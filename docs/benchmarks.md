# Benchmarks

Measured on December 1, 2026, outside the execution sandbox.

- Version: `mado 6.0.0`.
- Commit: `1ba08098407d2e6ff8b38b60ecfde8fb810378eb` (only documentation/instructions changed).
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
| Sequential (no `--jobs`) | 11.396 | 11.353–11.873 | 2.38 |
| `--jobs 2` | 6.167 | 6.069–6.532 | 35.30 |
| `--jobs 3` | 4.148 | 4.108–4.300 | 35.36 |
| `--jobs 4` | 3.151 | 3.092–3.247 | 35.09 |
| `--jobs 5` | 2.545 | 2.527–2.784 | 35.34 |
| `--jobs 6` | 2.408 | 2.331–2.514 | 35.47 |
| `--jobs 7` | 2.437 | 2.340–2.494 | 35.58 |
| `--jobs 8` | 2.740 | 2.613–2.858 | 35.62 |
| `--jobs 9` | 3.332 | 3.224–3.888 | 35.70 |
| `--jobs 10` | 3.913 | 3.601–4.060 | 35.77 |

Best parallel median: **2.408 s with 6 threads**, compared with
**11.396 s sequentially**. This is a simple execution-mode comparison on one
synthetic dataset, not a before/after optimization study.

---

[Documentation](README.md) · Previous: [Modification times](modification-times.md)
