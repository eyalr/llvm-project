# Stabilizing function layout across builds with ELF LLD

This opt-in x86-64 change targets performance losses in otherwise unchanged code after an edit elsewhere in the binary. It works with ordinary function sections and a map from the previous build. No LLVM code generator changes or patched input objects are required.

**The benefit concentrated in short loops.** At a 3% CPU-time threshold the ordinary relink showed 114 repeatable slowdowns. The main stability policy prevented 72 and introduced six clear new ones. The 14 application operations averaged 0.99988x relative to relinking with main. This does not justify default enablement.

## Results

Linux x86-64, shared AMD EPYC 9V74, LLVM main snapshot b2fee94371700b9bb68a18a90d885711ef4f0112. Both ELF drivers were built against matching LLVM 24 snapshot libraries. The modified driver recompiles LinkerScript.cpp. Default-off outputs matched the reference driver byte for byte on all 48 edited links. The final driver also reproduced all 96 timed enabled binaries exactly.

Each mode ran 34 workloads × 6 edits × 8 link orders = 1,632 cases. The figures below count workload/edit/order combinations. These are repeated observations of a small set of programs. Each threshold refers to excess CPU time relative to the pre-edit build of the same layout.

| Policy and threshold | Main losses | Prevented | Newly introduced | Remaining losses including new |
|---|---:|---:|---:|---:|
| Standard 3% | 114 | 72 | 6 | 45 |
| Standard 5% | 88 | 63 | 1 | 24 |
| Standard 10% | 68 | 57 | 2 | 14 |
| Strict 3% | 119 | 58 | 3 | 59 |
| Strict 5% | 98 | 49 | 3 | 51 |
| Strict 10% | 84 | 45 | 0 | 39 |

Main losses vary because the two policies were timed in separate runs. A loss must exceed the threshold on both pinned CPUs. A prevention must also be at or below threshold with the candidate on both. A new loss requires the reverse. Mixed observations are unresolved, so the columns do not subtract directly. For example at 3% under the standard policy, 34 losses persisted, 8 were unresolved, and 5 candidate losses had inconsistent baseline readings.

| Standard 3% by workload | Cases | Main losses | Prevented | Introduced | Candidate losses | Speed ratio |
|---|---:|---:|---:|---:|---:|---:|
| Tight loops | 960 | 90 | 66 | 2 | 24 | 1.01835 |
| Application operations | 672 | 24 | 6 | 4 | 21 | 0.99988 |

A copy of the edited main binary was loaded separately as a noise control. When both copies had to confirm the main slowdown at 3% on both CPUs, 66 of 97 were prevented. That includes 65 of 88 loop losses and only one of nine application losses. At 10%, 55 of 66 copy-confirmed losses were prevented, all in loops. The larger application timings are too noisy for strong conclusions. Timings on this shared machine included competing jobs, including an overlapping preliminary run on the initial four layouts. On the four additional layouts the standard policy separately prevented 34 of 54 losses at 3%.

The standard policy restored 30,560 of 42,786 displaced same-size function offsets modulo 64. Strict restored 24,991. Neither displaced a previously matching offset. Both preserved linked .text and file length exactly relative to the equivalent ordinary edited build in every case. The code edits themselves can change size relative to the previous release.

Median warm linker process CPU on one API-addition case over 21 randomized repetitions was 32.973 ms disabled, 34.874 ms standard and 34.546 ms strict. Map generation is extra. This is a small sample, not a scaling result.

## Mechanism and limits

Use only with independently reorderable, named ELF function sections. The map contains section name, decimal size, prior virtual address modulo 64 and positive weight up to 65535 separated by spaces. The standalone helper assumes each unique symbol starts its section and fills it. Use its prior objects and an unstripped prior binary. All test weights were one.

    python3 layout.py old.so old-objects/*.o >previous.layout
    clang -shared -fuse-ld=lld -Wl,-mllvm,-x86-stable-layout=previous.layout new-objects/*.o -o new.so

Add -Wl,-mllvm,-x86-stable-layout-strict to forbid moving a tracked section to a third residue. In both modes the map is a hint. Equal size and equal name do not prove equal contents. Renames, duplicate names, aliases and changed alignments limit matching. A stale map can hurt placement. This implementation reads the file during address assignment and may reread it. Keep it unchanged throughout the link.

The pass groups a 16-byte-aligned section with subsequent less-aligned sections. It considers disjoint rotations in windows of up to 64 groups, using a suffix dynamic program to maximize retained weight. Inter-group shifts are multiples of 16, preserving internal alignment. The last group is fixed. All earlier groups consume their size rounded to 16 regardless of order, so the span is invariant. The algorithm is bounded by 64 times the number of groups per pass and uses linear auxiliary storage. Matching groups are barriers. The policy can change code proximity and prior call-graph ordering. It skips explicit SECTIONS scripts, symbol ordering files, nondefault section sorting and relocatable output. It does not support arbitrary order-sensitive assembly. The constraint covers the text span. The experiment additionally asserts file length equality after linking.

## Benchmark protocol

The inputs are PGO-compiled LZ4 1.10.0, cJSON 1.7.18, xxHash 0.8.3, SQLite 3.50.4 and 20 scalar/SIMD loops. Operations include compression, decompression, parsing, two hashes and nine SQLite queries. Six SQL queries were absent from training. PGO guides ordinary compilation. LLD needs no runtime profile.

The six separate edits add a separator-counting API, add a callback iterator, add a diagnostic string table, bound cJSON version formatting with snprintf, add a null check to the sum kernel, or rebuild LZ4 for size. The null check invalidates the old sum profile and Clang discards it in both links. The table edit left the measured offsets unchanged, providing a negative control. Every comparison uses the same edited objects on both linkers. Timings cover the same tasks on valid inputs, including code that may itself have changed.

Each case uses 32 randomized rounds after four warmups, per-thread CPU time, and reversed library load order on a second CPU. The speed ratio is the geometric mean of median paired edited-main time divided by stabilized time. Above one means faster. The case counts use median paired times relative to the prior binary. Selection thresholds are descriptive. No formal statistical independence is assumed.

See results/combined.txt for threshold sensitivity. The second and confirm directories hold the initial four and additional four standard layouts. Strict covers all eight. Each contains function displacement and size counts, summary tables, and per-CPU paired medians in pairs.csv. The flags in the CSV use 3%. To recompute combined results from archived measurements, run the following.

    (cd results && python3 ../combine.py)

## Reproduce

Use a clean copy of this directory with matching llc, Clang, llvm-profdata, llvm-mc, GNU binutils, Python 3.9+, taskset, bash and curl. Place the SQLite 3.50.4 amalgamation sqlite.c here. The script checks its hash and downloads the other sources. Set PROFILE_RT to the absolute compiler-rt profile archive path if needed. Use the ELF ld.lld binaries from the main revision and this branch. Adjust CPU numbers in run and report.py together if needed.

    bash reproduce /path/to/main/ld.lld /path/to/patched/ld.lld
    python3 extra.py
    python3 cost.py /path/to/patched/ld.lld

The individual stages ran in the development workspace with preexisting trained objects. The packaged wrapper was syntax checked. Driver checksums, LZ4 and JSON round trips on 96 images, the focused LLVM test commands and 32 randomized mixed-alignment layouts of 2,000 sections passed. The full LLD suite was not run.
