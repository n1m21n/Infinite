---
description: "Does one line of code give the same number as a control, a sound, a point and a pixel? A pre-registered study in Infinite's Field language: about one real line in eight did not; a shared table of rules fixed nearly all. Vectors and noise still do not."
seo_title: "Does one line mean the same in sound, picture and shape? | Infinite Research"
keywords: "floating point, shading languages, domain-specific languages, creative coding, differential testing, audio DSP, GLSL"
series: "Infinite Research · Technical Report 4"
version: "1.0"
prereg_commit: "bc2792f76"
outcome: "8 of 12 pass marks met · random lines, audio cost, vectors and noise missed"
abstract: "Some creative-coding tools offer one notation for sound, pictures and shapes. We measure whether one line of that notation also gives one number in each, for Field, the expression language of the audiovisual workstation Infinite, which works a line out in five places: for a control, for each audio sample, for each point of a shape, for each pixel, and for points on the graphics card. Pass marks were fixed before each run. Among held-out lines of plain numbers, {{writtenBad}} % of those taken from the tool's own programs did not agree in the four places first studied, and {{othersBad}} % of 2,106 lines that other people wrote for other systems. All but five of the 947 disagreements have one of ten causes, none of them ordinary rounding. One table of rules shared by all places removed every disagreement among the tool's own lines and all but one among the outside lines, without changing the output of any program that ships. Four of twelve pass marks were missed: randomly made lines agree in 97.0 % where 99 were asked, audio code became about 7 % slower, and lines with vectors or with noise do not agree at all, because two places cannot run them. No real graphics card was measured, and nobody outside the study has repeated it."
---
## Introduction

Take the line `log(abs(a))`, from an audio library written by someone else, and let a be 0. Before the repair described here, the same line gave -20.7 as sound, -34.5 as the position of a point, "not a number" as the colour of a pixel, and an error when typed into a control. Each place had its own answer to a question that arithmetic does not answer.

A visual artist finds a curve that makes a shape breathe and wants the filter of a synthesiser to breathe the same way. In a language shared by sound, picture and shape this is a matter of copying one line. A programming agent does the same for another reason: it tries a line where that is cheap, as a single number on the processor, and then puts it into a shader or an audio kernel. Both assume that the line means the same there.

Shader languages, the small programs that run on a graphics card, do not promise this. GLSL leaves the results of `pow` for a negative base, `sqrt` below zero, `log` at or below zero, `atan` of two zeros and `clamp` with crossed limits undefined [@glsl]. A language that translates to several targets has to decide such cases itself. If each back end decides alone, one syntax has several meanings, and nobody is told.

We ask three questions. How often does one line give different numbers in different places? Why? And can it be repaired without changing finished work or slowing it down?

Words used below: a **kernel** is a short program of Field lines; a **back end** is the part of the software that runs it in one place; a **driver** is the software that runs shaders (llvmpipe and softpipe are two drivers that imitate a graphics card on the processor).

## Related work

That a program's floating-point result depends on more than its source is well known; Monniaux gives concrete cases and what they mean for analysis [@monniaux2008]. For graphics, Donaldson et al. explain why drivers cannot be compared pixel by pixel, since the shading language expects no particular result in many cases, and compare variants of one shader on one driver instead [@donaldson2017]. Zahid et al. run random programs on GPUs of two makers and find differences in about 1 % of double-precision and 9 % of single-precision runs, with library functions such as `fmod` among the causes [@zahid2024]. Varity does the same between processors and graphics cards [@varity]. In these studies one language definition meets several implementations of the same target. Here one line meets targets that differ in kind, and the definition itself is in question.

Systems that bring sound and pictures together share time, control or notation. ChuGL places graphics beside audio generators in one strongly timed language [@zhu2024]. Gibber shares mappings and sequencing between audio and graphics, while its shaders are written in GLSL [@roberts2014]. We found no measurement of whether a shared expression gives a shared number. Our search was limited to a few web searches and the works were not all read in full, so this is not a proof of absence.

## The five places

Field is a small typed expression language. The same operators were documented for all places. A line is worked out by **number**, a bytecode interpreter in double precision, once a frame, for controls; **sound**, a register machine in single precision, once a sample; **point**, a double-precision interpreter over the points of a mesh; **pixel**, a GLSL fragment shader; and **graphics point**, the point kernel translated to GLSL and run as a pass over a texture of points. A back end for Metal, Apple's graphics interface, exists and was not studied. The application has a command that runs a kernel and returns its numbers at chosen places. Every value below was read through it from the running application.

## Method

**Agreement.** Each line is written in three names a, b, c and run on a grid of 16 by 16 values, a and b from -4 to 3.5 in steps of 0.5, exact in every place, with one c per line. Two answers are the same when they differ by at most 0.002, or 0.2 % of the larger when that is more, after both are held to plus or minus 60,000 (the range of the picture format). "Not a number" equals only itself. Where the number place reports an error for a cell, that cell is not compared with it. A cell is **delicate**, and not judged, when a relative error of a few units in the last place at any inexact step moves the answer by more than the tolerance in one of twelve trials. A line **agrees** when every place accepts it and all judged cells are the same.

**Lines.** Random lines are drawn from a grammar, two to six levels deep. Shipped lines are right-hand sides from the kernels that come with the application and from pieces in its repository, with names replaced by a, b, c, split in half by hash. Outside lines are right-hand sides from the MilkDrop presets, Shadertoy shaders and Faust libraries packaged in Ubuntu 24.04, spelled as Field; an eighth of the files are for practice and 257 files were held out. A line is used as an input, not as a port: it need not mean what it meant where it came from.

**Registration.** Hypotheses, pass marks and failure marks were committed to version control before each round ([history](https://github.com/n1m21n/Infinite/commits/877892928/docs/research/one-meaning/README.md)). Practice lines served for debugging and for finding causes; held-out lines, which were not looked at while the repair was made, were run once before and once after it. The outside lines, the fifth place, the second driver and the home values form a second round, and vectors and noise a third, each registered after the earlier results and before its own lines were run.

**Statistics.** Intervals are 95 % bootstrap intervals. For outside lines and home values whole files and kernels are drawn, not lines, because lines of one file resemble each other. When every line agrees we give the exact binomial lower end.

<div data-fig="marks"></div>

## Results

### How often

Before the repair {{writtenBad}} % of the shipped lines and {{othersBad}} % of the outside lines did not agree ([[fig:agree]]). Outside lines vary by origin: about one in twenty from MilkDrop, about one in three from the shaders and from Faust. Most random lines disagree, which is expected, since they meet special cases on purpose.

<div data-fig="agree"></div>

### Why

[[fig:causes]] lists what the lines meet. Five of the 947 disagreeing lines are left without a known cause. Division by zero comes first for outside lines and a missing function for the others. The documentation promised seven functions in every place that the audio machine did not have, among them `smoothstep`, `step` and `atan2`.

<div data-fig="causes"></div>

### The repair

One header states what every place does: division and remainder by zero give 0; the square root is 0 below zero; the logarithm is held at that of 0.000000001; a power without a real answer gives 0; large powers are held inside single precision; crossed limits give the last limit; the angle of two zeros is 0. The interpreters call it and both shader back ends print it as text. The missing functions were added. The values are a choice: they keep one bad sample or point from spoiling a signal, and they hide an error that "not a number" would show. The number place, where people type, reports an error instead for a division by zero and the like.

After it every shipped line agrees and 2,105 of 2,106 outside lines do, in all five places. The exception, `mod(a, 0.05)`, sits on multiples of its divisor, where a last-digit difference decides between 0 and 0.05. Of the random lines 97.0 % agree, below the registered mark of 99 and above the failure mark of 95; what is left are very large remainders and powers near the edge of single precision.

The repair is in Infinite 2.5.0. Built from the released source, it gives the same counts on the held-out shipped and outside lines in the four places.

### A place and a driver not measured before

The graphics points got the same rules and were first read after the repair. There the shipped lines agree in 1,666 of 1,666 cases. With softpipe, a second software driver that executes shaders by another route than llvmpipe, 1,666 of 1,666 shipped and 2,105 of 2,106 outside lines agree.

### Values that lines really meet

The grid contains values that a line may never see. So we stopped {{homeKernels}} held-out kernels at {{homeLines}} scalar lines, kept what each line was about to read at 16 moments or positions, and ran the line on those values in four places. Before the repair {{homeBad}} % did not agree. All {{homeMissing}} of them used a function that a place lacked. Only {{homeNumbers}} of those, all the same expression, also gave different numbers in the places that could run them. After the repair none disagreed. So for finished kernels the practical fault was mostly a line that would not run elsewhere. Silent differences belong to new values: a control turned to zero, an input nobody tried.

### Cost

All 132 shipped kernels give exactly the numbers they gave before ([[fig:cost]]). Pixel and shape kernels cost the same. Audio kernels cost about 7 % more, so that picture and sound together miss the registered mark of 3 %: they cost 3.6 % more (1.2 to 4.7). The checks run on every sample.

<div data-fig="cost"></div>

## Vectors and noise

The lines above hold plain numbers. A third round used 300 made-up lines that build vectors and 300 around a noise function over space ([[fig:third]]). Both pass marks of 99 % failed completely. Audio code has neither kind of function, and controls have no vector functions, although the documentation said every place had them. Where a place does run a line, the numbers agree for 299 of the 300 lines of each kind. We did not add the functions. Memory between samples and random functions of time are not compared, since "the previous value" and "now" mean different things in different places.

<div data-fig="third"></div>

## What the grid could not see

The one differing line in each set of the third round gave 0 as a pixel. Both lines use only c, which is the same for every pixel. Field computes such a line once per frame on the processor, and that calculator knew about twenty functions, answered 0 for every other one and never ran an `if`, with no error shown. Two of the 45 pixel programs that ship were drawing wrongly because of it: one never drew its lens flare and one ignored its speed control. All earlier lines read a or b, so this path had never run.

**Infinite 2.5.0 still has this fault.** It is [repaired in the study's code](https://github.com/n1m21n/Infinite/commit/40291b5fb), as is the documentation's list of where each function runs, and neither is in a release yet. The numbers in this report were taken before that repair. A test of "the same line everywhere" must also vary the things that decide where a line is run.

## Limits

- **No real graphics card was measured.** Both drivers are software and share a front end. Real hardware treats "not a number" more loosely. Metal was not tested. [How to repeat the pixel measurement on a Mac](https://github.com/n1m21n/Infinite/blob/16e9fb440fa5a1ce9a0202b8f59d200aecd707c9/docs/research/one-meaning/MAC_STEPS.md).
- **Nobody outside the study has repeated it**, and no second person has checked the data or the text.
- The people who made the repair also made the test. The second round uses lines, a back end and a driver from outside, with marks fixed beforehand, but not by someone else. The first round's shipped lines contain near-copies, and their interval treats them as independent.
- One language and one application. Memory between samples and random functions of time are not covered; vectors and noise only by made-up lines. The Shadertoy set is small (197 lines from 33 files).
- Agreement on numbers is not agreement on what is heard or seen. The tolerance is a choice. Outside lines were respelled automatically, and lines that Field cannot spell were left out, so the rates describe what can be said in Field, not those systems.

## Conclusion

One notation did not bring one meaning. About one real line of plain numbers in eight, ours or other people's, gave different numbers or was refused in another place, for reasons that fit in a short table. Deciding those cases once removed nearly all of it. The same did not hold for vectors and noise, which some places cannot run at all, or for a shortcut that our test never reached. For anyone who builds a language with several back ends the advice is plain: write the table of cases without an answer first, make every back end use it, check every function the manual promises in every place, and test by running the same lines everywhere, including the lines a compiler treats specially.

## Reproducing

[The study folder](https://github.com/n1m21n/Infinite/tree/16e9fb440fa5a1ce9a0202b8f59d200aecd707c9/docs/research/one-meaning) holds the scripts, the lines, the per-line results and `ARTIFACT.md`, which maps each claim to a script and a file. The app before the repair is commit [fc2b0a21](https://github.com/n1m21n/Infinite/commit/fc2b0a21); after it, [8d71c56e](https://github.com/n1m21n/Infinite/commit/8d71c56e), and for the third round [05ae0d5b](https://github.com/n1m21n/Infinite/commit/05ae0d5b). The released 2.5.0 repeats the four-place lines. Reading graphics points needs the study's own engine, commit [877892928](https://github.com/n1m21n/Infinite/commit/877892928).

## Use of AI

An AI coding agent wrote the measurement scripts, made the repairs, ran the tests and drafted this text, working from the author's direction. The author is responsible for the content.
