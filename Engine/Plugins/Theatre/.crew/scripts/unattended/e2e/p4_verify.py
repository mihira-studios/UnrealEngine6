# Doc 102 P4 unattended check, phase "verify" (see p4_lib.py).
import importlib, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p4_lib
importlib.reload(p4_lib)
p4_lib.verify()
