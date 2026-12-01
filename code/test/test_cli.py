import errno
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import tempfile
import unittest


MADO = Path(sys.argv.pop(1)).resolve()
PROJECT = Path(sys.argv.pop(1)).resolve()
ENTRY_FILE_INTERPOSE = Path(sys.argv.pop(1)).resolve() if len(sys.argv) > 1 else None
TASK = "- NAME:\n- PRIORITY:\n- TAGS:\n- STATUS:\n- DEADLINE:\n"
NOTE = "- NAME:\n- TAGS:\n"
FIELDS = ("path", "time", "mtime", "name", "priority", "deadline", "status", "tags")
COMMAND_TIMEOUT = 10
LARGE_REPOSITORY_TIMEOUT = 60


class Cli_Tests(unittest.TestCase):
    def setUp(self):
        fixture = tempfile.TemporaryDirectory(prefix=".mado-test-cli-", dir=PROJECT)
        self.addCleanup(fixture.cleanup)
        self.work = Path(fixture.name) / "work with spaces"
        self.work.mkdir()
        self.repo = self.work / "MADO"

    def run_mado(self, *args, cwd=None, input=None, env=None, timeout=COMMAND_TIMEOUT):
        return subprocess.run(
            [str(MADO), *args],
            cwd=self.work if cwd is None else cwd,
            input=input,
            env=env,
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=timeout,
        )

    def test(self, condition, *checks):
        self.assertTrue(condition and all(checks))

    def check_output(self, result, expected):
        return (result.returncode, result.stdout, result.stderr) == (0, expected, "")

    def check_error(self, result, message):
        return result.returncode == 1 and result.stdout == "" and message in result.stderr

    def entry(self, timestamp, content):
        path = self.repo / timestamp / "MAIN.md"
        path.parent.mkdir(parents=True)
        path.write_text(content, encoding="utf-8")
        return path

    @unittest.skipUnless(os.name == "nt", "Windows console code pages required")
    def test_windows_console_utf8(self):
        name = "Привет мир"
        self.entry("20260101-000000", f"- NAME: {name}\n")
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
        result = subprocess.run(
            [sys.executable, str(PROJECT / "code/test/windows_console.py"), str(MADO), name],
            cwd=self.work, capture_output=True, text=True, encoding="utf-8",
            creationflags=subprocess.CREATE_NEW_CONSOLE, startupinfo=startup, timeout=COMMAND_TIMEOUT,
        )

        self.test(result.returncode == 0 and result.stderr == "" and
                  json.loads(result.stdout) == {"console_output": True, "console_error": True,
                                                "redirected": True})

    @unittest.skipIf(os.name == "nt", "POSIX directory permissions required")
    def test_repository_iteration_permission_denied(self):
        entry = self.entry("20260101-000000", "- NAME: Keep\n")
        original_permissions = self.repo.stat().st_mode
        self.addCleanup(self.repo.chmod, original_permissions)
        # Retain search permission so Repository.open can locate MADO,
        # but deny listing its entries.
        self.repo.chmod(0o111)
        try:
            list(self.repo.iterdir())
        except PermissionError:
            pass
        else:
            self.skipTest("current user bypasses directory read permissions")

        checks = []
        for command in ("ls", "info", "rm"):
            query = ("all",) if command == "rm" else ()
            for workers in ("1", "4"):
                result = self.run_mado(command, "-j", workers, *query)
                checks.append(self.check_error(result, str(self.repo)) and
                              "Permission denied" in result.stderr)
        self.test(all(checks) and entry.read_text(encoding="utf-8") == "- NAME: Keep\n")

    @unittest.skipIf(os.name == "nt", "POSIX file-size limits required")
    def test_stdout_full_receiver(self):
        import resource

        self.entry("20260101-000000", "- NAME: Example\n")

        def limit_output_file():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (0, 0))

        checks = []
        for args in (("version",), ("ls", "-format", "jsonl"), ("debug-ast", "all")):
            with (self.work / "output").open("wb") as output:
                result = subprocess.run(
                    [str(MADO), *args], cwd=self.work, stdout=output,
                    stderr=subprocess.PIPE, text=True, timeout=10,
                    preexec_fn=limit_output_file,
                )
            checks.append(result.returncode == 1 and
                          "Cannot write standard output" in result.stderr and
                          (self.work / "output").stat().st_size == 0)
        self.test(all(checks))

    def test_stdout_closed_pipe(self):
        self.entry("20260101-000000", "- NAME: Example\n")
        checks = []
        for args in (("version",), ("ls", "-format", "jsonl"), ("debug-ast", "all")):
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run(
                    [str(MADO), *args], cwd=self.work, stdout=write_fd,
                    stderr=subprocess.PIPE, text=True, timeout=10,
                )
            finally:
                os.close(write_fd)
            reported = result.returncode == 1 and "Cannot write standard output" in result.stderr
            signaled = os.name != "nt" and result.returncode == -signal.SIGPIPE
            checks.append(reported or signaled)
        self.test(all(checks))

    @unittest.skipUnless(hasattr(os, "mkfifo"), "POSIX named pipes required")
    def test_listing_skips_fifo_main_file(self):
        regular = self.entry("20260101-000000", "- NAME: Keep\n")
        fifo = self.repo / "20260102-000000" / "MAIN.md"
        fifo.parent.mkdir()
        os.mkfifo(fifo)

        checks = []
        for workers in ("1", "4"):
            result = self.run_mado("ls", "-j", workers, "-format", "path")
            checks.append(self.check_output(result, str(regular) + "\n"))
        self.test(all(checks) and fifo.exists())

    def test_metadata_line_limit(self):
        limit = 64 * 1024
        entry = self.entry("20260101-000000", "")
        entry.write_bytes(b"- NAME: " + b"x" * limit + b"\n")
        checks = []
        for workers in ("1", "4"):
            for query in ("all", "body ~ x"):
                result = self.run_mado("ls", "-j", workers, query)
                message = f"Metadata line 1 exceeds {limit} bytes in {entry}"
                checks.append(self.check_error(result, message))
            removed = self.run_mado("rm", "-j", workers, "all")
            checks.append(self.check_error(removed, "Metadata line 1 exceeds") and entry.is_file())
        self.test(all(checks))

    def entry_substitution_environment(self, entry, mode):
        environment = os.environ.copy()
        loader = "DYLD_INSERT_LIBRARIES" if sys.platform == "darwin" else "LD_PRELOAD"
        environment[loader] = str(ENTRY_FILE_INTERPOSE) + (
            ":" + environment[loader] if environment.get(loader) else "")
        environment["MADO_TEST_ENTRY_PATH"] = str(entry)
        environment["MADO_TEST_ENTRY_MODE"] = mode
        return environment

    @unittest.skipUnless(ENTRY_FILE_INTERPOSE, "POSIX open interposition required")
    def test_entry_type_substitution_before_open(self):
        entry = self.entry("20260101-000000", "- NAME: Original\n")
        checks = []
        for mode in ("fifo", "directory", "missing"):
            for workers in ("1", "4"):
                result = self.run_mado("ls", "-j", workers, "-format", "jsonl",
                                       env=self.entry_substitution_environment(entry, mode))
                checks.append(self.check_output(result, ""))
                if entry.is_dir():
                    entry.rmdir()
                elif entry.exists():
                    entry.unlink()
                entry.write_text("- NAME: Original\n", encoding="utf-8")
        self.test(all(checks))

    @unittest.skipUnless(ENTRY_FILE_INTERPOSE, "POSIX open interposition required")
    def test_entry_open_error_reports_os_reason(self):
        entry = self.entry("20260101-000000", "- NAME: Original\n")
        result = self.run_mado("ls", env=self.entry_substitution_environment(entry, "denied"))
        self.test(self.check_error(result, "Cannot open " + str(entry)) and
                  "Permission denied" in result.stderr and entry.is_file())

    @unittest.skipUnless(ENTRY_FILE_INTERPOSE, "POSIX read interposition required")
    def test_entry_read_error_reports_os_reason(self):
        entry = self.entry("20260101-000000", "- NAME: Original\n")
        checks = []
        for workers in ("1", "4"):
            result = self.run_mado("ls", "-j", workers,
                                   env=self.entry_substitution_environment(entry, "read-error"))
            checks.append(self.check_error(result, "Cannot read " + str(entry)) and
                          os.strerror(errno.EIO) in result.stderr and entry.is_file())
        self.test(all(checks))

    @unittest.skipUnless(ENTRY_FILE_INTERPOSE, "POSIX read interposition required")
    def test_entry_short_reads_preserve_metadata_and_body(self):
        entry = self.entry("20260101-000000", "- NAME: Имя🙂\n- TAGS: one, two\n\n" +
                           "padding\n" * 40 + "needle in body")
        checks = []
        for workers in ("1", "4"):
            result = self.run_mado("ls", "-j", workers, "-format", "jsonl",
                                   "body ~ 'needle in body'",
                                   env=self.entry_substitution_environment(entry, "short-read"))
            rows = [json.loads(line) for line in result.stdout.splitlines()]
            checks.append(result.returncode == 0 and result.stderr == "" and len(rows) == 1 and
                          rows[0]["name"] == "Имя🙂" and rows[0]["tags"] == ["one", "two"])
        self.test(all(checks))

    @unittest.skipUnless(ENTRY_FILE_INTERPOSE, "POSIX open interposition required")
    def test_entry_contents_and_mtime_use_opened_file(self):
        entry = self.entry("20260101-000000", "- NAME: Original\n\noriginal body\n")
        replacement = self.work / "replacement"
        checks = []
        for mode in ("replace", "unlink"):
            for workers in ("1", "4"):
                entry.write_text("- NAME: Original\n\noriginal body\n", encoding="utf-8")
                os.utime(entry, (1767225600, 1767225600))
                replacement.write_text("- NAME: Replacement\n", encoding="utf-8")
                os.utime(replacement, (1767312000, 1767312000))
                environment = self.entry_substitution_environment(entry, mode)
                environment["MADO_TEST_ENTRY_REPLACEMENT"] = str(replacement)
                result = self.run_mado("ls", "-j", workers, "-format", "jsonl",
                                       "body ~ 'original body'", env=environment)
                row = json.loads(result.stdout)
                checks.append(result.returncode == 0 and result.stderr == "" and
                              row["name"] == "Original" and row["mtime"] == "20260101-000000" and
                              row["path"] == str(entry) and
                              (entry.read_text(encoding="utf-8") == "- NAME: Replacement\n"
                               if mode == "replace" else not entry.exists()))
        self.test(all(checks))

    def test_query_resource_limits(self):
        nested = "(" * 12000 + "untagged" + ")" * 12000
        result = self.run_mado("debug-ast", nested)
        self.test(result.returncode == 1 and "Query nesting exceeds 64" in result.stderr)

    def test_matching_resource_limits(self):
        self.entry("20260101-000000", "- NAME: Large\n" + "\n" * 29 + "a" * 1000000)
        checks = []
        for jobs in ("1", "4"):
            for op in ("%~", "!%~"):
                result = self.run_mado("ls", "-j", jobs, "body " + op + " '*" + "a" * 10000 + "b'")
                checks.append(self.check_error(result, "Glob matching exceeds 10000000 steps"))
        # Keep CLI arguments below the Windows command-line limit; libmado
        # tests exercise million-byte query literals directly.
        for op, matched in (("~~", True), ("!~~", False), ("%~", False), ("!%~", True)):
            result = self.run_mado("ls", "-format", "path", "body " + op + " '" + "a" * 10000 + "'")
            checks.append(result.returncode == 0 and result.stderr == "" and bool(result.stdout) == matched)
        self.test(all(checks))

    def test_jobs_parallel_sort(self):
        for index in range(9001):
            self.entry(f"20260101-000000 entry-{index}",
                       f"- NAME: Entry {index % 13}\n- PRIORITY: {index % 7}\n"
                       f"- TAGS: a, bc\n\nbody-{index % 11}\n")
        checks = []
        for spec in ("+priority,-body", "-name,+tags"):
            sequential = self.run_mado("ls", "-j", "1", "-format", "path", "-sort", spec,
                                       timeout=LARGE_REPOSITORY_TIMEOUT)
            parallel = self.run_mado("ls", "-j", "4", "-format", "path", "-sort", spec,
                                     timeout=LARGE_REPOSITORY_TIMEOUT)
            checks.append(sequential.returncode == 0 and sequential.stderr == "" and
                          len(sequential.stdout.splitlines()) == 9001 and
                          self.check_output(parallel, sequential.stdout))
        self.test(all(checks))

    def test_jobs_listing_and_info(self):
        for index in range(16):
            self.entry(f"20260101-000000 entry-{index}",
                       f"- NAME: Entry {index}\n- STATUS: open\n\nneedle\n")
        checks = []
        for command, args in (("ls", ("-format", "jsonl", "-sort", "+name", "body ~ needle")),
                              ("info", ("-format", "jsonl"))):
            baseline = self.run_mado(command, *args)
            checks.append(baseline.returncode == 0 and baseline.stderr == "")
            for flag in ("-j", "-jobs", "--jobs"):
                for workers in ("1", "4", "32"):
                    result = self.run_mado(command, flag, workers, *args)
                    checks.append(self.check_output(result, baseline.stdout))
        self.test(all(checks))

    def test_jobs_invalid(self):
        entry = self.entry("20260101-000000", "- NAME: Example\n")
        checks = []
        for command in ("ls", "info", "rm"):
            query = ("all",) if command == "rm" else ()
            for value in ("0", "-1", "abc", "1.5", "4x", "", "184467440737095516160"):
                result = self.run_mado(command, "-j", value, *query)
                checks.append(self.check_error(result, "Invalid job count"))
            missing = self.run_mado(command, "-j")
            checks.append(self.check_error(missing, "Usage:"))
        self.test(all(checks) and entry.exists())

    def test_jobs_interactive_remove(self):
        first = self.entry("20260101-000000", "- NAME: First\n")
        second = self.entry("20260102-000000", "- NAME: Second\n")
        baseline = self.run_mado("ls", "-format", "path")
        paths = baseline.stdout.splitlines()
        result = self.run_mado("rm", "-j", "4", "-interactive", "-format", "path", "all",
                               input="y\nn\n")
        self.test(result.returncode == 0 and result.stdout == paths[0] + "\n" and
                  result.stderr.count("[y/N]") == 2 and
                  not Path(paths[0]).exists() and Path(paths[1]).exists() and
                  first != second)

    def test_ls_body_keeps_output_formats(self):
        entry = self.entry("20260101-000000", "- NAME: Example\n\nbody-only needle\n")
        self.entry("20260102-000000", "- NAME: Other\n")
        query = 'body ~ "BODY-ONLY needle"'
        baseline = self.run_mado("ls", "name = Example")
        default = self.run_mado("ls", query)
        paths = self.run_mado("ls", "-format", "path", query)
        jsonl = self.run_mado("ls", "-format", "jsonl", query)
        rows = [json.loads(line) for line in jsonl.stdout.splitlines()]
        self.test(self.check_output(default, baseline.stdout) and
                  self.check_output(paths, str(entry) + "\n") and
                  jsonl.returncode == 0 and jsonl.stderr == "" and
                  len(rows) == 1 and set(rows[0]) == set(FIELDS) and
                  rows[0]["name"] == "Example" and
                  "body-only" not in default.stdout and "body-only" not in jsonl.stdout)

    def test_ls_unicode_query(self):
        self.entry("20260101-000000",
                   "- NAME: Что такое Unicode 🙂\n- TAGS: 漢字, é\n- STATUS: открыто\n")
        self.entry("20260102-000000", "- NAME: Other\n- TAGS: other\n- STATUS: closed\n")
        result = self.run_mado("ls", "-format", "jsonl",
                               "name ~~ что and tag has (漢字,é) and status = открыто")
        rows = [json.loads(line) for line in result.stdout.splitlines()]
        self.test(result.returncode == 0 and result.stderr == "" and len(rows) == 1 and
                  rows[0]["name"] == "Что такое Unicode 🙂" and
                  rows[0]["tags"] == ["漢字", "é"] and rows[0]["status"] == "открыто")

    def test_legacy_command_aliases(self):
        aliases = {
            "help": ("usage",),
            "ls": ("list", "show", "search", "find", "view"),
            "rm": ("remove", "delete", "clear", "trash"),
            "init": ("setup", "start", "install"),
            "new": ("add", "create", "note", "task"),
            "info": ("repo", "about", "summary", "stat"),
            "debug-ast": ("debug", "check"),
        }
        general = self.run_mado("help")
        for command, names in aliases.items():
            expected = self.run_mado("help", command)
            for alias in names:
                with self.subTest(alias=alias):
                    actual = self.run_mado("usage", alias)
                    self.test(expected.returncode == 0 and
                              (actual.returncode, actual.stdout, actual.stderr) ==
                              (0, expected.stdout, expected.stderr) and
                              not re.search(rf"^  {alias}\s+-", general.stderr, re.MULTILINE))

    def test_legacy_list_alias_dispatch(self):
        entry = self.entry("20260101-000000", "- NAME: Example\n")
        result = self.run_mado("list", "-format", "path", "name = Example")
        self.test(self.check_output(result, str(entry) + "\n"))

    def test_legacy_list_flags(self):
        self.entry("20260101-000000", "- NAME: Older\n")
        self.entry("20260102-000000", "- NAME: Newer\n")
        expected = self.run_mado("ls", "-sort", "-time", "-format", "js",
                                 "-only-hidden", "-hide-name")
        self.test(self.check_output(expected, '{"name":"Newer"}\n{"name":"Older"}\n') and
                  self.check_output(self.run_mado("list", "-s", "-time", "-f", "js", "-O", "-N"),
                                    expected.stdout) and
                  self.check_output(self.run_mado("list", "--sort=-time", "-format", "path",
                                                  "--format=js", "--only-hidden", "--hide-name"),
                                    expected.stdout))

    def test_legacy_hide_flags(self):
        self.entry("20260101-000000", "- NAME: Example\n")
        for field, short in zip(FIELDS, "HTMNPDSG"):
            with self.subTest(field=field):
                expected = self.run_mado("ls", "-format", "jsonl", "-only-hidden", f"-hide-{field}")
                self.test(expected.returncode == 0 and expected.stderr == "" and
                          list(json.loads(expected.stdout)) == [field] and
                          self.check_output(self.run_mado("ls", "-f", "jsonl", "-O", f"-{short}"),
                                            expected.stdout) and
                          self.check_output(self.run_mado("ls", "--format", "jsonl", "--only-hidden",
                                                          f"--hide-{field}"), expected.stdout))

    def test_legacy_info_flags(self):
        self.repo.mkdir()
        expected = json.dumps(str(self.repo), ensure_ascii=False) + "\n"
        self.test(self.check_output(self.run_mado("--working-dir", str(self.work),
                                                  "stat", "-f", "js", "-d",
                                                  cwd=self.work.parent), expected) and
                  self.check_output(self.run_mado("info", "--format=jsonl", "--dir"), expected))

    def test_legacy_init_and_new_flags(self):
        for index, (force, template, fmt) in enumerate(
                (("-F", "-t", "-f"), ("--force", "--template", "--format"))):
            with self.subTest(force=force, template=template):
                work = self.work / str(index)
                work.mkdir()
                initialized = self.run_mado("setup", force, cwd=work)
                created = self.run_mado("add", template, "note", fmt, "path", cwd=work)
                path = Path(created.stdout.strip())
                self.test(self.check_output(initialized, str(work / "MADO") + "\n") and
                          self.check_output(created, str(path) + "\n") and
                          path.is_file() and path.read_text() == NOTE)

    def test_mtimes_commands(self):
        self.run_mado("init", "-force")
        main = self.entry("20260101-000000", "- NAME: sample\n")
        original = main.stat().st_mtime_ns
        dumped = self.run_mado("dump-mtimes")
        index = self.repo / "mtimes"
        custom = self.work / "custom times"
        copied = self.run_mado("dump-mtimes", str(custom))
        os.utime(main, ns=(original, original + 10000000000))
        restored = self.run_mado("restore-mtimes")
        default_time = main.stat().st_mtime_ns
        os.utime(main, ns=(original, original + 20000000000))
        explicit = self.run_mado("restore-mtimes", str(custom))
        self.test(self.check_output(dumped, str(index) + "\n") and self.check_output(copied, str(custom) + "\n") and
                  self.check_output(restored, str(index) + "\n") and self.check_output(explicit, str(custom) + "\n") and
                  index.read_bytes() == custom.read_bytes() and default_time == original and
                  main.stat().st_mtime_ns == original)

    def test_mtimes_strict_flag(self):
        self.run_mado("init", "-force")
        main = self.entry("20260101-000000", "- NAME: existing\n")
        missing = self.entry("20260102-000000", "- NAME: missing\n")
        original = main.stat().st_mtime_ns
        custom = self.work / "custom times"
        self.run_mado("dump-mtimes", str(custom))
        missing.unlink()
        os.utime(main, ns=(original, original + 10000000000))
        changed = main.stat().st_mtime_ns
        strict = self.run_mado("restore-mtimes", "-strict", str(custom))
        unchanged = main.stat().st_mtime_ns == changed
        restored = self.run_mado("restore-mtimes", str(custom))
        self.test(self.check_error(strict, "Missing regular entry file") and unchanged and
                  self.check_output(restored, str(custom) + "\n") and main.stat().st_mtime_ns == original)

    def test_mtimes_keep_newer_flag(self):
        self.run_mado("init", "-force")
        main = self.entry("20260101-000000", "- NAME: newer\n")
        missing = self.entry("20260102-000000", "- NAME: missing\n")
        original = main.stat().st_mtime_ns
        custom = self.work / "custom times"
        self.run_mado("dump-mtimes", str(custom))

        os.utime(main, ns=(original, original + 10000000000))
        newer = main.stat().st_mtime_ns
        kept = self.run_mado("restore-mtimes", "-strict", "-keep-newer", str(custom))
        preserved = main.stat().st_mtime_ns == newer
        missing.unlink()
        strict = self.run_mado("restore-mtimes", "-strict", "-keep-newer", str(custom))
        unchanged = main.stat().st_mtime_ns == newer
        skipped = self.run_mado("restore-mtimes", "-keep-newer", str(custom))
        still_newer = main.stat().st_mtime_ns == newer
        overwritten = self.run_mado("restore-mtimes", str(custom))

        self.test(self.check_output(kept, str(custom) + "\n") and preserved and
                  self.check_error(strict, "Missing regular entry file") and unchanged and
                  self.check_output(skipped, str(custom) + "\n") and still_newer and
                  self.check_output(overwritten, str(custom) + "\n") and main.stat().st_mtime_ns == original)

    def test_mtimes_index_discovery(self):
        self.run_mado("init", "-force")
        main = self.entry("20260101-000000", "- NAME: entry\n")
        original = main.stat().st_mtime_ns
        dumped = self.run_mado("dump-mtimes")
        default = self.repo / "mtimes"
        legacy = self.repo / "_mtimes"
        default.rename(legacy)

        os.utime(main, ns=(original, original + 10000000000))
        restored = self.run_mado("restore-mtimes")
        help_result = self.run_mado("help")

        self.test(self.check_output(dumped, str(default) + "\n") and self.check_output(restored, str(legacy) + "\n") and
                  main.stat().st_mtime_ns == original and not default.exists() and legacy.is_file() and
                  "Save entry modification times to MADO/mtimes or FILE" in help_result.stderr and
                  "Restore entry modification times from MADO/mtimes or FILE" in help_result.stderr and
                  all(f"MADO/{name}" not in help_result.stderr for name in (".mtimes", "_mtimes")))

    def test_mtimes_relative_output_path(self):
        self.run_mado("init", "-force")
        dumped = self.run_mado("dump-mtimes", "backup times")
        restored = self.run_mado("restore-mtimes", "backup times")
        expected = str(self.work / "backup times") + "\n"

        self.test(self.check_output(dumped, expected) and self.check_output(restored, expected))

    def test_mtimes_dump_failure_output(self):
        self.run_mado("init", "-force")
        result = self.run_mado("dump-mtimes", "missing/index")

        self.test(self.check_error(result, "Cannot write mtime index"))

    def test_mtimes_command_errors(self):
        root = Path(self.work.anchor)
        if (root / "MADO").is_dir():
            self.skipTest("filesystem root contains a MADO repository")
        missing_repo = [self.run_mado(command, cwd=root)
                        for command in ("dump-mtimes", "restore-mtimes")]
        self.run_mado("init", "-force")
        missing_index = self.run_mado("restore-mtimes")
        extra = [self.run_mado(command, "one", "two")
                 for command in ("dump-mtimes", "restore-mtimes")]
        flags = [self.run_mado(command, "-unknown")
                 for command in ("dump-mtimes", "restore-mtimes")]
        self.test(all(self.check_error(result, "No MADO/") for result in missing_repo) and
                  self.check_error(missing_index, "Cannot read mtime index") and
                  all(self.check_error(result, "Usage:") for result in extra + flags))

    def test_general_help(self):
        result = self.run_mado("help")
        self.test(
            result.returncode == 0 and result.stdout == "",
            all(re.search(rf"^  {name}\s+-", result.stderr, re.MULTILINE)
                for name in ("help", "version", "ls", "rm", "init", "new", "info", "debug-ast")),
            "<command> [OPTIONS]" in result.stderr and "-C <path>" in result.stderr,
        )

    def test_command_help(self):
        signatures = {
            "help": "[COMMAND]", "version": "version", "ls": "[QUERY]",
            "rm": "<QUERY>", "init": "[-force]", "new": "[-template <name>]",
            "info": "[-only-dir]", "debug-ast": "<QUERY>",
            "dump-mtimes": "[FILE]", "restore-mtimes": "[-strict] [-keep-newer] [FILE]",
        }
        for command, signature in signatures.items():
            with self.subTest(command=command):
                result = self.run_mado("help", command)
                self.test(result.returncode == 0 and result.stdout == "" and
                          result.stderr.startswith("Usage: ") and signature in result.stderr)

    def test_help_uses_full_flag_names(self):
        checks = []
        for command in ("ls", "rm", "info"):
            result = self.run_mado("help", command)
            checks.append(result.returncode == 0 and result.stdout == "" and
                          "[-jobs <threads>]" in result.stderr and
                          "[-j " not in result.stderr)
        remove = self.run_mado("help", "rm")

        self.test(all(checks) and "[-interactive]" in remove.stderr and
                  "[-dry-run]" in remove.stderr)

    def test_unknown_help_topic(self):
        self.test(self.check_error(self.run_mado("help", "missing"), "Unknown command: missing"))

    def test_version(self):
        result = self.run_mado("version")
        self.test(result.returncode == 0 and result.stderr == "" and
                  re.fullmatch(r"mado version \d+\.\d+\.\d+\n", result.stdout) is not None)

    def test_global_argument_errors(self):
        cases = [
            ((), "No command is provided"),
            (("missing",), "Unknown command: missing"),
            (("-missing",), "unknown flag"),
            (("-C",), "no value provided"),
            (("-C", "missing", "info"), "Cannot change to missing"),
        ]
        for args, message in cases:
            with self.subTest(args=args):
                self.test(self.check_error(self.run_mado(*args), message))

    def test_global_working_directory(self):
        self.repo.mkdir()
        nested = self.work / "nested dir"
        nested.mkdir()
        self.test(self.check_output(
            self.run_mado("-C", str(nested), "info", "-only-dir", cwd=self.work.parent),
            str(self.repo) + "\n",
        ))

    def test_command_argument_errors(self):
        cases = [
            (("ls", "all", "all"), "QUERY must be a single argument"),
            (("rm",), "QUERY is required"),
            (("rm", "all", "all"), "QUERY must be a single argument"),
            (("init", "extra"), "init takes no positional arguments"),
            (("new", "extra"), "new takes no positional arguments"),
            (("info", "extra"), "Usage:"),
            (("ls", "-format"), "Usage:"),
            (("new", "-template"), "Usage:"),
            (("init", "-unknown"), "Usage:"),
        ]
        for args, message in cases:
            with self.subTest(args=args):
                self.test(self.check_error(self.run_mado(*args), message))

    def test_invalid_formats(self):
        for args in (("ls",), ("rm",), ("new",), ("info",)):
            for fmt in ("", "zzzz"):
                with self.subTest(command=args[0], format=fmt):
                    query = ("all",) if args[0] == "rm" else ()
                    message = "Invalid format for info:" if args[0] == "info" else "Unknown format:"
                    self.test(self.check_error(self.run_mado(*args, "-format", fmt, *query), message))

    def test_commands_without_repository(self):
        # Project-local fixtures have a real MADO ancestor in this checkout.
        root = Path(self.work.anchor)
        if (root / "MADO").is_dir():
            self.skipTest("filesystem root contains a MADO repository")
        for args in (("ls",), ("rm", "all"), ("new",), ("info",)):
            with self.subTest(args=args):
                self.test(self.check_error(self.run_mado(*args, cwd=root), "No MADO/ directory found"))

    def test_init_creates_repository(self):
        result = self.run_mado("init", "-force")
        templates = self.repo / "templates"
        self.test(self.check_output(result, str(self.repo) + "\n") and
                  (templates / "note.md").read_text() == NOTE and
                  (templates / "task.md").read_text() == TASK)

    def test_init_restores_ancestor_templates(self):
        templates = self.repo / ".templates"
        templates.mkdir(parents=True)
        (templates / "note.md").write_text("changed", encoding="utf-8")
        (templates / "custom.md").write_text("custom", encoding="utf-8")
        nested = self.work / "nested"
        nested.mkdir()
        result = self.run_mado("init", cwd=nested)
        self.test(self.check_output(result, str(self.repo) + "\n") and
                  (templates / "note.md").read_text() == NOTE and
                  (templates / "task.md").read_text() == TASK and
                  (templates / "custom.md").read_text() == "custom" and
                  not (nested / "MADO").exists())

    def test_init_force_creates_nested_repository(self):
        self.repo.mkdir()
        nested = self.work / "nested"
        nested.mkdir()
        result = self.run_mado("init", "-force", cwd=nested)
        self.test(self.check_output(result, str(nested / "MADO") + "\n") and
                  (nested / "MADO" / "templates" / "note.md").is_file() and
                  not (self.repo / "templates").exists())

    def test_init_rejects_mado_file(self):
        self.repo.write_text("keep me", encoding="utf-8")
        result = self.run_mado("init")
        self.test(self.check_error(result, "MADO") and self.repo.read_text() == "keep me")

    def test_init_reports_template_write_error(self):
        (self.repo / "templates" / "note.md").mkdir(parents=True)
        self.test(self.check_error(self.run_mado("init"), "Cannot write template"))

    def test_new_uses_builtin_without_templates(self):
        self.repo.mkdir()
        result = self.run_mado("new", "-suffix", "-example", "-format", "pth")
        path = Path(result.stdout.strip())
        self.test(self.check_output(result, str(path) + "\n") and path.is_file() and
                  path.parent.parent == self.repo and path.name == "MAIN.md" and
                  re.fullmatch(r"\d{8}-\d{6}-example", path.parent.name) is not None and
                  path.read_text() == TASK)

    def test_new_copies_named_template(self):
        templates = self.repo / "_templates"
        templates.mkdir(parents=True)
        content = b'- NAME: a "quoted" name\n- TAGS: bug\n\nBody\n'
        (templates / "custom.md").write_bytes(content)
        result = self.run_mado("new", "-template", "custom", "-format", "js")
        row = json.loads(result.stdout)
        self.test(result.returncode == 0 and result.stderr == "" and
                  row["name"] == 'a "quoted" name' and row["tags"] == ["bug"] and
                  Path(row["path"]).read_bytes() == content)

    def test_new_missing_templates_directory(self):
        self.repo.mkdir()
        self.test(self.check_error(self.run_mado("new", "-template", "note"), "mado init") and
                  not list(self.repo.iterdir()))

    def test_new_rejects_unsafe_inputs(self):
        self.repo.mkdir()
        cases = [
            ("-suffix", "../escape", "Invalid suffix"),
            ("-suffix", "a:b", "Invalid suffix"),
            ("-suffix", "a\\b", "Invalid suffix"),
            ("-template", "../note", "Invalid template name"),
            ("-template", "a:b", "Invalid template name"),
            ("-template", "", "Invalid template name"),
        ]
        for flag, value, message in cases:
            with self.subTest(flag=flag, value=value):
                self.test(self.check_error(self.run_mado("new", flag, value), message) and
                          not list(self.repo.iterdir()))

    def test_ls_sorts_body(self):
        later = self.entry("20260101-000000", "- NAME: Same\n\nzulu needle\n")
        first = self.entry("20260102-000000", "- NAME: Same\n\nalpha needle\n")
        tied = self.entry("20260103-000000", "- NAME: Same\n\nalpha needle\n")
        ascending = self.run_mado("ls", "-sort", "+body,+time", "-format", "path")
        descending = self.run_mado("ls", "-sort", "-body,+time", "-format", "path",
                                   "name = Same")
        both = self.run_mado("ls", "-sort", "+name,+bod,-time", "-format", "path",
                             "body ~ needle")
        jsonl = self.run_mado("ls", "-sort", "+body,+time", "-format", "jsonl")
        rows = [json.loads(line) for line in jsonl.stdout.splitlines()]
        self.test(self.check_output(ascending, f"{first}\n{tied}\n{later}\n") and
                  self.check_output(descending, f"{later}\n{first}\n{tied}\n") and
                  self.check_output(both, f"{tied}\n{first}\n{later}\n") and
                  jsonl.returncode == 0 and jsonl.stderr == "" and
                  [row["path"] for row in rows] == [str(first), str(tied), str(later)] and
                  all(set(row) == set(FIELDS) for row in rows) and
                  "needle" not in jsonl.stdout)

    def test_ls_filters_sorts_and_formats_paths(self):
        older = self.entry("20260101-000000", "- NAME: Fix one\n- PRIORITY: 1\n")
        newer = self.entry("20260102-000000", "- NAME: Fix two\n- PRIORITY: 1\n")
        self.entry("20260103-000000", "- NAME: Ignore\n- PRIORITY: 0\n")
        result = self.run_mado("ls", "-format", "pth", "-sort", " + prio , - time ",
                               "priority = 1")
        self.test(self.check_output(result, f"{newer}\n{older}\n"))

    def test_ls_default_output_and_hidden_path(self):
        path = self.entry("20260101-000000", "- NAME: Example\n")
        result = self.run_mado("ls", "-hide-path", "-only-hidden", "-hide-name")
        hidden_path = self.run_mado("ls", "-only-hidden", "-hide-name")
        self.test(self.check_output(result, f"{path}:1: PATH:[{path}] NAME:[Example]\n") and
                  self.check_output(hidden_path, f"{path}:1: NAME:[Example]\n"))

    def test_ls_json_visibility(self):
        path = self.entry("20260101-000000", "- NAME: Example\n- TAGS: bug\n")
        result = self.run_mado("ls", "-format", "js")
        row = json.loads(result.stdout)
        hidden = [
            json.loads(self.run_mado("ls", "-format", "jsonl", f"-hide-{field}").stdout)
            for field in FIELDS
        ]
        only = self.run_mado("ls", "-format", "js", "-only-hidden", "-hide-name", "-hide-tags")
        self.test(result.returncode == 0 and result.stderr == "" and tuple(row) == FIELDS and
                  row["path"] == str(path) and row["name"] == "Example" and
                  all(actual == {key: value for key, value in row.items() if key != field}
                      for field, actual in zip(FIELDS, hidden)) and
                  self.check_output(only, '{"name":"Example","tags":["bug"]}\n') and
                  self.check_output(self.run_mado("ls", "-format", "jsonl", "-only-hidden"), "{}\n"))

    def test_jsonl_rejects_invalid_utf8_metadata(self):
        entry = self.entry("20260101-000000", "")
        malformed = (b"\xff", b"\x80", b"\xc0\x80", b"\xe0\x80\x80", b"\xed\xa0\x80",
                     b"\xf4\x90\x80\x80", b"\xe2\x82", b"\xf0\x90\x80", b"\xe2x\xa1")
        checks = []
        for field in (b"NAME", b"STATUS", b"TAGS"):
            for value in malformed:
                entry.write_bytes(b"- " + field + b": before" + value + b"after\n")
                result = self.run_mado("ls", "-format", "jsonl")
                checks.append(self.check_error(result, "Invalid UTF-8 in JSON output"))
                hidden = self.run_mado("ls", "-format", "jsonl", "-hide-" + field.decode().lower())
                checks.append(hidden.returncode == 0 and hidden.stderr == "" and
                              field.decode().lower() not in json.loads(hidden.stdout))
                if field != b"NAME":
                    info = self.run_mado("info", "-format", "jsonl")
                    checks.append(self.check_error(info, "Invalid UTF-8 in JSON output"))
        self.test(all(checks))

    def test_jsonl_keeps_complete_records_before_invalid_entry(self):
        valid = self.entry("20260101-000000", "- NAME: Я é € 😀\n")
        invalid = self.entry("20260102-000000", "")
        invalid.write_bytes(b"- NAME: broken\xff\n")
        result = subprocess.run([str(MADO), "ls", "-format", "jsonl", "-sort", "+time"],
                                cwd=self.work, capture_output=True, timeout=10)
        rows = [json.loads(line) for line in result.stdout.decode("utf-8", errors="strict").splitlines()]
        self.test(result.returncode == 1 and b"Invalid UTF-8" in result.stderr and
                  result.stdout.endswith(b"\n") and len(rows) == 1 and
                  rows[0]["name"] == "Я é € 😀" and rows[0]["path"] == str(valid))

    @unittest.skipIf(os.name == "nt", "POSIX byte paths required")
    def test_jsonl_rejects_invalid_utf8_path(self):
        parent = os.fsencode(self.repo) + b"/20260101-000000 invalid-\xff"
        try:
            os.makedirs(parent)
        except OSError as error:
            if error.errno in (errno.EPERM, errno.EINVAL, errno.EILSEQ, errno.ENOTSUP):
                self.skipTest("filesystem does not support non-UTF-8 paths")
            raise
        with open(parent + b"/MAIN.md", "wb") as entry:
            entry.write(b"- NAME: Good\n")
        result = self.run_mado("ls", "-format", "jsonl")
        hidden = self.run_mado("ls", "-format", "jsonl", "-hide-path")
        self.test(self.check_error(result, "Invalid UTF-8 in JSON output") and
                  hidden.returncode == 0 and hidden.stderr == "" and
                  "path" not in json.loads(hidden.stdout) and json.loads(hidden.stdout)["name"] == "Good")

    def test_jsonl_unicode_paths(self):
        work = self.work / "日本😀"
        work.mkdir()
        entry = work / "MADO" / "20260101-000000" / "MAIN.md"
        entry.parent.mkdir(parents=True)
        entry.write_text("- NAME: é Я € 😀\n", encoding="utf-8")
        checks = []
        for args in (("ls", "-format", "jsonl"), ("info", "-format", "jsonl"),
                     ("info", "-format", "jsonl", "-only-dir")):
            result = subprocess.run([str(MADO), *args], cwd=work,
                                    capture_output=True, timeout=10)
            value = json.loads(result.stdout.decode("utf-8", errors="strict"))
            actual = value if isinstance(value, str) else value["path" if args[0] == "ls" else "main_dir"]
            expected = str(entry if args[0] == "ls" else work / "MADO")
            checks.append(result.returncode == 0 and result.stderr == b"" and actual == expected)
        self.test(all(checks))

    @unittest.skipIf(os.name == "nt", "POSIX byte paths required")
    def test_info_jsonl_rejects_invalid_utf8_repository_path(self):
        work = os.fsencode(self.work) + b"/invalid-\xff"
        try:
            os.makedirs(work + b"/MADO")
        except OSError as error:
            if error.errno in (errno.EPERM, errno.EINVAL, errno.EILSEQ, errno.ENOTSUP):
                self.skipTest("filesystem does not support non-UTF-8 paths")
            raise
        results = [self.run_mado("info", "-format", "jsonl", *args, cwd=work)
                   for args in ((), ("-only-dir",))]
        self.test(all(self.check_error(result, "Invalid UTF-8 in JSON output") for result in results))

    def test_ls_json_escapes_tab_in_name(self):
        name = "first\tsecond"
        self.entry("20260101-000000", f"- NAME: {name}\n")
        result = self.run_mado("ls", "-format", "jsonl")

        self.test(result.returncode == 0 and result.stderr == "" and
                  r'"name":"first\tsecond"' in result.stdout and
                  json.loads(result.stdout)["name"] == name)

    def test_ls_json_escapes_other_control_characters(self):
        name = "first\x00\x01\b\f\x1fsecond"
        self.entry("20260101-000000", f"- NAME: {name}\n")
        result = self.run_mado("ls", "-format", "jsonl")

        self.test(result.returncode == 0 and result.stderr == "" and
                  json.loads(result.stdout)["name"] == name)

    def test_ls_invalid_sort(self):
        for spec in ("", "+", "zzzz"):
            with self.subTest(spec=spec):
                self.test(self.check_error(self.run_mado("ls", "-sort", spec), "Invalid sort specification"))

    def test_invalid_queries_do_not_mutate(self):
        entry = self.entry("20260101-000000", "- NAME: Keep\n")
        for command in ("ls", "rm"):
            with self.subTest(command=command):
                result = self.run_mado(command, "name =")
                self.test(self.check_error(result, "Expected a string") and entry.is_file())

    def test_rm_removes_only_matching_entries(self):
        removed = self.entry("20260101-000000", "- NAME: Remove\n")
        kept = self.entry("20260102-000000", "- NAME: Keep\n")
        result = self.run_mado("rm", "-format", "path", "name = remove")
        self.test(self.check_output(result, str(removed) + "\n") and
                  not removed.parent.exists() and kept.is_file())

    def test_rm_dry_run_formats_and_aliases(self):
        content = "- NAME: Keep\n- TAGS: пример\n"
        entry = self.entry("20260101-000000", content)
        attachment = entry.parent / "attachment.txt"
        attachment.write_text("keep attachment", encoding="utf-8")
        checks = []
        for flag in ("-dry-run", "-n", "--dry-run"):
            for output_format in ("default", "path", "jsonl"):
                with self.subTest(flag=flag, output_format=output_format):
                    listed = self.run_mado("ls", "-format", output_format, "name = keep")
                    preview = self.run_mado("rm", flag, "-j", "4", "-interactive",
                                            "-format", output_format, "name = keep", input="y\n")
                    checks.append(preview.returncode == 0 and preview.stdout == listed.stdout and
                                  listed.returncode == 0 and listed.stderr == "" and
                                  preview.stderr == "" and
                                  entry.read_text(encoding="utf-8") == content and
                                  attachment.read_text(encoding="utf-8") == "keep attachment")

        self.test(all(checks))

    def test_rm_dry_run_no_matches(self):
        entry = self.entry("20260101-000000", "- NAME: Keep\n")
        result = self.run_mado("rm", "--dry-run", "name = missing")

        self.test(result.returncode == 0 and result.stdout == "" and
                  result.stderr == "" and entry.is_file())

    def test_rm_dry_run_invalid_arguments(self):
        entry = self.entry("20260101-000000", "- NAME: Keep\n")
        checks = []
        for arguments, message in (((), "QUERY is required"),
                                   (("name =",), "Expected a string"),
                                   (("-format", "unknown", "all"), "Unknown format"),
                                   (("-j", "0", "all"), "Invalid job count"),
                                   (("all", "all"), "QUERY must be a single argument")):
            result = self.run_mado("rm", "--dry-run", *arguments)
            checks.append(self.check_error(result, message) and entry.is_file())

        self.test(all(checks))

    def test_rm_interactive_confirms_each_entry(self):
        first = self.entry("20260101-000000", "- NAME: First\n")
        second = self.entry("20260102-000000", "- NAME: Second\n")
        result = self.run_mado("rm", "-interactive", "-format", "path", "all",
                               input="y\ny\n")
        self.test(result.returncode == 0 and sorted(result.stdout.splitlines()) ==
                  sorted((str(first), str(second))) and
                  result.stderr.count("Remove ") == 2 and str(first.parent) in result.stderr and
                  str(second.parent) in result.stderr and not first.parent.exists() and
                  not second.parent.exists())

    def test_rm_interactive_accepts_uppercase(self):
        removed = self.entry("20260101-000000", "- NAME: Remove\n")
        result = self.run_mado("rm", "-i", "-format", "path", "all", input="Y\n")

        self.test(result.returncode == 0 and result.stdout.strip() == str(removed) and
                  result.stderr.count("Remove ") == 1 and not removed.parent.exists())

    def test_rm_interactive_eof_preserves_entries(self):
        kept = self.entry("20260101-000000", "- NAME: Keep\n")
        result = self.run_mado("rm", "-interactive", "all", input="")

        self.test(result.returncode == 0 and result.stdout == "" and
                  result.stderr.count("Remove ") == 1 and kept.is_file())

    def test_rm_interactive_declines_removal(self):
        kept = self.entry("20260101-000000", "- NAME: Keep\n")
        result = self.run_mado("rm", "-interactive", "all", input="n\n")
        self.test(result.returncode == 0 and result.stdout == "" and
                  result.stderr.count("Remove ") == 1 and str(kept.parent) in result.stderr and
                  kept.is_file())

    def check_rm_failure(self, mixed):
        blocked = self.entry("20260101-000000", "- NAME: blocked\n")
        removable = self.entry("20260102-000000", "- NAME: removable\n") if mixed else None
        if os.name == "nt":
            # MSVC remove_all can clear read-only attributes. An open file
            # without delete sharing reliably exercises a Windows I/O failure.
            locked = blocked.open("rb")
            self.addCleanup(locked.close)
        else:
            target = blocked.parent
            original_permissions = target.stat().st_mode
            self.addCleanup(target.chmod, original_permissions)
            target.chmod(original_permissions & ~0o222)
            if os.access(target, os.W_OK):
                self.skipTest("current user bypasses deletion permissions")

        result = self.run_mado("rm", "-format", "jsonl", "all")
        output = [json.loads(line) for line in result.stdout.splitlines()]
        expected_paths = [str(removable)] if mixed else []

        return (result.returncode == 1 and
                [entry["path"] for entry in output] == expected_paths and
                f"Cannot remove {blocked.parent}: " in result.stderr and
                bool(result.stderr.split(": ", 1)[-1].strip()) and blocked.is_file() and
                (not mixed or not removable.parent.exists()))

    def test_rm_partial_failure(self):
        self.test(self.check_rm_failure(True))

    def test_rm_all_failed(self):
        self.test(self.check_rm_failure(False))

    def test_rm_no_matches(self):
        kept = self.entry("20260101-000000", "- NAME: Keep\n")
        self.test(self.check_output(self.run_mado("rm", "name = missing"), "") and kept.is_file())

    def test_info_reports_counts(self):
        self.entry("20260101-000000", "- STATUS: open\n- TAGS: bug, docs\n- PRIORITY: 7\n")
        self.entry("20260102-000000", "- STATUS: closed\n- TAGS: bug\n- PRIORITY: 7\n")
        result = self.run_mado("info", "-format", "js")
        self.test(result.returncode == 0 and result.stderr == "" and json.loads(result.stdout) == {
            "main_dir": str(self.repo), "entries_count": 2, "statuses_count": 2,
            "tags_count": 2, "priorities_count": 1, "statuses": {"closed": 1, "open": 1},
            "tags": {"bug": 2, "docs": 1}, "priorities": {"7": 2},
        } and self.check_output(self.run_mado("info"),
                                f"Main directory: {self.repo}\nEntries count: 2\n"
                                "Statuses (2):\n  closed: 1\n  open: 1\n"
                                "Tags (2):\n  bug: 2\n  docs: 1\nPriorities (1):\n  7: 2\n"))

    def test_info_empty_repository(self):
        self.repo.mkdir()
        self.test(self.check_output(self.run_mado("info"),
                                    f"Main directory: {self.repo}\nEntries count: 0\n"
                                    "Statuses (0):\nTags (0):\nPriorities (0):\n"))

    def test_info_directory_formats(self):
        self.repo.mkdir()
        result = self.run_mado("info", "-format", "js", "-only-dir")
        self.test(result.returncode == 0 and result.stderr == "" and
                  json.loads(result.stdout) == str(self.repo) and
                  self.check_output(self.run_mado("info", "-only-dir"), str(self.repo) + "\n"))

    def test_info_rejects_path_format(self):
        self.test(self.check_error(self.run_mado("info", "-format", "path"), "Invalid format for info"))


    def test_debug_prints_ast(self):
        result = self.run_mado("debug-ast", "priority = 3 and not all")
        self.test(self.check_output(result,
                                    "Binary: And\n  Comparison: Priority Eq 3\n"
                                    "  Unary: Not\n    All\n"))

    def test_debug_prints_normalized_values(self):
        result = self.run_mado("debug-ast", 'name = "ПРОЕКТ"')
        self.test(self.check_output(result, "Comparison: Name Eq проект\n"))

    def test_debug_partial_preserves_string_case(self):
        result = self.run_mado("debug-ast", 'name = "ПРОЕКТ" and')
        self.test(result.returncode == 1 and
                  result.stdout == "Binary: And\n  Comparison: Name Eq ПРОЕКТ\n" and
                  "query ended" in result.stderr)

    def test_debug_ast_partial_output(self):
        result = self.run_mado("debug-ast", "all and")
        self.test(result.returncode == 1 and
                  result.stdout == "Binary: And\n  All\n" and
                  "query ended" in result.stderr)

    def test_debug_invalid_query(self):
        result = self.run_mado("debug-ast", "nme = )")
        self.test(result.returncode == 1 and
                  result.stdout == "Comparison: Name Eq <missing>\n" and
                  "Expected a string" in result.stderr and
                  "Field 'name' matched from 'nme'" in result.stderr)

    def test_debug_empty_query(self):
        self.test(self.check_error(self.run_mado("debug-ast", ""), "Empty query"))

    def test_debug_argument_errors(self):
        self.test(self.check_error(self.run_mado("debug-ast"), "QUERY is required") and
                  self.check_error(self.run_mado("debug-ast", "all", "all"),
                                   "QUERY must be a single argument") and
                  self.check_error(self.run_mado("debug-ast", "-unknown"), "Usage:"))


def main():
    loader = unittest.TestLoader()
    loader.testMethodPrefix = "test_"
    unittest.main(testLoader=loader)


if __name__ == "__main__":
    main()
