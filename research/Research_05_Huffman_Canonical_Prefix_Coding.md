# Research 05: Huffman and Canonical Prefix Coding

## 1. Question and conclusion

Huffman coding assigns shorter bit codes to frequent symbols and longer codes to rare symbols while maintaining a uniquely decodable prefix code. Canonical Huffman coding stores code lengths and reconstructs a deterministic code assignment.

## 2. Formulae

For frequency f_i and total symbol count N:

p_i = f_i/N.

If symbol i has code length l_i, average code length is:

L = sum(i) p_i*l_i.

Total payload bits:

B = sum(i) f_i*l_i.

A binary prefix code satisfies Kraft's inequality:

sum(i) 2^(-l_i) <= 1.

Huffman construction repeatedly combines the two least-frequent nodes.

## 3. Worked calculation

Consider frequencies A=8, B=4, C=2, D=2.

Merge C(2)+D(2)=4.
Merge B(4)+CD(4)=8.
Merge A(8)+BCD(8)=16.

One valid length set is A:1, B:2, C:3, D:3.

B = 8*1 + 4*2 + 2*3 + 2*3 = 28 bits.

Average length = 28/16 = 1.75 bits per symbol.

A fixed 2-bit code for four symbols uses 16*2=32 bits. The Huffman payload saves 4 bits before code-table overhead.

## 4. Canonical assignment

Canonical codes are assigned deterministically after sorting by code length and symbol value as a tie-breaker. One assignment for the above lengths is:

- A: 0
- B: 10
- C: 110
- D: 111

The exact assignment depends on the specified ordering. The decoder rebuilds the same mapping from symbols and lengths.

## 5. Metadata break-even

Let Bp be payload bits, Bm metadata bits, and Bb baseline bits. Huffman is smaller only when:

Bp + Bm < Bb.

Short inputs may lose because the table costs more than the payload savings.

## 6. DXFS mapping: DXH

DXFS adds a Huffman-based representation identified by flag 5. The encoder builds a frequency table, constructs code lengths, derives canonical codes, and writes model metadata plus the bitstream. The decoder reconstructs the same mapping.

DXH is one Packed candidate and is tested directly. It is not required to win every input because other representations, including DXP, may produce smaller complete output.

## 7. Limitations

Huffman table overhead, integer code lengths, static global frequencies and deterministic tie-breaking all matter. Decoder validation must reject malformed lengths, impossible trees, invalid symbols and truncated streams.

## 8. References

- David A. Huffman, A Method for the Construction of Minimum-Redundancy Codes (1952): https://doi.org/10.1109/JRPROC.1952.273898
- Peter Gutmann, An Introduction to Data Compression: https://www.cs.cmu.edu/~guyb/real-world/compress/gutmann.html
- Witten, Neal and Cleary, Arithmetic Coding for Data Compression (1987): https://doi.org/10.1145/214762.214771
