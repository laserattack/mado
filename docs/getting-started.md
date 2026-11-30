# Build and quick start

## Build

Requires a C compiler, a C++20 compiler, Meson, and Ninja.

On Windows, install Visual Studio Build Tools with the Desktop development with C++ workload and run the following commands from an x64 Native Tools Command Prompt.

```sh
meson setup build
meson compile -C build
```

The executable is at `build/code/cli/mado` on Linux/macOS, or
`build\code\cli\mado.exe` on Windows. All documentation examples assume it is on your
`PATH`; otherwise invoke it by its full path.

## Quick start

```sh
mado init
mado new -format path
```

`init` creates the `MADO/` repository and standard templates in the current
directory (or restores templates in an existing repository found above it).
Templates are Markdown files whose contents are copied into new entries.
`new` creates a task entry; `-format path` prints only its main file's path.
Open that returned `MAIN.md` in your editor and edit it:

```markdown
- NAME: Fix login redirect
- PRIORITY: 7
- TAGS: bug, auth
- STATUS: open
- DEADLINE: 20261113-180000

The login page should redirect back to the original URL.
```

The uppercase headers store metadata. `DEADLINE` is a UTC timestamp in
`YYYYMMDD-HHMMSS` form; the text below the headers is the body.
Saving the file is enough; there is no import or indexing step.

Then query your entries (`ls` lists entries, `-sort` chooses sort fields,
`-format jsonl` produces JSON Lines, and `info` summarizes the repository):

```sh
mado ls 'tag = bug and status = open'
mado ls -sort -priority,+deadline 'status = open'
mado ls -format jsonl 'priority >= 5'
mado info
```

Commands find the nearest `MADO/` directory in the current directory or its ancestors. Use `mado -C <directory>` to start elsewhere.

Continue with [Repository files and metadata](repository.md) for storage rules.
See [Command-line reference](command-line.md), [Output and sorting](output.md),
and [Queries](queries.md) for the complete syntax used in these examples.

---

[Documentation](README.md) · Next: [Repository files and metadata](repository.md)
