#!/usr/bin/env python3
"""Build libprism.so and copy it with prismflow.py into site-packages (of the venv, or of the user)."""
import os
import shutil
import site
import sys
import sysconfig

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, here)
import prismflow  # noqa: E402  (builds libprism.so next to this file)

if len(sys.argv) > 1:
    target = sys.argv[1]
elif sys.prefix != sys.base_prefix:
    target = sysconfig.get_paths()["purelib"]
else:
    target = site.getusersitepackages()
os.makedirs(target, exist_ok=True)
for name in ("prismflow.py", "libprism.so"):
    shutil.copy(os.path.join(here, name), os.path.join(target, name))
print("installed into", target)
