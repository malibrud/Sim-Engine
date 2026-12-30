"""The FMU (SPECIFICATION.md section 14.5), run by a host that is not ours.

    python fmu_test.py LABEL Fmu=DIR Drivetrain=DIR InDrive=DIR Text=DIR ArrSt=DIR

Each DIR is an emitted model whose program is built; this builds its .fmu, with
the compiler of build.ps1 or, elsewhere, of $CXX. The host is FMPy, so
tests/run.ps1 and tests/linux.sh run this only where there is one.
It prints one `ok   ...` or `FAIL ...` line per group of checks.
"""
import csv
import math
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

import fmpy
from fmpy.fmi1 import FMICallException
from fmpy.fmi2 import FMU2Slave
from fmpy.validation import validate_fmu

label = sys.argv[1]
dirs = {k: os.path.abspath(v) for k, v in (a.split("=", 1) for a in sys.argv[2:])}
work = tempfile.mkdtemp(prefix="se-fmu-")
wrong = []
failed = False
out = os.path.join("build", "release", "bin")
OK, WARNING, DISCARD, ERROR = 0, 1, 2, 3


def check(good, what):
    if not good:
        wrong.append(what)


def fmu(name):
    return os.path.join(dirs[name], out, name + ".fmu")


def build(names):
    """Every name's build script, all at once; what each said."""
    script = (["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "build.ps1"] if os.name == "nt"
              else ["sh", "build.sh"])
    if os.name == "nt":
        script[-1] = ".\\build.ps1"
    run = {n: subprocess.Popen(script + ["fmu"], cwd=dirs[n], stdout=subprocess.PIPE, stderr=subprocess.STDOUT) for n in names}
    said = {n: p.communicate()[0].decode(errors="replace") for n, p in run.items()}
    for n in names:
        check(run[n].returncode == 0 and "warning" not in said[n], "%s: exit %d, %s" % (n, run[n].returncode, said[n][-400:]))
    return said


unpacked = {}


class Host:
    """One instance, whose variables go by name and whose calls answer with their status."""

    def __init__(self, name, logging=False, start=0.0):
        if name not in unpacked:
            unpacked[name] = fmpy.extract(fmu(name)), fmpy.read_model_description(fmu(name))
        folder, self.md = unpacked[name]
        self.var = {v.name: v for v in self.md.modelVariables}
        self.said = []

        def logger(environment, instance, status, category, message):
            self.said.append((status, category.decode(), message.decode()))

        import ctypes
        from fmpy.fmi2 import (fmi2CallbackFunctions, fmi2CallbackLoggerTYPE,
                               fmi2CallbackAllocateMemoryTYPE, fmi2CallbackFreeMemoryTYPE)
        libc = ctypes.cdll.msvcrt if os.name == "nt" else ctypes.CDLL(None)
        libc.calloc.restype = ctypes.c_void_p
        self.keep = fmi2CallbackFunctions()
        # Of the logger's `...` there is one string, and this is how ctypes takes one.
        kind = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int,
                                ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p)
        self.logger = kind(lambda e, i, s, c, m, a: logger(e, i, s, c, a if m == b"%s" else m))
        self.keep.logger = ctypes.cast(self.logger, fmi2CallbackLoggerTYPE)
        self.keep.allocateMemory = ctypes.cast(libc.calloc, fmi2CallbackAllocateMemoryTYPE)
        self.keep.freeMemory = ctypes.cast(libc.free, fmi2CallbackFreeMemoryTYPE)
        self.f = FMU2Slave(guid=self.md.guid, unzipDirectory=folder,
                           modelIdentifier=self.md.coSimulation.modelIdentifier, instanceName="it")
        self.f.instantiate(callbacks=self.keep, loggingOn=logging)
        self.start = start

    def call(self, f, *args):
        try:
            f(*args)
        except FMICallException as e:
            return e.status
        return OK

    def begin(self, **values):
        self.f.setupExperiment(startTime=self.start)
        for k, v in values.items():
            self[k] = v
        self.f.enterInitializationMode()
        self.f.exitInitializationMode()
        return self

    def pair(self, name):
        v = self.var[name]
        kind = {"Enumeration": "Integer"}.get(v.type, v.type)
        return [v.valueReference], getattr(self.f, "get" + kind), getattr(self.f, "set" + kind)

    def __getitem__(self, name):
        vr, get, _ = self.pair(name)
        v = get(vr)[0]
        return v.decode() if isinstance(v, bytes) else v

    def __setitem__(self, name, value):
        vr, _, put = self.pair(name)
        put(vr, [value])

    def put(self, name, value):
        vr, _, put = self.pair(name)
        return self.call(put, vr, [value])

    def step(self, at, h):
        return self.call(self.f.doStep, at, h)

    def end(self):
        s = self.call(self.f.terminate)
        self.f.freeInstance()
        return s


def table(path):
    with open(path, newline="") as f:
        rows = list(csv.reader(f))
    return [h.split(" [")[0] for h in rows[0]], [[float(x) for x in r] for r in rows[1:]]


def plain(name, *args):
    """What the model's own program records, run with `args`."""
    where = tempfile.mkdtemp(dir=work)
    exe = os.path.join(dirs[name], out, name + (".exe" if os.name == "nt" else ""))
    p = subprocess.run([exe, *args], cwd=where, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
    found = [f for f in os.listdir(where) if f.endswith(".csv") and not f.startswith("in")]
    if p.returncode or not found:
        raise RuntimeError("the program: exit %d, %s" % (p.returncode, p.stdout.decode()[-300:]))
    return table(os.path.join(where, found[0]))


def group(what):
    def run(f):
        global failed
        del wrong[:]
        try:
            f()
        except Exception as e:                       # a failure to report, not to die of
            wrong.append("%s: %s" % (type(e).__name__, e))
        print(("FAIL %s : %s (%s)" % (label, what, "; ".join(wrong[:6]))) if wrong
              else "ok   %s : %s" % (label, what), flush=True)
        failed = failed or bool(wrong)
    return run


here = "win64" if os.name == "nt" else "linux64"


@group("build makes one file that needs nothing beside it")
def _():
    for name in dirs:
        if os.path.exists(fmu(name)):
            os.remove(fmu(name))
    build(dirs)
    for name in dirs:
        with zipfile.ZipFile(fmu(name)) as z:
            library = "binaries/%s/%s.%s" % (here, name, "dll" if os.name == "nt" else "so")
            check(sorted(z.namelist()) == [library, "modelDescription.xml"], z.namelist())
            z.extract(library, os.path.join(work, name))
        library = os.path.join(work, name, library)
        if os.name == "nt":
            text = subprocess.run(["dumpbin", "/nologo", "/dependents", "/exports", library], stdout=subprocess.PIPE).stdout.decode()
            needs = {w.lower() for w in text.split() if w.lower().endswith(".dll")
                     and os.path.basename(w).lower() != name.lower() + ".dll"}
            gives = {line.split()[3] for line in text.splitlines() if len(line.split()) >= 4 and line.split()[0].isdigit() and line.split()[1].isalnum() and len(line.split()[2]) == 8}
            check(needs == {"kernel32.dll"}, "%s needs %s" % (name, needs))
        else:
            text = subprocess.run(["nm", "-D", "--defined-only", library], stdout=subprocess.PIPE).stdout.decode()
            gives = {line.split()[-1] for line in text.splitlines()}
            text = subprocess.run(["ldd", library], stdout=subprocess.PIPE).stdout.decode()
            check("stdc++" not in text and "libgcc" not in text, "%s needs %s" % (name, text))
        check(len(gives) > 30 and all(g.startswith("fmi2") for g in gives), "%s gives %s" % (name, sorted(gives)[:5]))


@group("every description is valid FMI 2.0, and says which inputs reach which outputs")
def _():
    for name in dirs:
        problems = validate_fmu(fmu(name))
        check(not problems, "%s: %s" % (name, problems[:2]))
        check(here in fmpy.supported_platforms(fmu(name)), name + ": the platform")
    md = fmpy.read_model_description(fmu("Fmu"))
    var = {v.name: v for v in md.modelVariables}
    reach = {u.variable.name: [d.name for d in u.dependencies] for u in md.outputs}
    check(reach == {"x": [], "direct": ["push"], "both": ["push"], "ticks": [], "phase": [], "name": []}, reach)
    check(md.description == "An integrator beside a gain, that can end its own run.", md.description)
    check(var["gain"].description == "What the direct output is multiplied by." and var["u"].description == "The speed.", "the comments")
    check(var["gain"].start == "3" and var["follows"].start == "30" and var["label"].start == 'a <b> & "c"', "the starts")
    check(var["x.initial"].start == "1" and var["x"].unit == "m" and var["u"].unit == "m/s", "a state and an output of one name")
    check([(i.name, int(i.value)) for i in var["phase"].declaredType.items] == [("IDLE", 3), ("MOVING", 7)], "the values of a finite type")
    check(md.defaultExperiment.stopTime == "1" and md.defaultExperiment.stepSize == "0.01", "the experiment")


@group("the states and all they alone reach are the program's own, in every digit it records")
def _():
    with open(os.path.join(work, "in.csv"), "w") as f:
        f.write("time (s),axle_torque [N*m],ground_speed [m/s]\n0,300,2\n5,300,2\n")
    names, rows = plain("Drivetrain", "--inputs", os.path.join(work, "in.csv"))
    h = Host("Drivetrain").begin()
    h["axle_torque"], h["ground_speed"] = 300.0, 2.0
    seen = [n for n in names if n != names[0] and not n.startswith("sim.")]
    check("whl.state.omega" in seen and len(seen) >= 4, seen)
    step, n = 0.001, 0
    bad = 0
    for row in rows:
        while n < round(row[0] / step):
            if h.step(n * step, step) != OK:
                raise RuntimeError(h.said)
            n += 1
        for name in seen:
            a, b = h[name], row[names.index(name)]
            bad += not (a == b or abs(a - b) <= 1e-8 * abs(b) or (a != a and b != b))
    check(len(rows) > 400 and not bad, "%d of %d differ" % (bad, len(rows) * len(seen)))
    check(h.end() == OK, "ended")


@group("a value is of the moment it is read, and reading it moves nothing")
def _():
    h = Host("Fmu").begin(u=2.0, push=1.0)
    check((h["x"], h["direct"], h["ticks"], h["phase"], h["name"]) == (1.0, 3.0, 0, 3, 'a <b> & "c"'), "at time zero")
    check(h.step(0.0, 0.01) == OK and abs(h["x"] - 1.02) < 1e-15 and h["ticks"] == 1 and h["phase"] == 7, "after a step: %r" % h["x"])
    h["push"] = 5.0
    check(h["direct"] == 15.0 and h["both"] == 36.0 and h["u"] == 2.0 and h["push"] == 5.0, "a new input, and no step")
    for i in range(50):
        h["push"] = float(i)
        h["direct"]
    check(h["ticks"] == 1 and abs(h["x"] - 1.02) < 1e-15, "asked fifty times, the states are where they were")
    a, b = Host("Fmu").begin(u=1.0), Host("Fmu").begin(u=1.0)
    for i in range(100):
        a.step(i * 0.01, 0.01)
        b.step(i * 0.01, 0.01)
        a["x"], a["state.x"]
    check(a["x"] == b["x"] == b["state.x"], "read at every step, or once")
    check(a.step(1.0, 5.0) == OK, "on past the .sim's duration")
    for i in (h, a, b):
        i.end()


@group("a parameter flows to what follows it, and one written back unchanged cuts no link")
def _():
    h = Host("Fmu")
    for v in h.md.modelVariables:                    # as some hosts do
        if v.causality == "parameter":
            h[v.name] = {"Real": float, "Integer": int, "Boolean": lambda s: s == "true", "String": str}[v.type](v.start)
    h["gain"] = 4.0
    h["x.initial"] = 6.0
    h["label"] = "new"
    h["up"] = False
    h.begin(u=1.0)
    check(h["follows"] == 40.0 and h["both"] == 40.0 and h["x"] == 6.0 and h["name"] == "new", (h["follows"], h["x"], h["name"]))
    h.step(0.0, 0.01)
    check(abs(h["x"] - 5.99) < 1e-12, "down: %r" % h["x"])
    check(h.put("gain", 5.0) == ERROR and "gain" in h.said[-1][2] and h["gain"] == 4.0, "refused once it runs: %s" % h.said[-1:])
    h.end()
    h = Host("Fmu").begin(follows=1.0, gain=9.0)
    check(h["follows"] == 1.0 and h["gain"] == 9.0, "a link that was cut stays cut")
    h.end()
    # Read during initialization, and then changed.
    h = Host("Fmu")
    h.f.setupExperiment()
    h.f.enterInitializationMode()
    h["push"] = 2.0
    check(h["direct"] == 6.0, "before")
    h["gain"] = 7.0
    check(h["direct"] == 14.0 and h["follows"] == 70.0, "and after: %r" % h["direct"])
    check(h.put("label", "far too long to be kept in it") == ERROR and h["name"] == 'a <b> & "c"' and h["direct"] == 14.0, "one that is refused changes nothing")
    h.f.exitInitializationMode()
    h.f.reset()
    h.begin(push=1.0)
    check(h["direct"] == 3.0 and h["x"] == 1.0, "as new after a reset")
    h.end()


@group("a host's step is any whole number of the model's, and no other")
def _():
    a, b = Host("Fmu", start=3.0).begin(u=1.0), Host("Fmu").begin(u=1.0)
    t = 3.0
    for i in range(10):                              # as a host adds it up
        check(a.step(t, 0.05) == OK, "five at once: %s" % a.said[-1:])
        t += 0.05
    for i in range(50):
        b.step(i * 0.01, 0.01)
    check(a["x"] == b["x"] and a["ticks"] == 50, (a["x"], b["x"], a["ticks"]))
    check(a.step(t, 0.015) == ERROR and "0.01 s" in a.said[-1][2], "one and a half: %s" % a.said[-1:])
    check(a.step(t + 1, 0.01) == ERROR, "from somewhere else")
    check(a.step(t, 0.01) == OK and a["ticks"] == 51, "and neither of them did anything")
    a.end()
    b.end()


@group("sim.stop ends the run and a fault fails it, each with its reason")
def _():
    from ctypes import byref
    from fmpy.fmi2 import fmi2Terminated, fmi2LastSuccessfulTime, fmi2Boolean, fmi2Real
    for how, status, word in ((1, DISCARD, "far enough"), (2, ERROR, "a fault"), (4, ERROR, "a need")):
        h = Host("Fmu").begin(how=how, u=1.0)
        check(h.step(0.0, 0.03) == OK and h.step(0.03, 0.05) == status, "how = %d" % how)
        check(any(word in m for _, _, m in h.said), "how = %d said %s" % (how, h.said))
        over, last = fmi2Boolean(), fmi2Real()
        h.f.fmi2GetBooleanStatus(h.f.component, fmi2Terminated, byref(over))
        h.f.fmi2GetRealStatus(h.f.component, fmi2LastSuccessfulTime, byref(last))
        check(bool(over.value) == (how == 1) and abs(last.value - 0.05) < 1e-12, "over: %s, last %r" % (over.value, last.value))
        if how == 1:
            check(abs(h["x"] - 1.05) < 1e-12 and h.step(0.05, 0.01) == DISCARD, "it stays where it ended")
        h.end()
    h = Host("Fmu").begin(how=3)
    check(h.step(0.0, 0.1) == OK and h.end() == OK, "a broken contract does not end the run")
    # FMPy lets a warning pass, so it is the log that shows this one.
    check([m for m in h.said if m[0] == WARNING or "a promise" in m[2]], "but it is a warning at the end: %s" % h.said)
    r = fmpy.simulate_fmu(fmu("Fmu"), start_values={"how": 1}, stop_time=1.0, output=["x"], validate=True)
    check(r["time"][-1] < 0.07, "FMPy ends its run there too: %r" % r["time"][-1])


@group("the log goes to the host by level, and nothing else leaves the model")
def _():
    here = os.getcwd()
    os.chdir(tempfile.mkdtemp(dir=work))
    try:
        h = Host("Fmu").begin()
        check(not h.said, "quiet: %s" % h.said)
        h.end()
        h = Host("Fmu", logging=True).begin()
        check([m for m in h.said if m[1] == "info" and "starting ## 1" in m[2]] and not [m for m in h.said if m[1] == "debug"], h.said)
        h.end()
        h = Host("Fmu")
        h.f.setDebugLogging(True, ["debug"])
        h.begin()
        check([m[1] for m in h.said] == ["debug"], h.said)
        check(h.call(h.f.setDebugLogging, True, ["loud"]) == ERROR, "no such category")
        h.end()
        h = Host("Drivetrain").begin()
        h.step(0.0, 0.1)
        h.end()
        check(not os.listdir("."), "no files: %s" % os.listdir("."))
    finally:
        os.chdir(here)


@group("every type goes in and comes out, and a value of the wrong one is refused")
def _():
    h = Host("InDrive").begin()
    given = {"u": 1.5, "n": 7, "on": True, "gear": 5, "w.speed": 2.5, "w.heading": 0.5, "h": -1.0}
    for k, v in given.items():
        h[k] = v
    for k, v in given.items():
        back = h[k.replace(".", "_out.") if "." in k else k + "_out"]
        check(back == v, "%s: %r" % (k, back))
    check(h.put("gear", 1) == ERROR and h["gear_out"] == 5, "no such gear")
    check(h.call(h.f.getReal, [h.var["n"].valueReference]) == ERROR and "Integer" in h.said[-1][2], "a Real that is an Integer")
    check(h.call(h.f.getReal, [9999]) == ERROR, "no such variable")
    h.end()
    h = Host("Text").begin()
    texts = [v.name for v in h.md.modelVariables if v.type == "String" and v.causality == "input"]
    check(texts, "it has text to give")
    for i in range(3):
        for t in texts:
            h[t] = "at %d" % i
        check(all(h[t] == "at %d" % i for t in texts) and h.step(i * 0.01, 0.01) == OK, "text")
    h.end()
    # An array state is a variable for each element, and starts where the .sim has it.
    names, rows = plain("ArrSt")
    h = Host("ArrSt").begin()
    n = 0
    for row in rows[:5]:
        while n < round(row[0] / 0.001):
            h.step(n * 0.001, 0.001)
            n += 1
        for name, x in zip(names[1:], row[1:]):
            if name in h.var and h.var[name].causality != "parameter":
                check(abs(h[name] - x) <= 1e-8 * max(1.0, abs(x)), "%s at %g: %r, %r" % (name, row[0], h[name], x))
    check(sum("[" in name and name in h.var for name in names) >= 4, "elements: %s" % names)
    h.end()


@group("a library for another system stays in the file while the model is the same")
def _():
    for name in ("Fmu", "ArrSt"):
        with zipfile.ZipFile(fmu(name)) as z:
            files = {n: z.read(n) for n in z.namelist()}
        files["binaries/other/%s.lib" % name] = b"not really"
        if name == "ArrSt":                          # an FMU of the model as it was before
            files["modelDescription.xml"] = files["modelDescription.xml"].replace(b'guid="{', b'guid="{0')
        with zipfile.ZipFile(fmu(name), "w") as z:
            for n in files:
                z.writestr(n, files[n])
    said = build(("Fmu", "ArrSt"))
    for name, both in (("Fmu", True), ("ArrSt", False)):
        with zipfile.ZipFile(fmu(name)) as z:
            check(("binaries/other/%s.lib" % name in z.namelist()) == both and len(z.namelist()) == 2 + both, z.namelist())
        check(("other" in said[name].splitlines()[-1]) == both, said[name][-80:])
        check(not validate_fmu(fmu(name)), name + " is valid still")


for folder, _ in unpacked.values():
    shutil.rmtree(folder, ignore_errors=True)        # a loaded library stays, on Windows
shutil.rmtree(work, ignore_errors=True)
sys.exit(1 if failed else 0)
