# Benchmarks

Measured on December 1, 2026, outside the execution sandbox.

- Version: `mado 6.0.0`.
- Commit: `76a5b68d3e563af758e32593f1ce0b707c1b9313` (only documentation/instructions changed).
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
All 50 runs exited successfully with empty stdout and stderr. Filesystem-cache
state was uncontrolled; these are not controlled cold-cache measurements.

Elapsed time includes process startup. The table shows the median and range
of the five runs, in seconds. `--jobs` sets worker threads, not CPU affinity.

| Mode | Median, s | Min–max, s |
| --- | ---: | ---: |
| Sequential (no `--jobs`) | 9.637 | 9.211–10.126 |
| `--jobs 2` | 4.505 | 4.465–4.636 |
| `--jobs 3` | 2.991 | 2.977–3.029 |
| `--jobs 4` | 2.331 | 2.320–2.354 |
| `--jobs 5` | 2.222 | 2.146–2.291 |
| `--jobs 6` | 2.419 | 2.357–2.951 |
| `--jobs 7` | 3.615 | 3.310–3.752 |
| `--jobs 8` | 4.414 | 4.333–4.527 |
| `--jobs 9` | 4.836 | 4.693–4.861 |
| `--jobs 10` | 5.479 | 4.788–5.634 |

Best parallel median: **2.222 s with 5 threads**, compared with
**9.637 s sequentially**. This is a simple execution-mode comparison on one
synthetic dataset, not a before/after optimization study.

---

[Documentation](README.md) · Previous: [Modification times](modification-times.md)
