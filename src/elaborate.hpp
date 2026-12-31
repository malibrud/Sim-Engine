// ─────────────────────────────────────────────────────────────────────────────
//  Stage 4 — elaboration.  SPECIFICATION.md §7, §9.2, §13, §14.
//
//  Folds the hierarchy flat. Settings become numbers, composites evaporate,
//  wires become producer/consumer pairs with their conversion folded to a
//  constant, and states are handed slots in
//  the flat vector.
//
//  Everything here happens once, at compile time, and the language of §7 is
//  small precisely so that it can: no conditionals, no run-time signals, no
//  cross-instance references, and therefore a guaranteed-terminating evaluation
//  whose every result folds into the generated code.
// ─────────────────────────────────────────────────────────────────────────────
#ifndef SE_ELABORATE_HPP
#define SE_ELABORATE_HPP

#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "diag.hpp"
#include "model.hpp"
#include "resolve.hpp"

namespace se {

// A value in the §7 expression language: a real number with a dimension.
struct Value {
    double v = 0.0;
    Unit unit;
    // §7.2 — "a bare literal takes the unit of the site it initialises". True
    // while every literal that contributed was written without a unit suffix,
    // so `0.31` adopts `(m)` but `130 (km/h)` is converted.
    bool bare = true;

    // §15.5 — the same expression in emittable form, built by the same walk that
    // computes `v`. Keeping them in one traversal is what makes the promise in
    // §7 hold: the emitted and the evaluated reading of a §7 expression cannot
    // drift, because there is only one reading.
    ExprCode code;

    // False once anything that a configuration override could move (§6.2b) has
    // entered the expression — a `param.*`. While true the whole expression folds and
    // `cpp` is discarded in favour of the number, which is why the generated
    // code for a model that overrides nothing looks exactly as it did before
    // settings became runtime values.
    bool constant = true;

    // §4.5 — a π was multiplied or divided in, as the constant or as a number.
    // With a conversion from cycles to radians on top it is there twice.
    bool has_pi = false;

    // §7.2a — the enum this value is an enumerator of, or null for a number.
    // `v` then holds the enumerator's integer and `code` an expression of the
    // enum's C++ type, which no arithmetic may touch (SE0404).
    const EnumInfo* enm = nullptr;

    // §7.2b — text, which has no unit and no arithmetic. `text` is the value,
    // `cap` the most bytes it can be: its own length for a literal, the
    // capacity of the setting a `param.` copy reads (SE0427 compares it).
    bool is_text = false;
    std::string text;
    long cap = 0;

    // The number, its unit and whether it was written bare; every site that
    // builds a `Value` from parts then sets `code`, `constant` and `enm` by
    // name. A constructor rather than a three-field brace list, which compilers
    // flag (-Wmissing-field-initializers) for leaving the rest to defaults.
    Value() = default;
    Value(double v_, Unit unit_, bool bare_) : v(v_), unit(std::move(unit_)), bare(bare_) {}
};

// A setting whose value arrives from outside the node — a flow-down binding
// (§6.9.1) or an override (§13.3). It carries the expression as well as the
// number, because a binding that reads the parent's `param.*` has to keep
// reading it at configuration for an override of the parent to reach the child.
//
// An override is `constant`: §13.3 says a deep override detaches from the
// flow-down, so it emits as a literal and the flow-down expression is not run
// for that setting at all — the same rule at elaboration and at configuration.
struct Pin {
    // A constructor, not an aggregate: most pins are made from the first four
    // alone, and the rest default.
    Pin(double v = 0.0, ExprCode c = {}, bool k = true, std::string t = {})
        : value(v), code(std::move(c)), constant(k), text(std::move(t)) {}

    double value = 0.0;
    ExprCode code;
    bool constant = true;
    std::string text;      // §5.1b — a string setting's value

    // §13.3 — set when an override put the value here rather than a binding:
    // a sim. Whether it cuts a link
    // is only known once the node's own defaults are in scope, so settings_of()
    // decides, from these.
    bool overridden = false;
    bool detach = false;              // written `detach path = …;`
    const Source* src = nullptr;      // where the override is, for SE0462/SE0463
    Loc loc;
    // The parent's binding the override displaced, if there was one. A
    // non-constant one is a link (§6.9.1); a literal one is not.
    bool bound = false;
    ExprCode link;
    bool link_constant = true;
};

// One path-addressed value from a sim or a file it includes (§13.3), in the
// order the files apply. Last writer wins, and these are the last writer.
struct OverrideEntry {
    std::string path;              // root-relative, "" for a bare root setting
    const ast::Expr* value = nullptr;
    const Source* src = nullptr;
    Loc loc;
    bool used = false;
    bool detach = false;           // §13.3 — `detach path = …;`
};

class Elaborator {
public:
    Elaborator(Diagnostics& diag, Resolver& resolver);

    // `sim_dir` is the directory the sim lives in, where its includes are looked
    // for. Returns false if any error was reported.
    bool run(const ast::SimFile& sim, const Source& sim_src, const std::string& sim_dir,
             Model& out);

    // ─── §6.13 — node tests ──────────────────────────────────────────────────
    // A node under test is elaborated as the root of a synthesised model, and
    // unlike a sim file's root it may be parametric: the `tests { units {} }`
    // preamble binds its units exactly as an instantiation's arguments would.
    void set_root_units(std::vector<Unit> u) { root_units_ = std::move(u); }
    // The preamble's settings: the test's author configuring the node under test
    // as an instantiation does, so they are bindings and not overrides (§13.3).
    void set_root_bindings(std::vector<ast::Binding> b) { root_bindings_ = std::move(b); }
    // The model as it is: none of the values that the sim and its includes give.
    void leave_out_values() { no_values_ = true; }
    // True once any expression evaluated `sample_rate` or `time_step` — how
    // `sec --test` knows a set reached a rate-derived setting (SE0470).
    bool rate_reached() const { return rate_reached_; }

    // One scalar a test cell supplies or expects, already converted into the
    // column's declared unit.
    struct CellLeaf {
        std::string key;          // "q.w" — the member path under the namespace
        Unit unit;
        std::string scalar;
        double value = 0.0;
        const EnumInfo* enm = nullptr;   // §5.2a — `value` is this enum's
    };
    // Evaluates one cell against its column's type: a brace list destructures
    // against a record exactly as §6.2c destructures a binding, and every leaf
    // is unit-checked (SE0410) and converted by the same evaluator a setting
    // default goes through. A cell must give every field it destructures into.
    bool eval_cell(const ast::Expr* e, const Type& target, const std::string& key,
                   const Source& src, Loc loc, const std::string& what,
                   std::vector<CellLeaf>& out);

private:
    std::vector<Unit> root_units_;
    bool rate_reached_ = false;
    std::vector<ast::Binding> root_bindings_;
    bool no_values_ = false;

    // ─── The sim file ────────────────────────────────────────────────────────
    // §13.2 — the sim and what it includes, in the order they apply: a file
    // after everything it includes, and one reached twice where it came first.
    struct Layer {
        const ast::SimFile* sim;
        const Source* src;
    };
    std::vector<Layer> layers_;
    std::set<std::string> layer_files_;      // read, or being read
    std::vector<std::string> layer_chain_;   // being read, outermost first
    void add_layer(const ast::SimFile& sim, const Source& src, const std::string& dir);
    void include_file(const ast::Include& in, const Source& from, const std::string& dir);
    // The last file to write `sim.<key>`, or null.
    const ast::SimLine* sim_line(const char* key, const Source*& src) const;
    bool read_sim_lines(Model& m);
    bool time_value(const ast::Expr* e, const Source& src, const char* key, double& out);

    // ─── The §7 evaluator ────────────────────────────────────────────────────
    using Env = std::map<std::string, Value>;
    bool eval(const ast::Expr* e, const Source& src, const Env& env, Value& out);
    bool eval_call(const ast::Expr* e, const Source& src, const Env& env, Value& out);
    // `eval` at a site of type `target`. The same thing for every target but an
    // enum, where a bare name is looked up among the enumerators first (§7.2a).
    bool eval_at(const ast::Expr* e, const Type& target, const Source& src, const Env& env,
                 Value& out);
    // SE0404 if `v` is an enumerator: it reached a place only a number may go.
    bool require_number(const Value& v, const Source& src, Loc loc, const char* where);
    // Converts `v` to `target`, reporting SE0410 against `loc` if it cannot.
    // When `out_code` is given it receives the same conversion applied to the
    // expression rather than to the number (§15.5).
    bool coerce(const Value& v, const Type& target, const Source& src, Loc loc,
                const char* what, double& out, ExprCode* out_code = nullptr);

    // ─── §6.2c — record settings ─────────────────────────────────────────────
    // One scalar a setting actually carries. A scalar setting yields exactly one
    // of these, keyed by its own name, so every walk below is the walk it always
    // was; a record setting simply contributes more than one node to it.
    // Everything downstream works on leaves and never on the record: the §6.2
    // dependency sort, pinning, the configuration program, the §15.6 manifest
    // row, and the §13.2 override path.
    struct Leafling {
        std::string key;              // "gain" | "gain.x" | "seat.p.x"
        Type type;                    // scalar, unit already substituted
        const ast::Expr* expr;        // the value bound here, or null if none is
        Loc loc;                      // the value's span, or the declaration's
        Loc decl_loc;                 // the declaration's span, always
        // A shape error was already reported for this leaf's setting, so it must
        // not also be reported as unbound. One mistake, one diagnostic: a
        // three-field record that fails to destructure would otherwise answer a
        // single wrong brace list with SE0423 and three SE0420s.
        bool errored = false;
    };
    // Splits `value` across `target`'s field tree, appending one Leafling per
    // scalar leaf. A brace list is destructured HERE and never evaluated, which
    // is what keeps §7 scalar (§7.2) while a setting may be a record. Reports
    // SE0423–SE0426 and returns false on a shape error, having still produced
    // whatever leaves it could so the model stays emittable.
    bool destructure(const Type& target, const ast::Expr* value, const std::string& key,
                     Loc decl_loc, const Source& src, const std::string& what,
                     std::vector<Leafling>& out);
    // Synthesised `param.<a>.<b>` nodes for a whole-record copy. Owned here
    // because a Leafling borrows its expression and there is nothing in the AST
    // to borrow: the copy is spelled once at the source and reaches N leaves.
    std::vector<std::unique_ptr<ast::Expr>> synth_;

    // ─── Instantiation ───────────────────────────────────────────────────────
    void instantiate(const NodeInfo* def, const std::string& path,
                     std::map<std::string, Pin> pinned, const Source& src, Loc loc,
                     int depth, Model& m, std::vector<Unit> unit_binding = {});
    // §6.2a — evaluates an instance's unit arguments against the definition's
    // `units` declaration, checking arity. Empty (and silent) for a definition
    // with no unit parameters and no arguments. `parent` is the enclosing
    // composite, whose own parameters an argument may name.
    std::vector<Unit> unit_args_of(const NodeInfo* parent, const NodeInfo* child,
                                   const ast::Instance& inst, const Source& src);
    // The unit binding of the node currently being instantiated. A member for
    // the same reason `Resolver::unit_params_` is: every declared unit inside
    // the node has to be substituted, and they are reached from settings,
    // states and ports alike.
    std::vector<Unit> unit_binding_;
    Unit bound(const Unit& u) const { return unit_bind(u, unit_binding_); }
    // §5.2 — the record-aware form: a record port binds the ARGUMENTS it passes
    // to its type, so `v: Vec3(U)` in a node bound `(m/s)` becomes `Vec3(m/s)`.
    Type bound_type(const Type& t) const { return bind_type(t, unit_binding_); }

    // §10.4 — `sample_rate` / `time_step`: 1/step from the sim file, and zero
    // outside a node's settings, where neither has a value.
    double base_rate_ = 0.0;
    double sample_rate_ = 0.0;
    // Model path of the node whose settings are being evaluated — the owner
    // recorded on every `param.*` reference, since §6.2 confines those to the
    // node itself.
    std::string settings_path_;
    // Filled by `settings_of` with the node's slice of the configuration program
    // and consumed immediately by its caller, which is the only place that knows
    // where in the model this node sits.
    std::vector<SettingSlot> slots_;
    // Evaluates a node's settings: pinned values first, then the remaining
    // defaults in dependency order (§6.2), so overriding `total_mass`
    // recomputes `corner_mass` while overriding `corner_mass` pins it.
    bool settings_of(const NodeInfo* def, const std::map<std::string, Pin>& pinned,
                     const Source& src, Loc loc, std::vector<SettingValue>& out);
    void apply_overrides(const NodeInfo* def, const std::string& path,
                         std::map<std::string, Pin>& pinned);
    OverrideEntry* find_override(const std::string& path);
    // §13.3 — a `detach` with nothing to cut (SE0463). `what` finishes the
    // note: why there is no link here.
    void no_link(const Source& src, Loc loc, const std::string& path, const std::string& what);
    // A `detach` written on a binding: an instance's, or a node test's (SE0463).
    void detach_in_binding(const Source& src, const ast::Binding& b);
    // §6.4a — an extent on a state or a var. Checks what elaboration CAN
    // check (dimension always; the value only when nothing overridable feeds
    // it) and hands the rest to configuration, where the expression is
    // re-evaluated against whatever a §14 source moved.
    bool extent_of(const ast::Expr* e, Loc loc, const Source& src, const Env& env,
                   const std::string& what, Extent& out);

    // ─── Wires ───────────────────────────────────────────────────────────────
    // One hop of a wire, recorded while the composite is walked and replayed
    // when a leaf input is resolved.
    struct Hop {
        std::string source;        // the producing endpoint's path
        double scale = 1.0;
        double offset = 0.0;
        // Record ports only — one entry per leaf scalar field. Every hop on one
        // chain carries the same record type, so these compose element-wise
        // exactly as `scale`/`offset` do for a scalar.
        std::vector<FieldConv> field_convs;
        // §13.5 — the DESTINATION port's declared type, unit already
        // substituted. A recorded port path reports the unit of the port it
        // names, not of the storage it lands on, and after flattening this is
        // the only place that unit survives.
        Type dest_type;
        Loc loc;
        const Source* src = nullptr;
    };
    // §6.9.2 — a setting wired as a source. Keyed in `setting_sources_` by
    // `<composite path>.param.<dotted setting>`, which cannot collide with any
    // port path because no member may be named `param` (§6.11).
    struct ParamSource {
        std::string owner;         // model path of the composite holding it
        std::string name;          // the leaf, dotted: "grav" | "grav.z"
    };
    // `child_binding` maps a child instance name to its §6.2a unit arguments.
    // Passed in rather than recomputed so arity errors are reported once.
    void collect_wires(const NodeInfo* def, const std::string& path, Model& m,
                       const std::map<std::string, std::vector<Unit>>& child_binding);
    bool port_conversion(const Field& from, const Field& to, const Source& src, Loc loc,
                         double& scale, double& offset, std::vector<FieldConv>& field_convs);
    void resolve_inputs(Model& m);
    // Chases the producer chain from a wire-DESTINATION key to whatever
    // actually holds the value, composing every hop's conversion on the way.
    // One walk serves both callers, because they ask the same question: a port
    // is not storage after flattening — a composite evaporates and a wire
    // coincides with the producer's member (§15.3) — so "what is at this port"
    // is always "what does this chain end on". `dead_end` receives the last key
    // reached, which is what a `nothing drives this` diagnostic has to name.
    bool trace_source(const std::string& key, InputSource& out,
                      std::string& dead_end) const;
    void resolve_boundary(const NodeInfo* root, Model& m);

    // ─── Recording and logging ───────────────────────────────────────────────
    // §13.5 — one recordable path, resolved as a column; false, with the
    // diagnostic reported, when it names none.
    bool resolve_signal(const ast::Path& p, const Source& src, Model& m, RecordedSignal& out);
    // §13.2 — the bodies in layering order: an included file's before those of
    // the file that includes it. Each applies its edits in turn.
    struct RecordLayer {
        const ast::RecordBlock* block;
        const Source* src;
    };
    struct LogLayer {
        const ast::LogBlock* block;
        const Source* src;
    };
    struct InputsLayer {
        const ast::InputsBlock* block;
        const Source* src;
    };
    void resolve_record(const std::vector<RecordLayer>& layers, Model& m);
    // §13.5 — one `path;` or `-path;` since the last `clear;`. A path is
    // resolved as it is read; a pattern (`wash.aout.*`, `bw.state.w1[*]`)
    // waits for the channel table it is matched against.
    struct RecordPick {
        bool remove = false;
        bool pattern = false;
        ast::Path path;                // a pattern, as written
        const Source* src = nullptr;
        RecordedSignal sig;            // a path, resolved
    };
    std::vector<RecordPick> record_picks_;
    // The picks as rows of the table: Model::record's columns and signals.
    void select_record(Model& m);
    void resolve_log(const std::vector<LogLayer>& layers, Model& m);
    // §13.8 — the inputs file, and the root inputs that hold between its rows.
    void resolve_inputs_file(const std::vector<InputsLayer>& layers, Model& m);
    // §14.1 — every recordable channel, and the selection as rows of them.
    void build_channels(const Source& src, Model& m);

    Diagnostics& diag_;
    Resolver& resolver_;

    std::vector<OverrideEntry> overrides_;
    // The included files, whose Source and AST the layers point into.
    std::vector<std::unique_ptr<Source>> include_srcs_;
    std::vector<std::unique_ptr<ast::SimFile>> include_asts_;

    std::map<std::string, Hop> producers_;              // dest path -> hop
    std::map<std::string, std::pair<std::size_t, std::string>> leaf_outputs_;
    std::map<std::string, ParamSource> setting_sources_;   // §6.9.2
    // §6.9.2 — a literal wired as a source, keyed by
    // `<composite path>.#lit@<byte offset>`. The offset is what makes two
    // `0.0 -->` wires in one composite distinct keys, and `#` cannot occur in
    // an identifier, so no port path can collide with one. The value is held in
    // the SOURCE's unit; a bare literal has none of its own (§7.2 gives it the
    // site's), so for one the source and destination units coincide.
    std::map<std::string, double> literal_sources_;
    std::map<std::string, std::string> literal_texts_;   // §5.1b — string literals
    std::map<std::string, std::size_t> leaf_by_path_;
    // The root's own inputs, by bare name — where a producer chain terminates
    // when the host drives it (§15.6). Filled by `resolve_inputs`, which runs
    // before `resolve_record` reads it.
    std::set<std::string> root_inputs_;
    // Every instantiated node, composites included, so that an override that
    // landed on nothing can be told what it nearly hit.
    std::map<std::string, const NodeInfo*> instances_;
    std::vector<std::string> known_setting_paths_;
    // §6.4a — where each `Model::element_refs` entry came from: the ref's
    // own index, the leaf, and the state within it. The offset table it needs
    // does not exist until every leaf is built, so the link is recorded here
    // and resolved in one pass at the end.
    struct ElementSite {
        std::size_t ref = 0;
        std::size_t leaf = 0;
        std::size_t state = 0;
    };
    std::vector<ElementSite> element_sites_;
    bool failed_ = false;
    // §5.1b — definitions already told that a string input away from the root
    // is a reader (SE0324), so a node used many times is told once.
    std::set<const NodeInfo*> string_input_reported_;
};

}  // namespace se

#endif  // SE_ELABORATE_HPP
