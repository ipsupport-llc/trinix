"""pyrun.py FILE.ty - run a Tryton program under CPython, the reference
for tests/ty/run.sh: the ternary builtins (tryton.py, loaded by path so
that `python3 -I` works) become builtins, `from tryton import *` finds
the same module, and `import tnn` finds tnn.py (only imported, as in
trinix). Files under /var/db/nn, where trinix has them, are read
(and seen by os.path.exists) from the repository's nn/ (os/install.sh
puts them there), nn/trilm/ or out/trilm/ (the converted language
model)."""
import builtins
import importlib.util
import os
import runpy
import sys

here = os.path.dirname(os.path.abspath(__file__))


def load(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(here, name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


tryton = load("tryton")
for name in tryton.TERNARY:
    setattr(builtins, name, getattr(tryton, name))
load("tnn")
load("term")

NN = "/var/db/nn/"
real_open = builtins.open


real_exists = os.path.exists


def nn_path(file):
    """a path under /var/db/nn as the host has it"""
    if isinstance(file, str) and file.startswith(NN):
        name = file[len(NN):]
        top = os.path.join(here, "..", "..")
        # nn/, then nn/trilm/ and out/trilm/ (the language model, `make trilm`)
        for d in ("nn", "nn/trilm", "out/trilm"):
            file = os.path.join(top, d, name)
            if real_exists(file):
                break
    return file


def nn_open(file, *args, **kw):
    return real_open(nn_path(file), *args, **kw)


builtins.open = nn_open
os.path.exists = lambda p: real_exists(nn_path(p))
sys.argv = sys.argv[1:]
script = os.path.abspath(sys.argv[0])
sys.path.insert(0, os.path.dirname(script))
# the system's Tryton modules (os/share/tryton), as /usr/share/tryton
# has them inside trinix
sys.path.append(os.path.join(here, "..", "..", "os", "share", "tryton"))
runpy.run_path(script, run_name="__main__")
