#include "dx/blockstore.hpp"
#include "dx/bigint.hpp"

#include <cstdint>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

static bool expect(bool value, const char* message) {
    if (!value) std::cerr << "FAIL: " << message << '\n';
    return value;
}

int main() {
    bool ok = true;
    std::string error;

    // Prefix conversion must match the established fixed-width conversion.
    const dx::Big sample{ uint64_t(1234567890123456789ULL) };
    ok &= expect(sample.toDecimalPrefix(5) == "12345",
                  "decimal prefix should return only the requested leading digits");
    ok &= expect(sample.toDecimalPrefix(25) == sample.toDecimal(25),
                  "wide decimal prefix should preserve fixed-width zero padding");

    // Empty blocked streams are valid and should round-trip as empty.
    dx::BlockWriter emptyWriter;
    auto emptyBytes = emptyWriter.finish();
    dx::BlockReader emptyReader;
    ok &= expect(emptyReader.open(std::move(emptyBytes), &error),
                 "empty DXF2 file should open");
    ok &= expect(emptyReader.count() == 0, "empty DXF2 count should be zero");
    ok &= expect(emptyReader.readRange(0, 10).empty(),
                 "empty DXF2 range should be empty");

    // Multiple blocks should decode without changing their contents.
    dx::BlockWriter writer(3);
    writer.append("1234567890");
    auto bytes = writer.finish();
    dx::BlockReader reader;
    error.clear();
    ok &= expect(reader.open(bytes, &error), "valid multi-block DXF2 should open");
    ok &= expect(reader.readRange(0, 10) == "1234567890",
                 "multi-block range should round-trip");

    // A count that disagrees with blockCount must be rejected.
    auto badCount = bytes;
    badCount[8] = 0xFF;
    error.clear();
    dx::BlockReader countReader;
    ok &= expect(!countReader.open(std::move(badCount), &error),
                 "inconsistent block count must be rejected");

    // A repeated block offset is invalid and must be rejected.
    auto badOffsets = bytes;
    for (int i = 0; i < 8; ++i) badOffsets[40 + i] = badOffsets[32 + i];
    error.clear();
    dx::BlockReader offsetReader;
    ok &= expect(!offsetReader.open(std::move(badOffsets), &error),
                 "non-increasing block offsets must be rejected");

    return ok ? 0 : 1;
}
