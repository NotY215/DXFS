# Research 08: DXF3 Container and Integrity

## 1. Question and conclusion

How can DXFS identify a representation, know the decoded character count, and detect accidental corruption without a large fixed header? DXF3 uses a compact header with a variable-length character count and checksum.

## 2. Header fields

The documented DXF3 layout contains:
- 4-byte magic.
- 1-byte version.
- 1-byte representation kind.
- Variable-length character count.
- 4-byte CRC32 field.
- Payload, with length implicit from end of file.

The fixed fields total 4+1+1+4 = 10 bytes.

## 3. Variable-length integer

A base-128 unsigned varint stores 7 data bits per byte; a continuation bit indicates another byte follows.

For n >= 1, the byte count is:

v(n) = ceil(bit_length(n)/7).

For n=0, v(0)=1.

Examples:
- n=100 needs 7 bits, so v(100)=1.
- n=200 needs 8 bits, so v(200)=2.
- n=16,384 needs 15 bits, so v(16,384)=3.

Exact bytes depend on the varint continuation and byte-order convention.

## 4. Header-size calculation

S_header = 10 + v(n).

A count below 128 uses 11 header bytes. A count from 128 through 16,383 uses 12 bytes. These sizes describe the stated field layout and should be checked against implementation whenever the format changes.

## 5. CRC32

CRC32 is a 32-bit error-detection checksum. It can detect many accidental changes but is not cryptographic authentication. Encoder and decoder must agree on polynomial, initialization, reflection, final XOR, byte order, and exactly which bytes are covered.

## 6. DXFS mapping

DXF3 is the compact container introduced to reduce fixed overhead compared with DXF1. The repository retains a DXF1 reader for compatibility. Representation flags identify payload coding:

- 0: Base-10.
- 1: Base-11.
- 2: 7-bit ASCII.
- 3: Adaptive alphabet.
- 4: Mixed-radix blocks.
- 5: DXH Huffman.
- 6: DXP context arithmetic.

## 7. Integrity versus security

A CRC can detect accidental corruption, but anyone who modifies the file can recompute it. It does not encrypt content or prevent deliberate tampering. Authenticity would require a cryptographic MAC or digital signature and a key-management design.

## 8. Maintenance checks

Reject unsupported versions and flags, check integer overflow when parsing lengths, verify decoded character count, reject truncated or malformed data, retain compatibility tests, and update this note whenever header fields or checksum coverage change.

## 9. References

- RFC 1952, GZIP file format specification: https://www.rfc-editor.org/rfc/rfc1952
- RFC 8949, Concise Binary Object Representation: https://www.rfc-editor.org/rfc/rfc8949
