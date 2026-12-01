#include "dx/format.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <queue>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace dx {
namespace {
struct Node { uint64_t freq; int left; int right; int symbol; int minSymbol; };
struct QueueItem { uint64_t freq; int minSymbol; int node; };
struct Later {
    bool operator()(const QueueItem& a, const QueueItem& b) const {
        if (a.freq != b.freq) return a.freq > b.freq;
        if (a.minSymbol != b.minSymbol) return a.minSymbol > b.minSymbol;
        return a.node > b.node;
    }
};
struct Trie { int child[2] = {-1, -1}; int symbol = -1; };

std::vector<std::string> canonicalCodes(const std::vector<uint8_t>& symbols,
                                        const std::vector<uint8_t>& lengths) {
    std::vector<size_t> order(symbols.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (lengths[a] != lengths[b]) return lengths[a] < lengths[b];
        return symbols[a] < symbols[b];
    });
    std::vector<std::string> codes(symbols.size());
    if (order.empty()) return codes;
    std::string code(lengths[order[0]], '0');
    codes[order[0]] = code;
    for (size_t k = 1; k < order.size(); ++k) {
        size_t p = code.size();
        while (p && code[p - 1] == '1') { code[p - 1] = '0'; --p; }
        if (!p) throw std::runtime_error("invalid canonical Huffman lengths");
        code[p - 1] = '1';
        if (lengths[order[k]] < code.size()) throw std::runtime_error("invalid Huffman code order");
        code.append(size_t(lengths[order[k]]) - code.size(), '0');
        codes[order[k]] = code;
    }
    return codes;
}
}

std::vector<uint8_t> encHuffmanExported(const std::string& input) {
    std::array<uint64_t, 128> freq{};
    for (unsigned char c : input) {
        if (c > 127) throw std::runtime_error("DX Packed text currently supports ASCII only");
        ++freq[c];
    }
    std::vector<uint8_t> symbols;
    for (unsigned i = 0; i < 128; ++i) if (freq[i]) symbols.push_back(uint8_t(i));
    if (symbols.size() <= 1) return {};
    std::vector<Node> nodes;
    std::priority_queue<QueueItem, std::vector<QueueItem>, Later> q;
    for (uint8_t s : symbols) {
        int id = int(nodes.size());
        nodes.push_back({freq[s], -1, -1, int(s), int(s)});
        q.push({freq[s], int(s), id});
    }
    while (q.size() > 1) {
        auto a = q.top(); q.pop();
        auto b = q.top(); q.pop();
        int id = int(nodes.size());
        nodes.push_back({a.freq + b.freq, a.node, b.node, -1,
                         (std::min)(a.minSymbol, b.minSymbol)});
        q.push({a.freq + b.freq, nodes.back().minSymbol, id});
    }
    std::array<uint8_t, 128> lengthBySymbol{};
    auto visit = [&](auto&& self, int id, unsigned depth) -> void {
        const Node& n = nodes[size_t(id)];
        if (n.symbol >= 0) {
            lengthBySymbol[size_t(n.symbol)] = uint8_t((std::max)(1u, depth));
            return;
        }
        self(self, n.left, depth + 1);
        self(self, n.right, depth + 1);
    };
    visit(visit, q.top().node, 0);
    std::vector<uint8_t> lengths;
    lengths.reserve(symbols.size());
    for (uint8_t s : symbols) lengths.push_back(lengthBySymbol[s]);
    auto codes = canonicalCodes(symbols, lengths);

    std::vector<uint8_t> out{5, uint8_t(symbols.size())};
    out.insert(out.end(), symbols.begin(), symbols.end());
    out.insert(out.end(), lengths.begin(), lengths.end());
    uint8_t byte = 0; unsigned used = 0;
    for (unsigned char c : input) {
        const std::string& code = codes[size_t(std::lower_bound(symbols.begin(), symbols.end(), c) - symbols.begin())];
        for (char bit : code) {
            byte = uint8_t((byte << 1) | (bit == '1'));
            if (++used == 8) { out.push_back(byte); byte = 0; used = 0; }
        }
    }
    if (used) out.push_back(uint8_t(byte << (8 - used)));
    return out;
}

std::string decHuffmanExported(const std::vector<uint8_t>& payload, uint64_t count) {
    if (payload.size() < 2) throw std::runtime_error("truncated DXH header");
    const size_t n = payload[1];
    if (n < 2 || n > 128 || payload.size() < 2 + n * 2)
        throw std::runtime_error("invalid DXH alphabet table");
    std::vector<uint8_t> symbols(payload.begin() + 2, payload.begin() + 2 + n);
    std::vector<uint8_t> lengths(payload.begin() + 2 + n, payload.begin() + 2 + n * 2);
    std::array<bool, 128> seen{};
    for (size_t i = 0; i < n; ++i) {
        if (symbols[i] > 127 || seen[symbols[i]] || lengths[i] == 0 || lengths[i] > 127)
            throw std::runtime_error("invalid DXH symbol or code length");
        seen[symbols[i]] = true;
    }
    auto codes = canonicalCodes(symbols, lengths);
    std::vector<Trie> trie(1);
    for (size_t i = 0; i < n; ++i) {
        int node = 0;
        for (char bit : codes[i]) {
            if (trie[size_t(node)].symbol >= 0) throw std::runtime_error("invalid DXH prefix table");
            int b = bit == '1';
            if (trie[size_t(node)].child[b] < 0) {
                trie[size_t(node)].child[b] = int(trie.size());
                trie.emplace_back();
            }
            node = trie[size_t(node)].child[b];
        }
        if (trie[size_t(node)].symbol >= 0 || trie[size_t(node)].child[0] >= 0 ||
            trie[size_t(node)].child[1] >= 0) throw std::runtime_error("duplicate DXH code");
        trie[size_t(node)].symbol = symbols[i];
    }
    if (count > uint64_t((std::numeric_limits<size_t>::max)()))
        throw std::runtime_error("DXH output exceeds addressable memory");
    std::string out; out.reserve(size_t(count));
    size_t pos = 2 + n * 2;
    int node = 0;
    while (out.size() < size_t(count)) {
        if (pos >= payload.size()) throw std::runtime_error("truncated DXH bitstream");
        uint8_t b = payload[pos++];
        for (int shift = 7; shift >= 0 && out.size() < size_t(count); --shift) {
            int bit = (b >> shift) & 1;
            node = trie[size_t(node)].child[bit];
            if (node < 0) throw std::runtime_error("invalid DXH code");
            if (trie[size_t(node)].symbol >= 0) {
                out.push_back(char(trie[size_t(node)].symbol));
                node = 0;
            }
        }
    }
    if (node != 0) throw std::runtime_error("incomplete DXH final code");
    if (pos != payload.size()) {
        const uint8_t last = payload.back();
        const size_t usedBits = (size_t(count) == 0) ? 0 : 0;
        (void)last; (void)usedBits;
        if (pos != payload.size()) throw std::runtime_error("trailing DXH payload data");
    }
    return out;
}
} // namespace dx
