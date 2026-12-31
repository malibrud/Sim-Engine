"""A loaded model: what it has, and the runs that start from it."""
from collections import namedtuple
from collections.abc import Mapping

from ._errors import ModelError
from ._library import Library, text

Setting = namedtuple("Setting", "path value unit type kind linked doc")
Setting.__doc__ = """What can be set before a run. `kind` is "setting", "initial value" or "run", and
`linked` says that it follows another setting, so that it takes `detach` to change it."""
Port = namedtuple("Port", "name unit type doc")
Port.__doc__ = "An input or an output of the model."
Channel = namedtuple("Channel", "path unit recorded")
Channel.__doc__ = "A signal that a run can record; `recorded` says that it does when nothing else is asked for."


class Table(Mapping):
    """A mapping that can't be changed, and prints a row for each entry."""

    def __init__(self, what, rows):
        self._what = what
        self._rows = rows

    def __getitem__(self, name):
        try:
            return self._rows[name]
        except KeyError:
            raise KeyError(missing(name, self._rows, self._what)) from None

    def __iter__(self):
        return iter(self._rows)

    def __len__(self):
        return len(self._rows)

    def __repr__(self):
        if not self._rows:
            return "(no %ss)" % self._what
        rows = [[name] + [_cell(v) for v in row[1:]] for name, row in self._rows.items()]
        rows.insert(0, list(next(iter(self._rows.values()))._fields))
        wide = [max(len(r[c]) for r in rows) for c in range(len(rows[0]))]
        return "\n".join("  ".join(x.ljust(w) for x, w in zip(r, wide)).rstrip() for r in rows)


def _cell(v):
    return ("yes" if v else "") if isinstance(v, bool) else "%.10g" % v if isinstance(v, float) else str(v)


def missing(name, names, what):
    import difflib
    near = difflib.get_close_matches(str(name), list(names), 3, 0.6)
    return "no %s %r%s" % (what, name, "; did you mean %s?" % " or ".join(near) if near else "")


def typed(kind, value):
    """A number from C as what the model has it as."""
    if kind == "bool":
        return value != 0.0
    return value if kind == "double" or value != value else int(value)


class Model:
    """A model that was loaded. It never changes; `run` and `start` make runs of it."""

    def __init__(self, path):
        lib = self._lib = Library(path)
        self.path = path
        self.name = text(lib.model_name())
        self.step = lib.step_seconds()

        def ports(side):
            rows = {}
            for i in range(getattr(lib, side + "_count")()):
                name, unit = (text(getattr(lib, side + f)(i)) for f in ("_name", "_unit"))
                if lib.input_type:
                    kind, doc = (text(getattr(lib, side + f)(i)) for f in ("_type", "_doc"))
                else:                       # an older export says no more than the unit
                    kind, doc = unit if unit == "string" or "#" in unit else "double", ""
                rows[name] = Port(name, unit, kind, doc)
            return Table(side, rows)
        self.inputs, self.outputs = ports("input"), ports("output")

        s = lib.create()
        if not s:
            raise MemoryError(self.name)
        try:
            settings, channels = {}, {}
            for i in range(lib.setting_count(s)):
                path, kind = lib.setting_path(s, i), text(lib.setting_type(s, i))
                name = text(path)
                value = text(lib.get_text(s, path)) if kind == "string" else typed(kind, lib.get(s, path))
                settings[name] = Setting(name, value, text(lib.setting_unit(s, i)), kind,
                                         ("setting", "initial value", "run")[lib.setting_kind(s, i)],
                                         bool(lib.setting_linked(s, i)),
                                         text(lib.setting_doc(s, i)) if lib.setting_doc else "")
            for i in range(lib.channel_count(s)):
                name = text(lib.channel_path(s, i))
                channels[name] = Channel(name, text(lib.channel_unit(s, i)), bool(lib.channel_selected(s, i)))
            self.settings, self.channels = Table("setting", settings), Table("channel", channels)
            self.duration = lib.get(s, b"sim.duration")
            if self.duration == float("inf"):       # the sim gives none
                self.duration = None
        finally:
            lib.destroy(s)

    def start(self, settings=None, inputs=None, *, detach=None, duration=None, record=None, every=None,
              settings_file=None, inputs_file=None, log_level=None):
        """A run that goes a step at a time, for use in a `with`. Its arguments are those of `run`."""
        from ._run import Simulation
        return Simulation(self, settings, inputs, detach, duration, record, every, settings_file, inputs_file, log_level)

    def run(self, settings=None, inputs=None, *, detach=None, duration=None, record=None, every=None,
            settings_file=None, inputs_file=None, log_level=None, check=True):
        """Run the model to its end, and return what it recorded.

        settings       {path: value}: a number in the setting's own unit, or text with
                       a unit, "33 (cm)". Initial values are settings too.
        inputs         {name: value}: a number; a table, (times, values), which a double
                       is interpolated in and anything else holds between rows, and whose
                       end ends the run; or a function of the time in seconds.
        detach         {path: value}: settings that follow another one, and now don't
        duration       seconds, or text with a unit. Needed if the sim gives none and no
                       table of inputs ends the run
        record         the signals to return: a path or pattern ("whl.**"), or a list of
                       them. Without it, those that the sim records, or the outputs if
                       it records none.
        every          steps from one row to the next
        settings_file  a .se-sim file, read before `settings`
        inputs_file    a CSV file for the inputs in place of the sim's; "" for none
        log_level      "trace", "debug", "info", "warn" or "error"
        check          False: a run that fails is returned too, and not raised
        """
        with self.start(settings, inputs, detach=detach, duration=duration, record=record, every=every,
                        settings_file=settings_file, inputs_file=inputs_file, log_level=log_level) as sim:
            return sim._to_end(check)

    def __repr__(self):
        return "<simengine model %s: %d inputs, %d outputs, step %g s>" % (
            self.name, len(self.inputs), len(self.outputs), self.step)

    def __reduce__(self):                   # for multiprocessing: loaded again over there
        return Model, (self.path,)
