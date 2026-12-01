# Research 06: Context Modeling and Arithmetic Coding

## 1. Question and conclusion

Can an encoder use previous characters to predict the next one and encode predictable transitions more cheaply? Yes. Context models estimate next-symbol probabilities conditioned on recent history. Arithmetic coding converts those probabilities into a compact bitstream.

Context modeling and arithmetic coding are established techniques. DXP is DXFS's deterministic implementation and integration, not a claim that DXFS invented either technique.

## 2. Conditional model

A zero-order model estimates P(X=x). A first-order model estimates:

P(X_t=x | X_(t-1)=c).

Conditional entropy is:

H(X_t|X_(t-1)) = -sum(c) P(c) sum(x) P(x|c) log2 P(x|c).

Predictable transitions can make this smaller than zero-order entropy.

## 3. Worked example: alternating symbols

For ABABABAB... the next symbol is B after A and A after B. In an ideal deterministic transition model:

H(X_t|X_(t-1)) = 0

after the first symbol. A practical adaptive model initially lacks this knowledge, so it pays a learning cost and maintains nonzero uncertainty.

## 4. Adaptive counts and DXFS model size

With count c_(context,symbol), a simple estimate is:

P(symbol|context) = c_(context,symbol) / sum(y)c_(context,y).

DXP initializes counts to 1, equivalent to additive smoothing with alpha=1. This prevents unseen symbols from having zero probability.

DXP currently uses 128 ASCII symbols and 129 contexts: 128 previous-symbol contexts plus one start context.

Count entries = 129*128 = 16,512.

At 2 bytes per count:

16,512*2 = 33,024 bytes.

This is the raw count-array size, excluding other coder state and object overhead.

## 5. Arithmetic interval update

Maintain inclusive interval [L,H], with R=H-L+1. Let total frequency be T and the selected symbol's cumulative range be [C_low,C_high).

L' = L + floor(R*C_low/T)

H' = L + floor(R*C_high/T) - 1.

The old L is used in both equations. Renormalization emits or consumes bits when the interval enters a stable range.

## 6. Worked interval calculation

Assume L=0, H=255, so R=256. Let T=4 and selected cumulative range be [1,3).

L' = 0 + floor(256*1/4) = 64.

H' = 0 + floor(256*3/4) - 1 = 191.

The new interval is [64,191], containing 128 integer values, half the previous 256 values. This corresponds to probability 2/4.

## 7. Adaptive update and rescaling

Encoder and decoder must update counts identically after every symbol. A common rescaling rule is:

c'_i = max(1, floor(c_i/2)).

DXP uses a defined periodic rescaling threshold. Its exact threshold and update order are part of the implementation contract and must remain synchronized.

## 8. DXFS mapping: DXP

DXP is representation flag 6. It uses:
- A start context and one context per previous ASCII symbol.
- Adaptive per-context symbol counts.
- A 32-bit arithmetic interval with renormalization.
- Deterministic model initialization and updates.
- No separately transmitted learned probability table.

The decoder begins with the same model and reproduces every update in the same order.

## 9. Limitations and next research

First-order contexts can miss patterns requiring longer history. Sparse contexts may have little training data. Model initialization and rescaling affect results. Arithmetic coding is more complex than direct bit packing. Truncated streams and termination must be validated carefully.

Next experiments: bounded order-2 contexts, deterministic mixing of global and local models, sparse context storage, explicit end markers, and joint measurement of ratio, speed and memory.

## 10. References

- Cleary and Witten, Data Compression Using Adaptive Coding and Partial String Matching (1984): https://doi.org/10.1109/TCOM.1984.1096090
- Witten, Neal and Cleary, Arithmetic Coding for Data Compression (1987): https://doi.org/10.1145/214762.214771
- Stanford-hosted paper: https://web.stanford.edu/class/ee398a/handouts/papers/WittenACM87ArithmCoding.pdf
- Mahoney, Adaptive Weighing of Context Models for Lossless Data Compression: https://citeseerx.ist.psu.edu/document?doi=f758d8e6dee5348c2b5bf56f33994ad96e88a591&repid=rep1&type=pdf
- Gutmann, An Introduction to Data Compression: https://www.cs.cmu.edu/~guyb/real-world/compress/gutmann.html
