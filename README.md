# DXFS

DXFS is a digit-container format and editor written in C++20. It stores numeric
streams using compact codecs or generator descriptions, then reconstructs the
original data when opened.

**Generator storage:** 100,000 digits of π can be represented by a compact
constant-generator record instead of storing all 100,000 digits. This is a
reproducible generator representation, not general-purpose compression of
arbitrary data.

## Build

Requirements:

- CMake 3.20 or newer
- A C++20 compiler
- Windows: Visual Studio 2022 or another supported MSVC toolchain
- POSIX: a C++20 compiler for the terminal editor

Configure and build:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The build produces:

- **Windows:** `bin/dxtool.exe` and `bin/dxstudio.exe`
- **POSIX:** `bin/dxtool` and `bin/dxedit`

DX Studio is the native Win32 editor. The current application does not require
Qt.

## Quick tour

```sh
# Pack a digit text file
dxtool pack input.txt output.dx

# Reconstruct a DX file as text
dxtool unpack output.dx restored.txt

# Store 100,000 digits of pi as a generator description
dxtool gen pi 100000 pi.dx

# Inspect a DX file
dxtool info pi.dx
```

## Storage methods

| Method | Representation | Best suited for |
|---|---|---|
| Packed | Groups decimal cells into compact integer words | General digit streams |
| RLE | Repeated digit plus run length | Long repeated runs |
| Pattern | One repeating period | Repeating sequences |
| LZ | Packed literals and backward references | Repeated substrings |
| Constant | Generator identifier and requested digit count | Supported mathematical constants |
| LCG | Seed and sequence length | Reproducible pseudo-random streams |
| Blocked (DXF2) | Indexed independently decodable blocks | Large files and range-based reading |

The `auto` mode compares the applicable ordinary codecs. Generator storage is
used when the input is explicitly represented as a supported constant
generator. LZ can also be selected explicitly with `--mode lz`.

Constant-generator records can also preserve a decimal point without expanding
the generated digits. The generator ID remains one byte and an optional second
payload byte stores the decimal-point position. For example, a π record with a
decimal point is 34 bytes total (32-byte header + 2-byte payload), compared
with 33 bytes when no decimal point is present. The digit count includes the
visible decimal point. Existing one-byte constant records remain readable.

## DX Studio

DX Studio is the Windows desktop editor. It retains the native Win32 UI and
does not depend on the experimental Qt interface.

Current performance work includes:

- Background file reading and decoding so the window remains responsive.
- Progressive display of decoded content after the background load completes.
- Constant-generator files reopening through the streaming generator.
- Batched digit rendering to reduce repeated full-buffer redraw work.
- Prefix-only decimal conversion for live previews of supported generators.
- Lazy DXF2 block access for large files, avoiding full materialization at open.
- Decimal-point preservation in ordinary packed DX files.

The editor enforces its configured digit-buffer limit. DXF2 files that declare
more digits than the editor can safely handle are rejected before being shown.

## DXF2 block format

DXF2 stores a digit count, block size, block count, and an offset index followed
by independently packed blocks. The reader validates the index before accepting
the file, including block-count consistency, payload bounds, and strictly
increasing offsets. Empty blocked files are valid.

## Tests

CTest includes:

- Packed round-trip
- π generator output
- LZ round-trip
- Decimal-point round-trip
- DXF2 block index and empty-file validation

Run all configured tests with:

```sh
ctest --test-dir build -C Release --output-on-failure
```

## Project policies

- [Contributing](CONTRIBUTING.md)
- [Code of Conduct](CODE_OF_CONDUCT.md)
- [Security](SECURITY.md)
- [Support](SUPPORT.md)
- [Citation](CITATION.cff)
- [Governance](GOVERNANCE.md)
- [License](LICENSE)
