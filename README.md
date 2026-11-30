# DXFS

DXFS is a digit-container format, command-line utility, and desktop digit workspace written in C++20.

**Generator-first compression:** when a digit stream is verified as a supported mathematical constant, DXFS can store a compact generator description rather than storing every digit. For example, the current 100,000-digit π generator representation is approximately 33 bytes. This is a reproducible generator recipe, not ordinary compression of arbitrary digits.

## Applications

- **DX Studio** — Qt 6 desktop workspace for opening DXFS files, editing and viewing digit streams, searching, generating supported constants, saving compressed files, and exporting digits.
- **dxtool** — command-line pack, unpack, info, check, and generator utility.
- **dxedit** — POSIX terminal editor retained for terminal workflows.

## Build

See [docs/BUILDING.md](docs/BUILDING.md) for installing Qt 6 with aqt into `C:/Qt` and building DX Studio on Windows.

CLI-only build:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Qt 6 desktop build (Windows/MSVC example):

```powershell
cmake -S . -B build -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/msvc2022_64" -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

## Quick tour

```powershell
# Generate a compact 100,000-digit pi container
dxtool gen pi 100000 pi.dx

# Inspect and validate the container
dxtool info pi.dx
dxtool check pi.dx

# Restore the digits
dxtool unpack pi.dx pi.txt
```

## Existing representations

| Kind | Representation |
|---|---|
| Packed | Base-10 / base-11 packed digit cells |
| RLE | Consecutive repeated digit runs |
| Pattern | Repeating-period representation |
| DX-LZ | Packed literal runs and backward references |
| Constant | Supported mathematical constant generator |
| LCG | Deterministic pseudo-random digit generator |
| Blocked | Indexed packed blocks for range access |

No additional compression codec is being introduced in this performance-focused stage. The existing generator representation remains the preferred compact representation for supported constants when the input matches exactly. Arbitrary input continues to use the existing lossless codecs.

## DX Studio file workflow

DX Studio opens DXFS `.dx` containers and exports the visible digit stream to TXT, Markdown, CSV, JSON, HTML, or XML. New documents are digit-stream documents and support numeric characters plus a decimal point. The current DXFS format is not a general-purpose arbitrary-text or binary archive format.

The desktop generator calculates on a worker thread and then reveals the result in viewport chunks with a live digit counter. The Stop control stops the reveal and discards a calculation result that has not finished; cooperative cancellation inside the mathematical algorithms remains future work. The decimal-point display option places the decimal after the first digit.

## Performance direction

Current work focuses on faster .dx opening, background decoding and generation, responsive digit rendering, efficient scrolling and searching, and profiling arbitrary-precision calculations. DX Studio paints only visible digit rows rather than creating an individual UI element for every digit. See [docs/PERFORMANCE.md](docs/PERFORMANCE.md).

## Project policies

- [Contributing](CONTRIBUTING.md)
- [Code of Conduct](CODE_OF_CONDUCT.md)
- [Security](SECURITY.md)
- [Support](SUPPORT.md)
- [Citation](CITATION.cff)
- [Governance](GOVERNANCE.md)
- [License](LICENSE.txt)
