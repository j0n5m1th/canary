"""One guarded import of the optional pyntcore dependency, shared by the NT4 scripts.

`import ntcore` is not needed to build or test, only to talk NT4 from the command line, so a
missing install should say how to fix it instead of printing a traceback.
"""

import sys

INSTALL_HINT = "ERROR: pyntcore is not installed. Run: pip install -r scripts/requirements.txt"


def require_ntcore():
    """Return the ntcore module, or exit 1 with the install hint if pyntcore is missing."""
    try:
        import ntcore
    except ImportError:
        print(INSTALL_HINT, file=sys.stderr)
        raise SystemExit(1)
    return ntcore
