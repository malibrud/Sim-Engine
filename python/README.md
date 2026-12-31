# simengine

Run models made with sim-engine from Python: whole runs that come back as NumPy
arrays, or a step at a time.

```
python -m pip install ./python
```

from the top of the repository. It needs Python 3.9 or later, on Windows or
Linux, and installs NumPy with it. It is not on PyPI.

```python
import simengine

car = simengine.load("Drivetrain.dll")      # exported, or built with `build.ps1 dynamic`
car = simengine.load("Drivetrain.se-sim")      # or the source, built when it has changed

a = car.run(settings={"whl.radius": 0.33}, inputs={"axle_torque": 300})
a.time, a["whl.state.omega"], a.units["whl.state.omega"]
```

## What a model has

`car.settings`, `car.inputs`, `car.outputs` and `car.channels` list it all, with
units, types and the `///` comments. Print one to see a table. A model never
changes: what a run is given goes for that run alone, so the same call gives the
same answer again, unless the model itself reads a clock, a device or a socket.

## A whole run

`car.run()` runs the model as its `.se-sim` says, and writes no files. All of its
arguments may be left out:

| | |
|---|---|
| `settings` | `{path: value}`. A number is in the setting's own unit; text may have another, `"33 (cm)"`. Initial values are settings too |
| `inputs` | `{name: value}`, each one of the three below |
| `detach` | `{path: value}` for settings that follow another one, and in this run don't |
| `duration` | in seconds, or text with a unit |
| `record` | which signals come back: a path, a pattern such as `"whl.**"`, or a list of them; `"**"` is every one. Without it, those that the `.se-sim` records, or the outputs if it records none |
| `every` | steps from one row to the next. Without it, what the `.se-sim` says |
| `settings_file`, `inputs_file` | files, as the program takes with `--settings` and `--inputs`. An `inputs_file` of `""` drops the one that the `.se-sim` names |
| `log_level` | `"trace"`, `"debug"`, `"info"`, `"warn"` or `"error"` |

An input is

- **a value**, for the whole run;
- **a table**, `(times, values)`, by the rules of an inputs file: a `double` is
  interpolated, any other type holds between rows, two rows at one time make a
  step, and the last row ends the run. `simengine.Table(times, values, hold=True)`
  holds a `double` too;
- **a function** of the time in seconds, called at every step.

What comes back is a mapping from path to array, so `dict(a)` and
`pandas.DataFrame(dict(a), index=a.time)` work. A path may be written as in a
`.se-sim`, without `state` or `out`: `a["whl.omega"]`. `a.reason` says how the run
ended and `a.log` has what the model logged. Every number is a `float64`; a
finite type is the number of its value.

## How a run ends

- `sim.stop` is a normal end. `a.reason` is `"stopped"`, and `a.error` the message.
- A run that fails raises `RunError`: `sim.abort`, a failed `sim.require`, a value
  that can't be used. Its `run` has everything up to there. With `check=False` it
  is returned like any other, and `a.ok` is False.
- A `sim.check` that fails lets the run go on. Python gives a `ContractWarning` at
  the end, and `a.broken` has the lines.

## A step at a time

For a controller in Python, or anything else that depends on the model:

```python
with car.start(settings={"whl.radius": 0.33}) as sim:
    while not sim.done:
        sim.inputs["axle_torque"] = 300 - 10 * sim.time
        sim.step()                          # or sim.step(10)
    a = sim.recorded                        # what run() would have returned
```

`start` takes the arguments of `run`. An input that is set stays until it is set
again. `sim.outputs["ws.speed"]`, and `sim["whl.state.omega"]` for any other
signal, are as they are at `sim.time` with the inputs as they are now, also before
the first step.

## Many runs

Runs share nothing, so several can be open at once, in threads as well. A model
can be sent to other processes, which is what makes a large sweep faster:

```python
from multiprocessing import Pool

def top_speed(radius):
    return car.run(settings={"whl.radius": radius})["whl.omega"].max()

if __name__ == "__main__":
    with Pool() as pool:
        speeds = pool.map(top_speed, [0.30, 0.31, 0.32, 0.33])
```

## Loading a .se-sim

That takes `sec`, the sim-engine compiler, and a C++ compiler. `sec` is looked for
where `sec=` says, in the variable `SIMENGINE_SEC`, on `PATH`, and in this
repository's `build` folder when the package is used from there. On Windows, Visual
Studio is found by itself; on Linux it is `CXX`, or else `c++`, `g++` or `clang++`.

The first load builds, which takes some seconds. Later ones only check that the
generated code, and the headers and libraries it names, are still the same. Each version is a file of its own, so an edited
model can be loaded again without restarting Python. They are in
`%LOCALAPPDATA%\simengine\cache` or `~/.cache/simengine`, or where `SIMENGINE_CACHE`
says, and one that is not used for a month is deleted.

`roots=` names more folders to look for nodes in, as `sec -I` does.

An exported DLL needs none of this. On Windows, one that Python has loaded can't be
replaced until Python ends.

## The log

The model's log lines go to Python's `logging`, to the logger `simengine`. Python
shows warnings and errors unless told otherwise; `logging.basicConfig(level="INFO")`
shows the rest.
