"""Run a sim-engine model from Python, through its --pipe option.

    from se_pipe import Model

    with Model("build/release/bin/Drivetrain.exe") as car:
        car.set("wheel_inertia", 1.2)
        car.start()
        while not car.done:
            r = car.step(inputs={"axle_torque": 250})
            print(r["t"], r["out"]["ws.speed"])

The model moves only when it is told to step, and waits in between, so a run is
the same every time however slow the program that drives it is. The protocol is
described in SPECIFICATION.md section 14.4. This file needs Python 3.8 and
nothing else: copy it to where it is wanted.
"""
import json
import subprocess
import sys

PROTOCOL = 1


class ModelError(Exception):
    """The model refused a command, or its process is gone."""


def _print_log(line):
    if line["level"] in ("warn", "error"):
        print("[%.6f] %s %s: %s" % (line["t"], line["level"], line["path"], line["text"]), file=sys.stderr)


def _number(v):
    """Values JSON has no number for come as these three words."""
    return float(v) if v in ("nan", "inf", "-inf") else v


class Model:
    """One model, running as a process of its own.

    command   the program, or a list of it and its arguments: ["ssh", "host", "./Car"]
              runs it on another computer
    on_log    called with each line the model logs, a dict with t, level, path and text;
              warnings and errors are printed when it is not given
    """

    def __init__(self, command, on_log=_print_log, **popen):
        command = [command] if isinstance(command, str) else list(command)
        self.on_log = on_log
        self.done = False
        self.code = None        # the run's exit code, once it is done
        self.message = ""       # and why it ended early, if it did
        self.time = 0.0         # what the next step samples, s
        self._process = subprocess.Popen(command + ["--pipe"], stdin=subprocess.PIPE,
                                         stdout=subprocess.PIPE, **popen)
        try:
            hello = self._read()
            if hello.get("type") != "hello":
                raise ModelError("this program does not speak the protocol")
            if hello["protocol"] != PROTOCOL:
                raise ModelError("the model speaks protocol %s, and this file %s" % (hello["protocol"], PROTOCOL))
        except BaseException:
            self._process.stdin.close()
            self._process.stdout.close()
            self._process.wait()
            raise
        self.name = hello["model"]
        self.dt = hello["step"]
        self.inputs = {p["name"]: p for p in hello["inputs"]}      # name, unit, type
        self.outputs = {p["name"]: p for p in hello["outputs"]}
        self._text = {n for n, p in self.outputs.items() if p["type"] == "string"}

    # ── before a run ────────────────────────────────────────────────────────

    def set(self, path, value, detach=False):
        """Sets a setting: a number in its own unit, or text with one, "340 (kg)"."""
        self.command("set", path=path, value=value, detach=detach)

    def load(self, text):
        """Loads settings as a .settings file has them."""
        self.command("load", text=text)

    def settings(self):
        """Every setting, as a dict from its path."""
        return {s["path"]: s for s in self.command("settings")["settings"]}

    def channels(self):
        """Everything inside the model that can be watched, as a dict from its path."""
        return {c["path"]: c for c in self.command("channels")["channels"]}

    def watch(self, *paths):
        """From now on every answer has these too, under "watch". Patterns do: "plant.**"."""
        found = self.command("watch", channels=list(paths))["channels"]
        self._text = {n for n, p in self.outputs.items() if p["type"] == "string"}
        self._text |= {c["path"] for c in found if c["unit"].startswith("string")}
        return [c["path"] for c in found]

    # ── a run ───────────────────────────────────────────────────────────────

    def start(self):
        self._standing(self.command("start"))

    def step(self, n=None, to=None, every=None, inputs=None):
        """Takes one step, or n of them, or as many as it takes to have sampled the time `to`.

        inputs    values for the root's inputs by name; one not given stays as it was
        every     also returns a sample of every so many steps on the way, in "samples"

        Returns a dict: t, the instant sampled, out, the outputs at it, and watch.
        """
        fields = {"n": n, "to": to, "every": every, "in": inputs}
        samples = []
        r = self._standing(self.command("step", samples, **{k: v for k, v in fields.items() if v is not None}))
        self._numbers(r)
        if every is not None:
            r["samples"] = [self._numbers(s) for s in samples]
        return r

    def stop(self):
        """Ends the run early, as the model's own sim.stop would."""
        self._standing(self.command("stop"))

    def restart(self):
        """Makes ready for another run, configured as the last one began. start() begins it."""
        self.command("restart")
        self.done, self.code, self.message, self.time = False, None, "", 0.0

    def close(self):
        """Ends the program. A run that is still going is stopped, and its files are finished."""
        if self._process.stdin.closed:
            return
        try:
            self.command("quit")
        except ModelError:
            pass                # it is gone already
        self._process.stdin.close()
        self._process.stdout.close()
        self._process.wait()

    def __enter__(self):
        return self

    def __exit__(self, *what):
        self.close()

    # ── the protocol ────────────────────────────────────────────────────────

    def command(self, cmd, samples=None, **fields):
        """Sends one command and returns its reply. Raises ModelError if it was refused."""
        line = json.dumps(dict(cmd=cmd, **fields), default=float)
        try:
            # Python writes NaN and Infinity, which are not JSON.
            json.loads(line, parse_constant=_not_json)
        except ValueError:
            line = json.dumps(_words(dict(cmd=cmd, **fields)), default=float)
        try:
            self._process.stdin.write(line.encode() + b"\n")
            self._process.stdin.flush()
        except OSError:
            raise ModelError("the model's process has ended")
        while True:
            m = self._read()
            if m["type"] == "reply":
                if not m["ok"]:
                    raise ModelError(m["error"])
                return m
            if m["type"] == "sample" and samples is not None:
                samples.append(m)
            elif m["type"] == "log" and self.on_log:
                self.on_log(m)

    def _read(self):
        line = self._process.stdout.readline()
        if not line.endswith(b"\n"):
            raise ModelError("the model's process has ended")
        try:
            return json.loads(line)
        except ValueError:
            raise ModelError("this program does not speak the protocol")

    def _standing(self, r):
        self.done = r["done"]
        self.time = r.get("next", self.time)
        self.code = r.get("code")
        self.message = r.get("message", "")
        return r

    def _numbers(self, r):
        for part in ("out", "watch"):
            for name, v in r.get(part, {}).items():
                if isinstance(v, str) and name not in self._text:
                    r[part][name] = _number(v)
        return r


def _not_json(word):
    raise ValueError(word)


def _words(v):
    if isinstance(v, dict):
        return {k: _words(x) for k, x in v.items()}
    if isinstance(v, float) and (v != v or v in (float("inf"), float("-inf"))):
        return "nan" if v != v else "inf" if v > 0 else "-inf"
    return v
