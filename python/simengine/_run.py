"""One run of a model, a step at a time or to its end, and what it recorded."""
import csv
import logging
import os
import re
import warnings
from collections import namedtuple
from collections.abc import Mapping, MutableMapping

import numpy as np

from ._errors import ContractWarning, ModelError, RunError
from ._library import text
from ._model import missing, typed

log = logging.getLogger("simengine")
LEVELS = {"trace": 5, "debug": logging.DEBUG, "info": logging.INFO, "warn": logging.WARNING, "error": logging.ERROR}
LEVEL_NAMES = list(LEVELS)
CHUNK = 1024                            # steps between two looks at the log

LogLine = namedtuple("LogLine", "time level path text")
LogLine.__doc__ = "A line that the model logged, at `time` seconds into the run."


class Table:
    """An input over time, by the rules of an inputs file (SPECIFICATION.md section 13.8).

    A double is interpolated between rows, or with `hold` keeps the last row's
    value, as every other type does. Two rows at one time make a step. The first
    row is at or before 0, and the last one ends the run.
    """

    def __init__(self, times, values, hold=False):
        self.times = np.asarray(times, dtype=float).reshape(-1)
        self.values = np.asarray(values)
        self.hold = hold
        if self.values.shape != self.times.shape or not len(self.times):
            raise ValueError("a table has as many values as times, and at least one: these are %s and %s"
                             % (self.values.shape, self.times.shape))
        if not np.all(np.isfinite(self.times)) or np.any(np.diff(self.times) < 0):
            raise ValueError("a table's times are finite, and never go back")

    def _at(self, t, near, hold):
        row = np.maximum(np.searchsorted(self.times, t + near, side="right") - 1, 0)
        v0 = self.values[row]
        if hold or self.hold:
            return v0.tolist()
        t0, after = self.times[row], np.minimum(row + 1, len(self.times) - 1)
        on_row = (np.abs(t0 - t) <= near) | (after == row)
        width = np.where(on_row, 1.0, self.times[after] - t0)
        return np.where(on_row, v0, v0 + (self.values[after] - v0) * ((t - t0) / width)).tolist()


class Run(Mapping):
    """What a run recorded: each signal's NumPy array by its path, over `time`.

    reason   how it ended: "completed", "stopped" by the model or the host, or
             "aborted" or "error" when it failed; "running" while it hasn't
    ok       it did not fail
    error    why it stopped or failed, or ""
    broken   what the model promises and did not hold (sim.check), a line each
    log      what it logged, as LogLine
    units    each signal's unit
    """

    def __init__(self, model, time, signals, units, reason, error, broken, lines):
        self.model, self.time, self.units = model, time, units
        self.reason, self.error, self.broken, self.log = reason, error, broken, lines
        self._signals = signals

    @property
    def ok(self):
        return self.reason not in ("aborted", "error")

    def __getitem__(self, name):
        return self._signals[resolve(name, self._signals, "signal")]

    def __iter__(self):
        return iter(self._signals)

    def __len__(self):
        return len(self._signals)

    def __eq__(self, other):
        return self is other

    __hash__ = object.__hash__

    def __repr__(self):
        return "<run of %s, %s: %d rows of %d signals%s%s>" % (
            self.model, self.reason, len(self.time), len(self), " to %g s" % self.time[-1] if len(self.time) else "",
            ", " + self.error if self.error else "")


def _short(path):
    return ".".join(p for p in path.split(".") if p not in ("state", "out", "var"))


def resolve(name, paths, what):
    """`name` among `paths`: as it is, or as a sim may shorten it, without `state` or `out`."""
    if name in paths:
        return name
    found = [p for p in paths if _short(p) == name]
    if len(found) == 1:
        return found[0]
    if found:
        raise KeyError("%r is more than one %s: %s" % (name, what, " or ".join(found)))
    raise KeyError(missing(name, paths, what))


class _Inputs(MutableMapping):
    """The inputs of a run, by name. One that is set stays until it is set again."""

    def __init__(self, sim):
        self._sim = sim

    def __getitem__(self, name):
        i = self._sim._input(name)
        self._sim._drive_now()
        if name in self._sim._file_drives:
            return float("nan")                         # the model reads the file by itself
        kind = self._sim._kinds[i]
        return self._sim._texts.get(i, "") if kind == "string" else typed(kind, float(self._sim._u[i]))

    def __setitem__(self, name, value):
        self._sim._give(name, value)

    def __delitem__(self, name):
        raise TypeError("an input can't be deleted; set it to 0")

    def __iter__(self):
        return iter(self._sim.model.inputs)

    def __len__(self):
        return len(self._sim.model.inputs)

    def __repr__(self):
        return repr(dict(self))


class _Outputs(Mapping):
    """The outputs of a run at its time, with the inputs as they are."""

    def __init__(self, sim):
        self._sim = sim
        self._at = {name: i for i, name in enumerate(sim.model.outputs)}

    def __getitem__(self, name):
        sim = self._sim
        i = self._at.get(name)
        if i is None:
            raise KeyError(missing(name, self._at, "output"))
        s = sim._fresh()
        kind = sim.model.outputs[name].type
        return text(sim._lib.get_output_text(s, i)) if kind == "string" else typed(kind, sim._lib.get_output(s, i))

    def __iter__(self):
        return iter(self._at)

    def __len__(self):
        return len(self._at)

    def __repr__(self):
        return repr(dict(self))


class Simulation:
    """One run, a step at a time. `Model.start` makes it.

    inputs    set these, `sim.inputs["throttle"] = 0.5`
    outputs   and read these, as they are at `time` with the inputs as they are now
    sim[path] any other signal, in the same way
    recorded  what has been recorded so far, as `Model.run` returns it
    """

    def __init__(self, model, settings, inputs, detach, duration, record, every, settings_file, inputs_file, log_level):
        self.model, self._lib = model, model._lib
        lib = self._lib
        self._s = lib.create()
        if not self._s:
            raise MemoryError(model.name)
        try:
            self._configure(settings, detach, duration, record, every, settings_file, inputs_file, log_level)
            self._begin(inputs)
        except BaseException:
            self.close()
            raise

    # ---- before the first step ----------------------------------------------
    def _refused(self, ok):
        if not ok:
            raise ModelError(self._why())

    def _why(self):
        return text(self._lib.error(self._s))

    def _configure(self, settings, detach, duration, record, every, settings_file, inputs_file, log_level):
        lib, s = self._lib, self._s
        lib.log_capture(s, 1)
        if settings_file is not None:
            self._refused(lib.load_settings_file(s, os.fsencode(os.path.abspath(settings_file)) if os.name != "nt"
                                                 else os.path.abspath(settings_file).encode("utf-8")))
        for path, value in dict(settings or {}).items():
            row = self.model.settings.get(path)
            if row and row.linked:
                try:
                    self._set(path, value, 0)
                except ModelError as e:
                    if "detach" in str(e).lower():
                        follows = re.search(r"follows (\S+?),", str(e))
                        raise ModelError("%s follows %s; to give it a value of its own, use detach={%r: %r}"
                                         % (path, follows.group(1) if follows else "another setting", path, value)) from None
                    raise
            else:
                self._set(path, value, 0)
        for path, value in dict(detach or {}).items():
            self._set(path, value, 1)
        if duration is not None:
            self._set("sim.duration", duration, 0)
        if log_level is not None:
            self._refused(lib.log_level(s, str(log_level).encode()))
        lib.log_file(s, b"")
        if inputs_file is not None:
            inputs_file = os.path.abspath(inputs_file) if inputs_file else ""
            self._refused(lib.inputs_file(s, inputs_file.encode("utf-8")))

        # The recording: what is selected, read by handles and written nowhere.
        if every is not None:
            if int(every) != every or every < 1:
                raise ValueError("every is a number of steps, 1 or more")
            self._refused(lib.record_every(s, int(every)))
        self.every = lib.get_record_every(s)
        if record is not None:
            lib.record_clear(s)
            for path in [record] if isinstance(record, str) else record:
                self._refused(lib.record(s, path.encode("utf-8")))
        names = [text(lib.channel_path(s, i)) for i in range(lib.channel_count(s)) if lib.channel_selected(s, i)]
        if not names and record is None:
            there = self.model.channels
            names = [c for o in self.model.outputs for c in ("out." + o, o) if c in there and (c != o or "out." + o not in there)]
        lib.record_clear(s)
        units = {n: self.model.channels[n].unit for n in names}
        self._numbers = [n for n in names if units[n] != "string"]
        self._strings = [n for n in names if units[n] == "string"]
        self._units = units
        self._handles = {}
        self._reads = np.array([self._handle(n) for n in self._numbers], dtype=np.intc)
        self._read_strings = [self._handle(n) for n in self._strings]
        self._rows = np.empty((0, len(self._numbers)))
        self._times = np.empty(0)
        self._lines_of_text = []
        self._n = 0

    def _set(self, path, value, flags):
        lib, at = self._lib, path.encode("utf-8")
        if isinstance(value, str):
            self._refused(lib.set_text(self._s, at, value.encode("utf-8"), flags))
            return
        try:
            number = float(value)
        except (TypeError, ValueError):
            raise ModelError("%s takes a number, or text with a unit, and not %r" % (path, value)) from None
        if not lib.set(self._s, at, number, flags):
            why = self._why()
            near = "" if path in self.model.settings else missing(path, self.model.settings, "setting")
            raise ModelError(why + near[near.index("; did"):] if "; did" in near else why)

    def _handle(self, name):
        if name not in self._handles:
            h = self._lib.channel_handle(self._s, name.encode("utf-8"))
            self._refused(h >= 0)
            self._handles[name] = h
        return self._handles[name]

    def _begin(self, inputs):
        lib, s, model = self._lib, self._s, self.model
        self._index = {name: i for i, name in enumerate(model.inputs)}
        self._kinds = [p.type for p in model.inputs.values()]
        self._u = np.zeros(len(self._index))
        self._u_at = self._u.ctypes.data
        self._texts, self._tables, self._functions = {}, {}, {}
        self._changed = self._stale = True
        self._near = model.step * 1e-3                  # a row this close to a step is at it
        self._file_drives = self._columns(text(lib.get_inputs_file(s)))
        self._live = False
        self._log, self.reason, self.error, self.broken = [], "running", "", []
        self._finished = False
        for name, i in self._index.items():             # as the model has them
            if "#" in self._kinds[i]:
                self._u[i] = self._first_of(i)
        for name, value in dict(inputs or {}).items():
            self._give(name, value)
        ends = [t.times[-1] for t in self._tables.values()]
        if ends:
            last = np.floor((min(ends) + self._near) / model.step) * model.step
            if last < lib.get(s, b"sim.duration"):
                self._refused(lib.set(s, b"sim.duration", float(last), 0))
        self._live = True
        if not lib.init(s):
            why = self._why()
            self._drain()
            self._end()
            if self.reason != "stopped":
                if not self._log or self.reason not in ("aborted", "error"):
                    raise ModelError("%s did not start: %s" % (model.name, why))
                raise self._failure()
        elif lib.done(s):
            self._drain()
            self._end()
        self._drain()

    def _first_of(self, i):
        """The value a finite input starts with: any number it does not have is refused, with a list of them."""
        lib, s = self._lib, self._s
        if lib.set_input(s, i, 0.5):
            return 0.0
        first = re.search(r": \w+ (-?\d+)", self._why())
        return float(first.group(1)) if first else 0.0

    @staticmethod
    def _columns(path):
        if not path:
            return set()
        try:
            with open(path, newline="", encoding="utf-8") as f:
                head = next(csv.reader(f, skipinitialspace=True), [])
        except (OSError, UnicodeDecodeError):
            return set()                                # init() says what is wrong with it
        return {re.sub(r"\s*(\[[^\]]*\]|\(.*\))\s*$", "", h.strip()) for h in head[1:]}

    # ---- the inputs -----------------------------------------------------------
    def _input(self, name):
        i = self._index.get(name)
        if i is None:
            raise KeyError(missing(name, self._index, "input"))
        return i

    def _give(self, name, value):
        i = self._input(name)
        if name in self._file_drives:
            raise ModelError("%s comes from the inputs file, %s; with inputs_file=\"\" the run has none"
                             % (name, text(self._lib.get_inputs_file(self._handle_of()))))
        kind = self._kinds[i]
        if isinstance(value, (tuple, list)) and len(value) == 2 and not isinstance(value[0], (int, float, str)):
            value = Table(*value)
        if isinstance(value, Table):
            if self._live:
                raise ModelError("%s: a table is given when the run starts, since its end is the run's" % name)
            if value.times[0] > self._near:
                raise ModelError("%s: its table starts at %g s, and the run starts at 0" % (name, value.times[0]))
        elif not callable(value):
            self._put(i, name, value)
        self._tables.pop(i, None)
        self._functions.pop(i, None)
        if isinstance(value, Table):
            self._tables[i] = value
        elif callable(value):
            self._functions[i] = value
        self._stale = True

    def _put(self, i, name, value):
        """Gives input `i` its value, which the model may refuse."""
        s = self._handle_of()
        if self._kinds[i] == "string":
            if not isinstance(value, str):
                raise ModelError("%s takes text, and not %r" % (name, value))
            self._refused(self._lib.set_input_text(s, i, value.encode("utf-8")))
            self._texts[i] = value
            return
        try:
            number = float(value)
        except (TypeError, ValueError):
            raise ModelError("%s takes a number, a table or a function of time, and not %r" % (name, value)) from None
        if self._kinds[i] != "double":
            self._refused(self._lib.set_input(s, i, number))
        self._u[i] = number
        self._changed = True

    def _drive(self, k, table_rows=None, j=0):
        """The tables and functions at step `k`, and then every number to the model."""
        for i, f in self._functions.items():
            self._put(i, self._name(i), f(k * self.model.step))
        for i, t in self._tables.items():
            v = table_rows[i][j] if table_rows else self._sampled(i, t, k, 1)[0]
            if self._kinds[i] == "double":
                self._u[i] = v
                self._changed = True
            else:
                self._put(i, self._name(i), v)
        if self._changed and len(self._u):
            self._refused(self._lib.set_inputs(self._s, self._u_at, len(self._u)))
        self._changed = False

    def _sampled(self, i, t, k, n):
        return t._at(np.arange(k, k + n) * self.model.step, self._near, self._kinds[i] != "double")

    def _name(self, i):
        return list(self._index)[i]

    def _drive_now(self):
        if not self._finished:
            self._drive(self._lib.tick_index(self._handle_of()))

    # ---- the steps ------------------------------------------------------------
    def _handle_of(self):
        if self._s is None:
            raise ModelError("this run is closed")
        return self._s

    def _fresh(self):
        """The run, with its outputs as they are now."""
        s = self._handle_of()
        if self._stale and not self._finished:
            self._drive_now()
            if self._lib.sample:
                self._lib.sample(s)
                if self._lib.done(s):
                    self._drain()
                    self._end()
            self._stale = False
        return s

    def step(self, steps=1):
        """Go on by one step of the model, or `steps` of them, or to the end if that comes first."""
        if int(steps) != steps or steps < 1:
            raise ValueError("steps is a whole number, 1 or more")
        self._handle_of()
        if self._finished:
            raise ModelError("the run is over: %s" % self.reason)
        self._advance(int(steps))
        if self.reason in ("aborted", "error"):
            raise self._failure()

    def _advance(self, steps):
        lib, s = self._lib, self._s
        tick, done, index, every = lib.tick, lib.done, lib.tick_index, self.every
        driven = bool(self._tables or self._functions)
        while steps > 0 and not self._finished:
            n = min(steps, CHUNK)
            steps -= n
            k = index(s)
            self._room(n // every + 2)
            sampled = {i: self._sampled(i, t, k, n) for i, t in self._tables.items()} if driven else None
            over = False
            for j in range(n):
                if driven or self._changed:
                    self._drive(k, sampled, j)
                tick(s)
                if k % every == 0:
                    self._row(k)
                if done(s):
                    over = True
                    break
                k += 1
            self._stale = True
            if not over and index(s) != k:              # a step that did not happen
                self.error, over = self._why(), True
                self.reason = "error"
            self._drain()
            if over:
                self._end()

    def _room(self, more):
        if self._n + more > len(self._times):
            size = max(2 * len(self._times), self._n + more, min(self._lib.tick_count(self._s) // self.every + 2, 1 << 20))
            self._rows = np.concatenate([self._rows[:self._n], np.empty((size - self._n, self._rows.shape[1]))])
            self._times = np.concatenate([self._times[:self._n], np.empty(size - self._n)])
            self._rows_at, self._stride = self._rows.ctypes.data, self._rows.strides[0]
            self._reads_at = self._reads.ctypes.data

    def _row(self, k):
        n, s = self._n, self._s
        self._times[n] = k * self.model.step
        if len(self._reads):
            self._lib.read_many(s, self._reads_at, len(self._reads), self._rows_at + n * self._stride)
        if self._read_strings:
            self._lines_of_text.append([text(self._lib.read_text(s, h)) for h in self._read_strings])
        self._n = n + 1

    def _drain(self):
        lib, s = self._lib, self._s
        while True:
            said = lib.log_next(s)
            if said is None:
                return
            line = LogLine(lib.log_line_time(s), LEVEL_NAMES[lib.log_line_level(s)], text(lib.log_line_path(s)), text(said))
            self._log.append(line)
            log.log(LEVELS[line.level], "%s: [%g s] %s: %s", self.model.name, line.time, line.path, line.text)

    def _end(self):
        """The run is over: final() is called, and what came of it is kept."""
        if self._finished:
            return
        lib, s = self._lib, self._s
        self._finished = True
        self.error = self.error or self._why()
        mark = len(self._log)
        bad = lib.finish(s)
        self._drain()
        if self.reason != "error":
            if lib.reason:
                self.reason = text(lib.reason(s))
            else:                                       # an older export only logs it
                ends = [re.match(r"run (\w+): ", x.text) for x in self._log[mark:] if x.path == "sim"]
                self.reason = next((m.group(1) for m in ends if m), "completed")
        if self.reason == "completed":
            self.error = ""
        if bad and self.reason in ("completed", "stopped"):
            self.broken = [x.text.strip() for x in self._log[mark:]
                           if x.path == "sim" and x.level == "error" and x.text.startswith("  ")]
            warnings.warn(ContractWarning("%s: %s" % (self.model.name, "; ".join(self.broken) or "a contract was broken")),
                          stacklevel=5)

    def _failure(self):
        return RunError("%s %s at %g s: %s" % (self.model.name, {"aborted": "aborted"}.get(self.reason, "failed"),
                                               self.time, self.error), self.recorded)

    def _to_end(self, check):
        if self._lib.tick_count(self._s) == 2 ** 64 - 1:
            raise ModelError("%s: how long to run? The sim gives no sim.duration: pass duration=, in seconds" % self.model.name)
        while not self._finished:
            self._advance(1 << 20)
        if check and self.reason in ("aborted", "error"):
            raise self._failure()
        return self.recorded

    @property
    def done(self):
        """The run is over."""
        return self._finished

    @property
    def time(self):
        """Seconds into the run: the time that the next step starts at."""
        return self._lib.time(self._handle_of())

    @property
    def inputs(self):
        return _Inputs(self)

    @inputs.setter
    def inputs(self, values):
        for name, value in dict(values).items():
            self._give(name, value)

    @property
    def outputs(self):
        return _Outputs(self)

    def __getitem__(self, path):
        name = resolve(path, self.model.channels, "signal")
        if name not in self._handles:
            self._handle(name)
            self._stale = True
        s = self._fresh()
        if self.model.channels[name].unit == "string":
            return text(self._lib.read_text(s, self._handles[name]))
        return self._lib.read(s, self._handles[name])

    @property
    def recorded(self):
        n = self._n
        rows = self._rows[:n].T.copy()                  # each signal in one piece
        signals = dict(zip(self._numbers, rows))
        for c, name in enumerate(self._strings):
            signals[name] = np.array([r[c] for r in self._lines_of_text], dtype=object)
        return Run(self.model.name, self._times[:n].copy(), {k: signals[k] for k in self._units}, dict(self._units),
                   self.reason, self.error, list(self.broken), list(self._log))

    def stop(self, message="stopped by the host"):
        """End the run here, as the model's own `sim.stop` would."""
        s = self._handle_of()
        if not self._finished:
            self._lib.stop(s, message.encode("utf-8"))
            self._end()

    def close(self):
        """End the run if it hasn't, and give back its memory. The end of a `with` does this."""
        if getattr(self, "_s", None) is None:
            return
        try:
            if getattr(self, "_live", False) and not self._finished:
                self.stop("closed by the host")
        finally:
            s, self._s = self._s, None
            self._lib.destroy(s)

    def __enter__(self):
        return self

    def __exit__(self, *what):
        self.close()

    def __del__(self):
        s, self._s = getattr(self, "_s", None), None
        if s is not None:
            self._lib.destroy(s)

    def __repr__(self):
        if self._s is None:
            return "<simulation of %s, closed>" % self.model.name
        return "<simulation of %s, %s at %g s>" % (self.model.name, self.reason, self.time)
