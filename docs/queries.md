# Queries

A query is a comparison, a standalone predicate, or expressions combined with
logical operators. Fields and keywords are case-insensitive. `ls` accepts an
omitted query or an empty string as "all entries"; `rm` and `debug-ast` require
a nonempty expression. A whitespace-only query is invalid for all three.

Metadata values and defaults are defined in
[Repository files and metadata](repository.md#entry-metadata). Timestamp literals
use the [timestamp formats](repository.md#timestamp-formats) from the same page.

## Fields and values

| Field | Meaning | Example |
| --- | --- | --- |
| `name` | Entry name | `name ~ "login redirect"` |
| `tag` | An individual tag | `tag = bug` |
| `status` | Status text | `status = open` |
| `priority` | Numeric priority, 0–999 | `priority >= 5` |
| `deadline` | Deadline timestamp | `deadline < 20261201` |
| `time` | Creation timestamp from the directory name | `time >= 20260101` |
| `mtime` | Main file modification timestamp | `mtime >= 20261113` |
| `path` | Path to the selected main file | `path ~ "-login"` |
| `body` | Full main file text, including metadata, excluding attachments | `body ~ "original URL"` |
| `any` | Any metadata field, including path/times/tags, excluding body | `any ~ login` |

String comparisons are case-insensitive, including Unicode lowercase handling.
Lowercasing does not perform Unicode normalization: visually identical composed
and decomposed strings can compare differently.
Use unquoted one-to-three-digit numbers for priority and unquoted timestamps or
macros for date fields. String fields also accept numbers, timestamps, and
keywords as literal text. For `any`, an unquoted one-to-three-digit number also
compares priority numerically; quoting it searches only string metadata.
For numeric `any` values, string fields are searched with the normalized decimal
form: `any = 007` tests priority 7 and string `"7"`; `any = "007"` preserves
leading zeros and does not test priority. Priority operands must be unquoted
one-to-three-digit integers; quoted numbers, negative numbers, and `1000` are
invalid. Date fields require unquoted valid timestamps or time macros; quoting
a timestamp makes it a string and is invalid for those fields.

Unquoted ASCII values use letters, digits, underscores, and hyphens, and cannot
start with a hyphen. Non-ASCII text may also be unquoted unless it contains
whitespace or control characters. For example, `tag = bug-fix` is valid, while
`tag = "c++"` and `path ~ "/notes/"` require quotes.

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
escapes. Query quoting and shell quoting are separate: in
`mado ls 'name = "Fix login"'`, the shell removes the outer single quotes and
the query parser receives `name = "Fix login"`. Unicode whitespace separates
unquoted values. Malformed UTF-8 bytes are preserved in string values; JSON output rejects invalid UTF-8.

## Comparison operators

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
lowercasing. Empty strings are valid string operands: `name ~ ""`, `name ^~ ""`,
`name $~ ""`, and `name ~~ ""` match every entry, while their negations match
none. `name = ""` matches only an empty name.

All operators are accepted for priority; positive string-matching
operators act as numeric equality and their negations as numeric inequality.

For `tag`, a comparison succeeds if **at least one tag** satisfies it. Thus
`tag != bug` can match an entry tagged both `bug` and `auth`. Use `not tag = bug`
to exclude every entry containing `bug`. The same existential rule applies to
`any`: `not any ~ login` excludes matches across all metadata, whereas
`any !~ login` only needs one metadata value without the substring.

Date fields use the same string operators. A short timestamp is a literal
prefix, not an automatically expanded interval. For example,
`time ^~ 202611` matches November, while `time = 202611` requires exact equality
with that short string. For a full month interval, use
`time >= 20261101 and time < 20261201`. Similarly, `deadline <= 20261113` excludes
a full timestamp later that day; use `deadline < 20261114` to include the day.

## Glob syntax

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
set) matches neither `%~` nor `!%~`. Special characters inside a set must also
be escaped when used as members, for example `name %~ "task [\*\?]"`.
The empty set `[]` is valid but cannot match a byte, so `name %~ "[]"` matches
nothing and `name !%~ "[]"` matches everything. An empty pattern matches only
an empty field.

## Standalone predicates

| Predicate | Matches | Example |
| --- | --- | --- |
| `all` | Every entry | `mado ls all` |
| `untagged` | No tags | `mado ls untagged` |
| `unstatused` | Empty status | `mado ls unstatused` |
| `unnamed` | Empty name | `mado ls unnamed` |
| `unprioritized` | Priority 0 | `mado ls unprioritized` |
| `undeadlined` | Deadline equal to the no-deadline sentinel | `mado ls undeadlined` |

Combine them normally: `mado ls 'unprioritized and not untagged'`.

## Logic and grouping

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

## Time macros

Time macros are unquoted query values resolved to UTC timestamp strings.
They follow the same comparison and prefix rules as literal timestamps.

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
They also work as values for string fields, where the resolved timestamp is
compared as text; quote `"@today"` to search for the literal macro name.

```sh
mado ls 'deadline >= @today and deadline < @today+7'
mado ls 'time >= @week and time < @week+1'
mado ls 'time ^~ @month'
mado ls 'not undeadlined and deadline < @today'
```

## Lists and ranges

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
rules. For `tag` and `any`, each bound can match a different value because
ranges expand to separate comparisons; `tag in [a..z]` does not require the
same tag to satisfy both bounds. Bounds are not reordered: `priority in [9..3]`
is valid syntax but cannot match. A date upper bound includes only values
lexicographically at or below it, so `deadline in [..20261231]` does not include
full timestamps later on December 31. Use `deadline < 20270101` for that.
`has` takes a list, not a range. For a single-valued field,
`status has (open, closed)` requires both equalities and therefore cannot match.
Negated operators inside `anyof`/`allof` retain the shown OR/AND expansion;
use `not status in (closed, archived)` to exclude both statuses.
`not FIELD in (...)` and `not FIELD in [...]` are supported; SQL-style
`FIELD not in (...)` is not.

```sh
mado ls 'status in (open, reopened) and tag has (bug, auth)'
mado ls 'name ~ anyof("login", "redirect")'
mado ls 'tag ~ allof(bug, auth)'
mado ls 'priority in [3..9] and deadline in [@today..@today+7]'
```

## Query limits and body loading

Queries allow 64 nested parentheses/`not` operators, AST depth 128, and 4096 AST
nodes. Lists and ranges expand to AST nodes and count toward those limits.
Exceeding a limit reports a parse error. Query text and pattern lengths are not
capped. The `~~` operator uses a linear subsequence check. Glob matching reports an
error after 10 million command steps per comparison, including negated
operators; this does not bound total repository search time.

Entry output never includes the body. Full file text is loaded only when the
query contains a `body` comparison (even inside a logical expression) or sorting
uses `body`. Text read only for filtering is discarded after each entry is
checked; sorting by `body` retains matching entries' text until sorting finishes.
In libmado, `find()` and `for_each_matching()` return or pass entries with an
empty `body()` unless `load_body=true`, even for Body comparisons. Callers that
need the full text after filtering must request it explicitly (changed in 7.0.0).

## Fuzzy abbreviations

Query keywords (including fields and predicates), sort fields, output formats,
and macro names accept case-insensitive fuzzy abbreviations. Characters must
occur in order; exact names win, otherwise the highest-scoring candidate wins.
An abbreviation need not be a prefix and may be ambiguous; equal scores use
the first candidate in implementation order, so use full names in scripts. This does not abbreviate command names or flags. Literal query values
keep their original text even if recognized as a keyword.

```sh
mado ls -sort -prio -format js 'name ~~ "fl uncd"'
```

---

[Documentation](README.md) · Previous: [Output and sorting](output.md) · Next: [Modification times](modification-times.md)
