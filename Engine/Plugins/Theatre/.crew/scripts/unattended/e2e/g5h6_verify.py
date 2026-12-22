# Doc 100 G5 + doc 99 H6 unattended check, phase "verify" (see g5h6_lib.py).
import importlib, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import g5h6_lib
importlib.reload(g5h6_lib)
g5h6_lib.verify()
