#include "dx/format.hpp"
#include "dx/bigint.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <limits>
#include <unordered_map>

namespace dx {

// ------------------------------------------------------------------ helpers
static uint64_t fnv1a(const uint8_t* p, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
    return h;
}

static uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc;
}
static void putVarint(std::vector<uint8_t>& out, uint64_t v) {
    while (v >= 0x80) { out.push_back(uint8_t(v) | 0x80); v >>= 7; }
    out.push_back(uint8_t(v));
}
static uint64_t getVarint(const std::vector<uint8_t>& in, size_t& pos) {
    uint64_t v = 0; int shift = 0;
    while (pos < in.size() && shift < 64) {
        uint8_t b = in[pos++];
        v |= uint64_t(b & 0x7F) << shift;
        if (!(b & 0x80)) break;
        shift += 7;
    }
    return v;
}

const char* kindName(Kind k) {
    switch (k) {
        case Kind::Packed:   return "packed";
        case Kind::Rle:      return "rle";
        case Kind::Constant: return "constant";
        case Kind::Lcg:      return "lcg";
        case Kind::Pattern:  return "pattern";
        case Kind::Blocked:  return "blocked";
        case Kind::Lz:       return "lz";
    }
    return "?";
}

// ---- digit stream helpers ----
bool hasDot(const std::string& s) {
    return s.find('.') != std::string::npos;
}

// Keep digits and at most one '.', skip whitespace/commas/underscores.
std::string normalizeDigitStream(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool sawDot = false;
    for (char c : s) {
        if (c >= '0' && c <= '9') out.push_back(c);
        else if (c == '.' && !sawDot) { out.push_back(c); sawDot = true; }
        else if (c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
                 c == ',' || c == '_') continue;
        else throw std::runtime_error(std::string("invalid character: '") + c + "'");
    }
    return out;
}

bool isDigitStream(const std::string& s) {
    try { normalizeDigitStream(s); return true; }
    catch (...) { return false; }
}

double effectiveDigitCount(const std::string& s) {
    double n = 0;
    for (char c : s) {
        if (c >= '0' && c <= '9') n += 1.0;
        else if (c == '.')        n += 0.5;
    }
    return n;
}

// ------------------------------------------------------------------- packed
// payload layout: [1 flag][N*8 bytes]
//   flag 0 = base-10, 19 digits/limb   (no dots)
//   flag 1 = base-11, 18 cells/limb    (dots -> cell value 10)
static std::vector<uint8_t> encPacked(const std::string& d) {
    std::vector<uint8_t> out;
    const bool dot = hasDot(d);
    const bool decimalOnly = std::all_of(d.begin(), d.end(), [](unsigned char c) {
        return (c >= '0' && c <= '9') || c == '.';
    });
    if (!decimalOnly) {
        std::array<uint64_t, 2> seen{};
        for (unsigned char ch : d) {
            if (ch > 0x7F) throw std::runtime_error("DX Packed text currently supports ASCII only");
            seen[ch >> 6] |= uint64_t(1) << (ch & 63);
        }
        std::vector<uint8_t> alphabet;
        for (unsigned ch = 0; ch < 128; ++ch)
            if (seen[ch >> 6] & (uint64_t(1) << (ch & 63)))
                alphabet.push_back(static_cast<uint8_t>(ch));

        std::vector<int16_t> code(128, -1);
        for (size_t i = 0; i < alphabet.size(); ++i) code[alphabet[i]] = static_cast<int16_t>(i);

        std::vector<uint8_t> sevenBit;
        sevenBit.reserve(1 + (d.size() * 7 + 7) / 8);
        sevenBit.push_back(2);
        uint32_t sevenBits = 0;
        unsigned sevenAvailable = 0;
        for (unsigned char ch : d) {
            sevenBits |= uint32_t(ch) << sevenAvailable;
            sevenAvailable += 7;
            while (sevenAvailable >= 8) {
                sevenBit.push_back(uint8_t(sevenBits & 0xFF));
                sevenBits >>= 8;
                sevenAvailable -= 8;
            }
        }
        if (sevenAvailable) sevenBit.push_back(uint8_t(sevenBits & 0xFF));

        if (alphabet.size() <= 1) {
            std::vector<uint8_t> compact{3, static_cast<uint8_t>(alphabet.size())};
            if (!alphabet.empty()) compact.push_back(alphabet[0]);
            return compact.size() < sevenBit.size() ? compact : sevenBit;
        }

        unsigned width = 0;
        size_t capacity = 1;
        while (capacity < alphabet.size()) { ++width; capacity <<= 1; }
        std::vector<uint8_t> compact;
        compact.reserve(2 + alphabet.size() + (d.size() * width + 7) / 8);
        compact.push_back(3);
        compact.push_back(static_cast<uint8_t>(alphabet.size()));
        compact.insert(compact.end(), alphabet.begin(), alphabet.end());

        uint32_t indexBits = 0;
        unsigned indexAvailable = 0;
        for (unsigned char ch : d) {
            indexBits |= uint32_t(code[ch]) << indexAvailable;
            indexAvailable += width;
            while (indexAvailable >= 8) {
                compact.push_back(uint8_t(indexBits & 0xFF));
                indexBits >>= 8;
                indexAvailable -= 8;
            }
        }
        if (indexAvailable) compact.push_back(uint8_t(indexBits & 0xFF));

        // Flag 4: blockwise base-N alphabet encoding.
        uint64_t groupPower = 1;
        unsigned groupSize = 0;
        while (groupPower <= (std::numeric_limits<uint64_t>::max)() / alphabet.size()) {
            groupPower *= alphabet.size();
            ++groupSize;
        }
        std::vector<uint8_t> mixed{4, static_cast<uint8_t>(alphabet.size())};
        mixed.insert(mixed.end(), alphabet.begin(), alphabet.end());

        auto byteWidthForPower = [](uint64_t power) -> unsigned {
            for (unsigned bytes = 1; bytes < 8; ++bytes)
                if (power <= (uint64_t(1) << (bytes * 8))) return bytes;
            return 8;
        };
        for (size_t offset = 0; offset < d.size();) {
            const size_t take = (std::min)(size_t(groupSize), d.size() - offset);
            uint64_t value = 0;
            for (size_t j = take; j > 0; --j)
                value = value * alphabet.size() +
                    uint64_t(code[static_cast<unsigned char>(d[offset + j - 1])]);
            uint64_t power = 1;
            for (size_t j = 0; j < take; ++j) power *= alphabet.size();
            const unsigned bytes = take == groupSize ? 8u : byteWidthForPower(power);
            for (unsigned j = 0; j < bytes; ++j)
                mixed.push_back(uint8_t(value >> (j * 8)));
            offset += take;
        }

        // Flag 5: DXH canonical Huffman representation. It adapts code
        // lengths to the actual per-file symbol frequencies.
        std::vector<uint8_t> huffman = encHuffmanExported(d);
        std::vector<uint8_t> context = encContextExported(d);
        const std::vector<uint8_t>* best = &sevenBit;
        if (compact.size() < best->size()) best = &compact;
        if (mixed.size() < best->size()) best = &mixed;
        if (!huffman.empty() && huffman.size() < best->size()) best = &huffman;
        if (!context.empty() && context.size() < best->size()) best = &context;
        return *best;
    }
    out.push_back(dot ? 1 : 0);

    if (!dot) {
        constexpr size_t PER = 19;
        out.reserve(1 + (d.size() / PER + 1) * 8);
        for (size_t i = 0; i < d.size(); i += PER) {
            size_t take = (std::min)(PER, d.size() - i);
            uint64_t v = 0;
            for (size_t j = 0; j < take; ++j) v = v * 10 + uint64_t(d[i + j] - '0');
            for (int b = 0; b < 8; ++b) out.push_back(uint8_t((v >> (8 * b)) & 0xFF));
        }
    } else {
        constexpr size_t PER = 18;
        out.reserve(1 + (d.size() / PER + 1) * 8);
        for (size_t i = 0; i < d.size(); i += PER) {
            size_t take = (std::min)(PER, d.size() - i);
            uint64_t v = 0;
            for (size_t j = 0; j < take; ++j) {
                uint64_t c = (d[i + j] == '.') ? 10u : uint64_t(d[i + j] - '0');
                v = v * 11 + c;
            }
            for (int b = 0; b < 8; ++b) out.push_back(uint8_t((v >> (8 * b)) & 0xFF));
        }
    }
    return out;
}

static std::string decPacked(const std::vector<uint8_t>& p, uint64_t count) {
    if (count > uint64_t((std::numeric_limits<size_t>::max)()))
        throw std::runtime_error("DX output exceeds addressable memory");
    if (p.empty()) {
        if (count != 0) throw std::runtime_error("empty Packed payload for nonempty data");
        return "";
    }
    uint8_t flag = p[0];
    std::string out;
    out.reserve((size_t)count);
    size_t pos = 1;
    uint64_t rem = count;

    if (flag == 2) {
        if (count > ((std::numeric_limits<uint64_t>::max)() - 7) / 7)
            throw std::runtime_error("7-bit packed character count overflow");
        const uint64_t expected = 1 + (count * 7 + 7) / 8;
        if (expected != p.size())
            throw std::runtime_error("invalid 7-bit packed payload length");
        size_t produced = 0;
        uint32_t bits = 0;
        unsigned available = 0;
        while (produced < count && pos < p.size()) {
            bits |= uint32_t(p[pos++]) << available;
            available += 8;
            while (available >= 7 && produced < count) {
                out.push_back(char(bits & 0x7F));
                bits >>= 7;
                available -= 7;
                ++produced;
            }
        }
        if (produced != count) throw std::runtime_error("truncated 7-bit packed payload");
        return out;
    } else if (flag == 3) {
        if (p.size() < 2) throw std::runtime_error("truncated adaptive alphabet header");
        const unsigned alphabetSize = p[1];
        if (alphabetSize > 128) throw std::runtime_error("invalid adaptive alphabet size");
        if (alphabetSize == 0) {
            if (count != 0 || p.size() != 2) throw std::runtime_error("invalid empty adaptive alphabet");
            return out;
        }
        if (p.size() < 2 + alphabetSize) throw std::runtime_error("truncated adaptive alphabet table");
        std::array<bool, 128> seenSymbols{};
        for (unsigned i = 0; i < alphabetSize; ++i) {
            uint8_t ch = p[2 + i];
            if (ch > 0x7F || seenSymbols[ch]) throw std::runtime_error("invalid adaptive alphabet symbol");
            seenSymbols[ch] = true;
        }
        size_t alphabetPos = 2 + alphabetSize;
        if (alphabetSize == 1) {
            if (p.size() != alphabetPos) throw std::runtime_error("unexpected singleton alphabet data");
            return std::string(static_cast<size_t>(count), char(p[2]));
        }
        unsigned width = 0;
        size_t capacity = 1;
        while (capacity < alphabetSize) { ++width; capacity <<= 1; }
        if (count > ((std::numeric_limits<uint64_t>::max)() - 7) / width)
            throw std::runtime_error("adaptive alphabet character count overflow");
        const uint64_t dataBytes = (count * width + 7) / 8;
        if (dataBytes != p.size() - alphabetPos) throw std::runtime_error("invalid adaptive alphabet payload length");
        uint32_t bits = 0;
        unsigned available = 0;
        uint64_t produced = 0;
        while (produced < count) {
            while (available < width) {
                if (alphabetPos >= p.size()) throw std::runtime_error("truncated adaptive alphabet data");
                bits |= uint32_t(p[alphabetPos++]) << available;
                available += 8;
            }
            uint32_t index = bits & ((uint32_t(1) << width) - 1);
            bits >>= width;
            available -= width;
            if (index >= alphabetSize) throw std::runtime_error("adaptive alphabet index out of range");
            out.push_back(char(p[2 + index]));
            ++produced;
        }
        return out;
    } else if (flag == 5) {
        return decHuffmanExported(p, count);
    } else if (flag == 6) {
        return decContextExported(p, count);
    } else if (flag == 4) {
        if (p.size() < 2) throw std::runtime_error("truncated mixed-radix alphabet header");
        const unsigned alphabetSize = p[1];
        if (alphabetSize < 2 || alphabetSize > 128)
            throw std::runtime_error("invalid mixed-radix alphabet size");
        if (p.size() < 2 + alphabetSize)
            throw std::runtime_error("truncated mixed-radix alphabet table");
        std::array<bool, 128> seenSymbols{};
        for (unsigned i = 0; i < alphabetSize; ++i) {
            uint8_t ch = p[2 + i];
            if (ch > 0x7F || seenSymbols[ch])
                throw std::runtime_error("invalid mixed-radix alphabet symbol");
            seenSymbols[ch] = true;
        }
        uint64_t groupPower = 1;
        unsigned groupSize = 0;
        while (groupPower <= (std::numeric_limits<uint64_t>::max)() / alphabetSize) {
            groupPower *= alphabetSize;
            ++groupSize;
        }
        auto byteWidthForPower = [](uint64_t power) -> unsigned {
            for (unsigned bytes = 1; bytes < 8; ++bytes)
                if (power <= (uint64_t(1) << (bytes * 8))) return bytes;
            return 8;
        };
        const uint64_t fullGroups = count / groupSize;
        const size_t tailCount = size_t(count % groupSize);
        if (fullGroups > (uint64_t((std::numeric_limits<size_t>::max)()) / 8))
            throw std::runtime_error("mixed-radix payload size overflow");
        uint64_t expectedData = fullGroups * 8;
        if (tailCount) {
            uint64_t tailPower = 1;
            for (size_t i = 0; i < tailCount; ++i) tailPower *= alphabetSize;
            expectedData += byteWidthForPower(tailPower);
        }
        const size_t tableEnd = 2 + alphabetSize;
        if (expectedData != p.size() - tableEnd)
            throw std::runtime_error("invalid mixed-radix payload length");
        size_t posMixed = tableEnd;
        uint64_t produced = 0;
        while (produced < count) {
            const size_t take = size_t((std::min<uint64_t>)(groupSize, count - produced));
            uint64_t power = 1;
            for (size_t i = 0; i < take; ++i) power *= alphabetSize;
            const unsigned bytes = take == groupSize ? 8u : byteWidthForPower(power);
            uint64_t value = 0;
            for (unsigned i = 0; i < bytes; ++i)
                value |= uint64_t(p[posMixed++]) << (i * 8);
            if (value >= power)
                throw std::runtime_error("mixed-radix block value out of range");
            for (size_t i = 0; i < take; ++i) {
                const unsigned index = unsigned(value % alphabetSize);
                value /= alphabetSize;
                out.push_back(char(p[2 + index]));
            }
            if (value != 0) throw std::runtime_error("nonzero mixed-radix block remainder");
            produced += take;
        }
        return out;
    } else if (flag == 0) {
        constexpr size_t PER = 19;
        const uint64_t groups = count / PER + (count % PER != 0);
        if (groups > (uint64_t((std::numeric_limits<size_t>::max)()) - 1) / 8 ||
            p.size() != 1 + size_t(groups) * 8)
            throw std::runtime_error("invalid base-10 Packed payload length");
        while (rem > 0 && pos + 8 <= p.size()) {
            uint64_t v = 0;
            for (int b = 0; b < 8; ++b) v |= uint64_t(p[pos + b]) << (8 * b);
            pos += 8;
            size_t take = size_t((std::min<uint64_t>)(PER, rem));
            char blk[19];
            for (int i = 18; i >= 0; --i) { blk[i] = char('0' + int(v % 10)); v /= 10; }
            out.append(blk + (19 - take), take);
            rem -= take;
        }
    } else if (flag == 1) {
        constexpr size_t PER = 18;
        const uint64_t groups = count / PER + (count % PER != 0);
        if (groups > (uint64_t((std::numeric_limits<size_t>::max)()) - 1) / 8 ||
            p.size() != 1 + size_t(groups) * 8)
            throw std::runtime_error("invalid base-11 Packed payload length");
        while (rem > 0 && pos + 8 <= p.size()) {
            uint64_t v = 0;
            for (int b = 0; b < 8; ++b) v |= uint64_t(p[pos + b]) << (8 * b);
            pos += 8;
            size_t take = size_t((std::min<uint64_t>)(PER, rem));
            char blk[18];
            for (int i = 17; i >= 0; --i) {
                int c = int(v % 11);
                blk[i] = (c == 10) ? '.' : char('0' + c);
                v /= 11;
            }
            out.append(blk + (18 - take), take);
            rem -= take;
        }
    }
    return out;
}

std::vector<uint8_t> encPackedExported(const std::string& d) { return encPacked(d); }
std::string          decPackedExported(const std::vector<uint8_t>& p, uint64_t n) {
    return decPacked(p, n);
}

// ---------------------------------------------------------------------- rle
static std::vector<uint8_t> encRle(const std::string& d) {
    std::vector<uint8_t> out;
    size_t i = 0;
    while (i < d.size()) {
        char c = d[i];
        size_t j = i;
        while (j < d.size() && d[j] == c) ++j;
        out.push_back(uint8_t(c == '.' ? 10 : (c - '0')));
        putVarint(out, j - i);
        i = j;
    }
    return out;
}
static std::string decRle(const std::vector<uint8_t>& p, uint64_t count) {
    std::string out;
    out.reserve((size_t)count);
    size_t pos = 0;
    while (out.size() < count && pos < p.size()) {
        uint8_t d = p[pos++];
        uint64_t run = getVarint(p, pos);
        char c = (d == 10) ? '.' : char('0' + int(d));
        for (uint64_t i = 0; i < run && out.size() < count; ++i) out.push_back(c);
    }
    return out;
}


 // DX-LZ: tag 0 = packed literal run; tag 1 = backward distance/length.
static std::vector<uint8_t> encLz(const std::string& d) {
    std::vector<uint8_t> out;
    std::unordered_map<uint32_t, size_t> latest;
    auto cell = [](char c) -> uint32_t { return c == '.' ? 10u : uint32_t(c - '0'); };
    auto keyAt = [&](size_t p) -> uint32_t {
        return cell(d[p]) * 121u + cell(d[p + 1]) * 11u + cell(d[p + 2]);
    };
    auto add = [&](size_t p) { if (p + 2 < d.size()) latest[keyAt(p)] = p; };
    auto match = [&](size_t p, size_t& distance, size_t& length) {
        if (p + 2 >= d.size()) return false;
        auto it = latest.find(keyAt(p));
        if (it == latest.end() || it->second >= p) return false;
        size_t candidate = it->second, dist = p - candidate, n = 3;
        while (p + n < d.size() && d[candidate + (n % dist)] == d[p + n]) ++n;
        if (n < 3) return false;
        distance = dist; length = n; return true;
    };
    size_t p = 0;
    while (p < d.size()) {
        size_t distance = 0, length = 0;
        if (match(p, distance, length)) {
            out.push_back(1); putVarint(out, distance); putVarint(out, length);
            for (size_t i = 0; i < length; ++i) add(p + i);
            p += length; continue;
        }
        size_t start = p++;
        add(start);
        while (p < d.size() && !match(p, distance, length)) add(p++);
        size_t count = p - start;
        out.push_back(0); putVarint(out, count);
        for (size_t i = 0; i < count; i += 2) {
            uint8_t a = uint8_t(cell(d[start + i]));
            uint8_t b = i + 1 < count ? uint8_t(cell(d[start + i + 1])) : 0;
            out.push_back(uint8_t((a << 4) | b));
        }
    }
    return out;
}

static std::string decLz(const std::vector<uint8_t>& p, uint64_t count) {
    if (count > uint64_t((std::numeric_limits<size_t>::max)()))
        throw std::runtime_error("LZ output too large");
    std::string out; out.reserve(size_t(count));
    size_t pos = 0;
    auto readVar = [&]() -> uint64_t {
        uint64_t value = 0; unsigned shift = 0;
        while (pos < p.size() && shift <= 63) {
            uint8_t b = p[pos++];
            if (shift == 63 && (b & 0x7E)) throw std::runtime_error("invalid LZ varint");
            value |= uint64_t(b & 0x7F) << shift;
            if (!(b & 0x80)) return value;
            shift += 7;
        }
        throw std::runtime_error("truncated LZ varint");
    };
    while (out.size() < size_t(count)) {
        if (pos >= p.size()) throw std::runtime_error("truncated LZ token");
        uint8_t tag = p[pos++];
        if (tag == 0) {
            uint64_t n = readVar();
            if (!n || n > count - out.size()) throw std::runtime_error("invalid LZ literal length");
            uint64_t bytes = (n + 1) / 2;
            if (bytes > p.size() - pos) throw std::runtime_error("truncated LZ literals");
            for (uint64_t i = 0; i < n; ++i) {
                uint8_t b = p[pos + size_t(i / 2)];
                uint8_t v = (i & 1) ? (b & 15) : (b >> 4);
                if (v > 10) throw std::runtime_error("invalid LZ digit cell");
                out.push_back(v == 10 ? '.' : char('0' + v));
            }
            pos += size_t(bytes);
        } else if (tag == 1) {
            uint64_t distance = readVar(), n = readVar();
            if (!distance || distance > out.size() || n < 3 || n > count - out.size())
                throw std::runtime_error("invalid LZ back-reference");
            for (uint64_t i = 0; i < n; ++i) out.push_back(out[out.size() - size_t(distance)]);
        } else throw std::runtime_error("unknown LZ token");
    }
    if (pos != p.size()) throw std::runtime_error("trailing LZ payload data");
    return out;
}

// ------------------------------------------------------------------ pattern
static uint64_t smallestPeriod(const std::string& d) {
    size_t n = d.size();
    if (n == 0) return 0;
    std::vector<size_t> pi(n, 0);
    for (size_t i = 1; i < n; ++i) {
        size_t j = pi[i - 1];
        while (j > 0 && d[i] != d[j]) j = pi[j - 1];
        if (d[i] == d[j]) ++j;
        pi[i] = j;
    }
    return n - pi[n - 1];
}
static std::vector<uint8_t> encPattern(const std::string& d) {
    std::vector<uint8_t> out;
    uint64_t p = smallestPeriod(d);
    putVarint(out, p);
    for (uint64_t i = 0; i < p && i < d.size(); ++i)
        out.push_back(uint8_t(d[i] == '.' ? 10 : (d[i] - '0')));
    return out;
}
static std::string decPattern(const std::vector<uint8_t>& p, uint64_t count) {
    size_t pos = 0;
    uint64_t period = getVarint(p, pos);
    std::string pat;
    for (uint64_t i = 0; i < period && pos < p.size(); ++i) {
        uint8_t c = p[pos++];
        pat.push_back(c == 10 ? '.' : char('0' + int(c)));
    }
    if (pat.empty()) return std::string((size_t)count, '0');
    std::string out;
    out.reserve((size_t)count);
    for (uint64_t i = 0; i < count; ++i) out.push_back(pat[i % pat.size()]);
    return out;
}

// ---------------------------------------------------------------------- lcg
static uint64_t xorshift64star(uint64_t& s) {
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return s * 2685821657736338717ULL;
}
std::string lcgDigits(uint64_t seed, uint64_t count) {
    if (seed == 0) seed = 88172645463325252ULL;
    std::string out;
    out.reserve((size_t)count);
    for (uint64_t i = 0; i < count; ++i)
        out.push_back(char('0' + int(xorshift64star(seed) % 10)));
    return out;
}

// ---------------------------------------------------------------- constants
const char* constantName(uint8_t id) {
    switch (id) {
        case 0: return "pi";
        case 1: return "e";
        case 2: return "tau";
        case 3: return "phi";
        case 4: return "sqrt2";
        case 5: return "gamma";
        case 6: return "delta_feig";
        case 7: return "alpha_feig";
        case 8: return "zeta3";
    }
    return "?";
}

uint64_t constantMaxDigits(uint8_t id) {
    switch (id) {
        case 0: case 1: case 2: case 3: case 4: case 8: return 0;   // unlimited
        case 5: return 300;    // γ — hardcoded prefix
        case 6: return 100;    // δ — hardcoded prefix
        case 7: return 100;    // α — hardcoded prefix
    }
    return 0;
}

// Precomputed prefixes for the constants that have no fast elementary series.
// These are the correct decimal expansions of the respective constants.
static const char* PREFIX_GAMMA =
    "57721566490153286060651209008240243104215933593992359880576723488486772677766467093694706329174674951463144724980708248096050401"
    "38601962676907692904662945678078955331854478399466380022144501178156878131318164102705893567893961147627475434344418174920652913"
    "73105012931725544625852462258110666594432174516970629195980645707188302991710408947701853207310887107261338356671412850359338888"
    "60606533939398254071212831179307286181667581638339954904877163555944050952897542040940107384779647621226441395249842537981870050"
    "55442652364780717572315529749137714280381193341673368752895509383681362962981983442176244276188845768349496897230215859356321209"
    "67342105018593658416061574551765201560334240659549468623231467701991220813733339539632626128449131686814925485147792089651723891";

static const char* PREFIX_FEIG_DELTA =
    "46692016091029906718532038204662016172581855774757684187738118348702423277031177445438339168845203975566091405560962346601017354"
    "21909433368755924360509361075972881235762922926125641120040016047396105993678550151616928155817218117945248478031367854618058747";

static const char* PREFIX_FEIG_ALPHA =
    "25029078750958928222839028732182157863812713767271411835694270655802144153261832173346780155640531580123799783437824496987119845"
    "86678668141582454094722486901126430963795137174155042469008975731235680614246992663096088224732301126859388960641949393103725633";

std::string constantDigits(uint8_t id, uint64_t count) {
    if (count == 0) return "";
    switch (id) {
        case 0: return piScaled(size_t(count) - 1).toDecimal(size_t(count));
        case 1: return eScaled(size_t(count) - 1).toDecimal(size_t(count));
        case 2: {   // τ = 2π
            Big p = piScaled(size_t(count) - 1);
            p.mulSmall(2);
            return p.toDecimal(size_t(count));
        }
        case 3: return phiScaled(size_t(count) - 1).toDecimal(size_t(count));
        case 4: return sqrtScaled(2, size_t(count) - 1).toDecimal(size_t(count));

        case 5: {   // γ — hardcoded prefix, integer part 0
            std::string s = "0";
            std::string pre = PREFIX_GAMMA;
            size_t want = size_t(count) - 1;
            if (want <= pre.size()) s += pre.substr(0, want);
            else s += pre;                          // caller should have warned
            return s;
        }
        case 6: {   // δ — integer part 4
            std::string s = "4";
            std::string pre = PREFIX_FEIG_DELTA;
            size_t want = size_t(count) - 1;
            if (want <= pre.size()) s += pre.substr(0, want);
            else s += pre;
            return s;
        }
        case 7: {   // α — integer part 2
            std::string s = "2";
            std::string pre = PREFIX_FEIG_ALPHA;
            size_t want = size_t(count) - 1;
            if (want <= pre.size()) s += pre.substr(0, want);
            else s += pre;
            return s;
        }
        case 8: {   // ζ(3) via Apéry's accelerated series
            size_t digits = size_t(count) - 1;
            const size_t guard = 24;
            size_t g = digits + guard;

            Big scale = pow10(g);            // 10^g
            Big total = scale;
            total.divSmall(1);               // = scale
            // sum = Σ_{k=1}^∞ (-1)^(k-1) / (k³ * C(2k,k))
            Big binom(1);                    // C(2k,k)
            Big bigK(0);
            Big term;
            uint64_t k = 1;
            while (true) {
                // update binomial: C(2k,k) = C(2k-2,k-1) * (2k)(2k-1)/k²
                if (k == 1) {
                    binom = Big(2);
                } else {
                    uint64_t a = 2 * k, b = 2 * k - 1;
                    binom.mulSmall(a);
                    binom.mulSmall(b);
                    binom.divSmall(k * k);
                }
                // term = 10^g / (k³ * C(2k,k))
                term = scale;
                uint64_t kk = k * k * k;
                term.divSmall(kk);
                Big denom = binom;
                Big q = term;
                q.divBig(denom);
                if (q.isZero()) break;
                if (k & 1) total.add(q); else total.sub(q);
                ++k;
                if (k > 50000) break;        // safety for very large requests
            }
            total.mulSmall(5);
            total.divSmall(2);
            for (size_t i = 0; i < guard; ++i) total.divSmall(10);
            return total.toDecimal(size_t(count));
        }
    }
    return std::string((size_t)count, '0');
}

// ------------------------------------------------------------- container I/O
std::vector<uint8_t> serialize(const File& f) {
    if (uint8_t(f.kind) > uint8_t(Kind::Lz)) throw std::runtime_error("unknown DX codec kind");
    std::vector<uint8_t> out;
    out.reserve(11 + 10 + f.payload.size());
    out.insert(out.end(), {'D','X','F','3'});
    out.push_back(3);
    out.push_back(uint8_t(f.kind));
    putVarint(out, f.count);
    uint32_t crc = crc32Update(0xFFFFFFFFu, out.data() + 5, out.size() - 5);
    crc = crc32Update(crc, f.payload.data(), f.payload.size());
    const uint32_t checksum = ~crc;
    for (unsigned i = 0; i < 4; ++i) out.push_back(uint8_t(checksum >> (8 * i)));
    out.insert(out.end(), f.payload.begin(), f.payload.end());
    return out;
}

std::optional<File> deserialize(const std::vector<uint8_t>& b, std::string* err) {
    auto fail = [&](const char* m) -> std::optional<File> { if (err) *err = m; return std::nullopt; };
    if (b.size() < 4) return fail("file too short");
    if (std::memcmp(b.data(), "DXF1", 4) == 0) {
        if (b.size() < HDR_SIZE) return fail("legacy DXF1 file too short");
        if (b[4] != VERSION) return fail("unsupported DXF1 version");
        if (b[5] > uint8_t(Kind::Lz)) return fail("unknown DX codec kind");
        auto get64 = [&](size_t off) {
            uint64_t v = 0;
            for (int i = 0; i < 8; ++i) v |= uint64_t(b[off + i]) << (8 * i);
            return v;
        };
        const uint64_t count = get64(8), plen = get64(16), checksum = get64(24);
        if (plen != uint64_t(b.size() - HDR_SIZE)) return fail("legacy DXF1 payload length mismatch");
        File f; f.kind = Kind(b[5]); f.count = count;
        f.payload.assign(b.begin() + HDR_SIZE, b.end());
        if (fnv1a(f.payload.data(), f.payload.size()) != checksum) return fail("legacy DXF1 checksum mismatch");
        return f;
    }
    if (std::memcmp(b.data(), "DXF3", 4) != 0) return fail("bad DX magic");
    if (b.size() < 10) return fail("compact DXF3 file too short");
    if (b[4] != 3) return fail("unsupported DXF3 version");
    if (b[5] > uint8_t(Kind::Lz)) return fail("unknown DX codec kind");
    size_t pos = 6; uint64_t count = 0; unsigned shift = 0; bool terminated = false;
    while (pos < b.size() && shift <= 63) {
        const uint8_t byte = b[pos++];
        if (shift == 63 && (byte & 0x7E)) return fail("DX character count varint overflow");
        count |= uint64_t(byte & 0x7F) << shift;
        if (!(byte & 0x80)) { terminated = true; break; }
        shift += 7;
    }
    if (!terminated) return fail("truncated DX character count");
    if (b.size() - pos < 4) return fail("truncated DX checksum");
    const uint32_t expectedCrc = uint32_t(b[pos]) | (uint32_t(b[pos+1]) << 8) |
        (uint32_t(b[pos+2]) << 16) | (uint32_t(b[pos+3]) << 24);
    pos += 4;
    File f; f.kind = Kind(b[5]); f.count = count;
    f.payload.assign(b.begin() + static_cast<ptrdiff_t>(pos), b.end());
    uint32_t crc = crc32Update(0xFFFFFFFFu, b.data() + 5, pos - 5 - 4);
    crc = crc32Update(crc, f.payload.data(), f.payload.size());
    if (~crc != expectedCrc) return fail("DXF3 CRC32 checksum mismatch");
    return f;
}
std::string materialize(const File& f) {
    switch (f.kind) {
        case Kind::Packed:  return decPacked(f.payload, f.count);
        case Kind::Rle:     return decRle(f.payload, f.count);
        case Kind::Pattern: return decPattern(f.payload, f.count);
        case Kind::Lz:      return decLz(f.payload, f.count);
        case Kind::Constant: {
            if (f.payload.empty()) throw std::runtime_error("constant file has no generator id");
            if (f.payload.size() > 2) throw std::runtime_error("constant file has unsupported metadata");
            const bool decimal = f.payload.size() == 2;
            if (!decimal) return constantDigits(f.payload[0], f.count);
            const size_t dotAt = f.payload[1];
            if (f.count == 0 || dotAt == 0 || dotAt >= f.count)
                throw std::runtime_error("invalid constant decimal marker");
            std::string out = constantDigits(f.payload[0], f.count - 1);
            out.insert(dotAt, 1, '.');
            return out;
        }
        case Kind::Lcg: {
            uint64_t s = 0;
            for (size_t i = 0; i < 8 && i < f.payload.size(); ++i)
                s |= uint64_t(f.payload[i]) << (8 * i);
            return lcgDigits(s, f.count);
        }
        case Kind::Blocked: return {};    // must be opened via BlockReader
    }
    return {};
}

File encode(const std::string& raw, const std::string& mode) {
    const bool digitStream = std::all_of(raw.begin(), raw.end(), [](unsigned char c) {
        return (c >= '0' && c <= '9') || c == '.';
    }) && std::count(raw.begin(), raw.end(), '.') <= 1;
    if (!digitStream) {
        File textFile;
        textFile.kind = Kind::Packed;
        textFile.count = raw.size();
        textFile.payload = encPacked(raw);
        return textFile;
    }
    std::string digits = normalizeDigitStream(raw);
    const size_t outputCount = digits.size();
    const size_t dotAt = digits.find('.');
    const bool decimal = dotAt != std::string::npos;
    const bool decimalMarkerSupported = !decimal || (dotAt > 0 && dotAt < outputCount - 1 && dotAt <= 255);
    std::string numeric;
    numeric.reserve(digits.size() - (decimal ? 1 : 0));
    if (decimal) {
        numeric.assign(digits.data(), dotAt);
        numeric.append(digits.data() + dotAt + 1, digits.size() - dotAt - 1);
    } else {
        numeric = digits;
    }
    const size_t n = numeric.size();

    auto mkConst = [outputCount, decimal, dotAt, decimalMarkerSupported](uint8_t id) -> File {
        if (!decimalMarkerSupported) throw std::runtime_error("constant decimal point must be between digits and within the one-byte marker range");
        File f;
        f.kind = Kind::Constant;
        f.count = outputCount;
        f.payload.push_back(id);
        if (decimal) f.payload.push_back((uint8_t)dotAt);
        return f;
    };

    if (mode == "packed")  { File f; f.kind = Kind::Packed;  f.count = outputCount; f.payload = encPacked(digits);  return f; }
    if (mode == "rle")     { File f; f.kind = Kind::Rle;     f.count = outputCount; f.payload = encRle(digits);     return f; }
    if (mode == "pattern") { File f; f.kind = Kind::Pattern; f.count = outputCount; f.payload = encPattern(digits); return f; }
    if (mode == "lz")      { File f; f.kind = Kind::Lz; f.count = outputCount; f.payload = encLz(digits); return f; }

    if (mode == "pi" || mode == "e" || mode == "tau" || mode == "phi" ||
        mode == "sqrt2" || mode == "gamma" || mode == "delta_feig" ||
        mode == "alpha_feig" || mode == "zeta3" || mode == "constant") {
        uint8_t id = 0;
        if (mode == "pi") id = 0;
        else if (mode == "e") id = 1;
        else if (mode == "tau") id = 2;
        else if (mode == "phi") id = 3;
        else if (mode == "sqrt2") id = 4;
        else if (mode == "gamma") id = 5;
        else if (mode == "delta_feig") id = 6;
        else if (mode == "alpha_feig") id = 7;
        else if (mode == "zeta3") id = 8;

        if (mode == "constant") {
            for (uint8_t i = 0; i < 9; ++i)
                if (constantDigits(i, n) == numeric) return mkConst(i);
            throw std::runtime_error("digits do not match any known constant");
        }
        if (constantDigits(id, n) != numeric)
            throw std::runtime_error(std::string("digits do not match ") + mode);
        return mkConst(id);
    }

    static const struct { const char* pfx; uint8_t id; } KNOWN[] = {
        {"31415926535897932384626433832795", 0},
        {"27182818284590452353602874713527", 1},
        {"62831853071795864769252867665590", 2},
        {"16180339887498948482045868343656", 3},
        {"14142135623730950488016887242096", 4},
        {"05772156649015328606065120900824", 5},
        {"46692016091029906718532038204662", 6},
        {"25029078750958928222839028732182", 7},
        {"12020569031595942853997381615114", 8},
    };
    if (n >= 32 && decimalMarkerSupported) {
        for (const auto& kn : KNOWN) {
            if (std::memcmp(numeric.data(), kn.pfx, 32) != 0) continue;
            if (constantDigits(kn.id, n) == numeric) return mkConst(kn.id);
            break;
        }
    }

    File a{Kind::Packed, outputCount, encPacked(digits)};
    File b{Kind::Rle, outputCount, encRle(digits)};
    File c{Kind::Pattern, outputCount, encPattern(digits)};
    File d{Kind::Lz, outputCount, encLz(digits)};
    const File* best = &a;
    if (b.payload.size() < best->payload.size()) best = &b;
    if (c.payload.size() < best->payload.size()) best = &c;
    if (d.payload.size() < best->payload.size()) best = &d;
    return *best;
}

} // namespace dx