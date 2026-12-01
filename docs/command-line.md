# Command-line reference

```text
mado [-C DIRECTORY | --working-dir DIRECTORY] COMMAND [OPTIONS] [ARGUMENTS]
```

Global flags go before the command; command flags go before positional arguments.
Pass a query as one shell argument. Examples below use POSIX shell quoting;
PowerShell also accepts single-quoted query arguments, while cmd.exe needs its
own quoting rules. Value flags accept both `-flag VALUE` and `-flag=VALUE`.
Use `--` to end flag parsing. Command names and flag names are case-sensitive.
Boolean flags enable an option by their presence; omit them to leave it disabled.
They do not consume a separate value. An attached `=VALUE` is ignored, so
`-dry-run=false` still enables dry-run; it does not disable it. Use
`mado help COMMAND` for usage; `-h` and `--help` are not built-in help flags.

```sh
mado -C ~/notes ls -format=jsonl 'status = open'
mado --working-dir ~/notes info
mado ls -- 'name ~ "login redirect"'
```

## Commands and aliases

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
`debug-ast` prints the optimized AST: string comparison values are converted
to Unicode lowercase. For example, `mado debug-ast 'name = "ПРОЕКТ"'` prints
`Comparison: Name Eq проект`. If parsing fails, it can print a partial AST
before reporting the syntax error; that partial tree retains the original
case of string values.
`help`, `version`, and `debug-ast` do not require a repository. See
[Output and sorting](output.md) and [Queries](queries.md) for their references.

## Flags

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

`-suffix` has no double-dash alias. Suffixes cannot contain `.`, `/`, `\`,
`:`, carriage returns, or newlines. Template names and extension precedence
follow the [Templates](templates.md) reference.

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
are printed to stdout. Deletion failures are reported on stderr and give exit
status 1; successfully removed entries stay removed and are still printed.
Loading and filtering finish before any deletions begin, so errors during that
stage do not delete any entries. An empty query string is an error for `rm`;
use the explicit `all` predicate to select every entry. Removing a symlinked
entry directory removes the link, leaving the target directory intact; links
inside ordinary entry directories are also removed without following them.

## Display flags (`ls` only)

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

---

[Documentation](README.md) · Previous: [Templates](templates.md) · Next: [Output and sorting](output.md)
