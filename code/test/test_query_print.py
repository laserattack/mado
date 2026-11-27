import locale
from pathlib import Path
import subprocess
import sys
import unittest


QUERY_TEST = Path(sys.argv.pop(1)).resolve()


class Query_Print_Tests(unittest.TestCase):
    def test(self, condition, *checks):
        self.assertTrue(condition and all(checks))

    def print_query(self, query):
        return subprocess.run(
            [str(QUERY_TEST), "-query", query],
            capture_output=True,
            text=True,
            encoding=locale.getpreferredencoding(False),
            timeout=10,
        )

    def test_comparisons(self):
        operators = (
            (">", "Gt"), ("<", "Lt"), (">=", "Ge"), ("<=", "Le"),
            ("=", "Eq"), ("!=", "Ne"), ("~", "Substr"), ("!~", "Nsubstr"),
            ("~~", "Fuzzy"), ("!~~", "Nfuzzy"), ("^~", "Starts"), ("!^~", "Nstarts"),
            ("$~", "Ends"), ("!$~", "Nends"), ("%~", "Glob"), ("!%~", "Nglob"),
        )
        fields = ("tag", "status", "path", "body", "name", "any")
        checks = []
        for field in fields:
            for spelling, name in operators:
                result = self.print_query(f'{field} {spelling} "текст 🙂"')
                checks.append((result.returncode, result.stdout, result.stderr) ==
                              (0, f"Comparison: {field.capitalize()} {name} текст 🙂\n", ""))
        for field, value in (("priority", "42"), ("time", "2026"),
                             ("deadline", "202601"), ("mtime", "20260101")):
            result = self.print_query(f"{field} = {value}")
            checks.append((result.returncode, result.stdout, result.stderr) ==
                          (0, f"Comparison: {field.capitalize()} Eq {value}\n", ""))
        self.test(all(checks))

    def test_logical_tree(self):
        result = self.print_query(
            "all or untagged xor unstatused and not (unnamed or unprioritized or undeadlined)")
        self.test(result.returncode == 0 and result.stderr == "" and result.stdout ==
                  "Binary: Or\n"
                  "  All\n"
                  "  Binary: Xor\n"
                  "    Untagged\n"
                  "    Binary: And\n"
                  "      Unstatused\n"
                  "      Unary: Not\n"
                  "        Binary: Or\n"
                  "          Binary: Or\n"
                  "            Unnamed\n"
                  "            Unprioritized\n"
                  "          Undeadlined\n")


def main():
    loader = unittest.TestLoader()
    loader.testMethodPrefix = "test_"
    unittest.main(testLoader=loader)


if __name__ == "__main__":
    main()
