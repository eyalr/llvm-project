# SQLite vectorizer RSS attribution

The CPU 5 replay measured a smaller difference than the earlier 14–15 MiB
increase. The median process peak was 168,216 KiB for tiny and
167,692 KiB for control, a difference of 524 KiB. In the maximum sampled
RSS snapshot for each process, the paired median difference was 542 KiB.
Tiny mapped 594 KiB more file-backed LLVM pages and had 12 KiB less
anonymous heap. The heap was about 105,000 KiB in both builds.

| Pipeline | Variant | Median peak RSS, KiB | LLVM file-backed at sample peak, KiB | Anonymous heap at sample peak, KiB |
| --- | --- | ---: | ---: | ---: |
| Vectorize | Control | 167,692 | 54,504 | 105,062 |
| Vectorize | Tiny | 168,216 | 55,098 | 105,058 |
| Vectorize | Tail | 168,184 | 55,052 | 105,152 |
| Vectorize | Final | 169,530 | 56,466 | 105,062 |
| Globals AA only | Control | 109,988 | 47,268 | 50,668 |
| Globals AA only | Tiny | 110,362 | 47,624 | 50,668 |
| Parse only | Control | 109,998 | 47,268 | 50,668 |
| Parse only | Tiny | 110,354 | 47,624 | 50,668 |

The parser-only control establishes a 356 KiB file-backed difference
before loop vectorization. Final also had roughly 1.8 MiB more LLVM
file-backed residency in the parser-only run than control, with equal
heap. The measurements attribute the small observed differences to mapped
LLVM pages. The original `wait4`-only harness independently measured 168,280 KiB for
tiny and 167,732 KiB for control across five pairs on CPU 5. Its paired
median increase was 0.329%.

## Earlier report

The earlier CPU 8 runs reported median tiny peaks of 182,928 KiB against
control and 182,960 KiB against tail, about 9% higher. The 21-pair CPU 8
wait4-only repeats measured 168,332 versus 167,668 KiB against control
(+0.398% paired, 95% interval +0.372% to +0.449%) and 168,348 versus
168,268 KiB against tail (+0.069%, interval +0.026% to +0.102%). The old reports
record the bitcode hash and affinity but lack the mapped library and
launcher hashes, leaving the earlier peak unattributed.

The CPU 8 sampled replay showed a paired tiny/control RSS difference of
866 KiB at the largest snapshots. LLVM file-backed pages accounted for
892 KiB and anonymous heap differed by −34 KiB. Parser-only CPU 8 runs
already had a 584 KiB difference in LLVM file-backed pages and equal heap.

## Method

The probe runs one `opt` process at a time and rotates the variant order
across four rounds. It samples Linux `smaps` at 8 ms intervals and records
the resource-usage peak from `wait4`. File backing is the mapping's
`Rss` minus `Anonymous`. The explicit heap and other anonymous mappings
are reported separately. The component columns describe the snapshot
with the highest sampled RSS for each run, so their timestamp can differ
from the kernel's peak. Each pipeline uses the same pre-vectorization
SQLite bitcode. SHA-256 hashes identify the bitcode, libraries and `opt`
executable.

```sh
source ws/env
mkdir -p ws/rss-scratch
python3 compiler-rss/probe.py --opt "$LLVM_BIN/opt" \
  --bitcode ws/controls/before-vect.bc --scratch ws/rss-scratch --cpu 5 \
  --variant control=ws/control-lib --variant tiny=tiny-probe/lib \
  --variant tail=ws/tail-lib --variant final=ws/final-lib
```

[Summary and hashes](results.json) · [Mapping samples](samples.tsv) · [Unsampled control](wait4-control-vs-tiny.json)

[CPU 8 unsampled control comparison](cpu8-wait4-control-vs-tiny.json) · [CPU 8 unsampled tail comparison](cpu8-wait4-tail-vs-tiny.json) · [CPU 8 mapping summary](cpu8-sampled/results.json)
