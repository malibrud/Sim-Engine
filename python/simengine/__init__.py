"""Run models made with sim-engine from Python.

    import simengine

    car = simengine.load("Drivetrain.se-sim")        # or an exported DLL
    a = car.run(settings={"whl.radius": 0.33}, inputs={"axle_torque": 300})
    a.time, a["whl.state.omega"], a.units["whl.state.omega"]

    with car.start() as sim:                      # or a step at a time
        while not sim.done:
            sim.inputs["axle_torque"] = 300 - 20 * sim.outputs["ws.slip"]
            sim.step()

A model never changes: every run starts from it as it was loaded, with the
settings, inputs and recording that the call gives.
"""
import os as _os

from ._build import BuildError, build
from ._errors import ContractWarning, ModelError, RunError
from ._model import Channel, Model, Port, Setting
from ._run import LogLine, Run, Simulation, Table
from ._version import __version__

__all__ = ["load", "build", "Model", "Simulation", "Run", "Table", "Setting", "Port", "Channel",
           "LogLine", "ModelError", "BuildError", "RunError", "ContractWarning"]


def load(path, *, roots=(), sec=None):
    """The model in `path`: an exported DLL or shared library, or a .se-sim file.

    A .se-sim is generated and built first, unless that was done before and the
    generated code is still the same. That takes `sec` and a C++ compiler; see
    `build`, which `roots` and `sec` go to.
    """
    path = _os.path.abspath(_os.fspath(path))
    kind = _os.path.splitext(path)[1].lower()
    if kind == ".se-sim":
        return Model(build(path, roots=roots, sec=sec))
    if kind == ".se":
        raise ModelError("%s: load the .se-sim that runs it" % path)
    if kind in (".exe", ".fmu", ".lib", ".a"):
        raise ModelError("%s: load the DLL or shared library, or the .se-sim" % path)
    if not _os.path.isfile(path):
        raise ModelError("there is no file %s" % path)
    return Model(path)
