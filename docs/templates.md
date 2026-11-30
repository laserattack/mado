# Templates

The first existing directory in this order is used: `MADO/templates/`,
`MADO/.templates/`, `MADO/_templates/`. Once selected, only that directory is
searched; templates from the other directories are not merged or used as a
fallback. `init` reuses that directory, or creates `templates/` if none exists.

Without `-template`, `new` uses the built-in task header with `NAME`, `PRIORITY`,
`TAGS`, `STATUS`, and `DEADLINE`, even if `task.md` has been edited or removed.
`-template task` reads the on-disk task template instead. The standard note
template contains only `NAME` and `TAGS`. These are convenient starting contents;
notes and tasks share the same [metadata rules](repository.md#entry-metadata) and have no separate stored type.

Pass the template's name without its extension. The supported Markdown
extensions are tried in the order listed in
[Repository files](repository.md#markdown-files-and-lookup-order). If both
`bug.md` and `bug.markdown` exist, `-template bug` uses `bug.md`. Template names
must be nonempty and cannot contain `/`, `\`, `:`, carriage returns, or newlines.
Dots and spaces are allowed; quote spaces in the shell.

To create a custom template, save a Markdown file such as
`MADO/templates/bug.markdown`:

```markdown
- NAME: New bug
- PRIORITY: 5
- TAGS: bug
- STATUS: open
- DEADLINE:

Steps to reproduce:
```

Then create entries from it:

```sh
mado new -template note -format path
mado new -template bug -suffix=-login -format path
```

The entire template is copied to the new `MAIN.md`, including its body; no
placeholder substitution is performed. Metadata in the copied file is parsed
normally. A missing template directory or template file is an error.

`mado init` restores the standard `note.md` and `task.md`, overwriting edits to
them when contents differ. Custom files and alternative-extension files are
left in place, but the restored `.md` files take precedence. Use separate names
for custom templates. Each changed default template is replaced atomically;
a failure leaves that template unchanged, but earlier template updates are not
rolled back. Unchanged defaults retain their modification times and permissions;
replaced defaults use the new file's permissions.

---

[Documentation](README.md) · Previous: [Repository files and metadata](repository.md) · Next: [Command-line reference](command-line.md)
