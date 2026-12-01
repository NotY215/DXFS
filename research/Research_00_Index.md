# DXFS Research Index

This folder records the research that informed DXFS representations and format decisions. Each numbered document includes definitions, formulas, worked calculations, implementation mapping, limitations, and references.

| File | Topic | DXFS connection |
|---|---|---|
| Research_01_Information_Theory_Storage_Limits.md | Entropy and lossless storage bounds | Establishes realistic compression limits |
| Research_02_Positional_Radix_Representations.md | Base-10, Base-11 and integer grouping | Numeric representations |
| Research_03_Adaptive_Alphabet_Coding.md | Observed alphabets and fixed-width indices | Adaptive alphabet representation |
| Research_04_Mixed_Radix_Block_Packing.md | N-ary blocks packed into integers | Mixed-radix representation |
| Research_05_Huffman_Canonical_Prefix_Coding.md | Frequency-based prefix codes | DXH representation |
| Research_06_Context_Modeling_Arithmetic_Coding.md | Previous-symbol contexts and arithmetic intervals | DXP representation |
| Research_07_Benchmarking_Candidate_Selection.md | Full-size accounting and reproducible tests | Packed selection and Benchmark UI |
| Research_08_DXF3_Container_Integrity.md | Header fields, varints and CRC32 | DXF3 container |

## Scope

Research background describes established coding and information-theory concepts. DXFS design describes concrete repository choices. Implementing an established technique does not mean DXFS invented that technique. Calculations are explanatory unless explicitly labelled as measured results.

## Rule for future research notes

Use the next unused number and the filename pattern Research_%S.no%_%info_it_contains%.md. Every new note must include formulas, variable definitions, a worked calculation, implementation mapping, limitations, and references. If a topic has no meaningful formula, provide an algorithm and byte-count or complexity calculation instead. Add every new note to this index.
