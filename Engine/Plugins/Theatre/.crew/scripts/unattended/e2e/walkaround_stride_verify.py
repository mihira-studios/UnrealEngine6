import importlib, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import walkaround_lib, walkaround_stride_lib
importlib.reload(walkaround_lib)
importlib.reload(walkaround_stride_lib)
walkaround_stride_lib.verify()
