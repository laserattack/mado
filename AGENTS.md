# Project structure

- Treat `code/libmado` as a standalone, portable library. Keep
  CLI-specific code in `code/cli` and keep the library independent of
  the CLI. Preserve portability across supported platforms.
- Put library headers under `code/libmado/include/mado/` and
  implementation files under `code/libmado/src/`, using matching
  component directories. Include library headers through their public
  paths, for example `#include <mado/common/glob.h>`.

# Third-party code

- Do not modify vendored code or other files bundled with third-party
  dependencies, regardless of their location. Apply project-wide
  refactors, formatting, and documentation changes only to
  project-owned files.

# Platform support

- All code must support Linux, macOS, and Windows. Use portable APIs
  wherever possible.
- Guard platform-specific APIs with preprocessor conditionals
  (`#ifdef` or `#if`). Provide an implementation for each required
  platform or a portable fallback that preserves the expected behavior.

# Consistency

- Code consistency is a core requirement. Before making changes, first
  find and read analogous implementations in the project, especially in
  the same component. Use them as the starting point for the change.
- Follow established patterns for structure, control flow, naming,
  abstractions, data placement, diagnostics, help text, and tests. Do not
  introduce a different convention for one implementation without a
  concrete reason required by the task or these instructions.
- When existing patterns differ, prefer the pattern used by the closest
  analogous code that complies with these instructions. Keep unrelated
  code unchanged, and explain any necessary departure from that pattern.
- Do not introduce helpers or global variables solely to deduplicate short
  declarations or descriptive text when analogous code keeps them inline.
  For example, register command flags directly alongside the existing flags;
  do not add registration wrappers or global description strings for one flag.
  Sharing behavioral values does not require sharing their surrounding code.
- Before finishing, compare the changed code with its analogues and
  resolve unintended inconsistencies.

# Readability

- Readability is a core requirement. Prefer direct control flow and
  descriptive names.
- Separate logical blocks inside functions and methods with blank lines.
  Keep related operations together, and visually separate setup, validation,
  processing, and output or cleanup so code does not form a continuous wall of text.

# Naming

- Use `Word_Word_Word` for classes and structs, `WORD_WORD` for
  all global variables, including global constants, and `word_word` for
  non-global variables and constants, functions, and methods.

# Constants

- Extract values that define formats, application rules, defaults, or limits
  and may need to change into descriptive named constants instead of
  hardcoding them at use sites. Examples include metadata prefixes, filenames,
  directory names, format versions, sentinel values, and numeric limits.
- Reuse a shared constant wherever the same logical value is needed. Keep
  constants in their owning component and the narrowest appropriate scope.
  Expose a constant in a public header only when callers need it or it has a
  clear potential use for them. Keep implementation details in source files,
  regardless of whether their values are literals or computed expressions.
  Derive related values, such as prefix lengths, from their constants instead
  of duplicating them.
- Build diagnostics, help text, and other derived output from those same
  constants. Do not repeat their values inside string literals: validation
  rules and their descriptions must stay consistent when a constant changes.
- These requirements apply to behavioral values, not ordinary labels or
  descriptions. Keep such text inline when that is the established pattern.
  Do not add default values or limits to descriptions merely to demonstrate
  constant reuse. When derived text is needed, construct it in the narrowest
  appropriate scope without introducing unnecessary globals or wrappers.

# Error handling

- Report OS and I/O failures with `std::runtime_error` when throwing
  an exception. Include the failed operation, the relevant path, and
  the OS error message when available. Standard exceptions such as
  `std::filesystem::filesystem_error` already derive from
  `std::runtime_error`.
- Use domain-specific exceptions such as `Repository_Error`,
  `Entry_Error`, and `Parse_Error` for invalid input, malformed data,
  and violations of application rules.
- Declare domain-specific exceptions that can escape the public API in
  public headers so callers can catch them by type.
- At each public C++ declaration, document escaping exceptions with
  `/// @throws Type If ...`. Include exceptions from nested calls.
  Describe errors handled internally through their observable result.
  Use `@throws ...` for exceptions propagated from caller-provided code
  and describe any exceptions the API handles itself.
- At each public API declaration, document what the operation does,
  including its return value, state changes, and relevant edge-case behavior.
  For C APIs, describe errors returned through result values, error codes,
  or output parameters because they cannot use C++ `@throws` documentation.
- Document generic allocation and container capacity failures once in
  the libmado API overview.

# Workspace files

- Create files and directories only inside the project root. Configure
  commands and tools to use a project-local temporary directory when
  they need one.
- Remove temporary files and directories as soon as they are no longer
  needed, including when a command fails.
- Keep all temporary files and directories out of Git. Place them under
  an ignored path or add a matching rule to `.gitignore` before creating
  them, even when automatic cleanup is in place. Never stage or commit
  temporary artifacts.

# Maintenance scripts

- Keep project maintenance and verification scripts in `scripts/`.
  Resolve project-relative paths from the script location so moving the
  caller's working directory does not break them. Preserve intentionally
  working-directory-relative behavior, such as the sample entry generator.
- Prefer portable Python for entry generators and other maintenance scripts.
- Do not add tests for generation or maintenance scripts, and do not document
  these scripts in user documentation (`README.md` or `docs/`) unless the user
  explicitly requests it.
  This is an exception to the behavior-change testing requirement below.

# Tests

- Test query syntax, ASTs, matching, and repository behavior directly
  through libmado. Use CLI integration tests for command dispatch, flags,
  exit codes, diagnostics, output formats, and representative end-to-end
  wiring. Keep detailed library cases in the library suites.
- Each test must set up its own isolated environment, independent of
  other tests and their execution order. Clean up all test resources
  after the test, including when it fails.
- Add or update tests for every change in behavior. Cover normal use
  and relevant edge cases, such as missing required files or
  directories, invalid formats, and invalid contents.
- One test for normal use is usually enough. Add separate tests for
  distinct edge cases.
- Use exactly one `test()` call per test function. Combine multiple
  conditions in that call with `&&`.

# Differential testing

- For internal changes intended to preserve existing behavior, including
  performance optimizations, refactoring, and algorithm replacements, verify
  correctness with differential testing against the pre-change implementation.
  Ordinary tests and performance measurements do not replace this comparison.
- Preserve the old implementation or executable before editing. Run old and
  new versions on identical, reproducible inputs and compare observable
  behavior: return values, matching and query results, stdout, stderr, exit
  status, exceptions, and filesystem effects, as applicable.
- Cover normal use, boundary cases, invalid inputs, and adversarial inputs.
  For matching or parsing changes, include exhaustive small cases and
  reproducible generated cases; use differential fuzzing where applicable.
  Require equivalence for behavior intended to remain unchanged, and
  investigate every unexplained difference before finishing.
- Bound reference input sizes and use process timeouts when the old version
  can hang, crash, or overflow the stack. Test large and pathological inputs
  separately against the new version with explicit expected results or
  errors and a timeout; do not treat an old-version timeout as equivalence.
- For changes that intentionally alter some behavior, document the expected
  differences and still compare the behavior intended to remain unchanged.
  Report the reference revision, comparison scope, outcome, and limitations.

# Sanitizers and fuzzing

- Run `python3 scripts/check-safety.py --mode sanitizers` after changes to
  project C/C++ code or tests. This runs the full test suite under ASan/UBSan.
- After changes to query lexing, parsing, AST construction, diagnostic
  formatting, or shared code used by these operations, also run
  `python3 scripts/check-safety.py --mode fuzz --seconds 60`.
  Use `--seconds 600` for substantial changes to input handling or recursion.
- Run `python3 scripts/check-safety.py` to perform both stages locally.
  The equivalent Meson target is `meson compile -C build check-safety`
  (reconfigure an existing build after adding the target). No scheduled
  execution or GitHub Actions is required.
- Use Clang with ASan/UBSan runtimes and libFuzzer. The script automatically
  selects Homebrew LLVM on macOS; use `--cc` and `--cxx` for explicit paths.
  Report missing tooling or unsupported configurations as verification
  limitations; do not silently skip a stage or disable sanitizer checks.
- Fuzz the lexer and parser directly through libmado. Treat Parse_Error as
  expected for invalid syntax, and exercise diagnostic formatting as well.
  Do not catch unexpected exceptions merely to make fuzzing pass.
- Sanitizer findings, crashes, unexpected exceptions, input timeouts, and
  memory-limit failures must fail verification. Preserve failing inputs in
  the ignored `build/safety-artifacts/` directory until investigated.
  Reproduce failures and add focused libmado regression tests for confirmed
  project bugs; keep useful input seeds in `scripts/fuzz/corpus/`.
- Keep temporary builds and generated corpus under ignored `build/` paths
  and clean them up on success and failure. Never stage generated artifacts.
- Report the command, fuzzing duration, and outcome. Console progress alone
  is not a completed check; require a successful exit and final
  `Safety checks passed`. Do not claim that a successful fuzz run proves
  correct ASTs or query results: retain assertions in ordinary tests and
  run the separate coverage check below.

# Coverage requirements

- Run `python3 scripts/check-coverage.py` after changes to project code or tests.
  The equivalent Meson target is `meson compile -C build check-coverage`
  (reconfigure an existing build after adding the target).
- Use Clang source-based coverage with matching `clang`, `clang++`,
  `llvm-cov`, and `llvm-profdata` tools. Each invocation must run the full
  test suite and generate a fresh report, even when tests or coverage checks
  fail. A failed build or missing profiles must fail the command; never use
  an old report as the result of a new invocation.
- Require at least 95% line coverage, 95% function coverage, 90% region
  coverage, and 90% branch-outcome coverage independently for libmado
  and the CLI. Include project-owned headers and implementations; exclude
  tests, vendored dependencies, and system headers. Missing coverage data
  for a component or implementation file must fail the check.
- These thresholds are project policy, not certification against an
  external industrial standard. Aim for full coverage of meaningful
  behavior; use `python3 scripts/check-coverage.py --strict` to require 100%.
  Coverage does not replace assertions about results and error handling.
- Add meaningful tests for uncovered behavior instead of lowering thresholds,
  excluding project code, or adding execution without checking results.
  Keep detailed library cases in the library suites and CLI wiring cases
  in CLI integration tests.
- Keep the fresh detailed report at `build/coverage.json`. Always print
  uncovered source positions and branch outcomes so missing cases can be
  located immediately. Run
  `python3 scripts/coverage-report.py build/coverage.json --show-uncovered`
  to inspect an existing report without running tests;
  it does not replace the mandatory fresh coverage run.

# Performance verification

- After changes that may affect performance, offer to run benchmarks before
  finishing. Examples include repository traversal and file loading, metadata
  parsing, query matching, sorting, output formatting, allocation, and worker
  scheduling. Explain which workloads may be affected. If benchmarking is
  already authorized, run it without asking again.
- For a routine CLI benchmark, use the simple protocol in
  `docs/benchmarks.md` unless the user requests something else: generate
  100,000 entries with `scripts/generate-entries.py` in an isolated directory,
  then run `ls 'status ~~ ope'` five times without `--jobs`, followed by five
  runs for each `--jobs N` from 2 through 10. Run outside the execution
  sandbox. Do not add warm-ups, screening, confirmation rounds, or other
  scenarios unless requested. Report median elapsed times and peak resident
  memory (peak RSS) for each mode. Use the maximum per-process peak RSS
  across the five runs, in MiB, and document the measurement method and units.
  Also report the best parallel median and its thread count, the program version,
  hardware, OS, and build settings. Keep the report concise
  and state that filesystem-cache state is uncontrolled. The broader A/B
  requirements below apply to investigating or validating optimizations,
  rather than this routine execution-mode comparison.
- When asked to investigate or improve performance, verify the running
  program with external measurements and profilers. Code inspection alone
  is not evidence of a bottleneck or an improvement. For performance-only
  work, retain changes that demonstrate a benefit and check for regressions
  in other relevant workloads; do not make blanket API or type changes.
- Preserve a baseline executable before editing. Build baseline and candidate
  with the same compiler, optimization settings, dependencies, and build type.
  Record the baseline revision, working-tree changes, binary hashes, build
  commands, tool versions, OS, and relevant hardware and thread settings.
  Benchmark the final implementation, repeating affected scenarios after
  subsequent changes. Keep sanitizer builds separate from timing builds.
- Measure finished CLI executables outside the execution sandbox when its
  overhead or restrictions can affect results. Compare both versions in the
  same environment. Verify this environment instead of treating sandbox
  timings as representative of normal program execution. Report unavailable
  measurements and tooling limitations explicitly.
- Use identical, reproducible datasets and arguments for each A/B pair.
  Cover small and large repositories, including tens of thousands of notes
  when relevant, metadata and body queries, Unicode, missing matches,
  sorting and output formats, and sequential and parallel execution. Include
  cases affected by the change, such as empty, duplicate, short, and long
  metadata values. Reset isolated fixtures between runs of mutating commands.
- Never attribute cache warming to an optimization. Do not compare a cold
  baseline with a warmed candidate. Distinguish filesystem-cache state from
  process startup and allocator state. Measure cold and warm workloads
  separately when relevant, using a documented, reproducible method. A new
  process alone does not establish a cold filesystem cache. If controlled
  cold-cache measurements are unavailable, explicitly limit claims to warm
  cache measurements; do not silently flush machine-wide caches.
- Alternate or randomize baseline/candidate execution order. For substantive
  claims, use at least nine measured A/B pairs per scenario in addition to
  excluded warm-up runs. Repeat noisy or borderline cases and confirm results
  in a separate series. Do not run builds, tests, allocation profilers, or
  other avoidable resource-intensive work during timing measurements.
- Collect individual runs in memory or temporary files, not just the fastest
  result. Report medians, spread, and paired uncertainty estimates, such as
  bootstrap confidence intervals.
  Distinguish measurable improvements, noise, and regressions. Define whether
  percentages describe reduced elapsed time or increased throughput; do not
  present a microbenchmark speedup as an end-to-end speedup.
- Collect elapsed time, user and system CPU time, and peak resident memory.
  On macOS, use external tools such as `/usr/bin/time -l`, `sample`, or a
  driver that captures per-process `wait4` resource usage. Use platform
  equivalents elsewhere. Run sampling and filesystem tracing separately
  from clean timing runs; `fs_usage` may require administrator access.
- For allocation-related changes, separately measure allocation and free
  events, cumulative allocated bytes, and relevant realloc/calloc activity;
  peak RSS alone does not establish fewer allocations. On macOS, enable
  `MallocStackLogging=1` and `MallocStackLoggingNoCompact=1`, capture full
  history with `leaks --fullStackHistory --outputGraph=... --atExit -- ...`,
  and inspect it with `malloc_history ... -allEvents`. Repeat profiles and
  attribute events to the changed component when possible. Distinguish
  allocator events from literal API-call counts and requested bytes from
  live or peak memory. Do not use instrumented runtimes to claim speedups.
- Check stdout, stderr, exit status, and relevant filesystem effects for
  equivalence in each comparison. Use byte-for-byte output comparison or
  saved hashes when appropriate. Explain intentional behavior differences
  instead of silently changing the workload to make results comparable.
- Use focused libmado microbenchmarks without disk I/O to separate computation
  from filesystem effects. Include unchanged operations as controls and
  validate checksums or other observable results so work cannot be optimized
  away. For non-owning views, verify lifetimes, buffer reuse, empty values,
  Unicode, and embedded null bytes; run AddressSanitizer/UBSan when available.
- Present the measurement method, relevant workload parameters, results,
  and conclusions in the final response. Do not persist reports or benchmark
  artifacts unless the user explicitly requests them. During the task, keep
  temporary datasets, binaries, profiler logs, scripts, reports, and separate
  benchmark or sanitizer builds under an ignored project-local path such as
  `build/`, directing temporary and allocator-log directories there too.
  Before the final response, remove all such task-created artifacts, including
  reports, raw measurements, hashes, reproduction material, and temporary
  directories, even from ignored build directories. Check that no temporary
  residue remains, including after failed commands. Only artifacts the user
  explicitly asked to retain may remain after the response.

# User documentation

- Keep `README.md` and `docs/` focused on CLI users. Do not document
  programming-language functions, methods, classes, structs, or library API
  parameters there; keep API documentation in public headers. Technical terms
  such as AST are allowed when explaining user-visible behavior.
- In CLI help and usage text, use the full flag name whenever one exists
  instead of its single-letter alias.
- Keep the root `README.md` minimal: the `mado - markdown organizer` heading,
  short project description, project image, a link to `docs/README.md`, and
  licenses. Keep build instructions, tutorials, and behavioral references in
  `docs/`, not in the root README.
- Use `docs/README.md` as the documentation entry point and ordered table of
  contents. Split documentation into Markdown files by logical topic. Reuse
  the existing topic files before adding new ones; update the entry point when
  adding, removing, renaming, or reordering pages.
- Keep `docs/` synchronized with public behavior. When changing commands,
  flags, output formats, repository metadata, query syntax, or semantics, update
  the corresponding documentation in the same change.
- Organize the guide and each page as a top-to-bottom explanation. Introduce
  concepts, supported values, terminology, and rules before relying on them.
  For example, list supported extensions before explaining commands that
  search them. Quick-start examples must explain enough to be usable on their
  own, then link to the detailed reference.
- When a topic depends on another page, link to that page or its relevant
  section. Do not retain positional references such as "above" or "below"
  across files. Keep relative links, section anchors, and previous/next
  navigation correct when moving content.
- Keep one authoritative explanation of each rule in its owning topic and
  link to it from other pages. Preserve useful examples and user-visible
  details when splitting or reorganizing documentation.
- Document every CLI command and alias, every supported flag spelling, flag
  placement, defaults, accepted values, and relevant interactions. Include a
  practical example for each command and flag.
- Document every query field, operator, predicate, logical construction, list
  and range form, quoting and escaping rule, glob construction, timestamp
  format, time macro, and abbreviation mechanism. Explain precedence, value
  types, boundary behavior, limits, and non-obvious matching semantics, with
  examples for each construction.
- Describe metadata layout and defaults, output schemas, sorting, templates,
  and modification-time preservation sufficiently for users to use them without
  reading implementation code. Preserve the documentation's established English
  language and style, and organize the reference so users can find individual
  features.
- Review documentation for completeness against the implementation and tests.
  A user must be able to understand how to use the program, what it supports,
  and what happens in relevant edge cases without reading source code or
  guessing omitted rules. Include prerequisites, defaults, accepted and rejected
  inputs, lookup and precedence rules, interactions, limits, errors, and
  partial filesystem effects where relevant. Resolve contradictions and
  unexplained terms; do not assume that a list of features alone is sufficient.
- Verify documentation against project-owned implementations and tests. Check
  that examples use supported syntax and flags; do not describe planned or
  inferred behavior as implemented. Documentation-only edits do not require a
  version bump or code coverage/sanitizer runs.

# Versioning

- Follow Semantic Versioning (`MAJOR.MINOR.PATCH`).
- Increment `MAJOR` for backward-incompatible changes to public behavior.
  Reset `MINOR` and `PATCH` to zero.
- Increment `MINOR` for backward-compatible functionality or public API
  deprecations. Reset `PATCH` to zero.
- Increment `PATCH` for backward-compatible bug fixes.
- Assess compatibility across the public libmado API, CLI commands and
  output formats, query syntax and semantics, and repository data formats.
- Update the version after each logically complete change that affects
  public behavior or the public API.
- Determine the version from the combined staged changes relative to `HEAD`,
  using the version in `HEAD` as the baseline. Do not accumulate version
  increments for intermediate edits within the same staged change set.
- Documentation, tests, and internal refactoring alone do not require
  a version change.
- Keep the shared CLI and library version in
  `code/libmado/include/mado/mado.hpp` as the single source of truth.

# Git commits

- Agents must never create Git commits.
- After each complete, self-contained change, include a suggested
  commit message in the final response using the Conventional Commits
  format.
- Base the suggested commit message on the full staged diff relative to
  `HEAD`, not just the latest edit or request. When no changes are staged,
  base it on the complete intended change set.
- Use `type(scope): description` when a change has a clear primary
  component. Choose a scope that names that component, such as `cli`,
  `repository`, `interpreter`, or `build`. For example,
  `feat(repository): add entry templates`.
- Use `type: description` when no single component is the primary
  focus.
