# DXFS Performance Focus

This development stage prioritizes application responsiveness and fast access to digit data. It does not introduce additional compression codecs.

## Current priorities

1. **Fast container opening:** read and validate the container, then perform expensive decoding or mathematical generation away from the UI thread.
2. **Responsive rendering:** use a virtual digit viewport that paints only visible rows instead of constructing a widget per digit or laying out the entire stream as individual UI elements.
3. **Fast navigation:** maintain row-based scrolling and search without repainting off-screen digits.
4. **Faster calculations:** profile the arbitrary-precision arithmetic and constant-generation paths before changing algorithms. Optimize allocation, limb operations, and repeated conversions only where benchmarks show a benefit.
5. **Reliable file operations:** keep encode, decode, generation, and export work off the GUI thread and report failures without freezing the application.
6. **Benchmark-driven changes:** measure cold open, decode/materialization, calculation, first paint, scroll throughput, save, and export independently.

## Generator-first compression

The compact generator representation remains the preferred route when the input is verified to match a supported mathematical constant or generator. It stores the generator identity and requested digit count, then recreates the digits when opened. Arbitrary input continues to use the existing lossless codecs.

## Rendering model

DX Studio's Qt digit view paints only the visible 80-character rows. The backing digit stream is held as a contiguous string, while the viewport limits painting to the current scroll window. This avoids creating thousands or millions of individual text controls.

## Measurement requirements

Do not publish speedup claims without repeatable before-and-after measurements on the same machine, build configuration, file, and warm/cold-cache conditions. Track peak memory as well as elapsed time.


## DX Studio workflow

- The Open command is restricted to DXFS `.dx` containers. Text and other output formats are produced through Export.
- Export formats currently supported by the desktop UI: TXT, Markdown, CSV, JSON, HTML, and XML.
- New file creates an empty digit-stream document. The editor accepts numeric characters and a decimal point; arbitrary prose/binary files are not part of the current digit-stream format.
- Unsaved changes are checked before opening another file, creating a new file, or closing the application.
- Generator results are calculated on a worker thread, then streamed into the viewport in chunks with a live count. Stop halts the reveal and discards a result if the calculation is still running; the current constant-generation algorithms do not yet expose cooperative cancellation inside their arithmetic loops.
- The decimal display option inserts a visual decimal point after the first digit. It is retained as part of the digit stream when saved/exported.
