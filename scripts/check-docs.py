#!/usr/bin/env python3
"""Run only the documentation-consistency checks, in a few seconds (no build, no compiler).

The same checks run as part of `python scripts/run-tests.py`; this is the fast loop for a docs-only
change and what the pre-commit hook runs. It checks that the docs use the words in CONTEXT.md, that
CONTEXT.md still quotes names the code has, that the ADR index is complete and its cited paths
exist, that dated sentences have not crept into prose, that every relative link resolves, and the structure
rules in docs/README.md (every page in the map, a purpose sentence under each title, prose within
100 columns, no common typos).

    python scripts/check-docs.py
"""

import sys
import unittest
from pathlib import Path

TESTS = Path(__file__).resolve().parents[1] / "tests" / "scripts"
MODULES = (
    "test_glossary_terms",
    "test_glossary_code_names",
    "test_adr_index",
    "test_prose_dates",
    "test_scripts_documented",
    "test_docs_links",
    "test_docs_style",
)


def main():
    sys.path.insert(0, str(TESTS))
    suite = unittest.defaultTestLoader.loadTestsFromNames(MODULES)
    result = unittest.TextTestRunner(verbosity=1).run(suite)
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
