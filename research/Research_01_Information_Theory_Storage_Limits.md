# Research 01: Information Theory and Storage Limits

## 1. Question and conclusion

Can a lossless representation always store arbitrary text in fewer bits than ASCII? No. A reversible representation cannot make every possible input shorter. It can reduce storage for structured inputs, restricted alphabets, skewed frequencies, or predictable transitions.

## 2. Injectivity and counting bound

A lossless encoder E must be injective:

E(x) = E(y) implies x = y.

There are 256^n = 2^(8n) possible byte strings of length n. The number of bit strings of length at most m is:

sum(i=0 to m) 2^i = 2^(m+1) - 1.

To encode every n-byte input in at most m bits:

2^(m+1) - 1 >= 2^(8n).

For integer m this requires m >= 8n. Thus no injective scheme can represent every possible n-byte input in fewer than 8n bits. Compression succeeds by exploiting properties of a subset or distribution of inputs.

## 3. Shannon entropy

For symbols with probabilities p_i:

H(X) = -sum(i=1 to k) p_i log2(p_i).

H is measured in bits per symbol.

### Worked calculation

For a binary source where P(A)=0.9 and P(B)=0.1:

H = -(0.9 log2 0.9 + 0.1 log2 0.1)

H = -(0.9 x -0.1520 + 0.1 x -3.3219)

H is approximately 0.4690 bits per symbol.

A 7-bit ASCII representation uses 7 bits per supported character. A statistical encoder can approach the source entropy over long messages, but model and framing overhead remain.

## 4. Conditional entropy

When the next character depends on prior context C:

H(X|C) = -sum(c) P(c) sum(x) P(x|c) log2 P(x|c).

If context predicts the next symbol well, conditional entropy can be lower than zero-order entropy. This motivates DXP research.

## 5. Model break-even equation

Let N be symbol count, r candidate payload bits per symbol, b baseline bits per symbol, and M metadata bits.

Candidate size is smaller when:

N*r + M < N*b.

For b > r, the break-even condition is:

N > M/(b-r).

Example: if a hypothetical encoder saves 4 bits per symbol and needs 256 metadata bits, then N > 256/4 = 64. It must encode more than 64 symbols to become strictly smaller. This is illustrative, not a measured DXFS result.

## 6. DXFS implications

- Exact reconstruction is mandatory.
- Compression is data-dependent, not a universal guarantee.
- Headers, tables, model data, padding and termination must be included in comparisons.
- Retain a valid representation for high-entropy inputs.
- Select a candidate only when its complete encoded form is smaller.

## 7. Limitations

Entropy depends on a source model. Short files may not reach theoretical averages because of model cost, rounding, termination and container overhead. The counting argument is universal; practical compression exploits structure.

## 8. References

- Claude E. Shannon, A Mathematical Theory of Communication (1948): https://doi.org/10.1002/j.1538-7305.1948.tb01338.x
- Cambridge University Press, Entropy Coding Techniques: https://www.cambridge.org/core/books/digital-signal-compression/entropy-coding-techniques/D37695D95F81472E2A31595CBBD61E19
- Peter Gutmann, An Introduction to Data Compression: https://www.cs.cmu.edu/~guyb/real-world/compress/gutmann.html
