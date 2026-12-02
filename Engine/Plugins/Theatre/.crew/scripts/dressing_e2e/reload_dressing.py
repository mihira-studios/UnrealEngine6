"""Reload the dressing proposal module in a running Theatre (picks up a theatre_py fix without a restart).
In place: modules that imported it keep the same module object. Its in-memory proposal store is reset, so Reject
first (or expect the open proposal to be gone) and re-seed."""
import importlib

from theatre_py.python.stagelib import _dressing_proposal

importlib.reload(_dressing_proposal)
print("DRESSING_RELOADED", _dressing_proposal.__file__)
