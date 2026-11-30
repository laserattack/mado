# mado

> AI-generated README. I don't speak English.

A personal CLI tool for managing tasks and notes stored as Markdown files. I made it primarily to manage entries from the Emacs compilation buffer.

For a more convenient Emacs interface, see [emado](https://github.com/laserattack/emado), which uses `transient`.

<p align="center">
  <img src="assets/mado-cabinet1-512.png" width="512" alt="Filing cabinet with mado graffiti, coffee, and cigarettes">
</p>

Each entry has its own directory containing `MAIN.md` and optional attachments. Entries can be searched, sorted, and formatted using metadata.

## Build

Requires a C compiler, a C++20 compiler, Meson, and Ninja.

On Windows, install Visual Studio Build Tools with the Desktop development with C++ workload and run the following commands from an x64 Native Tools Command Prompt.

```sh
meson setup build
meson compile -C build
```

The executable is at `build/code/cli/mado` on Linux/macOS, or `build\code\cli\mado.exe` on Windows.

## Quick start

```sh
mado init
mado new -format path
```

Open the returned `MAIN.md` and edit it:

```markdown
- NAME: Fix login redirect
- PRIORITY: 7
- TAGS: bug, auth
- STATUS: open
- DEADLINE: 20261113-180000

The login page should redirect back to the original URL.
```

Then query your entries:

```sh
mado ls 'tag = bug and status = open'
mado ls -sort -priority,+deadline 'status = open'
mado ls -format jsonl 'priority >= 5'
mado info
```

Commands find the nearest `MADO/` directory in the current directory or its ancestors. Use `mado -C <directory>` to start elsewhere.

## Command-line reference

```text
mado [-C DIRECTORY | --working-dir DIRECTORY] COMMAND [OPTIONS] [ARGUMENTS]
```

Global flags go before the command; command flags go before positional arguments.
Pass a query as one shell argument. Examples below use POSIX shell quoting;
PowerShell also accepts single-quoted query arguments, while cmd.exe needs its
own quoting rules. Value flags accept both `-flag VALUE` and `-flag=VALUE`.
Use `--` to end flag parsing. Command names and flag names are case-sensitive.
Boolean flags enable an option by their presence; omit them to leave it disabled.

```sh
mado -C ~/notes ls -format=jsonl 'status = open'
mado --working-dir ~/notes info
mado ls -- 'name ~ "login redirect"'
```

### Commands and aliases

| Command | Aliases | Behavior and example |
| --- | --- | --- |
| `init [-force]` | `setup`, `start`, `install` | Initialize `MADO/`, print its path, and restore standard templates: `mado init` |
| `new [OPTIONS]` | `add`, `create`, `note`, `task` | Create an entry and print it: `mado new -template note -format path` |
| `ls [OPTIONS] [QUERY]` | `list`, `show`, `search`, `find`, `view` | List matches; omitted or empty query lists everything: `mado ls 'status = open'` |
| `rm [OPTIONS] QUERY` | `remove`, `delete`, `clear`, `trash` | Delete matching entry directories and attachments: `mado rm -interactive 'status = closed'` |
| `info [OPTIONS]` | `repo`, `about`, `summary`, `stat` | Print repository path, entry count, and status/tag/priority counts: `mado info -format jsonl` |
| `dump-mtimes [FILE]` | — | Save modification times and print the index path: `mado dump-mtimes` |
| `restore-mtimes [OPTIONS] [FILE]` | — | Restore modification times and print the index path: `mado restore-mtimes -keep-newer` |
| `debug-ast QUERY` | `debug`, `check` | Print the parsed AST without opening a repository: `mado debug-ast 'not untagged and priority >= 5'` |
| `help [COMMAND]` | `usage` | Print command help: `mado help ls` |
| `version` | — | Print the version: `mado version` |

Aliases invoke the same command: `note` and `task` do not select a template.
Use `-template` explicitly. Successful commands exit with status 0; errors exit
with status 1. Help and diagnostics go to stderr; results go to stdout.
`debug-ast` can print a partial AST before reporting a syntax error.

### Flags

Every spelling supported by the commands is listed below. Flags apply only to
the commands in the middle column.

| Flag spellings | Commands | Meaning and example |
| --- | --- | --- |
| `-C DIR`, `--working-dir DIR` | Global | Change working directory first: `mado -C ~/notes ls` |
| `-force`, `-F`, `--force` | `init` | Create a local repository even when one exists above: `mado init -force` |
| `-suffix TEXT` | `new` | Append text directly to the timestamp directory name: `mado new -suffix=-login` |
| `-template NAME`, `-t NAME`, `--template NAME` | `new` | Copy `NAME` with a supported Markdown extension from the templates directory: `mado new -t note` |
| `-format FORMAT`, `-f FORMAT`, `--format FORMAT` | `ls`, `new`, `rm`, `info` | Select output format (default: `default`): `mado ls -f jsonl` |
| `-j N`, `-jobs N`, `--jobs N` | `ls`, `rm`, `info` | Use N worker threads (default: 1): `mado ls -j 4` |
| `-sort SPEC`, `-s SPEC`, `--sort SPEC` | `ls` | Sort by comma-separated fields: `mado ls -s +status,-priority` |
| `-interactive`, `-i`, `--interactive` | `rm` | Ask before each deletion: `mado rm -i 'tag = obsolete'` |
| `-dry-run`, `-n`, `--dry-run` | `rm` | Preview matching entries without deleting: `mado rm -n 'status = closed'` |
| `-only-dir`, `-d`, `--dir` | `info` | Print only the repository directory: `mado info -d` |
| `-strict`, `--strict` | `restore-mtimes` | Fail before restoring if an indexed entry is missing or uses a symlink: `mado restore-mtimes -strict` |
| `-keep-newer`, `--keep-newer` | `restore-mtimes` | Preserve modification times newer than the index: `mado restore-mtimes -keep-newer` |

`-suffix` has no double-dash alias. Suffixes cannot contain `.`, `/`, `\\`,
`:`, carriage returns, or newlines. Template names omit the extension; all supported Markdown extensions are searched in order.

N must be a positive integer and includes the calling thread. Workers load and
filter entries; for `ls`, they also perform stable sorting, including on small
or empty results. The default preserves sequential traversal. Output,
confirmation prompts, and deletion remain sequential; result order is preserved.

**Warning:** `rm` deletes entire entry directories. Use `-dry-run` to preview
matching entries in the selected output format on stdout, just like `ls`.
Nothing is printed when no entries match. The query is still required.
Preview does not prompt, even with `-interactive`, and does not reserve the
selection for a later deletion: entries can change between commands.
Without `-interactive`, deletion requires no confirmation. With it,
each entry is shown on stderr in the selected format; only an exact `y` or `Y`
confirms deletion. Other input or end of input skips that entry. Removed entries
are printed to stdout.

### Display flags (`ls` only)

| Flag spellings | Field hidden | Example |
| --- | --- | --- |
| `-hide-path`, `-H`, `--hide-path` | Path field | `mado ls -H` |
| `-hide-time`, `-T`, `--hide-time` | Creation time | `mado ls -T` |
| `-hide-mtime`, `-M`, `--hide-mtime` | Modification time | `mado ls -M` |
| `-hide-name`, `-N`, `--hide-name` | Name | `mado ls -N` |
| `-hide-priority`, `-P`, `--hide-priority` | Priority | `mado ls -P` |
| `-hide-deadline`, `-D`, `--hide-deadline` | Deadline | `mado ls -D` |
| `-hide-status`, `-S`, `--hide-status` | Status | `mado ls -S` |
| `-hide-tags`, `-G`, `--hide-tags` | Tags | `mado ls -G` |
| `-only-hidden`, `-O`, `--only-hidden` | Invert selection: show only fields selected by hide flags | `mado ls -N -P -O` |

Hide flags affect `default` and `jsonl` output. The default format always keeps
its `path:1:` location prefix, even with `-hide-path`. The `path` format ignores
display flags. `-only-hidden` without hide flags leaves only the location prefix
in default output, or `{}` in JSONL output.

## Entry metadata

Supported Markdown extensions, in lookup order, are `.md`, `.markdown`, `.mdown`,
`.mkdn`, `.mkd`, `.mdwn`, `.mdtxt`, and `.mdtext`. Entry files use the basename
`MAIN` with any supported extension (for example, `MAIN.markdown`), including
exact case even on case-insensitive filesystems. The first regular file in
extension order is used if several exist. Other spellings are skipped.
Search, removal, and modification-time dump/restore use this selected file.
New entries and restored default templates always use the first extension, `.md`.

Each entry is a timestamp-named directory containing `MAIN.md` and optional
attachments. Metadata is read from the first 30 lines of `MAIN.md`, using the
case-sensitive keys shown in the quick start. Leading/trailing whitespace is
trimmed. The first occurrence of a known key wins, including when its value is
invalid; later duplicates and unknown keys are ignored. Each of those first 30
lines is limited to 64 KiB; exceeding that limit is an error.

| Header | Value | Default when absent or invalid |
| --- | --- | --- |
| `- NAME:` | Free text | Empty string |
| `- PRIORITY:` | Integer from 0 to 999 (one to three digits) | 0 |
| `- TAGS:` | Comma-separated tags; surrounding whitespace is trimmed and exact duplicates removed | No tags |
| `- STATUS:` | Free text, such as `open` or `closed` | Empty string |
| `- DEADLINE:` | A timestamp in one of the formats below | `99990101-000000` (no deadline) |

Creation time comes from the entry directory name; modification time comes from
`MAIN.md`. They are not editable metadata headers. Query macros such as `@today`
are query syntax, not valid deadline header values.

## Queries

A query is a comparison, a standalone predicate, or expressions combined with
logical operators. Fields and keywords are case-insensitive.

### Fields and values

| Field | Meaning | Example |
| --- | --- | --- |
| `name` | Entry name | `name ~ "login redirect"` |
| `tag` | An individual tag | `tag = bug` |
| `status` | Status text | `status = open` |
| `priority` | Numeric priority, 0–999 | `priority >= 5` |
| `deadline` | Deadline timestamp | `deadline < @tomorrow` |
| `time` | Creation timestamp from the directory name | `time >= 20260101` |
| `mtime` | `MAIN.md` modification timestamp | `mtime >= @today` |
| `path` | Path to `MAIN.md` | `path ~ "-login"` |
| `body` | Full `MAIN.md` text, including metadata, excluding attachments | `body ~ "original URL"` |
| `any` | Any metadata field, including path/times/tags, excluding body | `any ~ login` |

String comparisons are case-insensitive, including Unicode lowercase handling.
Use unquoted one-to-three-digit numbers for priority and unquoted timestamps or
macros for date fields. String fields also accept numbers, timestamps, and
keywords as literal text. For `any`, an unquoted one-to-three-digit number also
compares priority numerically; quoting it searches only string metadata.

Values can be single- or double-quoted. Quote spaces, ASCII punctuation, glob
patterns, paths, empty strings, and values that should remain literal:

```sh
mado ls 'name = "Fix login redirect"'
mado ls 'status = ""'
mado ls 'name ~~ что or tag = 漢字'
mado ls 'name = "что угодно 🙂"'
mado ls 'name ~ "say \"hello\""'
```

Inside query quotes, a backslash before either quote character escapes that
quote. Other backslashes are preserved; `\n` and `\t` are not newline/tab
escapes. Unicode whitespace separates unquoted values. Malformed UTF-8 bytes
are preserved in string values; JSON output rejects invalid UTF-8.

### Comparison operators

| Operator | Meaning | Example |
| --- | --- | --- |
| `=` | Equal | `status = open` |
| `!=` | Not equal | `status != closed` |
| `<` | Less than | `priority < 5` |
| `<=` | Less than or equal | `priority <= 5` |
| `>` | Greater than | `priority > 5` |
| `>=` | Greater than or equal | `priority >= 5` |
| `~` | Contains substring | `name ~ login` |
| `!~` | Does not contain substring | `body !~ deprecated` |
| `^~` | Starts with | `name ^~ "Fix "` |
| `!^~` | Does not start with | `name !^~ "Draft "` |
| `$~` | Ends with | `name $~ redirect` |
| `!$~` | Does not end with | `name !$~ draft` |
| `~~` | Contains the pattern as an ordered subsequence | `name ~~ "fx lgn"` |
| `!~~` | Does not contain that subsequence | `name !~~ "fx lgn"` |
| `%~` | Matches the entire glob pattern | `name %~ "fix *"` |
| `!%~` | Does not match a valid glob pattern | `name !%~ "draft*"` |

`~~` allows gaps between matching bytes; it is not edit-distance matching.
Use `~` for a contiguous phrase. String ordering is lexicographic after
lowercasing. All operators are accepted for priority; positive string-matching
operators act as numeric equality and their negations as numeric inequality.

For `tag`, a comparison succeeds if **at least one tag** satisfies it. Thus
`tag != bug` can match an entry tagged both `bug` and `auth`. Use `not tag = bug`
to exclude every entry containing `bug`. The same existential rule applies to
`any`: `not any ~ login` excludes matches across all metadata, whereas
`any !~ login` only needs one metadata value without the substring.

### Glob syntax

Glob patterns match the entire field. Add `*` at either end for partial matches.
They operate on UTF-8 bytes, so `?` is one byte, not necessarily one character.

| Construct | Meaning | Example query |
| --- | --- | --- |
| `*` | Zero or more bytes, including path separators | `path %~ "*/MAIN.md"` |
| `?` | Exactly one byte | `name %~ "task ?"` |
| `[abc]` | One byte from the listed set | `name %~ "task [123]"` |
| `\*`, `\?`, `\[`, `\]`, `\\` | Literal special character | `name %~ "literal \*"` |

Character ranges and negated sets are not supported: `[a-z]` lists `a`, `-`,
and `z`; `[!ab]` lists `!`, `a`, and `b`. Backslash may escape only the five
special characters listed above. Invalid glob syntax (for example an unclosed
set) matches neither `%~` nor `!%~`.

### Logic and grouping

Precedence, highest first: parentheses, `not`, `and`, `xor`, `or`.
Binary operators of the same precedence associate left to right. Operators must
be explicit; adjacent comparisons do not imply `and`.

| Construct | Meaning | Example |
| --- | --- | --- |
| `not EXPR` | Negate an expression | `not untagged` |
| `EXPR and EXPR` | Both true | `status = open and priority >= 5` |
| `EXPR xor EXPR` | Exactly one true | `tag = bug xor tag = feature` |
| `EXPR or EXPR` | At least one true | `status = open or status = reopened` |
| `(EXPR)` | Override precedence | `(tag = bug or tag = auth) and not status = closed` |

```sh
mado ls '(tag = bug or tag = auth) and not status = closed'
mado debug-ast 'status = open or priority >= 5 and not untagged'
```

### Lists and ranges

| Construct | Expansion | Example |
| --- | --- | --- |
| `FIELD in (A, B)` | `FIELD = A or FIELD = B` | `status in (open, reopened)` |
| `FIELD has (A, B)` | `FIELD = A and FIELD = B` | `tag has (bug, auth)` |
| `FIELD OP anyof(A, B)` | `FIELD OP A or FIELD OP B` | `name ~ anyof(login, redirect)` |
| `FIELD OP allof(A, B)` | `FIELD OP A and FIELD OP B` | `body ~ allof(login, redirect)` |
| `FIELD in [A..B]` | `FIELD >= A and FIELD <= B` | `priority in [3..9]` |
| `FIELD in [A..]` | `FIELD >= A` | `priority in [5..]` |
| `FIELD in [..B]` | `FIELD <= B` | `deadline in [..20261231]` |

Lists require at least one value, commas between values, and no trailing comma.
Ranges include their bounds and require at least one bound; `[..]` is invalid.
These forms work with every field, using that field's value type and comparison
rules. `has` takes a list, not a range. For a single-valued field,
`status has (open, closed)` requires both equalities and therefore cannot match.
Negated operators inside `anyof`/`allof` retain the shown OR/AND expansion;
use `not status in (closed, archived)` to exclude both statuses.

```sh
mado ls 'status in (open, reopened) and tag has (bug, auth)'
mado ls 'name ~ anyof("login", "redirect")'
mado ls 'tag ~ allof(bug, auth)'
mado ls 'priority in [3..9] and deadline in [@today..@today+7]'
```

### Standalone predicates

| Predicate | Matches | Example |
| --- | --- | --- |
| `all` | Every entry | `mado ls all` |
| `untagged` | No tags | `mado ls untagged` |
| `unstatused` | Empty status | `mado ls unstatused` |
| `unnamed` | Empty name | `mado ls unnamed` |
| `unprioritized` | Priority 0 | `mado ls unprioritized` |
| `undeadlined` | Deadline equal to the no-deadline sentinel | `mado ls undeadlined` |

Combine them normally: `mado ls 'unprioritized and not untagged'`.

### Timestamps and time macros

All times use UTC. Valid literal formats are `YYYY`, `YYYYMM`, `YYYYMMDD`,
`YYYYMMDD-`, `YYYYMMDD-HH`, `YYYYMMDD-HHMM`, and `YYYYMMDD-HHMMSS`.
Calendar dates and clock components must be valid. Date fields are compared as
strings: a short timestamp is a prefix, not an automatically expanded interval.
For example, use `time ^~ 202611` for November, or
`time >= 20261101 and time < 20261201` for a month interval; `time = 202611`
requires exact equality with that short string.

| Macro | Value without offset | Offset unit | Example |
| --- | --- | --- | --- |
| `@now` | Current date and clock, `YYYYMMDD-HHMMSS` | Days, retaining clock | `mtime >= @now-1` |
| `@today` | Today's date, `YYYYMMDD` | Days | `deadline >= @today` |
| `@tomorrow` | Tomorrow's date | Days | `deadline < @tomorrow` |
| `@yesterday` | Yesterday's date | Days | `mtime >= @yesterday` |
| `@week` | Monday of the current ISO week, `YYYYMMDD` | Weeks | `time >= @week-1` |
| `@month` | Current month, `YYYYMM` | Months | `time >= @month-1` |
| `@year` | Current year, `YYYY` | Years | `time >= @year-1` |
| `@never` | No-deadline sentinel, `99990101-000000` | Days | `deadline = @never` |

Append `+N` or `-N`; spaces, tabs, and carriage returns around the sign are
also accepted. Offsets have at most six digits
and absolute value at most 999999; the resulting date must remain in years
0000–9999. Macros in one query share a single current-time snapshot.

```sh
mado ls 'deadline >= @today and deadline < @today+7'
mado ls 'time >= @week and time < @week+1'
mado ls 'time ^~ @month'
mado ls 'not undeadlined and deadline < @today'
```

### Fuzzy abbreviations

Query keywords (including fields and predicates), sort fields, output formats,
and macro names accept case-insensitive fuzzy abbreviations. Characters must
occur in order; exact names win, otherwise the highest-scoring candidate wins.
An abbreviation need not be a prefix and may be ambiguous, so use full names in
scripts. This does not abbreviate command names or flags. Literal query values
keep their original text even if recognized as a keyword.

```sh
mado ls -sort -prio -format js 'name ~~ "fl uncd"'
```

### Query limits and body loading

Queries allow 64 nested parentheses/`not` operators, AST depth 128, and 4096 AST
nodes. Lists and ranges expand to AST nodes and count toward those limits.
Exceeding a limit reports a parse error. Query text and pattern lengths are not
capped. Fuzzy search uses a linear subsequence check. Glob matching reports an
error after 10 million command steps per comparison, including negated
operators; this does not bound total repository search time.

Entry output never includes the body. Full file text is loaded only when the
query contains a `body` comparison (even inside a logical expression) or sorting
uses `body`.

## Output and sorting

`ls`, `new`, and `rm` accept `default`, `path`, and `jsonl` formats.
`info` accepts `default` and `jsonl` only.

| Format | Result | Example |
| --- | --- | --- |
| `default` | One entry per line, with `path:1:` locations for Emacs compilation mode and labeled metadata | `mado ls -format default` |
| `path` | One `MAIN.md` path per line | `mado new -format path` |
| `jsonl` | One JSON object per entry | `mado ls -format jsonl` |

Entry JSON fields are `path`, `time`, `mtime`, `name`, `priority`, `deadline`,
`status`, and `tags`. Priority is a number, tags an array, and the other values
strings. Empty tags are represented as `[""]`. Hidden fields are omitted.
`info -format jsonl` emits one object containing `main_dir`, `entries_count`,
`statuses_count`, `tags_count`, `priorities_count`, and the count maps `statuses`,
`tags`, `priorities`. Empty/default metadata values participate in counts.
`info -only-dir -format jsonl` emits a JSON string containing the directory path.

Sorting is available only for `ls`. Fields are `time`, `mtime`, `path`, `name`,
`priority`, `deadline`, `status`, `tags`, and `body`. A leading `+` (or no sign)
means ascending; `-` means descending. Comma-separated criteria are applied left
to right, and ties retain their original traversal order. Without `-sort`,
traversal order is preserved. String sorting uses stored values and is
case-sensitive, unlike query comparisons; priority sorting is numeric. Tags are
compared as their stored strings concatenated without separators.

```sh
mado ls -sort +status,-priority,+deadline
mado ls -s -mtime -f path 'tag = bug'
mado ls -sort body -hide-name -hide-priority -only-hidden -format jsonl
```

## Templates

Templates live in `MADO/templates/` (also supports `.templates` and `_templates`).

```sh
mado new -template note
mado new -template bug -suffix=-login
```

Without `-template`, `new` uses the built-in task header.

`mado init` restores the standard `note.md` and `task.md` templates, overwriting edits to them. Use separate files for custom templates.

Service directories (`MADO`, `templates`, `.templates`, `_templates`) may be
symbolic links to directories, including targets outside the repository.
Template files and modification-time indexes may be symbolic links to regular
files. Broken links, devices, FIFOs, sockets, and objects of the wrong type
are not valid service objects. Automatic searches skip invalid candidates;
explicit reads fail for invalid files. Existing template and index destinations
must resolve to regular files. Atomic writes replace a destination symlink
itself and leave its target unchanged.

## Modification times

To preserve `MAIN.md` modification times when copying a repository:

```sh
mado dump-mtimes
# Copy MADO/ to the destination
mado restore-mtimes
```

The default index is `MADO/mtimes`. Restore also recognizes `.mtimes` and
`_mtimes` in that order after `mtimes`. Custom relative paths are resolved from
the current working directory, not the repository root:

```sh
mado dump-mtimes saved-times.txt
mado restore-mtimes -strict -keep-newer saved-times.txt
```

Without `-strict`, missing or symlinked indexed entries are skipped. Invalid
index contents are errors. Restoration validates records before applying times;
`-keep-newer` can be combined with `-strict`.

`restore-mtimes` also accepts `-strict` (fail if indexed entries are missing or symlinked) and `-keep-newer` (preserve newer modification times).

## License

- mado: [WTFPL](LICENSE)
- Vendored `utf8proc`: MIT and Unicode Data License
- Vendored `flag.h`: MIT
