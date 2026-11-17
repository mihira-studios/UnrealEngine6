"""Run the Maya adapter tests under mayapy:  mayapy.exe run_maya_tests.py"""
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2]))  # parent of the maya_previz_export package

import maya.standalone  # noqa: E402

maya.standalone.initialize(name="python")
try:
    suite = unittest.defaultTestLoader.discover(str(HERE), pattern="test_*.py")
    result = unittest.TextTestRunner(verbosity=2).run(suite)
finally:
    maya.standalone.uninitialize()
sys.exit(0 if result.wasSuccessful() else 1)
