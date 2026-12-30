"""The pipe host (SPECIFICATION.md section 14.4), driven as another program drives it.

    python pipe_test.py LABEL Decay=EXE InDrive=EXE Text=EXE Noisy=EXE Drivetrain=EXE

Run by tests/run.ps1 and tests/linux.sh, with the client in examples/pipe. It
prints one `ok   ...` or `FAIL ...` line per group of checks, and the exit
status is 0 when all passed.
"""
import json
import math
import os
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "examples", "pipe"))
from launch import launch            # noqa: E402
from se_pipe import Model, ModelError  # noqa: E402

label = sys.argv[1]
exe = {k: os.path.abspath(v) for k, v in (a.split("=", 1) for a in sys.argv[2:])}
work = tempfile.mkdtemp(prefix="se-pipe-")
wrong = []
failed = False


def check(good, what):
    if not good:
        wrong.append(what)


def refused(call, *words):
    try:
        call()
    except ModelError as e:
        for w in words:
            check(w in str(e), "%r is not in the refusal: %s" % (w, e))
        return
    check(False, "not refused: %s" % (words,))


def raw(name, text, *args, **more):
    """Sends bytes, closes the input, and gives the answers, the stderr text and the exit code."""
    p = subprocess.run([exe[name], "--pipe", *args], input=text, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, cwd=work, timeout=60, **more)
    return [json.loads(line) for line in p.stdout.splitlines()], p.stderr.decode(), p.returncode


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


@group("--pipe steps a run to the values and the recording of a plain one")
def _():
    plain, piped = os.path.join(work, "plain"), os.path.join(work, "piped")
    os.mkdir(plain)
    os.mkdir(piped)
    subprocess.run([exe["Decay"]], cwd=plain, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    with Model(exe["Decay"], cwd=piped) as m:
        check(m.name == "Decay" and m.dt == 0.001, "hello")
        m.start()
        ts, worst = [], 0.0
        while not m.done:
            r = m.step()
            ts.append(r["t"])
            worst = max(worst, abs(r["out"]["value"] - math.exp(-2 * r["t"])))
        check(len(ts) == 2001 and ts[0] == 0 and ts[-1] == 2, "every instant once: %d" % len(ts))
        check(worst < 1e-9, "exp(-2t), off by %g" % worst)
        check(m.code == 0 and m.message == "", "a clean end")
        refused(m.step, "restart")
        # The same run in strides, to the last digit.
        m.restart()
        m.start()
        r = m.step(to=0.5, every=100)
        check([round(s["t"], 9) for s in r["samples"]] == [0, .1, .2, .3, .4, .5], "samples on the grid")
        check(r["t"] == 0.5 and r["next"] == 0.501 and r["samples"][-1]["out"] == r["out"], "to samples that time")
        half = r["out"]["value"]
        m.step(n=7)
        r = m.step(to=2)
        check(m.done and r["t"] == 2 and r["code"] == 0, "to the end ends it")
        m.restart()
        m.start()
        for _ in range(501):
            r = m.step()
        check(r["out"]["value"] == half, "steps and strides agree exactly")
    with open(os.path.join(plain, "decay.csv"), "rb") as a, open(os.path.join(piped, "decay.csv"), "rb") as b:
        a = a.read()
        # The last run was stopped at 0.5 s: what it recorded is how the plain one begins.
        b = b.read()
        check(len(b) > 60 and a.startswith(b) and len(a) > len(b), "the recording")


@group("settings, channels and refusals leave the model as it should be")
def _():
    with Model(exe["Decay"], cwd=work) as m:
        refused(m.step, "start the run first")
        m.set("k", 4)
        check(m.settings()["k"]["value"] == 4, "a number")
        m.set("sim.duration", "500 (ms)")
        check(m.settings()["sim.duration"]["value"] == 0.5, "text with a unit")
        refused(lambda: m.set("k", "3 (kg)"), "kg")
        refused(lambda: m.set("nope", 1), "nope")
        refused(lambda: m.load("k = 3; nope = 1;"), "nope")
        check(m.settings()["k"]["value"] == 4, "a refused load changes nothing")
        m.load("record { clear; }")
        check(not any(c["recorded"] for c in m.channels().values()), "load reaches the recording")
        check(any(x.split("=")[0].strip() == "k" and x.split("=")[1].strip().startswith("4")
                  for x in m.command("dump")["text"].splitlines() if "=" in x), "dump")
        check("state.x" in m.watch("state.*"), "a pattern")
        refused(lambda: m.watch("nope"), "nope")
        refused(lambda: m.watch("nope.*"), "nope")
        m.start()
        refused(lambda: m.set("k", 1), "restart")
        refused(m.start, "already")
        refused(lambda: m.step(n=0), "whole number")
        refused(lambda: m.step(n=1, to=1), "not both")
        refused(lambda: m.command("step", inn={}), "inn")
        refused(lambda: m.command("fly"), "fly")
        refused(lambda: m.step(inputs={"u": 1}), "u")
        r = m.step(to=0.25)
        check(abs(r["watch"]["state.x"] - math.exp(-1)) < 1e-9, "watched: %s" % r["watch"])
        refused(lambda: m.step(to=0.1), "not before")
        check(m.step()["t"] == 0.251, "refusals took no step")
        m.stop()
        check(m.done and m.code == 0, "stop")
        m.restart()
        check(m.settings()["k"]["value"] == 4, "a restart keeps the settings")
        m.set("k", 0)
        m.start()
        check(m.step(n=100)["watch"]["state.x"] == 1, "and the watch, on a new run")


@group("inputs of every type hold until they are changed, and a wrong one changes nothing")
def _():
    with Model(exe["InDrive"], cwd=work) as m:
        m.start()
        third = 1.0 / 3.0
        r = m.step(inputs={"u": third, "n": -4, "on": True, "gear": "HIGH", "w.speed": 5e-324, "h": 1.7976931348623157e308})
        want = {"u_out": third, "n_out": -4, "on_out": 1, "gear_out": 5, "w_out.speed": 5e-324,
                "w_out.heading": 0, "h_out": 1.7976931348623157e308}
        check(r["out"] == want, "to the last digit: %s" % r["out"])
        check(m.step()["out"] == want, "held")
        for bad, word in [({"n": 1.5}, "whole"), ({"on": 2}, "true or false"), ({"gear": 3}, "LOW 2"),
                          ({"gear": "UP"}, "UP"), ({"u": "1"}, "number"), ({"zz": 1}, "zz"), ({"n": 1e300}, "whole")]:
            refused(lambda: m.step(inputs=dict({"h": 0}, **bad)), word)
        check(m.step()["out"] == want, "a refused step wrote nothing")
        out = m.step(inputs={"u": float("nan"), "h": float("-inf"), "gear": 2, "on": False})["out"]
        check(math.isnan(out["u_out"]) and out["h_out"] == float("-inf") and out["gear_out"] == 2 and out["on_out"] == 0,
              "not a number, and no bound")
        m.restart()
        m.start()
        check(m.step()["out"]["n_out"] == 0, "a new run starts from zero")


@group("text goes both ways, and log lines arrive as messages")
def _():
    lines = []
    with Model(exe["Text"], cwd=work, on_log=lines.append) as m:
        m.load('log { level = debug; }')
        m.set("label", 'caf\u00e9 "q" \\ \t')
        m.watch("mid.tag.var.seen")
        m.start()
        check(any('caf\u00e9 "q"' in x["text"] and x["path"] == "mid.tag" and x["level"] == "debug" for x in lines),
              "the log: %s" % lines)
        r = m.step(inputs={"cmd": "go"})
        check(r["out"]["echo"] == "go" and r["out"]["name"] == 'caf\u00e9 "q" \\ \t', "text: %s" % r["out"])
        check(r["watch"]["mid.tag.var.seen"] == "go", "watched text")
        check(m.step(inputs={"cmd": "nan"})["out"]["echo"] == "nan", "the word nan is a word")
        refused(lambda: m.step(inputs={"cmd": "x" * 17}), "17 bytes")
        refused(lambda: m.step(inputs={"cmd": 1}), "string")


@group("what the model prints or reads stays out of the conversation")
def _():
    said, err, code = raw("Noisy", b'{"cmd":"start"}\n{"cmd":"step","to":1}\n{"cmd":"quit","id":"end"}\n')
    replies = [m for m in said if m["type"] == "reply"]
    check(len(replies) == 3, "three answers: %s" % said)
    check(replies[1]["out"]["got"] == 0, "the model read nothing")
    check(replies[1]["done"] and replies[1]["code"] == 1 and "enough" in replies[1]["message"], "an abort: %s" % replies[1])
    check(replies[2].get("id") == "end" and code == 1, "the exit code is the run's: %d" % code)
    check(err.count("printed by next") == 5 and "printed by init" in err and "printed by final" in err, "stderr: " + err)
    check(any(m["type"] == "log" and m["text"] == "logged by init" for m in said), "the log")


@group("odd lines, a closed pipe and a wrong command line are all handled")
def _():
    said, _, code = raw("Decay", b'\xef\xbb\xbf{"cmd":"start","id":1}\r\n\r\nnot json\n[1]\n{}\n{"cmd":"step","n":10,"id":2}\n')
    replies = [m for m in said if m["type"] == "reply"]
    check([r["ok"] for r in replies] == [True, False, False, False, True] and replies[4]["id"] == 2, "answers: %s" % replies)
    check(code == 0, "the pipe closed in a run: %d" % code)
    with open(os.path.join(work, "decay.csv")) as f:
        check(f.read().count("\n") == 2, "and its recording was finished")
    p = subprocess.run([exe["Decay"], "--pipe", "--monitor", "47119"], input=b"", capture_output=True, timeout=60)
    check(p.returncode == 2 and b"--monitor" in p.stderr and not p.stdout, "--pipe with --monitor")
    p = subprocess.run([exe["Decay"], "--set", "nope = 1", "--pipe"], input=b"", capture_output=True, timeout=60)
    check(p.returncode == 2 and not p.stdout, "a bad --set, before any hello")
    refused(lambda: Model([exe["Decay"], "--set", "nope = 1"], stderr=subprocess.DEVNULL), "ended")
    # A reader that leaves in the middle of a long answer.
    p = subprocess.Popen([exe["Decay"], "--pipe"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.DEVNULL, cwd=work)
    p.stdin.write(b'{"cmd":"set","path":"sim.duration","value":3600}\n{"cmd":"start"}\n{"cmd":"step","to":3600,"every":1}\n')
    p.stdin.flush()
    p.stdout.readline()
    p.stdout.close()
    began = time.time()
    code = p.wait(30)
    p.stdin.close()
    check(time.time() - began < 20 and code in (0, 1), "a reader that leaves ends it: %s" % code)


@group("--realtime paces the steps, and the example closes its loop")
def _():
    with Model([exe["Decay"], "--realtime", "10ms"], cwd=work) as m:
        m.start()
        began = time.perf_counter()
        m.step(to=0.3, every=100)
        took = time.perf_counter() - began
        check(0.27 < took < 1.5, "0.3 s took %.3f" % took)
    said = []
    speed = launch(exe["Drivetrain"], show=said.append)
    check(abs(speed - 20) < 0.5 and len(said) == 11, "20 m/s: %.2f, %d lines" % (speed, len(said)))


sys.exit(1 if failed else 0)
