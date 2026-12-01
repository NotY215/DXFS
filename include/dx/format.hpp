#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace dx {

    // DXF1 compatibility constants. New files are written as compact DXF3.
    inline constexpr uint8_t VERSION = 1;
    inline constexpr size_t  HDR_SIZE = 32;

    enum class Kind : uint8_t {
        Packed   = 0,   // digits, 7-bit ASCII, adaptive alphabet, or mixed-radix packing
        Rle      = 1,
        Constant = 2,
        Lcg      = 3,
        Pattern  = 4,
        Blocked  = 5,
        Lz       = 6,   // legacy dictionary references to earlier digit sequences
    };

    const char* kindName(Kind k);

    // Constant ids
    //   0 = π      1 = e      2 = τ      3 = φ      4 = √2
    //   5 = γ      6 = δ      7 = α      8 = ζ(3)
    const char* constantName(uint8_t id);
    uint64_t    constantMaxDigits(uint8_t id);  // 0 = unlimited

    // For Constant files, payload[0] is the generator id. Optional payload[1]
    // stores the decimal-point character index (one byte); count includes the dot.
    struct File {
        Kind                 kind  = Kind::Packed;
        uint64_t             count = 0;
        std::vector<uint8_t> payload;
    };

    // A "digit string" is digits 0-9 optionally interleaved with '.'.
    // The parser also accepts ',' and '_' and skips them.
    bool isDigitStream(const std::string& s);
    bool hasDot(const std::string& s);
    std::string normalizeDigitStream(const std::string& s);
    double effectiveDigitCount(const std::string& s);   // '.' counts as 0.5

    std::vector<uint8_t> serialize(const File& f);
    std::optional<File>  deserialize(const std::vector<uint8_t>& bytes,
                                     std::string* err = nullptr);

    std::string materialize(const File& f);
    File        encode(const std::string& digits, const std::string& mode = "packed");

    // expose packed primitives for blockstore.cpp
    std::vector<uint8_t> encPackedExported(const std::string& d);
    std::string          decPackedExported(const std::vector<uint8_t>& p, uint64_t count);
    std::vector<uint8_t> encHuffmanExported(const std::string& input);
    std::string          decHuffmanExported(const std::vector<uint8_t>& payload, uint64_t count);
    std::vector<uint8_t> encContextExported(const std::string& input);
    std::string          decContextExported(const std::vector<uint8_t>& payload, uint64_t count);

    // Generators
    std::string constantDigits(uint8_t id, uint64_t count);
    std::string lcgDigits(uint64_t seed, uint64_t count);

} // namespace dx