# Research 03: Adaptive Alphabet Coding

## 1. Question and conclusion

Can a file use only the symbols that occur in it rather than reserving the same number of bits for the entire ASCII alphabet? Yes. Build a per-file alphabet, map symbols to indices, and encode the indices. The alphabet list is metadata and must be stored.

## 2. Index width

Let A={a_0,...,a_(q-1)} be the observed alphabet with q distinct symbols. Map each symbol to an index. A fixed-width index needs:

w = ceil(log2 q) bits per symbol.

For N input symbols, approximate complete size is:

S = ceil(N*w/8) + alphabet_bytes + metadata_bytes.

The 7-bit baseline is:

S7 = ceil(7*N/8).

The candidate wins only when S < S7.

## 3. Worked calculation

Suppose N=1,000 characters use q=5 distinct symbols.

w = ceil(log2 5) = ceil(2.3219) = 3 bits.

Index payload = 1,000*3 = 3,000 bits = 375 bytes.

If the alphabet table costs 5 bytes, the approximate total is 380 bytes before container framing. The 7-bit baseline is:

ceil(1,000*7/8) = 875 bytes.

Illustrative saving = 875 - 380 = 495 bytes. This is a theoretical example, not a measured DXFS benchmark.

## 4. DXFS mapping

The adaptive alphabet representation builds a deterministic list of observed ASCII symbols and encodes each input character as a fixed-width index. The decoder reads the alphabet and maps every index back to its exact symbol.

## 5. Complexity and constraints

For maximum alphabet size A=128, counting frequencies is O(N+A), which is O(N). Encoding and decoding are O(N).

- Alphabet ordering must be deterministic.
- Indices must be in range.
- Exact source length must be known.
- Bit order and padding must be specified.
- Large alphabets may make this representation larger than direct 7-bit encoding.
- Empty and one-symbol inputs need explicit tests.

## 6. References

- Moffat, Sharman, Witten and Bell, An Empirical Evaluation of Coding Methods for Multi-Symbol Alphabets (1994): https://doi.org/10.1016/0306-4573(94)90007-8
- Peter Gutmann, An Introduction to Data Compression: https://www.cs.cmu.edu/~guyb/real-world/compress/gutmann.html
