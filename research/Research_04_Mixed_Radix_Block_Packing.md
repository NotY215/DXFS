# Research 04: Mixed-Radix Block Packing

## 1. Question and conclusion

A block of k symbols from an alphabet of size N has N^k possible states. The block can be represented as one integer, then stored in the smallest whole-byte width that can hold it.

## 2. Formula

For digits d_i in [0,N-1]:

V = d_0*N^(k-1) + d_1*N^(k-2) + ... + d_(k-1).

The possible values range from 0 to N^k-1.

Required bits:

B = ceil(log2(N^k)) = ceil(k log2 N).

Required bytes:

b = ceil(B/8).

## 3. Worked calculation

For N=26 and k=10:

26^10 = 141,167,095,653,376.

B = ceil(10 log2 26) = ceil(47.0044) = 48 bits.

b = ceil(48/8) = 6 bytes.

Ten 7-bit ASCII characters use 70 bits. The theoretical packed block uses 48 bits, saving 22 bits before alphabet and framing metadata.

## 4. Selecting a 64-bit group

Choose the largest k satisfying:

N^k <= 2^64.

To avoid overflow while appending digit d, check:

V <= floor((2^64 - 1 - d)/N)

before computing V' = V*N + d.

## 5. DXFS mapping

The mixed-radix candidate builds a deterministic alphabet, converts groups into base-N integers, writes complete groups in a fixed 8-byte form when the group size fits the 64-bit bound, and writes a partial final group using the minimum whole-byte width required by its range. The decoder reverses this process.

## 6. Complexity and limitations

For input length L and block size k, the number of groups is ceil(L/k). Encoding and decoding process O(L) symbols. Integer conversion may be slower than direct bit packing.

Alphabet metadata, partial-block framing and unused high bits affect actual size. This method is not guaranteed to beat adaptive fixed-width indices or entropy coding.

## 7. References

- Knuth, The Art of Computer Programming, Volume 2: Seminumerical Algorithms.
- Moffat et al., An Empirical Evaluation of Coding Methods for Multi-Symbol Alphabets (1994): https://doi.org/10.1016/0306-4573(94)90007-8
