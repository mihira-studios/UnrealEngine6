# Doc 99 H4/H5 unattended check, phase "verify" (see h45_lib.py).
import importlib, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import h45_lib
importlib.reload(h45_lib)
h45_lib.verify()
