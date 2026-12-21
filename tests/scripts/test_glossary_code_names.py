#!/usr/bin/env python3
"""The code names, topics and paths that CONTEXT.md mentions in backticks still exist.

The glossary is only useful while it matches the code. When a name it quotes is renamed, this test
fails so the entry is updated in the same change. Checked, per backticked token:

* a path (`src/pages/builtin/*.json`, `site/`): a tracked file matches it;
* a topic (`/Canary/Status/`, `/Tunables/<name>`): the text before any `<placeholder>` appears
  somewhere outside CONTEXT.md;
* a behavior ID (`DISP-020`): it appears in docs/internals/behavior.md;
* an identifier that has an underscore, a parenthesis or CamelCase (`may_contact_robot()`,
  `RobotContactLock`): it appears in a tracked file other than CONTEXT.md.

Plain words (`dynamic`, `Info`) are not checked.
"""

import fnmatch
import re
import subprocess
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
TOKEN = re.compile(r"`([^`\n]+)`")
BEHAVIOR_ID = re.compile(r"^[A-Z]+(?:-[A-Z]+)*-\d+$")
IDENTIFIER = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*(?:\(\))?$")
CAMEL = re.compile(r"[a-z][A-Z]")


def git_lines(*args):
    return subprocess.check_output(["git", *args], cwd=REPO_ROOT, text=True).splitlines()


def appears_outside_glossary(text):
    result = subprocess.run(
        ["git", "grep", "-q", "-F", "-e", text, "--", ".", ":!CONTEXT.md", ":!site/node_modules"],
        cwd=REPO_ROOT,
    )
    return result.returncode == 0


def tokens():
    text = (REPO_ROOT / "CONTEXT.md").read_text(encoding="utf-8")
    return sorted(set(TOKEN.findall(text)))


class GlossaryCodeNames(unittest.TestCase):
    def test_quoted_names_still_exist(self):
        tracked = git_lines("ls-files")
        missing = []
        for token in tokens():
            if BEHAVIOR_ID.match(token):
                behavior = (REPO_ROOT / "docs/internals/behavior.md").read_text(encoding="utf-8")
                ok = f"| {token} |" in behavior
            elif token.startswith("/"):
                ok = appears_outside_glossary(token.split("<")[0])
            elif "/" in token or "*" in token:
                if token.endswith("/"):
                    ok = any(path.startswith(token) for path in tracked)
                else:
                    ok = any(fnmatch.fnmatch(path, token) for path in tracked)
            elif token.endswith(":"):
                ok = appears_outside_glossary(token)
            elif IDENTIFIER.match(token) and ("_" in token or "(" in token or CAMEL.search(token)):
                ok = appears_outside_glossary(token.removesuffix("()"))
            else:
                continue  # a plain word, not checked
            if not ok:
                missing.append(token)
        self.assertEqual([], missing, "CONTEXT.md quotes names the repo no longer has")


if __name__ == "__main__":
    unittest.main()
