import importlib, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import c15_lib
importlib.reload(c15_lib)
c15_lib.mark_time('r1_start')
