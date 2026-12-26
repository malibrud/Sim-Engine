// ─────────────────────────────────────────────────────────────────────────────
//  AST.  SPECIFICATION.md §17.
//
//  Stage 2 output: a faithful syntactic record with no name resolution, no unit
//  evaluation and no elaboration (§1.3). Unit expressions and setting
//  expressions are kept as trees rather than folded, because folding needs the
//  unit-symbol table and the setting dependency graph — both stage 4.
// ─────────────────────────────────────────────────────────────────────────────
#ifndef SE_AST_HPP
#define SE_AST_HPP

#include <memory>
#include <string>
#include <vector>

#include "diag.hpp"
#include "lexer.hpp"

namespace se {
namespace ast {

// A dotted name: `std.mech.Damper`, or a model path `front.left.mass`.
struct Path {
    std::vector<std::string> segs;
    Loc loc;

    std::string str() const {
        std::string s;
        for (std::size_t i = 0; i < segs.size(); ++i) {
            if (i) s += '.';
            s += segs[i];
        }
        return s;
    }
};

// ─── Units (§4.1) ────────────────────────────────────────────────────────────

struct UnitExpr;
using UnitPtr = std::unique_ptr<UnitExpr>;

struct UnitExpr {
    enum class Kind {
        Dimensionless,  // (-)
        One,            // the literal 1, as in (1/(kg*m^2))
        Symbol,         // kg, m, %, degC …
        Mul,
        Div,
        Pow,
    };

    Kind kind = Kind::Dimensionless;
    std::string symbol;          // Symbol
    UnitPtr lhs, rhs;            // Mul / Div
    UnitPtr base;                // Pow
    long exp_num = 1;            // Pow — rational exponent, e.g. m^(1/2)
    long exp_den = 1;
    Loc loc;
};

// ─── Expressions (§7.1) ──────────────────────────────────────────────────────

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

struct Expr {
    enum class Kind {
        Number,     // literal, with an optional unit suffix
        Param,      // param.<name>, or param.<name>.<field>… into a record (§6.2c)
        Call,       // f(args…)
        Name,       // a named constant: pi, e, inf
        Unary,      // + -
        Binary,     // + - * / ^
        Aggregate,  // { … } — a record brace list (§6.2c)
        String,     // "…" — text, only where a string is expected (§7.2b)
    };

    Kind kind = Kind::Number;
    Loc loc;

    double number = 0.0;
    std::string text;            // Number: source spelling; Param/Call/Name: the name;
                                 // String: the decoded text
    UnitPtr unit;                // Number: optional unit suffix
    char op = 0;                 // Unary / Binary
    ExprPtr lhs, rhs;            // Binary; Unary uses lhs
    std::vector<ExprPtr> args;   // Call; Aggregate: the field values, in order
    // §6.2c — an Aggregate is positional when this is empty, and named when it
    // is parallel to `args`. The two spellings never mix (SE0243), so one
    // vector being empty-or-parallel is the whole discriminator.
    std::vector<std::string> field_names;
    std::vector<Loc> field_locs;   // Aggregate: per-field, for diagnostics
};

// ─── Types (§5) ──────────────────────────────────────────────────────────────

// A port, field or var type: either `(unit): scalar` or `: RecordName`.
struct TypeRef {
    bool is_scalar = false;
    UnitPtr unit;              // scalar only
    std::string scalar;        // "double" | "float" | "int" | "bool", as written
    Path record;               // record only
    // §5.2 — unit arguments for a parametric record, positional, in the type's
    // `units` order: `force: math.Vec3(N);`. A type has no instantiation site,
    // so unlike a node's (§6.2a) these are bound at every REFERENCE.
    std::vector<UnitPtr> unit_args;
    Loc unit_args_loc;
    // §5.1a — `buffer` / `buffer(N)`. Rides the scalar shape (`is_scalar`,
    // dimensionless) since it is one member with no fields; `capacity` is 0
    // when the declaration is bare, which is what a reader writes.
    bool is_buffer = false;
    // §5.1b — `string` / `string(N)`, bounded text, the same shape as a
    // buffer: one member, dimensionless, capacity 0 when bare.
    bool is_string = false;
    long capacity = 0;
    Loc capacity_loc;
    Loc loc;
};

// ─── Declarations inside a node ──────────────────────────────────────────────

struct FieldDecl {            // inputs / outputs / vars / record fields
    std::string name;
    TypeRef type;
    // §6.4a — `[expr]`, on a `var` only. A port may not carry one (SE0234) and
    // neither may a record field: both are in the signal block, whose offsets
    // come from `offsetof` (§15.5). Null when the declaration is scalar.
    ExprPtr extent;
    Loc extent_loc;
    Loc loc;
};

struct SettingDecl {          // §6.2
    std::string name;
    TypeRef type;
    ExprPtr default_value;    // null when the setting is required
    Loc loc;
};

// §6.4 — how a state changes: it flows, it is sampled, or it jumps between
// steps as a state machine's state (§6.4c). Three kinds, and no default.
enum class StateKind { Continuous, Discrete, Finite };

inline const char* state_kind_name(StateKind k) {
    return k == StateKind::Continuous ? "continuous"
           : k == StateKind::Discrete ? "discrete"
                                      : "finite";
}

struct StateDecl {            // §6.4
    StateKind kind = StateKind::Discrete;
    std::string name;
    TypeRef type;
    ExprPtr initial;          // the declared IC
    ExprPtr extent;           // §6.4a — `[expr]`; null when the state is scalar
    Loc extent_loc;
    Loc kind_loc;
    Loc loc;
};

struct NativeDecl {           // §6.7 — the type text is verbatim C++
    std::string name;
    std::string cpp_type;
    Loc loc;
    Loc type_loc;
};

struct BuildStmt {            // §12.1
    std::string primitive;    // link | include_dir | define | cflag
    std::string argument;
    std::string when;         // platform atom, empty when unconditional
    Loc loc;
    Loc when_loc;
};

struct Method {               // §8.1
    enum class Which { Init, Output, Derivative, Next, Final };
    Which which = Which::Init;
    std::vector<std::string> params;   // the feedthrough set for output()
    std::vector<Loc> param_locs;
    // §8.3a — the outputs an output group names, between `output` and its
    // parameter list. Empty on a bare `output()` and on every other method.
    std::vector<std::string> writes;
    std::vector<Loc> write_locs;
    // §8.3a — `output default(...)`: the method that writes what no group
    // names. Its `writes` stays empty; the resolver fills its share.
    bool is_default = false;
    Verbatim body;
    Loc loc;

    const char* name() const {
        switch (which) {
            case Which::Init:       return "init";
            case Which::Output:     return "output";
            case Which::Derivative: return "derivative";
            case Which::Next:       return "next";
            case Which::Final:      return "final";
        }
        return "?";
    }
};

struct Helper {               // §11.4 — verbatim private member function
    Verbatim signature;
    Verbatim body;
    Loc loc;
};

// ─── Annotations (§6.15) ─────────────────────────────────────────────────────

// One argument of an annotation: a bare flag (`collapsed`) or `key = value`,
// where the value is a string, a number or an identifier.
struct AnnotationArg {
    enum class Kind { Flag, String, Number, Ident };
    std::string key;
    Kind kind = Kind::Flag;
    std::string value;            // the spelling; a string's decoded text
    Loc loc;                      // the key
};

// `@diagram(collapsed)`, kept as written for the dump. The parser checks it
// against its key table and records what it means in `DiagramHints`, which is
// all any later stage reads.
struct Annotation {
    std::string name;
    std::vector<AnnotationArg> args;
    Loc loc;                      // the `@`
};

// What `@diagram` asked for. Diagram-only: nothing but the topology outputs
// read it, so it changes no path, no generated code and no order.
struct DiagramHints {
    enum class Collapse { Unset, Collapsed, Expanded };
    Collapse collapse = Collapse::Unset;
    Loc collapse_loc;
};

// ─── Structure (§6.9) ────────────────────────────────────────────────────────

struct Binding {              // setting = expression;
    std::string name;
    ExprPtr value;
    Loc loc;
    bool detach = false;      // §13.3 — `detach name = …;`, a sim file's root block only
};

struct Instance {             // node whl : Wheel { … };
    std::string name;
    Path definition;
    // §6.2a — unit arguments, positional, in the definition's `units` order:
    // `node hp : Biquad (m/s^2) { … };`. They sit after the definition path
    // rather than inside the brace list because nothing else may follow that
    // path, so a `(` here needs no lookahead. Inside the braces `U = (m/s^2)`
    // would be indistinguishable from a parenthesised setting expression such
    // as `mass = (total / 4)`.
    std::vector<UnitPtr> unit_args;
    Loc unit_args_loc;
    std::vector<Binding> bindings;
    Loc loc;
    // §6.9.3 — the innermost `group` this instance was declared in, as an
    // index into the enclosing `Structure::groups`, or npos. Diagram-only:
    // nothing but the topology printers reads it.
    std::size_t group = static_cast<std::size_t>(-1);
    std::vector<Annotation> annotations;     // §6.15
    DiagramHints diagram;
};

// §3.6 — `text` as the language writes it: in double quotes, with exactly
// the escapes the lexer reads, so it lexes back to the same characters.
inline std::string string_literal(const std::string& text) {
    std::string out = "\"";
    for (char c : text) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\0': out += "\\0"; break;
            default:   out += c;
        }
    }
    return out + "\"";
}

struct Endpoint {             // self.port | instance.port | instance.rec.field | 0.0 (m)
    bool is_self = false;
    std::vector<std::string> segs;   // excludes the `self` head
    Loc loc;

    // §6.9.2 — a literal as a wire SOURCE. `segs` is empty and `is_self` false,
    // which no other endpoint the parser produces can be.
    //
    // The unit is a `shared_ptr` and not a `UnitPtr` because an `Endpoint` must
    // stay copyable: `parse_wire_stmt` desugars a chain by copying each interior
    // endpoint into two wires. Nothing mutates a unit after parsing, so sharing
    // one is sound.
    bool is_literal = false;
    bool is_text = false;                   // §5.1b — a string literal; `str` holds it
    double value = 0.0;
    std::string str_value;                  // is_text: the decoded text
    std::string text;                       // the source spelling, for diagnostics
    std::shared_ptr<UnitExpr> unit;         // null when the literal is bare (§7.2)

    std::string str() const {
        if (is_literal) return text;
        std::string s = is_self ? "self" : "";
        for (std::size_t i = 0; i < segs.size(); ++i) {
            if (i || is_self) s += '.';
            s += segs[i];
        }
        return s;
    }
};

struct Wire {                 // source --> dest, dest, …;
    Endpoint source;
    std::vector<Endpoint> dests;
    Loc loc;
};

// §6.9.3 — `group "Tilt Channel" { … }`: a labelled box on the topology
// diagram and nothing else. Its instances and wires stay in the flat lists
// below, each instance pointing at its innermost group, so no stage that
// resolves or elaborates a composite has to know groups exist.
struct Group {
    std::string label;
    std::size_t parent = static_cast<std::size_t>(-1);   // npos: directly in `structure`
    Loc loc;                                             // the `group` keyword
    std::vector<Annotation> annotations;                 // §6.15
    DiagramHints diagram;
    // The line the declaration begins on: its first annotation's, else the
    // keyword's. A `///` attaches here (§3.2).
    std::uint32_t start_line = 0;
};

struct Structure {
    std::vector<Instance> instances;
    std::vector<Wire> wires;
    std::vector<Group> groups;          // parents before children
};

// §6.9.4 — `sum at 4, 2;`: where a drawing puts a child, in grid units. Read by
// drawing tools only; nothing that resolves or lowers a composite looks at it.
struct LayoutEntry {
    std::string name;
    int x = 0, y = 0;
    Loc loc;                   // the name
    Loc x_loc, y_loc;          // each number with its sign, so a tool can rewrite just that
};
struct Layout {
    std::vector<LayoutEntry> entries;
    Loc close;                 // the closing `}`
};

// Presence + location of an at-most-once section (§6, SE0220).
struct SectionMark {
    bool present = false;
    Loc loc;
};

// ─── Tests (§6.13) ───────────────────────────────────────────────────────────

// One column of a set header: `step`, or an accessor such as `out.q.w`. `ns` is
// the accessor's namespace and `segs` the member path under it, so `out.q.w`
// is ns "out", segs {"q", "w"}. An element index rides on its segment as
// `w1[3]`, exactly as a recorded column's does (§13.5).
struct TestColumn {
    bool is_step = false;
    std::string ns;
    std::vector<std::string> segs;
    Loc loc;

    std::string str() const {
        if (is_step) return "step";
        std::string s = ns;
        for (const std::string& g : segs) s += "." + g;
        return s;
    }
};

struct TestRow {
    std::vector<ExprPtr> cells;
    std::string label;
    Loc label_loc;
    Loc loc;
};

struct TestSet {
    std::string claim;
    Loc claim_loc;
    std::vector<TestColumn> given;
    std::vector<TestColumn> expected;
    bool approx = false;       // `~=` rather than `=`
    Loc op_loc;
    ExprPtr within;            // required with `~=`, forbidden with `=` (SE0272)
    std::vector<TestRow> rows;
    Loc loc;
};

struct UnitBinding {           // `U = m/s^2;` in a tests preamble
    std::string name;
    UnitPtr unit;
    Loc loc;
};

struct TestsSection {
    bool has_step = false;
    ExprPtr step;
    Loc step_loc;
    SectionMark sec_units, sec_settings;
    std::vector<UnitBinding> units;
    std::vector<Binding> settings;
    std::vector<TestSet> sets;
};

// ─── Definitions ─────────────────────────────────────────────────────────────

// One unit parameter — a name that stands for a unit inside a node's port,
// state and var declarations (§6.2a), or inside a record's field declarations
// (§5.2). It has no type and no default: a unit variable ranges over units, not
// values. A node binds its parameters once, at instantiation; a record binds
// them at every reference, since a record is never instantiated.
struct UnitParamDecl {
    std::string name;
    Loc loc;
};

struct TypeDef {              // §5.2
    std::string name;
    SectionMark sec_units;
    std::vector<UnitParamDecl> unit_params;
    std::vector<FieldDecl> fields;
    Loc loc;
    std::uint32_t start_line = 0;      // as `Group::start_line`
};

// §5.2a — `finite LinkState { IDLE, CONNECTING, FAULT = 15 }`. Values are
// assigned here, C's way, so every later stage reads a finished list.
struct Enumerator {
    std::string name;
    long value = 0;
    bool explicit_value = false;
    Loc loc;
};

struct EnumDef {
    std::string name;
    std::vector<Enumerator> enumerators;
    Loc loc;
    std::uint32_t start_line = 0;      // as `Group::start_line`
};

struct NodeDef {              // §6
    std::string name;
    Loc loc;
    std::vector<Annotation> annotations;     // §6.15
    DiagramHints diagram;
    std::uint32_t start_line = 0;            // as `Group::start_line`

    SectionMark sec_settings, sec_inputs, sec_outputs, sec_states, sec_vars;
    SectionMark sec_native, sec_declarations, sec_build, sec_structure;
    SectionMark sec_units;
    SectionMark sec_tests, sec_layout;
    Loc close;                               // the closing `}`

    std::vector<UnitParamDecl> unit_params;
    std::vector<SettingDecl> settings;
    std::vector<FieldDecl> inputs;
    std::vector<FieldDecl> outputs;
    std::vector<FieldDecl> vars;
    std::vector<StateDecl> states;
    std::vector<NativeDecl> natives;
    std::vector<BuildStmt> build;
    Verbatim declarations;
    Structure structure;
    Layout layout;
    std::vector<Method> methods;
    std::vector<Helper> helpers;
    // §6.13 — read only by `sec --test`; contributes nothing to a lowered model,
    // and so plays no part in `has_code()` either.
    TestsSection tests;

    // Kind inference (§6.1). Reported, not stored as a decision: stage 3 owns
    // the leaf/composite conflict check.
    bool has_code() const {
        return !methods.empty() || !helpers.empty() || sec_states.present ||
               sec_vars.present || sec_native.present || sec_declarations.present;
    }
    bool is_composite() const { return sec_structure.present; }
};

struct UseDecl {
    Path path;
    Loc loc;
};

// A `.se` file (§2.5).
struct ModelFile {
    Path package;
    bool has_package = false;
    std::vector<UseDecl> uses;
    std::vector<TypeDef> types;
    std::vector<EnumDef> enums;
    std::vector<NodeDef> nodes;
    // A package manifest (`package.se`, §2.6) carries only a file-level build
    // block and a file-level `declarations` block: the package's shared C++.
    // Stage 3 rejects the latter anywhere else (SE0322).
    std::vector<BuildStmt> build;
    SectionMark sec_build;
    Verbatim declarations;
    SectionMark sec_declarations;
    // §3.2 — the file's `///` lines, unattached. Only `sec --doc` reads them.
    std::vector<DocLine> doc_lines;
};

// ─── The sim file (§13) ──────────────────────────────────────────────────────

// §13.5 — a record body is a list of EDITS to a selection, applied in order,
// and the same body is a `.sim` entry or a settings-source section (§14).
struct RecordItem {
    enum class Kind {
        Clear,     // clear;
        Add,       // plant.out.velocity;
        Remove,    // -plant.out.velocity;
        File,      // file = "run.csv";
        Every,     // every = 10;
    };
    Kind kind = Kind::Add;
    Path path;                 // Add, Remove
    std::string file;          // File
    long every = 0;            // Every
    Loc loc;
};

struct RecordBlock {
    std::vector<RecordItem> items;
    Loc loc;
};

// §13.7 — likewise for the log: single values, last writer wins, and per-path
// thresholds in their own `levels { }`.
struct LogItem {
    enum class Kind {
        File,      // file = "run.log";
        Level,     // level = info;
        PathLevel, // levels { front.left = debug; }, one per line
    };
    Kind kind = Kind::File;
    std::string text;          // the file name, or the level
    Path path;                 // PathLevel
    Loc loc;
};

struct LogBlock {
    std::vector<LogItem> items;
    Loc loc;
};

// §13.8 — the inputs body: the file, a later line replacing an earlier one, and
// the inputs whose values hold between its rows.
struct InputsItem {
    enum class Kind {
        File,      // file = "drive.csv";
        Hold,      // hold axle_torque;
        Clear,     // clear;   every hold, and not the file
    };
    Kind kind = Kind::File;
    std::string file;          // File
    Path path;                 // Hold
    Loc loc;
};

struct InputsBlock {
    std::vector<InputsItem> items;
    Loc loc;
};

struct SimEntry {
    enum class Kind {
        Root,      // root: Vehicle { … };
        Value,     // step: 1 (ms);   every: 10;
        Word,      // solver: rk4;
        Text,      // settings: "file.settings";
        Record,
        Log,
        Inputs,
    };

    Kind kind = Kind::Value;
    std::string key;
    Loc key_loc;
    Loc loc;

    Path root;                       // Root
    std::vector<Binding> bindings;   // Root
    ExprPtr value;                   // Value
    std::string word;                // Word
    std::string text;                // Text
    RecordBlock record;              // Record
    LogBlock log;                    // Log
    InputsBlock inputs;              // Inputs
};

struct SimFile {
    std::string name;
    Loc loc;
    std::vector<SimEntry> entries;
};

// ─── The settings source (§14) ───────────────────────────────────────────────

struct Override {
    Path path;
    ExprPtr value;
    Loc loc;
    bool detach = false;      // §13.3 — `detach path = …;`: cuts the setting's link
};

struct SettingsFile {
    std::vector<Override> overrides;
    // §14 — the run's own configuration, each section in source order. A
    // binding's position among them does not matter: bindings layer per path.
    std::vector<RecordBlock> records;
    std::vector<LogBlock> logs;
    std::vector<InputsBlock> inputs;
};

}  // namespace ast
}  // namespace se

#endif  // SE_AST_HPP
