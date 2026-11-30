#include "dx/format.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

static std::string readText(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + p);
    return std::string((std::istreambuf_iterator<char>(f)),
                        std::istreambuf_iterator<char>());
}

static std::vector<uint8_t> readBin(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + p);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)),
                                 std::istreambuf_iterator<char>());
}

static void writeBin(const std::string& p, const std::vector<uint8_t>& b) {
    std::ofstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot write " + p);
    f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
}

static void writeText(const std::string& p, const std::string& s) {
    std::ofstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot write " + p);
    f.write(s.data(), std::streamsize(s.size()));
}

static void usage() {
    std::puts(
        "dxtool — DX digit container utility\n"
        "\n"
        "  dxtool pack   <in.txt> <out.dx> [--mode auto|packed|rle|pattern|lz|constant]\n"
        "  dxtool unpack <in.dx>  <out.txt>\n"
        "  dxtool info   <in.dx>\n"
        "  dxtool check  <in.dx>\n"
        "  dxtool gen    <name> <count> <out.dx> [arg]\n"
        "\n"
        "  gen names:  pi  e  tau  phi  sqrt2  gamma  delta_feig\n"
        "              alpha_feig  zeta3  lcg  pattern\n"
        "\n"
        "  gen arg:    lcg      -> seed (uint64, default 42)\n"
        "              pattern  -> digit string (default 3141592653)\n"
        "\n"
        "  LZ mode stores repeated sequences as backward position references.\n"
        "  Digit streams may include one '.' which encodes as half a digit.\n"
        "  Spaces, commas and underscores in input are ignored.\n");
}

// Map a gen name to a constant id (0..8). Returns -1 if not a constant.
static int constantIdFromName(const std::string& n) {
    if (n == "pi")         return 0;
    if (n == "e")          return 1;
    if (n == "tau")        return 2;
    if (n == "phi")        return 3;
    if (n == "sqrt2")      return 4;
    if (n == "gamma")      return 5;
    if (n == "delta_feig") return 6;
    if (n == "alpha_feig") return 7;
    if (n == "zeta3")      return 8;
    return -1;
}

int main(int argc, char** argv) {
    if (argc < 3) { usage(); return 1; }
    std::string cmd = argv[1];

    try {
        if (cmd == "pack") {
            if (argc < 4) { usage(); return 1; }
            std::string mode = "auto";
            for (int i = 4; i < argc; ++i)
                if (!std::strcmp(argv[i], "--mode") && i + 1 < argc) mode = argv[++i];

            std::string raw = readText(argv[2]);
            std::string digits = dx::normalizeDigitStream(raw);

            dx::File f = dx::encode(digits, mode);
            auto bytes = dx::serialize(f);
            writeBin(argv[3], bytes);

            double eff = dx::effectiveDigitCount(digits);
            std::printf("codec=%s  chars=%zu  effective=%.1f  payload=%zu B  file=%zu B  %.4f bits/digit\n",
                        dx::kindName(f.kind),
                        digits.size(), eff,
                        f.payload.size(), bytes.size(),
                        eff > 0 ? bytes.size() * 8.0 / eff : 0.0);
        }
        else if (cmd == "unpack") {
            auto bytes = readBin(argv[2]);
            std::string err;
            auto f = dx::deserialize(bytes, &err);
            if (!f) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
            writeText(argv[3], dx::materialize(*f));
            std::printf("wrote %llu chars to %s\n",
                        (unsigned long long)f->count, argv[3]);
        }
        else if (cmd == "info" || cmd == "check") {
            auto bytes = readBin(argv[2]);
            std::string err;
            auto f = dx::deserialize(bytes, &err);
            if (!f) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
            double eff = (double)f->count;
            std::printf("file      : %s\n", argv[2]);
            std::printf("codec     : %s\n", dx::kindName(f->kind));
            std::printf("chars     : %llu\n", (unsigned long long)f->count);
            std::printf("payload   : %zu bytes\n", f->payload.size());
            std::printf("file size : %zu bytes\n", bytes.size());
            std::printf("density   : %.4f bits/digit\n",
                        bytes.size() * 8.0 / (eff > 0 ? eff : 1.0));
            std::printf("vs ASCII  : %.1fx smaller\n",
                        eff / double(bytes.size() ? bytes.size() : 1));
            if (cmd == "check") std::puts("checksum  : OK");
        }
        else if (cmd == "gen") {
            if (argc < 5) { usage(); return 1; }
            std::string what = argv[2];
            uint64_t n = std::strtoull(argv[3], nullptr, 10);
            if (n == 0) throw std::runtime_error("count must be > 0");

            dx::File f;
            f.count = n;

            int cid = constantIdFromName(what);
            if (cid >= 0) {
                uint64_t cap = dx::constantMaxDigits((uint8_t)cid);
                if (cap > 0 && n > cap) {
                    std::fprintf(stderr,
                        "note: %s is only available up to %llu digits; clamping\n",
                        dx::constantName((uint8_t)cid), (unsigned long long)cap);
                    n = cap;
                    f.count = n;
                }
                f.kind = dx::Kind::Constant;
                f.payload.push_back((uint8_t)cid);
            } else if (what == "lcg") {
                uint64_t seed = (argc > 5)
                    ? std::strtoull(argv[5], nullptr, 10)
                    : 88172645463325252ULL;
                f.kind = dx::Kind::Lcg;
                for (int i = 0; i < 8; ++i)
                    f.payload.push_back(uint8_t(seed >> (8 * i)));
            } else if (what == "pattern") {
                std::string pat = (argc > 5) ? argv[5] : "3141592653";
                pat = dx::normalizeDigitStream(pat);
                if (pat.empty())
                    throw std::runtime_error("pattern must contain digits");
                std::string sample;
                sample.reserve((size_t)n);
                for (uint64_t i = 0; i < n; ++i) sample.push_back(pat[i % pat.size()]);
                f = dx::encode(sample, "pattern");
            } else {
                throw std::runtime_error("unknown generator: " + what);
            }

            auto bytes = dx::serialize(f);
            writeBin(argv[4], bytes);
            std::printf("generated %llu chars -> %zu bytes (%s)\n",
                        (unsigned long long)f.count, bytes.size(),
                        dx::kindName(f.kind));
        }
        else { usage(); return 1; }
    }
    catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}