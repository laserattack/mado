# Modification times

To preserve main-file modification times when copying a repository:

```sh
mado dump-mtimes
# Copy MADO/ to the destination
mado restore-mtimes
```

The default index is `MADO/mtimes`. Restore also recognizes `.mtimes` and
`_mtimes` in that order after `mtimes`, choosing the first regular file.
A corrupt selected index is an error; restore does not try the next name.
Dump always writes `mtimes` when no path is supplied, even if an alternative
index already exists. These index filenames do not receive Markdown extensions.
Custom relative paths are resolved from the current working directory, not the
repository root:

```sh
mado dump-mtimes saved-times.txt
mado restore-mtimes -strict -keep-newer saved-times.txt
```

Dump records the selected main file from each immediate child directory,
skipping symlinked directories and main files. Unlike entry searches, it does
not parse metadata or require timestamp directory names. It refuses to overwrite
a selected entry file, including through a hard link. Existing indexes are
replaced atomically after the new index has been written successfully. The
parent directory of a custom destination must already exist.

Restore resolves each recorded directory's main file using the supported
[extension order](repository.md#markdown-files-and-lookup-order); it can therefore restore after moving the repository or
renaming a main file to another supported extension. It changes only file
modification times, not contents, creation timestamps, or directory times.
Entries not listed in the index are left alone.

Without `-strict`, missing or symlinked indexed entries are skipped. Existing
targets of the wrong type, invalid index contents, and I/O failures remain errors.
`-strict` treats missing entries and symlinks as errors too. All records and
targets are validated before applying any times; an error during application
can still leave earlier files updated. With `-keep-newer`, a file whose current
mtime is newer than its saved mtime is left alone. Without it, saved times
replace current times even when older. Both flags default to disabled and can
be combined.

The index is a text file headed by `mado-mtimes-v1 unix-nanoseconds`. Each later
line contains a double-quoted entry directory name, a tab, and a signed 64-bit
integer of nanoseconds since the Unix epoch. Quotes and backslashes in names
are backslash-escaped. Records are sorted by directory name when dumped;
duplicate names, blank/malformed records, unsafe names (`.`, `..`, empty names,
or names containing `/`, `\`, `:`, CR, or LF), and times outside the target
filesystem clock's range are errors. The index stores directory names rather
than absolute paths or filename extensions.

---

[Documentation](README.md) · Previous: [Queries](queries.md) · Next: [Benchmarks](benchmarks.md)
