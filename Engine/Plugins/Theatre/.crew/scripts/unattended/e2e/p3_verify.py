# Doc 101 (P3 convoy) unattended check, phase "verify" (see p3_lib.py).
import importlib, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p3_lib
importlib.reload(p3_lib)
p3_lib.verify()
