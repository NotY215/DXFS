# Research 02: Positional and Radix Representations

## 1. Question and conclusion

Can a restricted alphabet be represented as large integers and stored in fewer bytes than one byte per character? Yes, if groups fit efficiently in integer storage and their lengths are recoverable.

## 2. Positional representation

For alphabet size N, map each symbol to digit d_i in [0,N-1]. A group of k symbols is:

V = sum(i=0 to k-1) d_i * N^(k-1-i).

The maximum group value is N^k - 1. It fits in an unsigned 64-bit integer if:

N^k <= 2^64.

The theoretical bits required are:

B = ceil(k log2 N).

The minimum whole bytes are ceil(B/8).

## 3. Decimal worked calculation

For decimal digits N=10:

10^19 = 10,000,000,000,000,000,000.

This is below 2^64, approximately 18,446,744,073,709,551,616. But 10^20 exceeds 2^64. Therefore 19 decimal digits fit in a 64-bit unsigned integer.

The bit calculation is:

ceil(19 log2 10) = ceil(63.1166) = 64 bits = 8 bytes.

So a full 19-digit group can occupy 8 bytes instead of 19 ASCII bytes, before framing and partial-group costs.

## 4. Base-11 worked calculation

For ten digits plus a decimal point, N=11.

11^18 = 555,991,731,349,223,148,1, which is below 2^64.
11^19 = 6,115,908,044,841,454,629, also below 2^64.

The current DXFS Base-11 implementation uses groups up to 18 symbols, a conservative size within the integer bound. Group size is a format implementation choice and must be changed only with matching encoder, decoder and compatibility updates.

## 5. DXFS mapping

DXFS includes specialized packed forms for Base-10 digits and Base-11 digits plus decimal point. Each group is converted to an integer. The decoder uses the known group length and repeated radix conversion to restore the symbols.

## 6. Correctness constraints

- Preserve leading zero-valued digits through explicit group length.
- Define final partial-group handling.
- Check overflow before multiplication and addition.
- Keep mapping deterministic and reversible.
- Compare complete payload and metadata against other candidates.

## 7. Complexity

For input length L and fixed group size k, the group count is ceil(L/k). Each symbol is processed once, so conversion is O(L), with multi-precision or fixed-width integer operations depending on group size.

## 8. References

- Donald E. Knuth, The Art of Computer Programming, Volume 2: Seminumerical Algorithms.
- NIST Dictionary of Algorithms and Data Structures: https://www.nist.gov/dads
