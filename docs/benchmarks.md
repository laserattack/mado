# Benchmarks

Measured on December 2, 2026, outside the execution sandbox.

- Version: `mado 8.0.0`.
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
| Sequential (no `--jobs`) | 9.502 | 9.417–9.769 | 2.36 |
| `--jobs 2` | 4.820 | 4.790–4.863 | 35.22 |
| `--jobs 3` | 3.291 | 3.271–3.364 | 35.22 |
| `--jobs 4` | 2.609 | 2.583–2.831 | 35.38 |
| `--jobs 5` | 2.072 | 2.014–2.143 | 35.44 |
| `--jobs 6` | 1.755 | 1.746–1.977 | 35.45 |
| `--jobs 7` | 1.678 | 1.654–1.762 | 35.50 |
| `--jobs 8` | 1.812 | 1.794–1.844 | 35.58 |
| `--jobs 9` | 2.280 | 2.251–2.403 | 35.58 |
| `--jobs 10` | 3.496 | 3.250–3.597 | 35.69 |

---

[Documentation](README.md) · Previous: [Modification times](modification-times.md)
