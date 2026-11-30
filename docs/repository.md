# Repository files and metadata

## Repository files

A repository is a directory named exactly `MADO`, including case. Commands look
for `MADO/` in the current directory and then walk up its ancestors, choosing
the nearest match. Run commands from the directory containing `MADO/` or a
subdirectory of that directory. The global `-C DIRECTORY` or
`--working-dir DIRECTORY` flag changes the starting directory.

`mado init` creates `MADO/` locally if no repository is found, or restores
standard templates in the existing repository. `mado init -force` creates a
local `MADO/` even when another repository exists above it. Other commands do
not create a missing repository.

### Markdown files and lookup order

Supported Markdown extensions, in lookup order, are `.md`, `.markdown`, `.mdown`,
`.mkdn`, `.mkd`, `.mdwn`, `.mdtxt`, and `.mdtext`. Entry files use the basename
`MAIN` with any supported extension (for example, `MAIN.markdown`), including
exact case even on case-insensitive filesystems. The first regular file in
extension order is used if several exist. Other spellings are skipped.
Search, removal, and modification-time dump/restore use this selected file.
New entries and restored default templates always use the first extension, `.md`.

For example, `MAIN.md` takes precedence over `MAIN.markdown`. The same
extension order selects templates: `bug.md` takes precedence over
`bug.markdown`. A directory or broken link with a supported filename is skipped
while looking for a regular file. An error reading the selected file does not
cause a fallback to another extension.

### Timestamp formats

All times use UTC. Valid literal formats are `YYYY`, `YYYYMM`, `YYYYMMDD`,
`YYYYMMDD-`, `YYYYMMDD-HH`, `YYYYMMDD-HHMM`, and `YYYYMMDD-HHMMSS`.
For example, `2026`, `202611`, `20261113`, `20261113-`, `20261113-18`,
`20261113-1800`, and `20261113-180000` are valid. Years range from 0000 to 9999;
calendar dates and clock components must be valid. ISO strings containing
separators such as `2026-11-13T18:00:00Z` are not accepted as timestamp values.
The legacy `T` separator accepted in entry directory names is described below.

### Layout and entry names

A typical repository looks like this:

```text
MADO/
  templates/
    note.md
    task.md
  20261113-180000-login/
    MAIN.md
    screenshot.png
  20261114-093000/
    MAIN.markdown
  mtimes
```

`templates/` stores files copied when creating entries. `mtimes` is an optional
modification-time index created explicitly with `dump-mtimes`; it is not needed
for normal use. Their lookup rules are described in [Templates](templates.md) and
[Modification times](modification-times.md).

New entry directories use the current UTC time as `YYYYMMDD-HHMMSS`, optionally
followed directly by `-suffix` text. For example,
`mado new -suffix=-login -format path` creates
`MADO/<current-timestamp>-login/MAIN.md`. No separator is inserted automatically.
The default suffix is empty. Creating an entry never overwrites an existing
directory: two creations in the same second with the same suffix collide.
Wait for the next second or choose a different suffix.

Only immediate child directories are loaded as entries; attachment directories
are not searched recursively. Loading checks the first 15 characters of the
directory name as a timestamp and ignores any remaining suffix. The legacy
`YYYYMMDDTHHMMSS` directory spelling is also accepted and exposed as
`YYYYMMDD-HHMMSS`. Shorter names are accepted if they are valid timestamp forms
listed above. Invalid timestamps and missing or non-regular main files cause
an entry to be skipped. I/O errors and oversized metadata lines fail the command.
Attachments are never searched as body text, but are deleted along with their
entry by `rm`.

### Symbolic links and file types

Repository, template, and entry directories may be symbolic links to directories,
including targets outside the repository. Main files, templates, and
modification-time indexes may be symbolic links to regular files. Ordinary
searches follow valid entry links. Modification-time dump/restore handles entry
links differently, as described in [Modification times](modification-times.md).

Broken links, devices, FIFOs, sockets, and objects of the wrong type are not
valid service objects. Automatic searches skip invalid candidates; explicit
reads fail for invalid files. Existing default-template and index write
destinations must resolve to regular files. Atomic writes replace a destination
symlink itself and leave its target unchanged.

## Entry metadata

Metadata is read from the first 30 physical lines of the selected main file,
using the case-sensitive keys shown in the [quick start](getting-started.md#quick-start). Blank lines and body
text count toward those 30 lines; a blank line does not end metadata scanning.
Unknown keys and ordinary text are ignored for metadata. Leading/trailing
whitespace is trimmed. The first occurrence of a known key wins, including when its value is
invalid; later duplicates are ignored. Each of those first 30
lines is limited to 64 KiB excluding LF/CRLF; exceeding that limit is an error.
Lines after the first 30 have no such length limit.

| Header | Value | Default when absent or invalid |
| --- | --- | --- |
| `- NAME:` | Free text | Empty string |
| `- PRIORITY:` | Integer from 0 to 999 (one to three digits) | 0 |
| `- TAGS:` | Comma-separated tags; surrounding whitespace is trimmed and exact duplicates removed | No tags |
| `- STATUS:` | Free text, such as `open` or `closed` | Empty string |
| `- DEADLINE:` | A timestamp in one of the formats above | `99990101-000000` (no deadline) |

Headers must use the exact prefixes shown above, such as `- NAME:`; a space
after the colon is optional. Trimming removes ASCII spaces, tabs, CR, and LF,
so leading indentation is accepted; Unicode whitespace is not trimmed. This is a fixed line-based format, not a YAML
front matter block. The file may contain LF or CRLF line endings.

Tag order is preserved. Tag deduplication is case-sensitive, so `bug, Bug`
keeps both tags, even though queries compare them case-insensitively. Missing
or empty `TAGS` is represented internally and in JSON as `[""]`. Empty tokens
between commas are retained once: `bug,,auth,` becomes `["bug", "", "auth"]`.
Only a single empty tag counts as `untagged` in queries.

Creation time comes from the entry directory name; modification time comes from
the selected main file. They are not editable metadata headers. Deadline
headers accept literal timestamps only. Relative time macros, introduced in
the [query reference](queries.md#time-macros), are not valid header values.

---

[Documentation](README.md) · Previous: [Build and quick start](getting-started.md) · Next: [Templates](templates.md)
