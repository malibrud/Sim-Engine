// ─────────────────────────────────────────────────────────────────────────────
//  The intermediate model — what stages 3, 4 and 5 build and stage 6 emits.
//
//  Two layers, matching the stage boundaries of SPECIFICATION.md §1.3:
//
//    Program   stage 3.  Definitions, resolved. Still hierarchical, still
//              symbolic: this is the .se files with every name bound.
//    Model     stages 4-5.  The FLAT runtime model. Composites are gone (§15.2),
//              settings are numbers, wires are producer/consumer pairs, states
//              own slots, and the leaves are in topological order.
//
//  Nothing here holds a unit expression: units are evaluated once, at the
//  boundary between the two layers, and every `Unit` below is the evaluated
//  form. What survives into stage 6 is a number plus a spelling (§15.6).
// ─────────────────────────────────────────────────────────────────────────────
#ifndef SE_MODEL_HPP
#define SE_MODEL_HPP

#include <limits>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

#include "ast.hpp"
#include "diag.hpp"
#include "units.hpp"

namespace se {

// §6.11 — a C++20 keyword or alternative token, which the generated code cannot
// use as a name. The DSL reserves only its own words (Appendix B), and a name
// the generator spells verbatim — a member, a field, an enumerator, a
// definition, a package segment — reaches the C++ compiler as written, so
// without this check `settings { new: ... }` is accepted here and fails there.
inline bool is_cpp_keyword(const std::string& n) {
    static const std::set<std::string> kw = {
        "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool",
        "break", "case", "catch", "char", "char8_t", "char16_t", "char32_t", "class",
        "compl", "concept", "const", "consteval", "constexpr", "constinit", "const_cast",
        "continue", "co_await", "co_return", "co_yield", "decltype", "default", "delete",
        "do", "double", "dynamic_cast", "else", "enum", "explicit", "export", "extern",
        "false", "float", "for", "friend", "goto", "if", "inline", "int", "long",
        "mutable", "namespace", "new", "noexcept", "not", "not_eq", "nullptr", "operator",
        "or", "or_eq", "private", "protected", "public", "register", "reinterpret_cast",
        "requires", "return", "short", "signed", "sizeof", "static", "static_assert",
        "static_cast", "struct", "switch", "template", "this", "thread_local", "throw",
        "true", "try", "typedef", "typeid", "typename", "union", "unsigned", "using",
        "virtual", "void", "volatile", "wchar_t", "while", "xor", "xor_eq"};
    return kw.count(n) != 0;
}

// §6.11 / I5 — a name that means something else where a leaf's identifier is
// used: a member of the generated `Sim::Impl`, or a parameter or local of one
// of its functions that also names leaves. An instance called `x` or `time` is
// as legal as one called `delete`, and the generator steps around it the same
// way. `errno`, `near` and `far` are macros, the last two from the Windows
// headers `se.net` includes.
//
// A new member of Sim::Impl, or a new local in a function that names leaves,
// belongs in this list, unless it begins `se_`, which the generator keeps for
// itself wholesale (elaborate.cpp). tests/run.ps1 names instances after every
// identifier in the generated Sim::Impl and compiles them, so a name missing
// here fails the suite.
inline bool is_generated_name(const std::string& n) {
    static const std::set<std::string> taken = {
        "a", "accept_settings", "apply_initial_conditions", "assign", "bind",
        "bind_discrete_array", "bind_state", "channel", "channel_extent", "channel_handle",
        "channel_is_text", "channel_str", "channels_list", "check_columns", "check_cuts",
        "config_error", "configure", "configure_run", "configuring", "count", "ctx",
        "default_config", "derivatives", "detach_at_generation", "dis", "dis_arr",
        "Discrete", "discrete_array_map", "discrete_array_size", "discrete_map", "done",
        "drive_inputs", "dump_settings", "element_base", "element_extent", "errno", "error",
        "exit_code", "far", "fin", "final_all", "finish", "Finite", "finite_map", "fnx",
        "get", "get_text", "handle_value", "i", "Impl", "InitialConditions", "input_rows",
        "inputs_clear", "inputs_file", "inputs_hold", "integrate", "list_signals", "load_inputs", "load_settings",
        "load_settings_file", "log_file", "log_file_name", "log_level", "n", "n_dstates",
        "n_states", "near", "next_tick", "nxt", "nxt_arr", "output_pass",
        "output_pass_minor", "publish_outputs", "publish_settings", "px", "pxd", "read",
        "read_text", "record", "record_clear", "record_every", "record_file",
        "record_file_name", "record_open", "record_row", "resolve_settings", "row",
        "sample", "sample_handles", "seed_next", "set", "set_text", "setting_rows", "settings_list",
        "settle", "settle_columns", "sig", "signal_map", "Signals", "Sim", "start",
        "state_map", "state_size", "step_seconds", "stop", "sync_realtime", "t", "tables",
        "text_of", "tick", "tick_index", "time", "v", "value_of", "x", "xd", "xnx"};
    return taken.count(n) != 0;
}

// ═════════════════════════════════════════════════════════════════════════════
//  Stage 3 — the resolved program
// ═════════════════════════════════════════════════════════════════════════════

struct RecordInfo;
struct EnumInfo;
struct NodeInfo;

// A `.se` file that has been located, read, parsed and had its imports bound.
struct FileInfo {
    std::string path;                  // as opened, for diagnostics and `#line`
    std::string package;               // dotted
    std::unique_ptr<Source> src;
    std::unique_ptr<ast::ModelFile> ast;

    // §2.4. Per-symbol imports bind a bare name to a fully-qualified one;
    // alias imports bind a last segment to a package path.
    std::map<std::string, std::string> symbol_imports;
    std::map<std::string, std::string> alias_imports;

    // The public declaration's name — also the namespace under which this
    // file's private declarations are emitted, which is what keeps two
    // same-named private helpers in one package from colliding in C++.
    std::string public_name;
};

// A resolved scalar-or-record type at a port, field, var or state.
//
// §5.2a — an enum is a scalar here, not a third shape: it occupies one member,
// travels a wire by value and has no fields, so every path that treats a
// scalar as one value is already right for it. `scalar` is its C++ name and
// `unit` is dimensionless; `enm` is what tells it apart, and is checked only
// where an enum genuinely differs — a §7 site, a wire, a printed literal.
struct Type {
    bool is_record = false;
    const RecordInfo* record = nullptr;   // record
    const EnumInfo* enm = nullptr;        // §5.2a — an enum, else null
    Unit unit;                            // scalar — evaluated
    std::string scalar = "double";        // scalar — the C++ spelling
    // §5.2 — a parametric record binds its units at the REFERENCE, so the
    // arguments belong to this use of the type, not to the type. They may
    // themselves be parametric (`Vec3(A*B)` inside a node with `units {A; B;}`),
    // in which case they are bound again when that node is instantiated.
    std::vector<Unit> unit_args;
    // §5.1a — a buffer is a scalar here for the same reason an enum is: one
    // member, no fields, carried by value through every path that treats a
    // scalar as one thing. `scalar` is its C++ spelling, `se_rt::buffer<N>`
    // for storage and `se_rt::buffer_view` for a reader (capacity 0), and
    // `unit` is dimensionless, so no wire ever converts one.
    bool buffer = false;
    // §5.1b — bounded text, the same shape: `se_rt::string<N>` for storage,
    // `std::string_view` for a reader (capacity 0). `capacity` is shared.
    bool text = false;
    long capacity = 0;
    Loc loc;

    const char* cpp() const { return scalar.c_str(); }
};

// §5.1a / §5.1b — how the DSL spells a buffer or string type, for
// diagnostics, the manifest, the topology page and a recorded column's header.
inline std::string bounded_label(const Type& t) {
    const char* name = t.text ? "string" : "buffer";
    return t.capacity > 0 ? std::string(name) + "(" + std::to_string(t.capacity) + ")" : name;
}
inline std::string buffer_label(const Type& t) { return bounded_label(t); }

// §5.1b — `text` as a C++ string literal: every byte the same, whatever it
// is. A control character is written as a three-digit octal escape, so a
// digit that follows can never extend it.
inline std::string cpp_string(const std::string& text) {
    static const char* const kOct = "01234567";
    std::string out = "\"";
    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += ch;
        } else if (ch == '\n') {
            out += "\\n";
        } else if (ch == '\t') {
            out += "\\t";
        } else if (c < 0x20 || c == 0x7f) {
            out += '\\';
            out += kOct[(c >> 6) & 7];
            out += kOct[(c >> 3) & 7];
            out += kOct[c & 7];
        } else {
            out += ch;
        }
    }
    return out + "\"";
}

struct Field {
    std::string name;
    Type type;
    // §6.4a — `[expr]` on a `var`. Null everywhere else: a port and a
    // record field are both in the signal block, and a run-time-sized member
    // would destroy the `offsetof` property it rests on (§15.5).
    const ast::Expr* extent = nullptr;
    Loc extent_loc;
    Loc loc;
};

struct RecordInfo {
    std::string fq;                    // "drivetrain.WheelState"
    std::string cpp_name;              // "drivetrain::WheelState"
    const ast::TypeDef* def = nullptr;
    const FileInfo* file = nullptr;
    // §5.2 — the record's own unit parameters, in declaration order. A field
    // declared `(U)` carries `param_exp` indexed against this list, exactly as a
    // node's ports do (§6.2a); `unit_bind` substitutes at each reference.
    std::vector<std::string> unit_params;
    std::vector<Field> fields;
    bool resolved = false;             // guards the §5.2 cycle check
    bool resolving = false;
};

// §5.2a. Nothing in an enum refers to anything else, so unlike a record it
// needs no cycle guard and no emission order of its own.
struct EnumInfo {
    std::string fq;                    // "device.LinkState"
    std::string cpp_name;              // "device::LinkState"
    const ast::EnumDef* def = nullptr;
    const FileInfo* file = nullptr;
    struct Value {
        std::string name;
        long value = 0;
    };
    std::vector<Value> values;         // declaration order

    const Value* find(const std::string& name) const {
        for (const Value& v : values)
            if (v.name == name) return &v;
        return nullptr;
    }
    const Value* find(long value) const {
        for (const Value& v : values)
            if (v.value == value) return &v;
        return nullptr;
    }
    // "IDLE, CONNECTING, CONNECTED, FAULT" — for a diagnostic's note.
    std::string names() const {
        std::string s;
        for (std::size_t i = 0; i < values.size(); ++i) s += (i ? ", " : "") + values[i].name;
        return s;
    }
};

// §5.2/§6.2a — a parametric type binds its units at the site that references
// it, so a declared type only becomes concrete once that site's arguments are
// substituted in. A scalar binds its own unit; a record binds the arguments it
// passes on, leaving its fields alone — those live in the record's own scope.
inline Type bind_type(const Type& t, const std::vector<Unit>& binding) {
    if (binding.empty()) return t;
    Type r = t;
    if (t.is_record) {
        for (Unit& u : r.unit_args) u = unit_bind(u, binding);
    } else {
        r.unit = unit_bind(t.unit, binding);
    }
    return r;
}

// The type of field `f` as seen through the reference `rec`. Descending a
// nested record threads that record's already-substituted arguments down, which
// is what makes `type Pose { p: Vec3(U); }` work.
inline Type field_type(const Type& rec, const Field& f) {
    return bind_type(f.type, rec.unit_args);
}

struct NodeInfo {
    std::string fq;                    // "drivetrain.Wheel"
    std::string cpp_name;              // "drivetrain::Wheel"
    const ast::NodeDef* def = nullptr;
    const FileInfo* file = nullptr;
    bool composite = false;

    // §6.2a — unit parameters in declaration order. This is the index space
    // `Unit::param_exp` is keyed by, and the order an instantiation's bindings
    // are resolved against. Empty for every non-parametric node.
    std::vector<std::string> unit_params;

    std::vector<Field> inputs;
    std::vector<Field> outputs;
    std::vector<Field> vars;

    struct SettingInfo {
        std::string name;
        Type type;
        const ast::Expr* default_value = nullptr;   // null when required
        Loc loc;
    };
    std::vector<SettingInfo> settings;

    struct StateInfo {
        std::string name;
        ast::StateKind kind = ast::StateKind::Discrete;
        Type type;
        Unit der_unit;                 // §4.3 — derived, never declared
        const ast::Expr* initial = nullptr;
        // §6.4a - the extent, unevaluated. It is a §7 expression that does
        // not settle until configuration, so nothing here is a size.
        const ast::Expr* extent = nullptr;
        Loc extent_loc;
        Loc loc;
    };
    std::vector<StateInfo> states;

    // Instances, by name, resolved to their definitions (composites only).
    std::map<std::string, const NodeInfo*> children;

    // §8.3a — one per output method, in declaration order. `writes` is what
    // the method writes: the names a group lists, or, for the bare
    // `output()`, every output no group names. `cpp` is the member it lowers
    // to (§15.4), and `grouped` says whether any method names its outputs —
    // without groups the bare one keeps today's `In_output` and `Out&`.
    struct OutputGroup {
        const ast::Method* method = nullptr;
        std::vector<std::string> writes;
        std::string cpp;   // "output", or "output_<first>"
        bool writes_port(const std::string& p) const {
            for (const std::string& w : writes)
                if (w == p) return true;
            return false;
        }
    };
    std::vector<OutputGroup> out_groups;
    bool grouped = false;

    const ast::Method* method(ast::Method::Which w) const;
    const Field* input(const std::string& n) const;
    const Field* output(const std::string& n) const;
    const StateInfo* state(const std::string& n) const;
    const SettingInfo* setting(const std::string& n) const;
    bool has_kind(ast::StateKind k) const;
    bool has_continuous() const { return has_kind(ast::StateKind::Continuous); }
    bool has_discrete() const { return has_kind(ast::StateKind::Discrete); }
    bool has_finite() const { return has_kind(ast::StateKind::Finite); }
};

struct Program {
    std::vector<std::unique_ptr<FileInfo>> files;
    std::map<std::string, std::unique_ptr<RecordInfo>> records;   // by fq
    std::map<std::string, std::unique_ptr<EnumInfo>> enums;       // by fq, §5.2a
    std::vector<const EnumInfo*> enum_order;                      // first reference first
    std::map<std::string, std::unique_ptr<NodeInfo>> nodes;       // by fq
    // Records in a valid emission order: a record precedes every record that
    // contains it.
    std::vector<const RecordInfo*> record_order;
    // Build primitives, aggregated and de-duplicated in first-appearance order.
    std::vector<ast::BuildStmt> build;
};

// ═════════════════════════════════════════════════════════════════════════════
//  Stages 4-5 — the flat model
// ═════════════════════════════════════════════════════════════════════════════

// One elaborated setting value. `value` is already in `unit`, post-conversion,
// which is exactly what §15.6 promises the manifest reader.
struct SettingValue {
    // §6.2c — the leaf, dotted for a record setting: "offset.x". Both consumers
    // want it that way: it is the tail of the §13.2 override path, and it is the
    // key a child's flow-down expression names as `param.offset.x`.
    std::string name;
    Unit unit;
    std::string scalar;
    double value = 0.0;
    const EnumInfo* enm = nullptr;     // §5.2a — `value` is an enumerator's
    bool is_text = false;              // §5.1b — a string setting; `text` is its value
    long capacity = 0;
    std::string text;
};

// One piece of an emitted §7 expression (§15.5). A setting reference cannot be
// rendered when the expression is built: it needs the owning node's C++
// identifier, and those are assigned only after the whole hierarchy is known,
// behind a collision-dedup pass. So a reference stays symbolic — owner path plus
// setting name — and stage 6 renders it once identifiers exist.
//
// Two kinds suffice because §6.2, §6.9.1 and §6.9.2 between them guarantee that
// a reference is only ever to a setting of the node being elaborated or of its
// parent: `param.*` reaches the same node, a flow-down binding is evaluated in
// the parent's scope, and a `param` wire endpoint names the enclosing
// composite's own setting. There is no third case to represent.
struct ExprTok {
    enum class Kind { Text, Param };
    Kind kind = Kind::Text;
    std::string text;    // Text: literal C++. Param: the setting's name.
    std::string owner;   // Param: model path of the node holding it, "" at root.
};

using ExprCode = std::vector<ExprTok>;

// §6.2b — one assignment in the configuration program. The program is the whole
// settings graph flattened into dependency order at elaboration, so the runtime
// performs no sorting and holds no graph: `resolve_settings()` is a straight
// sequence of these (§15.5).
//
// Composites appear here as well as leaves, which is the one place a composite
// leaves a runtime trace: its settings are the inputs to its own flow-down
// expressions, so overriding `front.left.mass` has something to flow through.
struct SettingSlot {
    std::string path;        // root-relative, §13.2: "fl.whl.inertia"
    std::string owner;       // the node holding it: "fl.whl" ("" at the root)
    // §6.2c — the LEAF, which for a record setting is a dotted path into it:
    // "inertia", or "offset.x". This is the right spelling in all three places
    // it is used — the §13.2 override path, the §15.6 manifest row, and C++
    // member access in `resolve_settings` — because a record lowers to a struct
    // whose members carry the field names verbatim.
    std::string name;
    // The setting the leaf belongs to, and its declared type. A dotted `name` is
    // not a declarable member name, so a composite's parameter struct declares
    // `decl_type decl` once and every leaf addresses into it (§15.5).
    std::string decl;        // "inertia" | "offset"
    Type decl_type;          // unit-substituted, as declared
    std::string pin;         // the pinned-flag member guarding it
    Unit unit;
    std::string scalar;      // "double" / "int" / an enum's C++ name
    const EnumInfo* enm = nullptr;   // §5.2a — an enum setting
    double value = 0.0;      // what elaboration computed — the dump's starting point
    bool is_text = false;    // §5.1b — a string setting: `text` is the value,
    long capacity = 0;       // and `capacity` its size in bytes
    std::string text;
    ExprCode expr;           // emitted right-hand side, references unresolved
    bool constant = true;    // `expr` is a literal; nothing upstream can move it
    bool structural = false; // fixed at elaboration (§6.2); refused on load
    // §13.3 — `expr` reads another setting, so an override cuts a link and has
    // to be written `detach`. `link` names what it reads: "wash.tltGain".
    bool linked = false;
    std::string link;
    // An override `sec` saw cut the link: `expr` is still the link, so the
    // setting stays linked in the binary, and `preset` is the override's value,
    // pinned before the first resolve.
    bool preset = false;
    ExprCode preset_expr;
    // For an editor: the file whose text gives the value (an override's, the
    // parent's where it binds the setting, else the node's own), and the file
    // that says the node is there.
    std::string given_in;
    std::string placed_in;
};

// §6.4a — an extent on a state or a var. The expression is not evaluated
// until configuration (§6.2b step 4), so what reaches stage 6 is emittable
// code, not a size: `dflt` is only what the elaborated defaults happen to give
// it, kept for diagnostics and for the manifest's default column.
struct Extent {
    bool present = false;
    ExprCode expr;                     // emitted into Sim::configure()
    std::string text;                  // as written, for the manifest (§15.6)
    double dflt = 0.0;
};

struct StateSlot {
    std::string name;
    ast::StateKind kind = ast::StateKind::Discrete;
    Unit unit;
    Unit der_unit;
    std::string scalar;
    const EnumInfo* enm = nullptr;     // §5.2a — an enum state
    double initial = 0.0;
    // §13.4 — a default that reads a setting: the initial value is linked, as a
    // derived setting is, and `expr` is emitted to follow it. `preset` is an
    // override `sec` saw cut that link; `initial` is then the override's value.
    ExprCode expr;
    bool linked = false;
    std::string link;                  // what it reads: "pid.integral0"
    bool preset = false;
    std::string given_in;              // as a setting's
    std::string placed_in;
    std::size_t slot = 0;              // index into Sim::x — continuous only
    // §6.4a — when the model has any array-shaped state, EVERY state's
    // position is settled at configuration rather than here, and `slot` gives
    // way to `off`: an index into the generated offset table, one entry per
    // state declaration, scalar states included with an extent of one.
    Extent extent;
    std::size_t off = 0;
    // §13.4 — per-element initial conditions from a settings source. A
    // scalar state rides `initial`; an array state has no aggregate value to
    // override, so its ICs arrive one index at a time.
    struct ElementIC {
        std::size_t index = 0;
        double value = 0.0;
    };
    std::vector<ElementIC> element_ic;
};

// §6.5 — an array-shaped var. Node-private storage, so the node sizes and
// owns it (Appendix C 8a): it is the one allocation in the lowering, and it
// happens once, at configuration.
struct ArrayVar {
    std::string name;
    Extent extent;
};

// Where a leaf input's value comes from. A wire is not its own variable
// (§15.3): it names the producer's `Out` member, plus any unit conversion the
// two declared units imply, folded to a constant.
// One field's affine conversion. A record wire carries one of these per leaf
// scalar field, flattened depth-first in declaration order, because §5.2 binds
// a parametric record's units at the reference and the two ends of a wire may
// therefore have bound them differently.
struct FieldConv {
    double scale = 1.0;
    double offset = 0.0;
    bool converts() const { return scale != 1.0 || offset != 0.0; }
};

struct InputSource {
    // §6.9.2 — `Param` is a setting of an enclosing composite wired straight to
    // this input. It materialises no storage and no schedule edge: the setting
    // is already a live C++ member (§6.2b), so the reference is rendered inline
    // into the `In` view exactly as a producer's `Out` member would be.
    //
    // §6.9.2 — `Const` is a literal wired straight to this input. It shares
    // `Param`'s shape — no storage, no schedule edge — and differs in exactly
    // one way: it is FOLDED at elaboration rather than emitted as a reference.
    // A setting can be overridden at configuration and so must stay live; a
    // literal has nothing to override, which is what keeps ports out of the
    // configuration schema (§15.6).
    enum class Kind { Leaf, Boundary, Param, Const };
    Kind kind = Kind::Leaf;
    std::size_t producer = 0;          // index into Model::leaves
    std::string port;                  // producer's output port
    std::string boundary;              // Kind::Boundary — the Sim member name
    ExprCode expr;                     // Kind::Param — rendered by stage 6
    // Kind::Const — already in the destination's unit, every hop's conversion
    // folded in, so `scale`/`offset` below are the identity for this kind.
    double value = 0.0;
    bool is_text = false;              // §5.1b — a string literal, `text`
    std::string text;
    double scale = 1.0;                // scalar: consumer_value = scale * x + offset
    double offset = 0.0;
    // Record ports only; empty for a scalar. Same flattening order the emitter
    // walks when it writes the brace initialiser.
    std::vector<FieldConv> field_convs;
    // The composite ports the wire passes through on its way here, source end
    // first: "pt.trans.w_e", "pt.trans.left.w_e". Flattening needs none of
    // them; the topology page draws a collapsed composite by them.
    std::vector<std::string> via;
    bool converts() const {
        if (scale != 1.0 || offset != 0.0) return true;
        for (const FieldConv& f : field_convs)
            if (f.converts()) return true;
        return false;
    }
};

struct Leaf {
    std::string path;                  // model path, root-relative: "fl.whl"
    std::string ident;                 // generated C++ member base: "fl_whl"
    const NodeInfo* node = nullptr;

    std::vector<SettingValue> settings;
    std::vector<StateSlot> states;
    std::vector<ArrayVar> array_vars;            // §6.5, in declaration order
    std::map<std::string, InputSource> inputs;   // by port name

    // §6.2a — the definition's ports with every unit parameter substituted.
    // Identical to `node->inputs`/`node->outputs` for a non-parametric node,
    // which is almost all of them; for a parametric one this is the only place
    // the port's real unit exists, since the definition only knows `(U)`.
    std::vector<Field> ports_in;
    std::vector<Field> ports_out;

    Loc loc;                           // the instance statement

    bool has_kind(ast::StateKind k) const;
    bool has_continuous() const { return has_kind(ast::StateKind::Continuous); }
    bool has_discrete() const { return has_kind(ast::StateKind::Discrete); }
    bool has_finite() const { return has_kind(ast::StateKind::Finite); }
};

// A root port the host drives or reads (§15.6 [boundary.in] / [boundary.out]).
struct BoundaryIn {
    std::string ident;                 // "src_axle_torque"
    std::string path;                  // "src.axle_torque"
    Type type;
};

struct BoundaryOut {
    std::string path;                  // "fl.whl.ws"
    // §6.9.2 — empty when the output is driven straight by a setting: there is
    // no producing leaf, so there is no signal-block member to name. The row
    // still belongs in the manifest, which is what the host reads.
    std::string expr;                  // "fl_whl_out.ws"
    Type type;
};

// A root output PORT, as the public `Sim::Outputs` struct declares it: the
// port's own name and type, and the chain that feeds it, with every hop's
// conversion folded in — exactly what a leaf's `In` view reads (§15.3).
// `boundary_out` above names the producer's storage field by field, which is
// what the manifest wants; this names the port, which is what a host wants.
struct RootOutput {
    std::string name;                  // "ws"
    Type type;                         // as the port declares it
    bool driven = false;               // false: nothing drives it, it reads 0
    InputSource src;
};

// A channel of the recording (§13.5).
struct RecordedSignal {
    std::string path;                  // as written
    // Its identity, whatever the spelling: `plant.velocity` and
    // `plant.out.velocity` are one channel, so adding either keeps one column
    // and removing either drops it. A port and the leaf member behind it are
    // two channels, as two paths the author wrote.
    std::string key;
    std::string expr;                  // a C++ expression in Sim scope
    // §13.5 — a port path whose chain terminates on a setting (§6.9.2) cannot be
    // rendered here, for the same reason `InputSource::expr` cannot: a setting
    // reference needs the owning node's C++ identifier, and those are assigned
    // only in stage 6. When this is non-empty it IS the column, and `expr` is
    // unused.
    ExprCode code;
    Unit unit;
    // §13.5 — an enum column is its integer value, headed by the enum's name
    // where a unit would go; the manifest's `[types]` row decodes it.
    const EnumInfo* enm = nullptr;
    // §13.5 — a buffer column is its size, headed by `buffer(N)` where a unit
    // would go, and a string column its text, headed `string`. Empty for
    // every other column.
    std::string label;
    bool text = false;                 // §5.1b — `expr` is text, not a number
    // §6.4a — an element of an array state, whose index configuration checks.
    bool element = false;
    bool elem_continuous = false;
    std::size_t elem_leaf = 0;
    std::size_t elem_state = 0;
    std::size_t elem_index = 0;
    // §13.5 — the manifest's note on an array taken whole whose elements a
    // later line took out again: "except [1], [3]".
    std::string except;
};

struct LogConfig {
    bool present = false;
    std::string file;
    std::string level = "info";
    std::vector<std::pair<std::string, std::string>> levels;   // path, level
};

// §13.8 — the file that drives the root inputs, as the layers left it. The
// name is kept as written: the run opens it from its working directory.
struct InputsConfig {
    bool present = false;
    std::string file;
    std::vector<std::string> holds;   // root inputs, flattened, that hold between rows
};

struct RecordConfig {
    bool present = false;
    std::string file;
    long every = 1;
    std::vector<RecordedSignal> signals;
    // §14.1 — the same selection as rows of `Model::channels`, which is what
    // the compiled model starts from and a settings source then edits.
    // Where a line took every element of an array (§13.5), the extent is not
    // known here, so `columns` is then the edits themselves, in order, which
    // the compiled model replays once configuration settles it; otherwise it
    // is the selection, every one an add.
    struct Column {
        std::size_t row = 0;
        std::size_t index = 0;
        std::string written;           // the path as the sim wrote it
        bool all = false;              // every element; `index` unused
        bool remove = false;           // an edit that takes the channel out
    };
    std::vector<Column> columns;
};

// §13.5, §14.1 — one channel the compiled model can record: every path the
// sim could name, resolved once here so the runtime only looks it up.
struct Channel {
    std::string path;                  // canonical; an array state without its index
    RecordedSignal sig;                // how to read it; an array's reads element `i`
    bool array = false;
    std::size_t leaf = 0;              // an array: the state whose extent bounds `i`
    std::size_t state = 0;
};

// A bare spelling of a leaf member (§13.5), `whl.omega` for `whl.state.omega`.
// `other` non-empty: the spelling is ambiguous, `row` is the state and `other`
// the output it might also mean (SE0461).
struct ChannelAlias {
    std::string spelling;
    std::size_t row = 0;
    std::string other;
};

struct Model {
    std::string name;                  // the sim declaration's name
    const NodeInfo* root = nullptr;
    std::string root_namespace;        // the C++ namespace `Sim` lands in

    std::vector<Leaf> leaves;          // elaboration order
    std::vector<std::size_t> order;    // §8.5 topological order, into `leaves`
    // §8.5, §8.3a — the sort's real vertices: one output method of one leaf,
    // `group` indexing `node->out_groups`, in the order the output pass calls
    // them. A leaf with no output method is one vertex with `group == none`,
    // so `order` above — each leaf at its first vertex — still lists them all.
    struct OutputCall {
        static constexpr std::size_t none = static_cast<std::size_t>(-1);
        std::size_t leaf = 0;
        std::size_t group = none;
    };
    std::vector<OutputCall> calls;
    std::size_t n_states = 0;

    // §6.4a — two lowerings, chosen by whether ANY state carries an extent
    // (§15.5a). False is the original one: `n_states` is a compile-time
    // constant, `x` is an owned `std::array`, and binding happens in the
    // constructor. True makes every block size a configuration result and every
    // published buffer the host's, which is why the choice is model-wide rather
    // than per-state — one block cannot be half constexpr.
    bool dynamic_states = false;
    std::size_t n_cont_slots = 0;      // continuous state DECLARATIONS
    std::size_t n_disc_arr_slots = 0;  // array-shaped discrete state declarations

    // §6.4a — every element index the model names, from an IC override
    // (§13.4) or a recorded column (§13.5). None of them can be checked
    // here: the extent does not settle until configuration, and the same source
    // may be valid against one `order` and invalid against another. So the
    // check is emitted, once per reference, into `Sim::configure()`.
    struct ElementRef {
        std::string path;              // as written, for the message
        bool continuous = false;
        std::size_t off = 0;           // index into the offset/length table
        std::size_t index = 0;
    };
    std::vector<ElementRef> element_refs;

    // §6.2b — every setting in the model, composites included, in the order
    // `resolve_settings()` must assign them. Doubles as the §15.6 configuration
    // schema, so the manifest and the loader cannot disagree about what exists.
    std::vector<SettingSlot> settings;

    std::vector<BoundaryIn> boundary_in;
    std::vector<BoundaryOut> boundary_out;
    std::vector<RootOutput> root_outputs;

    double step = 1e-3;                // seconds
    double duration = std::numeric_limits<double>::infinity();   // seconds; no end if not given
    std::string solver = "rk4";

    RecordConfig record;
    LogConfig log;
    InputsConfig inputs;
    std::vector<Channel> channels;
    std::vector<ChannelAlias> channel_aliases;

    // §6.9.3 — every `group` of every composite instance, diagram-only. A
    // composite instantiated twice contributes its groups twice, once per
    // `owner`. Parents precede their children.
    struct Group {
        std::string owner;             // the composite's path, "" for the root
        std::string label;
        std::size_t parent = static_cast<std::size_t>(-1);   // npos: directly in `owner`
        std::string file;              // where the `group` keyword is
        std::uint32_t line = 0;
        std::string doc;               // its `///` block, lines joined by '\n'
        bool collapsed = false;        // §6.15 `@diagram(collapsed)`
    };
    std::vector<Group> groups;
    // Child instance path ("fl.whl", leaf or composite) -> its innermost group.
    // An instance declared outside every group has no entry.
    std::map<std::string, std::size_t> instance_group;
    // §6.15 — the paths of the composite instances the topology page opens
    // collapsed: the instance's own `@diagram` if it has one, else its
    // definition's. Never the root, which has no box to collapse.
    std::set<std::string> collapsed;
    // Every composite instance's declared ports, unit arguments bound, by the
    // instance's path. The root is not here: its ports are the boundary.
    // Diagram-only, like `groups`: the page draws a collapsed composite with
    // these rather than with the ports of the leaves inside it.
    struct CompositePorts {
        std::vector<Field> ins;
        std::vector<Field> outs;
    };
    std::map<std::string, CompositePorts> composite_ports;

    const Program* program = nullptr;
};

}  // namespace se

#endif  // SE_MODEL_HPP
