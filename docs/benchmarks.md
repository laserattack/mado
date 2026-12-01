# Benchmarks

Measured on December 1, 2026, outside the execution sandbox.

- Version: `mado 6.0.0`.
- Hardware: Apple M4, 10 CPU cores, 16 GiB RAM.
- OS: macOS 15.8.3 (24H241), arm64.
- Build: Apple Clang 17.0.0, Meson release, `-O3 -DNDEBUG`, no sanitizers or LTO.

Generate 100,000 entries using `scripts/generate-entries.py 100000` in an
isolated directory. Run the following query five times sequentially, then five
times for each thread count from 2 through 10, in ascending order:

```sh
mado ls 'status ~~ ope'
mado ls --jobs N 'status ~~ ope'
```

No extra warm-ups or confirmation rounds. Entries are used as generated,
without modifying their contents or timestamps. All have status `closed`, so
every run scans the repository and reads metadata but returns no matches.
The query does not use `body`: only metadata is loaded; the full note body is
not loaded or searched, so this benchmark does not measure large-body searches.
All 50 runs exited successfully with empty stdout and stderr. Filesystem-cache
state was uncontrolled; these are not controlled cold-cache measurements.

Elapsed time includes process startup. The table shows the median and range
of the five runs, in seconds. Peak RSS is the maximum per-process resident-memory
high-water mark across those runs, including all worker threads, in MiB
(1 MiB = 1,048,576 bytes). It is collected with `wait4().ru_maxrss`, which macOS
reports in bytes; it excludes the generator and the OS filesystem cache.
`--jobs` sets worker threads, not CPU affinity.

| Mode | Median, s | Min–max, s | Peak RSS, MiB |
| --- | ---: | ---: | ---: |
| Sequential (no `--jobs`) | 8.911 | 8.777–9.513 | 2.38 |
| `--jobs 2` | 4.429 | 4.315–4.492 | 35.02 |
| `--jobs 3` | 2.946 | 2.913–2.969 | 34.94 |
| `--jobs 4` | 2.275 | 2.269–2.320 | 35.28 |
| `--jobs 5` | 1.870 | 1.827–1.943 | 35.44 |
| `--jobs 6` | 1.728 | 1.674–1.963 | 35.44 |
| `--jobs 7` | 1.875 | 1.804–1.956 | 35.53 |
| `--jobs 8` | 2.418 | 2.193–2.564 | 35.59 |
| `--jobs 9` | 3.336 | 3.091–3.506 | 35.61 |
| `--jobs 10` | 4.175 | 3.725–4.795 | 35.67 |

Best parallel median: **1.728 s with 6 threads**, compared with
**8.911 s sequentially**. This is a simple execution-mode comparison on one
synthetic dataset, not a before/after optimization study.

---

[Documentation](README.md) · Previous: [Modification times](modification-times.md)
