# Prior art: does the same line mean the same number as sound, picture and shape

Searched 2026-12-26: two web searches, this repo. `OPENED (part)` = fetched and read by summary. `Seen in search only (do not cite as verified)` = title only. Absence in a search is not proof of absence.

| Source | Status | What it shows | What it leaves open |
|---|---|---|---|
| [Testing GPU numerics: NVIDIA against AMD](https://arxiv.org/html/2410.09172v1), arXiv 2410.09172 | OPENED (part) | Random programs, the same input on two graphics chips: 1.0 % of runs differ in double and 9.0 % in single precision, most with fast-math. Library functions such as `fmod` and `ceil` are a cause. Results are classed NaN, Inf, zero, number | One language and one rate; two makers of chips, not two meanings of one language |
| [GLFuzz](https://www.doc.ic.ac.uk/~afd/papers/2017/OOPSLA.pdf), OOPSLA 2017 | OPENED (part) | Comparing exact pixels between chips is not possible, the shading language leaves too much open; so it compares variants of one shader on one chip. 64 real defects over 17 setups | Assumes the source language itself is the same everywhere |
| LLM4FP, arXiv 2509.00256; WGSLsmith | Seen in search only (do not cite as verified) | More random program generators for compilers | |
| [Shared sources for sound and picture](2026-12-24-one-language.md) | this repo | MayaFlux, TZPL, Slang and others, none with one typed language over sound, picture and shape | Whether one syntax also has one meaning |

## Already in Infinite

Field has one syntax and at least five places that work it out: a number per frame (`FieldVM.cpp`, double), sound (`SampleRuntime.h`, single), points on the processor (`ElementBackend.cpp`, double), points on the graphics card (`ElementGlslBackend.cpp`) and pixels (`GlslBackend.cpp`). `GlslHelpers.h` rewrites some functions so that they follow the first one.

## New here, stated narrowly

Not new: random programs, comparing two back ends, classing NaN and Inf apart.
Not found: a measurement of whether one creative language gives one number across sound, picture and shape, and a version in which it does.
