"""The state that functions of this image take as arguments.

The factory image keeps nearly all of its state in the Controller and reaches
it by address. A module of this image that has its state in one file gives
every other function a pointer to what it uses. A test that calls such a
function in both images names the arguments that both take; Machine.call puts
the state in front of them for this image.

Each module of the firmware has a file here, named after its directory. Its
STATE_ARGUMENTS gives, for a function, the symbols of the state that the
function takes first.
"""

from importlib import import_module
from pkgutil import iter_modules

STATE_ARGUMENTS = {}
for module in iter_modules(__path__):
    functions = import_module(f"{__name__}.{module.name}").STATE_ARGUMENTS
    repeated = sorted(STATE_ARGUMENTS.keys() & functions)
    if repeated:
        raise ValueError(f"{module.name} names {', '.join(repeated)} again")
    STATE_ARGUMENTS.update(functions)
