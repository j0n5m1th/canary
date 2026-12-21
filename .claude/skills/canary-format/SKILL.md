---
name: canary-format
description: Format or check the canary repo's code style (clang-format for C/C++, ruff for Python, LF line endings) with scripts/format.py. Use whenever you have written or edited C/C++/Python or any text file in this repo and are about to commit, when asked to "format", "lint", "fix style/line endings", when a pre-commit or CI format check failed, or when you want to keep a block unformatted. Run it yourself; do not ask the user to.
---

# Formatting in this repo

One entry point decides what is formatted, for you, the pre-commit hook and CI alike:

```bash
python ./scripts/format.py                  # fix every tracked file in place
python ./scripts/format.py path/a.cpp b.py  # only these files (fast; use it after editing a few)
python ./scripts/format.py --check          # change nothing; exit 1 listing what differs (what CI runs)
```

Fixing means: C/C++ through clang-format, Python through ruff format plus ruff's safe lint fixes,
and every text file to LF. Exit status: 0 clean (or formatted); 1 `--check` found work, or the lint
found a problem it cannot fix; 2 a tool is missing. If a tool is missing,
`pip install -r scripts/requirements-dev.txt` (it pins clang-format and ruff; never use another
clang-format version, because the output differs between versions).

## When to run it

- After you edit C/C++/Python, before committing: `python ./scripts/format.py <the files you
  touched>` (or no arguments for everything), the same way you run the tests.
- If the pre-commit hook stops a commit, it has already reformatted the staged files: `git add`
  them again and commit again.
- If CI's format job fails, run `python ./scripts/format.py` and commit the result.
- A lint finding the script cannot fix (unused import or variable, undefined name, syntax error)
  is a real bug: fix the code.

## The rules, so you can write conforming code first

`.clang-format`: 2-space indent, attached braces, 100 columns, pointers bind to the name
(`char *out`), includes are NOT reordered and comments are NOT reflowed. `ruff.toml`: 120 columns.
All text files are LF (`.gitattributes` has `* text=auto eol=lf`); on Windows an editor or a shell
redirect can leave CRLF, and the script rewrites it.

## Keeping a block as written

Wrap it in `// clang-format off` / `// clang-format on` and say why in a comment. Do this rarely: a
file that clang-format cannot make stable fails the CI check every time.

## Do not

- Do not hand-format to match the style; run the tool.
- Do not reformat generated or vendored code. `scripts/format.py` already skips the files in its
  `EXCLUDED` list (`src/img/field26_img.*`, `vendor/fatfs/*`, `site/*`, `tests/data/pages/*`).
- Do not mix a formatting-only change to code you did not otherwise edit with a behavior change in
  one commit (it buries the real diff); commit that separately.
- `scripts/check-behavior-links.py` reads a case's `// BEHAVIOR:` tag from the comment line(s)
  directly above its `static void test_...` function, so keep the tag there when formatting moves
  code.
