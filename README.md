# DXFS

A digit-container format, command-line utility, and desktop digit workspace written in C++20.

**Honest math first:** 100,000 arbitrary decimal digits = 40.5 KiB of entropy,
so they cannot fit in 1 KiB. DXFS instead stores *generators* — the smallest
recipe that reproduces the digits — so 100k digits of π really do take 33 bytes.

## Applications

- **DX Studio** — Qt 6 desktop workspace for opening DXFS files, viewing digit streams, searching, generating supported constants, saving compressed files, and exporting digits.
- **dxtool** — command-line pack, unpack, info, check, and generator utility.
- **dxedit** — POSIX terminal editor retained for terminal workflows.

## Build

See [docs/BUILDING.md](docs/BUILDING.md) for installing Qt 6 with aqt into `C:/Qt` and building the desktop application on Windows.


```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

Binaries:

* `build/dxtool` — pack / unpack / info / gen / check
* `build/dxedit` — full-screen digit editor (POSIX)

## Quick tour

```sh
# honest path: 100k random digits -> 42 KB, close to the 40.5 KB entropy floor
./build/dxtool pack rand.txt rand.dx

# generative path: 100k digits of pi -> 33 bytes total
./build/dxtool gen pi 100000 pi.dx

# repeating pattern -> ~37 bytes
./build/dxtool gen pattern 100000 rep.dx 314159

# open either in the editor
./build/dxedit pi.dx
```

## Performance direction

The current development focus is faster .dx opening, background decoding and generation, responsive digit rendering, efficient scrolling and searching, and profiling arbitrary-precision calculations. No new compression methods are being added in this stage. See [docs/PERFORMANCE.md](docs/PERFORMANCE.md).

## Codecs

| codec    | representation                    | 100k random | 100k of π |
|----------|-----------------------------------|-------------|-----------|
| packed   | 19 digits per uint64              | 42.1 KB     | 42.1 KB   |
| rle      | (digit, run) pairs                | varies      | small     |
| pattern  | one period + repeat count         | no gain     | 2 B       |
| lz       | packed literals + backward refs   | varies      | varies    |
| constant | 1-byte id, digits recomputed      | n/a         | **33 B**  |
| lcg      | 8-byte seed                       | 40 B        | n/a       |

The `lz` codec stores repeated numeric sequences as backward distance/length references. `auto` compares it with the existing codecs and selects the smallest payload. Use `--mode lz` to force it.\n\nSee `src/format.cpp` for the details.

# File tree recap
```
dxfs/
├── CMakeLists.txt
├── README.md                       (optional)
├── .gitignore                      (optional)
├── cmake/
│   ├── roundtrip.cmake
│   └── pi_test.cmake
├── include/
│   └── dx/
│       ├── bigint.hpp
│       └── format.hpp
└── src/
├── format.cpp                  → libdxfmt.a
├── dxtool.cpp                  → dxtool  (CLI, has its own main)
└── dxedit.cpp                  → dxedit  (editor, has its own main)
```

## Project policies

- [Contributing](CONTRIBUTING.md)
- [Code of Conduct](CODE_OF_CONDUCT.md)
- [Security](SECURITY.md)
- [Support](SUPPORT.md)
- [Citation](CITATION.cff)
- [Governance](GOVERNANCE.md)
- [License](LICENSE)
