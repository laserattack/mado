# Output and sorting

`ls`, `new`, and `rm` accept `default`, `path`, and `jsonl` formats.
`info` accepts `default` and `jsonl` only. Metadata values and defaults are
defined in [Repository files and metadata](repository.md#entry-metadata).

| Format | Result | Example |
| --- | --- | --- |
| `default` | One entry per line, with `path:1:` locations for Emacs compilation mode and labeled metadata | `mado ls -format default` |
| `path` | One selected main-file path per line | `mado new -format path` |
| `jsonl` | One JSON object per entry | `mado ls -format jsonl` |

Entry JSON fields are `path`, `time`, `mtime`, `name`, `priority`, `deadline`,
`status`, and `tags`. Priority is a number, tags an array, and the other values
strings. Paths are absolute; JSON paths use UTF-8. Times use the stored UTC
timestamp strings. Empty tags are represented as `[""]`. Hidden fields are
omitted. With no matches, entry commands emit no records. Each JSON object is
buffered before writing; if a later record fails, previously written records
remain on stdout.

`info -format jsonl` emits one object containing `main_dir`, `entries_count`,
`statuses_count`, `tags_count`, `priorities_count`, and the count maps `statuses`,
`tags`, `priorities`. `statuses_count`, `tags_count`, and `priorities_count`
count distinct values, while
each count-map value is the number of entries containing that status, tag, or
priority. Map keys are strings, including decimal priority keys. Empty/default
metadata values participate in counts. Status and tag groups are case-sensitive,
even though query comparisons ignore case. An entry with several tags counts
once under each distinct tag, so tag counts may sum to more than `entries_count`.
`info -only-dir -format jsonl` emits a JSON string containing the directory path.

Sorting is available only for `ls`. Fields are `time`, `mtime`, `path`, `name`,
`priority`, `deadline`, `status`, `tags`, and `body`. A leading `+` (or no sign)
means ascending; `-` means descending. Comma-separated criteria are applied left
to right, and ties retain their original traversal order. Without `-sort`,
traversal order is preserved; filesystem traversal order is not guaranteed
across runs; include a unique field such as `path` as the last criterion when
repeatable ordering matters. String sorting uses stored values and is
case-sensitive, unlike query comparisons; priority sorting is numeric. Tags are
compared as their stored strings concatenated without separators.
Whitespace around criteria and signs is ignored, and empty comma-separated
items are skipped: `-sort " + priority , - time "` is valid. An empty string is
invalid; a nonempty string containing only commas/whitespace selects no sort
criteria. An unknown field or a sign without a field is an error.

```sh
mado ls -sort +status,-priority,+deadline
mado ls -s -mtime -f path 'tag = bug'
mado ls -sort body -hide-name -hide-priority -only-hidden -format jsonl
```

---

[Documentation](README.md) · Previous: [Command-line reference](command-line.md) · Next: [Queries](queries.md)
