# Marks this run as a Play / Record run: e2e_3_check_rows.py then does not start a console bake of the leader.
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import importlib, e2e_lib
importlib.reload(e2e_lib)
from e2e_lib import *  # noqa

st = load()
st["no_console_bake"] = True
save(st)
say("Play / Record run: no console bakes before the batch")
