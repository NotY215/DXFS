# Research 07: Benchmarking and Candidate Selection

## 1. Question and conclusion

How should DXFS choose the best representation and demonstrate that it works? Compare complete encoded sizes and exact round trips across varied input classes. Do not select a method using payload bits alone or one favorable sample.

## 2. Complete-size equation

For candidate j:

S_j = S_container + S_model_metadata + S_payload + S_termination_padding.

Packed selection should choose:

j* = argmin_j S_j

among candidates that encode successfully and have valid decoders.

For N characters, a 7-bit baseline is:

S7 = ceil(7*N/8) bytes.

Saving:

Delta = S7 - S_j.

Percentage reduction:

R = 100*Delta/S7.

A negative result means the candidate is larger than the baseline.

## 3. Worked calculation

Suppose N=10,000. The 7-bit payload is:

ceil(10,000*7/8) = 8,750 bytes.

If a hypothetical candidate's complete file is 4,250 bytes:

Delta = 8,750 - 4,250 = 4,500 bytes.

R = 100*4,500/8,750 = approximately 51.43%.

This is illustrative, not a measured DXFS result.

## 4. Benchmark corpus

Include uniform random printable ASCII, random digits, repeated runs, alternating patterns, small uniform alphabets, skewed frequencies, natural-language-like text, punctuation-heavy text, short and long inputs, and boundary lengths.

## 5. Correctness before speed

For every input x, verify:

D(E(x)) = x.

Also test corrupt checksums, truncated headers and payloads, invalid flags, malformed metadata, empty input, boundary lengths, and legacy compatibility.

## 6. Timing and repeatability

Record input bytes and character count, output bytes including headers, selected flag, encode time, decode time, memory use, and round-trip equality. For repeated timing observations, sort t_1...t_m and report the middle value, or the mean of the two middle values when m is even.

## 7. DXFS mapping

DX Studio's Benchmark feature generates a random printable ASCII sample, writes a source text file and a DXFS file, and reports composition and encoding/decoding metrics. The alphabet efficiency sweep compares alphabet-based representation behavior. Future benchmark work should add the corpus classes above.

## 8. Limitations

A single sample does not represent all files. Random seeds should be fixed for reproducible comparisons. CPU frequency, compiler settings, cache state and disk I/O can distort timing. Report both payload and full-file sizes. Never claim universal superiority from one test.

## 9. References

- Moffat, Sharman, Witten and Bell, An Empirical Evaluation of Coding Methods for Multi-Symbol Alphabets (1994): https://doi.org/10.1016/0306-4573(94)90007-8
- Howard and Vitter, Analysis of Arithmetic Coding for Data Compression (1992): https://doi.org/10.1016/0306-4573(92)90066-9
