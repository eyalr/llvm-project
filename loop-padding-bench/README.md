# Moving loop padding within x86-64 ELF functions

Experimental two-pass build against LLVM main b2fee94371700b9bb68a18a90d885711ef4f0112. The fixed size budget worked. General application performance did not improve convincingly. The extra backend pass makes this unsuitable as a default.

## Results on one shared AMD EPYC 9V74 host

Speed factors are main CPU time divided by experimental CPU time. Each column includes one natural and seven shuffled layouts. Profile training uses a different buffer, fewer records and a subset of the queries. Files named main refer to profiled inputs, plain to unprofiled inputs. Both use unmodified main LLD.

| Test | Unprofiled | Profiled |
|---|---:|---:|
| 20 tight loops, 8128 bytes | 1.01380 | 1.02703 |
| Same loops, 64 bytes | 1.01934 | 1.03112 |
| Byte match counter, 8128 bytes | 1.24177 | 1.32742 |
| 14 operations across SQLite, LZ4, cJSON, xxHash | 0.99731 | 1.00091 |
| SQLite speedtest1 main, in memory, size 3 | 0.99541 | 1.00517 |
| Loop moves across layouts | 497 | 18 |

All 16 main comparisons preserved linked .text bytes in length, total file length and named text symbol addresses. The audit verified each of 515 moves by checking the old and new short branch displacement and cache-line span. This includes repeated placements of the same code. There were 222 distinct suite/function/offset combinations. No correctness check failed in the timed images. Additional JSON round-trip and LZ4 decompression checks passed on all 16 images. The focused test RUN lines passed. The full LLVM suite was not run.

The library benchmarks run 64 paired rounds after four warmups in each of two load orders, with randomized execution order, thread CPU timing, checksum checks and a duplicate baseline. The application controls measured 0.99753 and 0.99941. The independent SQLite test used 17 randomized paired rounds per layout, process CPU and a matching verification hash. Its 95% layout bootstrap intervals were 0.973–1.012 and 0.999–1.012. The worst observed layout (unprofiled seed 929, 0.925×) measured 0.9973× versus a 1.0019× duplicate in a separate 61-round recheck. Both runs are recorded.

## Why gains were limited

On the unprofiled main images only 74 of 220,659 in-image instruction samples from the 14 operations fell inside loops selected for movement. Of these 73 came from LZ4 compression. The periodic sampler uses a 71,293 ns timer for 160 ms per operation and layout. Counts are approximate and exclude time outside the shared library. Zero samples do not prove a loop was never executed. The exploratory hot.txt groups samples by backward conditional branch intervals up to 256 bytes. Nested intervals can overlap.

An optional wide.patch applies on top of this branch. It extends the span limit to 127 bytes, allows empty inline assembly barriers and moves the loop if it occupies fewer lines. Rebuilding only unprofiled LZ4 and xxHash with this variant preserved code and file size on eight layouts. A 92-byte XXH64 loop accounted for 99.73% of in-image samples in that operation. It moved from three lines to two on seeds 811 and 1321. Overall XXH64 speed was 1.001×. Five operations averaged 0.99893×, including 0.99125× compression. These 128-round tests argue against treating cache-line count alone as a measure of performance.

## Mechanism and cost

map.py extracts the low six address bits for named function sections from an initial link. The hidden llc option -x86-loop-layout=FILE reads one section name and decimal residue per line. -x86-trace-loop-moves reports the section, original offset, length and padding. Without the map the optimization is off. It requires integrated object emission and function sections. It skips COMDAT, debug subprograms, inline assembly and known zero-count loops.

AsmPrinter records temporary labels and reserves an empty alignment fragment immediately after a self-loop's conditional branch. After relaxation, MC considers a single fragment of 17–32 bytes starting at line offset 48. If the preceding 16-byte alignment has enough NOPs, MC moves those bytes to the fall-through exit. The entire region keeps its size. MC rechecks short branch fixups and rolls back the section if a branch needs expansion. This is a research prototype. It assumes ordinary compiler-selected alignments, stable section naming and unchanged link inputs. Stale or ambiguous maps can predict the wrong residues. More testing of unwind information, required alignments and mixed assembly configurations is needed.

The experiment used matching LLVM 24 snapshot libraries with changed translation units rebuilt, including the backend that allocates the ELF writer. Runtime measurements were retained after confirming the final implementation with direct fragment references reproduced every timed binary byte for byte. The first build took 16.6–17.5 CPU seconds for code generation on the five unprofiled modules. Feedback added 13.6–15.4 seconds of code generation plus another 30–41 ms link. This excludes the front end and map generation. Two observations per variant are illustrative only. The first pair used pinned CPU 4, the second unrestricted affinity. One intervening trial mixed experimental compiler versions during development, failed the binary comparison and was discarded. The timed pairs in build.csv passed exact binary comparison. Link times are the median of nine invocations per image. There is no claim of overall build-time neutrality.

## Reproduce

Use a scratch copy of this directory. Provide sqlite.c and sqlite3.h from the SQLite 3.50.4 amalgamation. Use matching clang, llvm-profdata, compiler-rt, main ld.lld, main and experimental llc, GNU binutils, Python 3.9+, curl, taskset and a znver4-compatible CPU. Adjust CPU IDs for local affinity. The scripts fetch SQLite speedtest1, LZ4 1.10.0, cJSON 1.7.18 and xxHash 0.8.3. The stages were run separately with existing main bitcode. The combined wrapper was syntax checked only.

    bash reproduce /path/to/main/llc /path/to/patched/llc /path/to/main/ld.lld

For the wider experiment build another llc with wide.patch and supply its path as the fourth argument.
