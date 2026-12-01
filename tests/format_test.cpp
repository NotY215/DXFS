#include "dx/format.hpp"
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

static void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
static void put64(std::vector<uint8_t>& out, uint64_t value) {
    for (unsigned i = 0; i < 8; ++i) out.push_back(uint8_t(value >> (i * 8)));
}
static uint64_t fnv1a(const std::vector<uint8_t>& bytes) {
    uint64_t hash = 1469598103934665603ULL;
    for (uint8_t byte : bytes) { hash ^= byte; hash *= 1099511628211ULL; }
    return hash;
}
static void roundTrip(const std::string& input) {
    dx::File encoded = dx::encode(input, "packed");
    const auto bytes = dx::serialize(encoded);
    std::string error;
    auto decoded = dx::deserialize(bytes, &error);
    require(bool(decoded), error.empty() ? "DX deserialize failed" : error.c_str());
    require(dx::materialize(*decoded) == input, "DX round-trip changed source bytes");
}
int main() {
    try {
        roundTrip("");
        roundTrip("012345678901234567890123456789");
        roundTrip("3.14159265358979323846264338327950288419716939937510");
        roundTrip(std::string(10000, 'Q'));
        std::string allAscii;
        for (int i = 0; i < 128; ++i) allAscii.push_back(char(i));
        roundTrip(allAscii);
        bool rejectedNonAscii = false;
        try { (void)dx::encode(std::string(1, char(0x80)), "packed"); }
        catch (const std::exception&) { rejectedNonAscii = true; }
        require(rejectedNonAscii, "non-ASCII input was not rejected explicitly");

        std::string twoSymbols;
        twoSymbols.reserve(20000);
        for (int i = 0; i < 10000; ++i) { twoSymbols.push_back('A'); twoSymbols.push_back('B'); }
        dx::File adaptive = dx::encode(twoSymbols, "packed");
        require(!adaptive.payload.empty() &&
                (adaptive.payload[0] == 3 || adaptive.payload[0] == 6),
                "two-symbol text selected an invalid Packed representation");
        roundTrip(twoSymbols);

        std::string skewedText;
        skewedText.append(12000, 'A');
        skewedText.append(1500, 'B');
        skewedText.append(500, 'C');
        auto huffmanPayload = dx::encHuffmanExported(skewedText);
        require(!huffmanPayload.empty() && huffmanPayload[0] == 5,
                "DXH encoder did not emit its representation marker");
        require(dx::decHuffmanExported(huffmanPayload, skewedText.size()) == skewedText,
                "DXH direct round-trip changed source bytes");
        roundTrip(skewedText);

        std::string alternating;
        alternating.reserve(40000);
        for (int i = 0; i < 20000; ++i) alternating += (i & 1) ? 'B' : 'A';
        dx::File contextPacked = dx::encode(alternating, "packed");
        require(!contextPacked.payload.empty() && contextPacked.payload[0] == 6,
                "predictable alternating text did not select DXP context storage");
        roundTrip(alternating);

        std::string threeSymbols;
        threeSymbols.reserve(30000);
        for (int i = 0; i < 10000; ++i) {
            threeSymbols.push_back("ABC"[i % 3]);
            threeSymbols.push_back("ABC"[(i + 1) % 3]);
            threeSymbols.push_back("ABC"[(i + 2) % 3]);
        }
        dx::File mixedRadix = dx::encode(threeSymbols, "packed");
        require(!mixedRadix.payload.empty() && mixedRadix.payload[0] == 4,
                "three-symbol text did not select mixed-radix alphabet storage");
        roundTrip(threeSymbols);

        dx::File singleton = dx::encode(std::string(10000, 'Z'), "packed");
        require(singleton.payload.size() == 3 && singleton.payload[0] == 3,
                "singleton alphabet representation is not minimal");
        roundTrip(std::string(10000, 'Z'));

        auto damaged = dx::serialize(dx::encode("checksum validation", "packed"));
        damaged.back() ^= 0x40;
        std::string error;
        require(!dx::deserialize(damaged, &error), "corrupted DX file passed CRC validation");
        auto damagedMetadata = dx::serialize(dx::encode("metadata validation", "packed"));
        damagedMetadata[6] ^= 0x01;
        require(!dx::deserialize(damagedMetadata, &error),
                "corrupted DX character-count metadata passed CRC validation");

        const std::string oldText = "DXF1 compatibility remains exact";
        dx::File oldFile;
        oldFile.kind = dx::Kind::Packed;
        oldFile.count = oldText.size();
        oldFile.payload = dx::encPackedExported(oldText);
        std::vector<uint8_t> legacy{'D','X','F','1',1,0,0,0};
        put64(legacy, oldFile.count);
        put64(legacy, oldFile.payload.size());
        put64(legacy, fnv1a(oldFile.payload));
        legacy.insert(legacy.end(), oldFile.payload.begin(), oldFile.payload.end());
        auto legacyDecoded = dx::deserialize(legacy, &error);
        require(bool(legacyDecoded), "legacy DXF1 could not be opened");
        require(dx::materialize(*legacyDecoded) == oldText, "legacy DXF1 changed source bytes");

        std::puts("format_validation OK");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "format_validation FAILED: %s\n", error.what());
        return 1;
    }
}