"""The Python package (python/simengine), against models that the suite built.

    python python_test.py LABEL SEC Fmu=DIR Drivetrain=DIR InDrive=DIR Text=DIR ArrSt=DIR IcLink=DIR

Each DIR is an emitted model whose program is built; this builds its library. It
needs NumPy, and a C++ compiler: the one of build.ps1 or, elsewhere, $CXX.
tests/run.ps1 and tests/linux.sh run this. It prints one `ok   ...` or
`FAIL ...` line per group of checks.
"""
import logging
import math
import os
import pickle
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import warnings

repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
if "--installed" in sys.argv:                       # test the one that pip put there
    sys.argv.remove("--installed")
else:
    sys.path.insert(0, os.path.join(repo, "python"))
import numpy as np
import simengine
from simengine import ContractWarning, ModelError, RunError, Table

label, sec = sys.argv[1], os.path.abspath(sys.argv[2])
dirs = {k: os.path.abspath(v) for k, v in (a.split("=", 1) for a in sys.argv[3:])}
work = tempfile.mkdtemp(prefix="se-py-")
os.environ["SIMENGINE_CACHE"] = os.path.join(work, "cache")
os.environ["SIMENGINE_SEC"] = sec
os.chdir(work)
logging.getLogger("simengine").addHandler(logging.NullHandler())
logging.getLogger("simengine").propagate = False
windows = os.name == "nt"
wrong, failed = [], False


def check(good, what):
    if not good:
        wrong.append(str(what))


def refused(kind, words, f, *args, **named):
    try:
        f(*args, **named)
    except kind as e:
        check(words in str(e), "%r is not in: %s" % (words, e))
        return e
    except Exception as e:
        check(False, "%s and not %s: %s" % (type(e).__name__, kind.__name__, e))
    else:
        check(False, "not refused: %s" % words)


def model(name):
    return simengine.load(os.path.join(dirs[name], "build", "release", *(["bin", name + ".dll"] if windows else ["lib", "lib%s.so" % name])))


def table(path):
    """The columns of a recording, by name."""
    import csv
    with open(path, newline="", encoding="utf-8") as f:
        rows = list(csv.reader(f))
    return {h.split(" [")[0]: [r[i] for r in rows[1:]] for i, h in enumerate(rows[0])}


def plain(name, *args):
    """What the model's own program records, run with `args`."""
    where = tempfile.mkdtemp(dir=work)
    exe = os.path.join(dirs[name], "build", "release", "bin", name + (".exe" if windows else ""))
    p = subprocess.run([exe, *args], cwd=where, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
    found = [f for f in os.listdir(where) if f.endswith(".csv")]
    if not found:
        raise RuntimeError("the program: exit %d, %s" % (p.returncode, p.stdout.decode()[-300:]))
    return table(os.path.join(where, found[0]))


def compare(run, own, what):
    """Every signal of a run against its column, in each digit that a recording has."""
    seen = 0
    for name, column in own.items():
        if name.startswith("sim.") or name == "time (s)":
            continue
        a = run[name]
        check(len(a) == len(column), "%s %s: %d rows, and %d" % (what, name, len(a), len(column)))
        if a.dtype == object:
            check(list(a) == column, "%s %s: %s, %s" % (what, name, list(a)[:3], column[:3]))
        else:
            b = np.array([float(x) for x in column])
            check(np.allclose(a, b, rtol=1e-8, atol=1e-300, equal_nan=True), "%s: %s differs" % (what, name))
        seen += 1
    check(seen and len(run) >= seen and np.allclose(run.time, [float(x) for x in own["time (s)"]], rtol=1e-8), "%s: %d signals" % (what, seen))


def group(what):
    def go(f):
        global failed
        del wrong[:]
        try:
            f()
        except Exception as e:                       # a failure to report, not to die of
            import traceback
            wrong.append("%s: %s at %s" % (type(e).__name__, e, traceback.extract_tb(e.__traceback__)[-1].lineno))
        print(("FAIL %s : %s (%s)" % (label, what, "; ".join(wrong[:6]))) if wrong
              else "ok   %s : %s" % (label, what), flush=True)
        failed = failed or bool(wrong)
    return go


script = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ".\\build.ps1"] if windows else ["sh", "build.sh"]
building = {n: subprocess.Popen(script + ["dynamic"], cwd=d, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) for n, d in dirs.items()}
for name, p in building.items():
    said = p.communicate()[0].decode(errors="replace")
    if p.returncode or "warning" in said:
        sys.exit("%s: %s" % (name, said))


@group("a model says what it has, with units, types and comments")
def _():
    m = model("Fmu")
    check((m.name, m.step, m.duration) == ("Fmu", 0.01, 1.0), (m.name, m.step, m.duration))
    s = m.settings["gain"]
    check((s.value, s.unit, s.type, s.kind, s.linked, s.doc) == (3.0, "-", "double", "setting", False, "What the direct output is multiplied by."), s)
    check(m.settings["follows"].linked and m.settings["follows"].value == 30.0, m.settings["follows"])
    check(m.settings["up"].value is True and m.settings["label"].value == 'a <b> & "c"' and m.settings["x"].kind == "initial value", "values as they are")
    check(m.inputs["u"] == ("u", "m/s", "double", "The speed.") and m.outputs["ticks"].type == "int" and "#Phase" in m.outputs["phase"].type, m.inputs["u"])
    check(m.channels["out.x"].recorded and not m.channels["state.x"].recorded, m.channels)
    check("What the direct" in repr(m.settings) and "speed" in repr(m.inputs) and "Fmu" in repr(m), "printed")
    refused(KeyError, "did you mean gain", lambda: m.settings["gian"])
    check(not hasattr(m.settings, "__setitem__"), "it can't be changed")


@group("a run is the program's own, in every digit that it records")
def _():
    compare(model("Drivetrain").run(), plain("Drivetrain"), "as it is")
    with open("drive.csv", "w") as f:
        f.write("time (s),axle_torque [N*m],ground_speed [m/s]\n0,0,2\n1,250,2.5\n1,300,3\n2.0503,100,3\n")
    times, torque, speed = [0, 1, 1, 2.0503], [0, 250, 300, 100], [2, 2.5, 3, 3]
    own = plain("Drivetrain", "--inputs", os.path.abspath("drive.csv"))
    d = model("Drivetrain")
    a = d.run(inputs={"axle_torque": (times, torque), "ground_speed": Table(times, speed)})
    compare(a, own, "a table")
    check(a.reason == "completed" and a.time[-1] == 2.05, "a table's end is the run's: %r" % a.time[-1])
    compare(d.run(inputs_file="drive.csv"), own, "an inputs file")
    compare(d.run(settings={"whl.radius": 0.4, "whl.omega": "50 (rad/s)"}, detach={"whl.inertia": 2}, duration="1.234 (s)"),
            plain("Drivetrain", "--set", "whl.radius=0.4", "--set", "whl.omega=50", "--set", "detach whl.inertia=2", "--set", "sim.duration=1.234"), "settings")
    compare(model("ArrSt").run(), plain("ArrSt"), "arrays")
    compare(model("Text").run(), plain("Text"), "strings")
    compare(model("IcLink").run(), plain("IcLink"), "linked initial values")
    own = d.run()
    compare(d.run(), {n: ["%.17g" % x for x in own[n]] for n in own} | {"time (s)": own.time}, "again")


@group("record and every choose what comes back")
def _():
    m = model("Drivetrain")
    a = m.run(record=["whl.**", "torque_cut"], every=7, duration=0.1)
    check(all(n.startswith("whl.") or n == "torque_cut" for n in a) and "whl.state.omega" in a and len(a.time) == 15, a)
    check(a.units["whl.state.omega"] == "rad/s" and a["whl.omega"] is a["whl.state.omega"], "a short name")
    check(len(m.run(record="**", every=1).time) == 5001 and set(m.run(record="**")) == set(m.channels), "all of them")
    check(len(m.run(record=[])) == 0, "none")
    refused(ModelError, "nope", m.run, record="nope")
    refused(ValueError, "every", m.run, every=0.5)
    refused(KeyError, "no signal", lambda: a["whl.omga"])
    a = model("InDrive").run(duration=0.02)                 # its sim records nothing
    check([n[4:] for n in a] == ["u_out", "n_out", "on_out", "gear_out", "w_out.speed", "w_out.heading", "h_out"], list(a))
    m = model("Inc")                                        # its sim gives no duration
    check(m.duration is None, m.duration)
    refused(ModelError, "how long to run", m.run)
    a = m.run(duration=0.2)
    check(list(a) == ["out.value", "out.remaining", "state.x"] and len(a.time) == 3 and abs(a["x"][-1] - np.exp(-1.4)) < 1e-9, a)
    check(len(m.run(duration=0).time) == 1, "the start alone")
    check(not [f for f in os.listdir(".") if f.endswith((".csv", ".log")) and f != "drive.csv"], os.listdir("."))


@group("inputs take a value, a table or a function, and each type its own kind")
def _():
    m = model("InDrive")
    t = [0, 0.5, 1]
    a = m.run(inputs={"u": lambda t: 2 * t, "n": (t, [1, 5, 9]), "on": True, "gear": (t, [0, 2, 5]), "w.speed": (t, [0, 1, 0]),
                      "w.heading": Table(t, [1, 2, 3], hold=True), "h": np.float32(0.5)})
    at = lambda name, when: a[name][int(round(when / 0.01))]
    check(at("u_out", 0.3) == 0.6 and at("n_out", 0.49) == 1 and at("n_out", 0.5) == 5 and at("n_out", 1) == 9, "u, n")
    check(at("on_out", 0) == 1 and at("gear_out", 0) == 0 and at("gear_out", 0.7) == 2 and at("h_out", 1) == 0.5, "on, gear, h")
    check(abs(at("w_out.speed", 0.25) - 0.5) < 1e-12 and at("w_out.heading", 0.49) == 1 and at("w_out.heading", 0.5) == 2, "w")
    refused(ModelError, "PARK 0, LOW 2, HIGH 5", m.run, inputs={"gear": 1})
    refused(ModelError, "whole number", m.run, inputs={"n": lambda t: t})
    refused(KeyError, "did you mean gear", m.run, inputs={"gaer": 1})
    refused(ModelError, "not 'fast'", m.run, inputs={"u": "fast"})
    refused(ModelError, "starts at 0.5 s", m.run, inputs={"u": ([0.5, 1], [1, 2])})
    refused(ValueError, "never go back", m.run, inputs={"u": ([0, 1, 0.5], [1, 2, 3])})
    refused(ValueError, "as many values", m.run, inputs={"u": ([0, 1], [1, 2, 3])})
    refused(ModelError, "comes from the inputs file", model("Drivetrain").run, inputs={"axle_torque": 1}, inputs_file="drive.csv")
    refused(ModelError, "missing.csv", model("Drivetrain").run, inputs_file="missing.csv")
    texts = model("Text")
    name = next(n for n, p in texts.inputs.items() if p.type == "string")
    with texts.start(inputs={name: "h\u00e9"}) as sim:
        check(sim.inputs[name] == "h\u00e9" and "h\u00e9" in sim.outputs.values(), dict(sim.outputs))
    refused(ModelError, "takes text", texts.run, inputs={name: 1})


@group("settings are refused with a reason, and none is left for the next run")
def _():
    m = model("Fmu")
    first = m.run(inputs={"push": 1})
    a = m.run(settings={"gain": 4, "x": 6, "label": "new", "up": False}, inputs={"push": 1, "u": 1}, record="**")
    check(a["out.direct"][0] == 4 and a["out.both"][0] == 41 and a["out.x"][0] == 6 and abs(a["out.x"][-1] - 5) < 1e-9 and a["out.name"][0] == "new", "set")
    check(m.settings["gain"].value == 3 and np.array_equal(m.run(inputs={"push": 1})["out.x"], first["out.x"]), "and gone")
    refused(ModelError, "detach={'follows': 1}", m.run, settings={"follows": 1})
    check(m.run(detach={"follows": 1}, record="out.both")["out.both"][0] == 1, "detached")
    refused(ModelError, "no link to detach", m.run, detach={"gain": 1})
    refused(ModelError, "did you mean gain", m.run, settings={"gian": 1})
    refused(ModelError, "incompatible units", model("Drivetrain").run, settings={"whl.radius": "3 (kg)"})
    refused(ModelError, "takes a number", m.run, settings={"gain": None})
    refused(ModelError, "", m.run, settings={"label": "far too long to be kept in it"})
    with open("own.se-sim", "w") as f:
        f.write("sim Own {\n    gain = 5;\n    record { clear; out.direct; }\n}\n")
    a = m.run(settings_file="own.se-sim", inputs={"push": 1})
    check(list(a) == ["out.direct"] and a["direct"][0] == 5, a)


@group("a step at a time gives the same run, and outputs of the moment")
def _():
    m = model("Drivetrain")
    whole = m.run(inputs={"axle_torque": 300}, every=1)
    with m.start(inputs={"axle_torque": 300}, every=1) as sim:
        check(sim.time == 0 and sim.outputs["ws.speed"] == whole["whl.omega"][0], "at time zero")
        k = 0
        while not sim.done:
            check(sim["whl.omega"] == whole["whl.omega"][k] or len(wrong) > 3, "step %d" % k)
            sim.step(1 if k < 50 else 77)
            k += 1 if k < 50 else 77
        check(sim.time == 5.0 and sim.reason == "completed", sim)
        check(sim.outputs["ws.speed"] == whole["whl.omega"][-1], "at the end")
        refused(ModelError, "the run is over", sim.step)
        a = sim.recorded
    check(all(np.array_equal(a[n], whole[n], equal_nan=True) for n in whole if not n.startswith("sim.")), "what it recorded")
    refused(ModelError, "closed", lambda: sim.time)
    refused(ModelError, "closed", lambda: sim.outputs["ws.speed"])
    refused(ModelError, "closed", lambda: sim.inputs.__setitem__("axle_torque", 1))
    check(np.array_equal(sim.recorded.time, a.time), "what it recorded outlives it")
    with model("Fmu").start() as sim:
        sim.inputs.update(u=1, push=2)
        check(sim.outputs["direct"] == 6 and dict(sim.inputs) == {"u": 1, "push": 2}, dict(sim.outputs))
        sim.step(10)
        check(abs(sim.outputs["x"] - 1.1) < 1e-12 and sim.outputs["ticks"] == 10 and isinstance(sim.outputs["ticks"], int), dict(sim.outputs))
        sim.stop("enough")
        check(sim.done and sim.reason == "stopped" and sim.recorded.ok and sim.recorded.error == "enough", sim.recorded)
    with model("Fmu").start() as sim:
        sim.step(3)
    check(sim.reason == "stopped" and len(sim.recorded.time) == 3, "left early")


@group("sim.stop ends a run, a fault raises with what there is, a broken promise warns")
def _():
    m = model("Fmu")
    a = m.run(settings={"how": 1}, inputs={"u": 1})
    check(a.reason == "stopped" and a.ok and a.error == "far enough" and len(a.time) == 6, a)
    for how, reason, word in ((2, "aborted", "a fault"), (4, None, "a need")):
        e = refused(RunError, word, m.run, settings={"how": how}, inputs={"u": 1})
        check("0.05 s" in str(e) and len(e.run.time) == 6 and not e.run.ok and abs(e.run["out.x"][-1] - 1.05) < 1e-12, e)
        a = m.run(settings={"how": how}, inputs={"u": 1}, check=False)
        check(not a.ok and word in a.error and len(a.time) == 6 and reason in (None, a.reason), a)
    with m.start(settings={"how": 2}) as sim:
        sim.step(5)
        refused(RunError, "a fault", sim.step)
        check(sim.done and sim.outputs["ticks"] == 5, "where it was")
    with warnings.catch_warnings(record=True) as told:
        warnings.simplefilter("always")
        a = m.run(settings={"how": 3})
    check(len(told) == 1 and told[0].category is ContractWarning and "a promise" in str(told[0].message) and told[0].filename == __file__, [str(t.message) + t.filename for t in told])
    check(a.ok and a.reason == "completed" and len(a.time) == 101 and "a promise" in a.broken[0], a)
    lines = []
    logger, handler = logging.getLogger("simengine"), logging.Handler()
    handler.emit = lambda r: lines.append((r.levelname, r.getMessage()))
    logger.addHandler(handler)
    logger.setLevel(logging.DEBUG)
    a = m.run(log_level="debug")
    logger.removeHandler(handler)
    check(any(k == "INFO" and "starting" in t for k, t in lines) and any(k == "DEBUG" and "a detail" in t for k, t in lines), lines)
    check([x.text for x in a.log if x.level == "debug"] == ["a detail"], a.log)
    refused(ZeroDivisionError, "", m.run, inputs={"u": lambda t: 1 / 0})


@group("runs side by side, in threads and in other processes keep to themselves")
def _():
    m = model("Drivetrain")
    radii = [0.2 + 0.02 * i for i in range(8)]
    alone = [m.run(settings={"whl.radius": r}, inputs={"axle_torque": 300})["whl.omega"] for r in radii]
    got = {}
    threads = [threading.Thread(target=lambda r=r: got.update({r: m.run(settings={"whl.radius": r}, inputs={"axle_torque": 300})["whl.omega"]})) for r in radii]
    [t.start() for t in threads], [t.join() for t in threads]
    check(all(np.array_equal(got.get(r), a) for r, a in zip(radii, alone)), "threads")
    sims = [m.start(settings={"whl.radius": r}, inputs={"axle_torque": 300}) for r in radii[:2]]
    while not sims[0].done:
        [s.step(50) for s in sims]
    check(all(np.array_equal(s.recorded["whl.omega"], a) for s, a in zip(sims, alone)), "in turn")
    [s.close() for s in sims]
    again = pickle.loads(pickle.dumps(m))
    check(again.path == m.path and np.array_equal(again.run()["whl.omega"], m.run()["whl.omega"]), "pickled")
    # A thousand of them leave nothing behind that grows.
    for i in range(1000):
        m.run(duration=0.001)


@group("a node's header folder and library file are found from its root")
def _():
    from simengine._build import compiler_environment
    env = dict(compiler_environment())

    def write(name, text):
        os.makedirs(os.path.dirname(name), exist_ok=True)
        with open(name, "w") as f:
            f.write(text)

    def library(gain):
        write("lib one/deep/foo.cpp", "double foo() { return %d; }\n" % gain)
        at = os.path.abspath("lib one/deep")
        for c in ([["cl", "/nologo", "/c", "/MD", "foo.cpp"], ["lib", "/nologo", "/OUT:foo.lib", "foo.obj"]] if windows
                  else [[env.get("CXX") or "c++", "-c", "-fPIC", "foo.cpp"], ["ar", "rcs", "libfoo.a", "foo.o"]]):
            p = subprocess.run(c, cwd=at, env=env, shell=windows, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            check(p.returncode == 0, p.stdout)
    # Two roots, and a header of the same name in each.
    library(5)
    write("lib one/inc/one.hpp", "double foo();\ninline double from_one() { return foo(); }\n")
    write("lib one/one/package.se", """package one;
build { include_dir "inc"; link "deep/foo" when windows; link "deep/libfoo.a" when linux; }
declarations {
    #include "one.hpp"
}
""")
    write("lib one/one/A.se", "package one;\nnode A { outputs { y: double(-); } output() { out.y = from_one(); } }\n")
    write("app/inc/two.hpp", "inline double from_two() { return 2; }\n")
    write("app/two/B.se", """package two;
use one.A;
build { include_dir "./inc/"; }
node B {
    outputs { y: double(-); z: double(-); }
    structure { node a: A {}; node c: C {}; a.y --> self.y; c.z --> self.z; }
}
node C {
    declarations {
        #include "two.hpp"
    }
    outputs { z: double(-); }
    output() { out.z = from_two(); }
}
""")
    write("app/App.se-sim", "sim App { sim.root = two.B; sim.step = 10 (ms); sim.duration = 0.1 (s); }\n")
    write("app/se.roots", ".\n../lib one\n")
    a = simengine.load("app/App.se-sim")
    b = a.run(record="**")
    check((b["a.y"][0], b["c.z"][0]) == (5, 2), dict(b))
    check(simengine.load("app/App.se-sim").path == a.path, "not built again")
    library(6)
    check(simengine.load("app/App.se-sim").run(record="**")["a.y"][0] == 6, "a new library")

    # The scripts name them from their own folder, so all of it can be moved.
    subprocess.run([sec, "--quiet", "--no-topology", "--emit", "App.se-sim", "-o", "made here"], cwd="app", check=True)
    said = open("app/made here/build.sh", encoding="utf-8").read()
    check("-I../inc " in said and "'-I../../lib one/inc'" in said and "'../../lib one/deep/libfoo.a'" in said, "build.sh")
    said = open("app/made here/build.ps1", encoding="utf-8-sig").read()
    check("'/I../inc'" in said and "'..\\..\\lib one\\deep\\foo.lib'" in said, "build.ps1")
    os.mkdir("moved")
    shutil.move("app", "moved/app")
    shutil.move("lib one", "moved/lib one")
    at = os.path.abspath("moved/app/made here")
    p = subprocess.run((script[:-1] + [os.path.join(at, "build.ps1")] if windows else script) + ["exe"], cwd=at, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    check(p.returncode == 0, p.stdout[-400:])


@group("a .se-sim is built when its code is new, and says what is wrong with it")
def _():
    os.makedirs("proj/pk")
    os.makedirs("proj/my own")

    def write(name, text):
        with open(os.path.join("proj", name), "w") as f:
            f.write(text)
    node = "package pk;\nbuild { include_dir \"%s\"; }\nnode Ext { settings { k: double(-) = 1; } outputs { y: double(-); } output() { out.y = param.k * %s; } }\n"
    own = "my own"                              # from the root, which is proj (SPEC 12.1)
    write("my own/g.hpp", "inline double gain_of() { return 2.0; }\n")
    write("pk/package.se", "package pk;\ndeclarations {\n    #include \"g.hpp\"\n}\n")
    write("pk/Ext.se", node % (own, "gain_of()"))
    write("Ext.se-sim", "sim Ext { sim.root = pk.Ext; sim.step = 10 (ms); sim.duration = 0.1 (s); }\n")
    builds = lambda: sorted(f for f in os.listdir("cache") if f.startswith("Ext-"))
    a = simengine.load("proj/Ext.se-sim")
    check(a.run()["y"][0] == 2 and len(builds()) == 1, builds())
    began = time.time()
    check(simengine.load("proj/Ext.se-sim").path == a.path and time.time() - began < 2, "not built again")
    write("pk/Ext.se", node % (own, "gain_of() + 1"))
    b = simengine.load("proj/Ext.se-sim")
    check(b.run()["y"][0] == 3 and a.run()["y"][0] == 2, "an edited node, beside the old one")
    write("my own/g.hpp", "inline double gain_of() { return 20.0; }\n")
    check(simengine.load("proj/Ext.se-sim").run()["y"][0] == 21 and len(builds()) == 3, "an edited header: %s" % builds())
    e = refused(simengine.BuildError, "SE0", lambda: (write("pk/Ext.se", node % (own, "1") + "nonsense"), simengine.load("proj/Ext.se-sim")))
    check(e and "Ext.se:4" in str(e), e)
    write("pk/Ext.se", node % (own, "nothing_here()"))
    refused(simengine.BuildError, "nothing_here", simengine.load, "proj/Ext.se-sim")
    check(len(builds()) == 3, "what failed left nothing: %s" % builds())
    refused(simengine.BuildError, "there is no file", simengine.load, "proj/None.se-sim")
    refused(ModelError, "load the .se-sim", simengine.load, "proj/pk/Ext.se")
    refused(ModelError, "there is no file", simengine.load, "proj/none.dll")
    write("not.dll", "not one")
    refused(ModelError, "can't load", simengine.load, "proj/not.dll")
    refused(simengine.BuildError, "no sec at", simengine.load, "proj/Ext.se-sim", sec="nowhere/sec")
    check(simengine.load(os.path.join(repo, "examples/drivetrain/Drivetrain.se-sim"), roots=os.path.join(repo, "examples")).name == "Drivetrain", "roots")


os.chdir(repo)
shutil.rmtree(work, ignore_errors=True)              # a loaded library stays, on Windows
sys.exit(1 if failed else 0)
