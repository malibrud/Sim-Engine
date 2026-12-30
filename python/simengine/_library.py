"""The C interface that every model's library exports (SPECIFICATION.md section 14.2)."""
import ctypes

from ._errors import ModelError

ABI = 2
P, S, D, I, N = ctypes.c_void_p, ctypes.c_char_p, ctypes.c_double, ctypes.c_int, ctypes.c_uint64

FUNCTIONS = {
    "abi_version": (I, []), "model_name": (S, []), "step_seconds": (D, []),
    "input_count": (I, []), "input_name": (S, [I]), "input_unit": (S, [I]),
    "output_count": (I, []), "output_name": (S, [I]), "output_unit": (S, [I]),
    "create": (P, []), "destroy": (None, [P]),
    "load_settings_file": (I, [P, S]),
    "setting_count": (I, [P]), "setting_path": (S, [P, I]), "setting_kind": (I, [P, I]),
    "setting_unit": (S, [P, I]), "setting_type": (S, [P, I]),
    "setting_structural": (I, [P, I]), "setting_linked": (I, [P, I]),
    "get": (D, [P, S]), "get_text": (S, [P, S]), "set": (I, [P, S, D, I]), "set_text": (I, [P, S, S, I]),
    "channel_count": (I, [P]), "channel_path": (S, [P, I]), "channel_unit": (S, [P, I]),
    "channel_selected": (I, [P, I]),
    "record": (I, [P, S]), "record_clear": (None, [P]), "record_every": (I, [P, N]), "get_record_every": (N, [P]),
    "log_file": (I, [P, S]), "log_level": (I, [P, S]), "log_capture": (None, [P, I]),
    "log_next": (S, [P]), "log_line_level": (I, [P]), "log_line_path": (S, [P]), "log_line_time": (D, [P]),
    "inputs_file": (I, [P, S]), "get_inputs_file": (S, [P]),
    "init": (I, [P]), "error": (S, [P]),
    "set_input": (I, [P, I, D]), "set_inputs": (I, [P, P, I]), "set_input_text": (I, [P, I, S]),
    "tick": (None, [P]), "get_output": (D, [P, I]), "get_output_text": (S, [P, I]),
    "done": (I, [P]), "time": (D, [P]), "tick_index": (N, [P]), "tick_count": (N, [P]),
    "stop": (None, [P, S]), "finish": (I, [P]),
    "channel_handle": (I, [P, S]), "read": (D, [P, I]), "read_many": (I, [P, P, I, P]), "read_text": (S, [P, I]),
}
# Since sec 0.3.0 and 0.4.0. A model exported before them has None here.
LATER = {
    "reason": (S, [P]), "sample": (None, [P]),
    "input_type": (S, [I]), "input_doc": (S, [I]), "output_type": (S, [I]), "output_doc": (S, [I]),
    "setting_doc": (S, [P, I]),
}


class Library:
    def __init__(self, path):
        self.path = path
        try:
            dll = ctypes.CDLL(path)
        except OSError as e:
            raise ModelError("can't load %s: %s" % (path, e)) from None
        for name, (result, takes) in {**FUNCTIONS, **LATER}.items():
            f = getattr(dll, "se_" + name, None)
            if f is None and name not in LATER:
                raise ModelError("%s is not a sim-engine model: it has no se_%s" % (path, name))
            if f is not None:
                f.restype, f.argtypes = result, takes
            setattr(self, name, f)
        if self.abi_version() != ABI:
            raise ModelError("%s has version %d of the C interface, and this package knows %d; export it again"
                             % (path, self.abi_version(), ABI))


def text(s):
    return s.decode("utf-8", "replace") if s else ""
