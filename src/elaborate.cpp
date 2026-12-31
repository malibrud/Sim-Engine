// ─────────────────────────────────────────────────────────────────────────────
//  Stage 4 — elaboration.  SPECIFICATION.md §7, §9.2, §13, §14.
// ─────────────────────────────────────────────────────────────────────────────
#include "elaborate.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>

#include "doc.hpp"
#include "dump.hpp"
#include "parser.hpp"

namespace se {
namespace {

std::string sub(const std::string& path, const std::string& name) {
    return path.empty() ? name : path + "." + name;
}

// §6.4a — `w1[3]` -> `w1` and 3. The index rides on the last path segment
// (§13.4, §13.5), so every matcher downstream keeps working on one string
// and only the two sites that care about elements have to look inside it.
bool split_index(const std::string& seg, std::string& base, std::size_t& index) {
    if (seg.empty() || seg.back() != ']') return false;
    const std::size_t open = seg.find('[');
    if (open == std::string::npos) return false;
    const std::string digits = seg.substr(open + 1, seg.size() - open - 2);
    if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos)
        return false;
    base = seg.substr(0, open);
    index = static_cast<std::size_t>(std::strtoul(digits.c_str(), nullptr, 10));
    return true;
}

std::string ident_of(const std::string& path) {
    std::string s = path;
    for (char& c : s)
        if (c == '.') c = '_';
    return s;
}

// A rational approximation with a small denominator, for `^` exponents (§7.2).
bool as_rational(double x, Rat& out) {
    for (long d = 1; d <= 12; ++d) {
        const double n = x * static_cast<double>(d);
        const double r = std::floor(n + 0.5);
        if (std::fabs(n - r) < 1e-9) {
            out = rat(static_cast<long>(r), d);
            return true;
        }
    }
    return false;
}

// Levenshtein, only ever run on a path that already failed to resolve.
int path_distance(const std::string& a, const std::string& b) {
    std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) prev[j] = static_cast<int>(j);
    for (std::size_t i = 1; i <= a.size(); ++i) {
        cur[0] = static_cast<int>(i);
        for (std::size_t j = 1; j <= b.size(); ++j)
            cur[j] = std::min({cur[j - 1] + 1, prev[j] + 1,
                               prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
        prev = cur;
    }
    return prev[b.size()];
}

// One spelling for one file, so that reaching it by two routes is noticed.
std::string file_key(const std::string& path) {
    std::error_code ec;
    const std::filesystem::path p = std::filesystem::weakly_canonical(path, ec);
    return (ec ? std::filesystem::path(path).lexically_normal() : p).generic_string();
}

std::string join_file(const std::string& dir, const std::string& rel) {
    if (dir.empty() || dir == ".") return rel;
    if (!rel.empty() && (rel[0] == '/' || rel[0] == '\\')) return rel;
    if (rel.size() > 1 && rel[1] == ':') return rel;   // absolute on Windows
    return dir + "/" + rel;
}

const char* const kSolvers[] = {"euler", "rk2", "rk4"};
const char* const kLevels[] = {"trace", "debug", "info", "warn", "error"};

bool one_of(const std::string& s, const char* const* set, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i)
        if (s == set[i]) return true;
    return false;
}

}  // namespace

Elaborator::Elaborator(Diagnostics& diag, Resolver& resolver)
    : diag_(diag), resolver_(resolver) {}

// ═════════════════════════════════════════════════════════════════════════════
//  The §7 expression language
// ═════════════════════════════════════════════════════════════════════════════

namespace {

// §4.5 — the two `SE0410` notes, plus a third when the dimensions disagree in
// angle alone. `rad*m` against `m` is legal, so an author who wrote `rad/m`
// against `1/m` deserves to be told why that one is not.
std::vector<Attachment> unit_notes(const Unit& a, const Unit& b, const std::string& a_is,
                                   const std::string& b_is) {
    std::vector<Attachment> v{note(a_is + a.dim_str()), note(b_is + b.dim_str())};
    if (!differs_only_in_angle(a, b)) return v;
    if (turns(a).zero() && turns(b).zero())
        v.push_back(note("angle cancels only against a positive power of length (\xc2\xa7""4.5)"));
    else
        v.push_back(note("a frequency counts cycles, and a cycle is an angle: `(1/s)` is a "
                         "decay rate, not a frequency, and a count of steps is a time "
                         "over `time_step` (\xc2\xa7""4.5)"));
    return v;
}

// §4.5 — `(Hz)` into `(rad/s)` is multiplied by 2π by itself, so the formula
// everyone knows by heart, `2 * pi * param.f`, would have it twice.
bool pi_twice(Diagnostics& diag, const Value& v, const Unit& to, const Source& src, Loc loc) {
    if (!v.has_pi || v.bare || turns(v.unit) == turns(to)) return false;
    diag.error("SE0422", src, loc, "this conversion already has the 2\xcf\x80 in it",
               "`(" + v.unit.str() + ")` to `(" + to.str() + ")`",
               {note("a cycle is 2\xcf\x80 rad, and the units convert by themselves (\xc2\xa7""4.5)"),
                help("leave the \xcf\x80 out: `param.f`, not `2 * pi * param.f`")});
    return true;
}

// §15.5 — a double as a C++ literal that reads back bit-identical. The settings
// program is generated source, so a lossy rendering here would be a silent
// numerical difference between what `sec` computed and what the binary runs.
std::string cpp_number(double v) {
    if (std::isinf(v)) return v < 0 ? "-HUGE_VAL" : "HUGE_VAL";
    std::ostringstream os;
    os << std::setprecision(std::numeric_limits<double>::max_digits10) << v;
    std::string s = os.str();
    if (s.find_first_of(".eE") == std::string::npos) s += ".0";
    return s;
}

ExprCode ec_lit(std::string s) {
    ExprCode c;
    ExprTok t;
    t.kind = ExprTok::Kind::Text;
    t.text = std::move(s);
    c.push_back(std::move(t));
    return c;
}

ExprCode ec_num(double v) { return ec_lit(cpp_number(v)); }

ExprCode ec_param(std::string owner, std::string name) {
    ExprCode c;
    ExprTok t;
    t.kind = ExprTok::Kind::Param;
    t.owner = std::move(owner);
    t.text = std::move(name);
    c.push_back(std::move(t));
    return c;
}

// A setting read inside a §7 expression. §7.2 evaluates in `double`, but a
// setting declared `int`, `float` or `bool` is stored as one, and referenced
// bare it lets C++ do arithmetic the evaluator never did: `param.a / param.b`
// over two `int`s divides as integers, and `max(1, param.n)` asks `std::max`
// for one `T` from a `double` and an `int`, which does not compile. Widening
// at the reference makes the emitted expression mean what was evaluated.
//
// §7.2a — an enum setting is the exception, and is read as itself: the only
// thing §7 may do with one is copy it to a site of the same enum, which wants
// the enum's own C++ type and not a number.
ExprCode ec_param_value(std::string owner, std::string name, const std::string& scalar,
                        const EnumInfo* enm = nullptr) {
    ExprCode c = ec_param(std::move(owner), std::move(name));
    // §7.2b — a string setting, like an enum, is only ever copied.
    if (scalar == "double" || enm || scalar.rfind("se_rt::string<", 0) == 0) return c;
    ExprCode r = ec_lit("static_cast<double>(");
    r.insert(r.end(), c.begin(), c.end());
    r.push_back(ec_lit(")")[0]);
    return r;
}

// Whether the code can be used as an operand without parentheses. A single
// reference or a single literal can; anything already carrying an operator
// cannot, and rather than track precedence we parenthesise. The generated
// program is read by people, but it is not hand-maintained, so a few redundant
// parentheses cost less than a precedence bug would.
bool ec_atomic(const ExprCode& c) {
    if (c.size() != 1) return false;
    if (c[0].kind == ExprTok::Kind::Param) return true;
    const std::string& s = c[0].text;
    return !s.empty() && s.find_first_of("+-*/ ", 1) == std::string::npos;
}

ExprCode ec_atom(ExprCode c) {
    if (ec_atomic(c)) return c;
    ExprCode r = ec_lit("(");
    r.insert(r.end(), c.begin(), c.end());
    r.push_back(ec_lit(")")[0]);
    return r;
}

// a <op> b, each operand parenthesised only if it needs to be.
ExprCode ec_bin(const ExprCode& a, const char* op, const ExprCode& b) {
    ExprCode r = ec_atom(a);
    r.push_back(ec_lit(std::string(" ") + op + " ")[0]);
    ExprCode rb = ec_atom(b);
    r.insert(r.end(), rb.begin(), rb.end());
    return r;
}

// fn(a, b) — arguments are already delimited, so they need no parentheses.
ExprCode ec_call(const char* fn, const std::vector<ExprCode>& args) {
    ExprCode r = ec_lit(std::string(fn) + "(");
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i) r.push_back(ec_lit(", ")[0]);
        r.insert(r.end(), args[i].begin(), args[i].end());
    }
    r.push_back(ec_lit(")")[0]);
    return r;
}

// The affine conversion `convert()` performs, applied to an expression instead
// of to a number (§4.2 units carry a scale and an offset). Emitted only when it
// would change the value, so an in-unit expression stays untouched — which is
// why the common case generates no conversion arithmetic at all.
ExprCode ec_convert(const ExprCode& c, const Unit& from, const Unit& to) {
    if (from.scale == to.scale && from.offset == to.offset) return c;
    ExprCode r = c;
    if (from.scale != 1.0) r = ec_bin(r, "*", ec_num(from.scale));
    if (from.offset != 0.0) r = ec_bin(r, "+", ec_num(from.offset));
    if (to.offset != 0.0) r = ec_bin(r, "-", ec_num(to.offset));
    if (to.scale != 1.0) r = ec_bin(r, "/", ec_num(to.scale));
    return r;
}

}  // namespace

bool Elaborator::eval(const ast::Expr* e, const Source& src, const Env& env, Value& out) {
    if (!e) return false;
    using K = ast::Expr::Kind;

    switch (e->kind) {
        case K::Number: {
            out.v = e->number;
            out.bare = (e->unit == nullptr);
            out.code = ec_num(e->number);
            out.constant = true;
            // `6.283185` and `3.14` are there for the same reason as `pi`.
            for (const double turn : {3.14159265358979323846, 6.28318530717958647693})
                out.has_pi |= out.bare && std::fabs(e->number / turn - 1.0) < 1e-3;
            UnitEval ue(src, diag_);
            return ue.eval(e->unit.get(), out.unit);
        }

        case K::Param: {
            auto it = env.find(e->text);
            if (it == env.end()) {
                std::vector<Attachment> att;
                att.push_back(note("a setting expression may reference other settings "
                                   "OF THE SAME NODE, through `param.` (§6.2)"));
                if (!env.empty()) {
                    std::string have = "in scope here: ";
                    bool first = true;
                    for (const auto& kv : env) {
                        if (!first) have += ", ";
                        have += "`" + kv.first + "`";
                        first = false;
                    }
                    att.push_back(help(have));
                }
                diag_.error("SE0304", src, e->loc,
                            "no setting named `" + e->text + "` here", "unresolved",
                            std::move(att));
                return false;
            }
            // `cpp` and `constant` ride along from the environment: the binding
            // that put this name in scope already knows whether it is a literal
            // or an lvalue a configuration override can move (§6.2b).
            out = it->second;
            out.bare = false;
            out.has_pi = false;
            return true;
        }

        case K::Name: {
            if (e->text == "pi") {
                out = Value{3.14159265358979323846, unit_one(), true};
                out.code = ec_num(out.v);
                out.has_pi = true;
                return true;
            }
            if (e->text == "e") {
                out = Value{2.71828182845904523536, unit_one(), true};
                out.code = ec_num(out.v);
                return true;
            }
            if (e->text == "inf") {
                out = Value{HUGE_VAL, unit_one(), true};
                out.code = ec_lit("HUGE_VAL");
                return true;
            }
            // §10.4 — the base rate, resolved at elaboration. NOT runtime
            // ambient context (§10.2) — these are compile-time constants, which
            // is why they carry none of the "which fields are live when"
            // baggage that closed `sim.*`.
            //
            // Both spellings ship because coefficient design wants a rate
            // (`K = 2 * sample_rate`) while anything expressed as a period
            // wants the reciprocal; deriving both from one number means they
            // cannot disagree.
            if (e->text == "sample_rate" || e->text == "time_step") {
                rate_reached_ = true;
                if (sample_rate_ <= 0.0) {
                    diag_.error("SE0413", src, e->loc,
                                "`" + e->text + "` has no value here",
                                "no sample rate in scope",
                                {note("it resolves to 1/step, which is known only "
                                      "inside a node's settings (§10.4)")});
                    return false;
                }
                Unit u;
                lookup_unit_symbol(e->text == "sample_rate" ? "Hz" : "s", u);
                out = Value{e->text == "sample_rate" ? sample_rate_ : 1.0 / sample_rate_,
                            u, false};
                // Both spellings come off one number, so they cannot disagree.
                out.code = e->text == "sample_rate"
                               ? ec_num(sample_rate_)
                               : ec_bin(ec_num(1.0), "/", ec_num(sample_rate_));
                out.constant = true;
                return true;
            }
            // The grammar has no other way to spell a bare name here, so this
            // is where `mass = fl.mass` lands.
            diag_.error("SE0440", src, e->loc,
                        "`" + e->text + "` is not a constant or a setting of this node",
                        "unresolved name",
                        {note("flow-down goes strictly parent -> child: there are no "
                              "cross-instance references in a setting binding (§6.9.1)"),
                         help("the constants are `pi`, `e` and `inf`; other settings of "
                              "this node are reached as `param." + e->text + "`")});
            return false;
        }

        case K::Unary: {
            if (!eval(e->lhs.get(), src, env, out)) return false;
            if (!require_number(out, src, e->loc, "an operand of unary `-`")) return false;
            if (e->op == '-') {
                out.v = -out.v;
                ExprCode neg = ec_lit("-");
                ExprCode a = ec_atom(out.code);
                neg.insert(neg.end(), a.begin(), a.end());
                out.code = std::move(neg);
            }
            return true;
        }

        case K::Binary: {
            Value a, b;
            if (!eval(e->lhs.get(), src, env, a)) return false;
            if (!eval(e->rhs.get(), src, env, b)) return false;
            const std::string opnd = std::string("an operand of `") + e->op + "`";
            if (!require_number(a, src, e->lhs->loc, opnd.c_str()) ||
                !require_number(b, src, e->rhs->loc, opnd.c_str()))
                return false;

            if (e->op == '^') {
                if (!b.unit.dimensionless()) {
                    diag_.error("SE0412", src, e->rhs->loc,
                                "the exponent of `^` must be dimensionless",
                                "`(" + b.unit.str() + ")`");
                    return false;
                }
                // §6.2b — an exponent that a configuration override could move
                // would move the DIMENSION of the result with it, and dimensions
                // are shape. §7.2 already asks for a literal here; this is where
                // that requirement becomes load-bearing rather than stylistic.
                if (!b.constant) {
                    diag_.error("SE0412", src, e->rhs->loc,
                                "the exponent of `^` must not depend on a setting",
                                "this can change after the binary is built",
                                {note("`^` multiplies the exponent vector, so an "
                                      "overridable exponent would change the result's "
                                      "dimension at configuration (§6.2b)"),
                                 help("settings are values, not shape (§6.2) — write the "
                                      "exponent as a literal")});
                    return false;
                }
                const double exp = to_si(b.v, b.unit);
                Rat r;
                if (as_rational(exp, r)) {
                    // A value `v` in unit `u` is `v * u.scale` in SI, so
                    // raising it leaves the number alone and raises the unit.
                    out.unit = unit_pow(a.unit, r);
                    out.v = std::pow(a.v, exp);
                    out.code = ec_call("std::pow", {a.code, ec_num(exp)});
                } else if (a.unit.dimensionless()) {
                    out.unit = unit_one();
                    out.v = std::pow(to_si(a.v, a.unit), exp);
                    out.code = ec_call(
                        "std::pow", {ec_convert(a.code, a.unit, unit_one()), ec_num(exp)});
                } else {
                    diag_.error("SE0412", src, e->rhs->loc,
                                "a dimensioned base needs an integer or rational exponent",
                                "not a simple rational",
                                {note("`^` multiplies the exponent vector, so the result "
                                      "must still have rational dimensions (§7.2)")});
                    return false;
                }
                out.bare = a.bare && b.bare;
                out.constant = a.constant;   // b is constant, checked above
                break;
            }

            if (e->op == '*' || e->op == '/') {
                if (e->op == '/' && b.v == 0.0) {
                    diag_.error("SE0413", src, e->loc, "division by zero at elaboration",
                                "the divisor is zero",
                                {note("the expression language is total by rejection, "
                                      "not by producing NaN (§7.3)")});
                    return false;
                }
                out.v = (e->op == '*') ? a.v * b.v : a.v / b.v;
                out.unit = (e->op == '*') ? unit_mul(a.unit, b.unit)
                                          : unit_div(a.unit, b.unit);
                out.bare = a.bare && b.bare;
                out.code = ec_bin(a.code, e->op == '*' ? "*" : "/", b.code);
                out.constant = a.constant && b.constant;
                out.has_pi = a.has_pi || b.has_pi;
                break;
            }

            // `+` and `-` require compatible dimensions and convert the right
            // operand to the left's unit. A bare literal on either side adopts
            // the other's unit, which is the same rule as at a declarative site.
            if (a.bare && !b.bare) a.unit = b.unit;
            if (b.bare && !a.bare) b.unit = a.unit;
            if (!compatible(a.unit, b.unit)) {
                diag_.error("SE0410", src, e->loc,
                            "incompatible units in `" + std::string(1, e->op) + "`",
                            "`(" + a.unit.str() + ")` and `(" + b.unit.str() + ")`",
                            unit_notes(a.unit, b.unit, "left is ", "right is "));
                return false;
            }
            if (pi_twice(diag_, b, a.unit, src, e->rhs->loc)) return false;
            const double rhs = convert(b.v, b.unit, a.unit);
            out.has_pi = a.has_pi || b.has_pi;
            out.v = (e->op == '+') ? a.v + rhs : a.v - rhs;
            out.unit = a.unit;
            out.bare = a.bare && b.bare;
            // The conversion the line above performs on the number, performed on
            // the expression — the two operands may be in different units and
            // only the left one's is kept.
            out.code = ec_bin(a.code, e->op == '+' ? "+" : "-",
                              ec_convert(b.code, b.unit, a.unit));
            out.constant = a.constant && b.constant;
            break;
        }

        case K::Call:
            if (!eval_call(e, src, env, out)) return false;
            break;

        // A brace list is consumed by `destructure` at the declaration site and
        // never becomes a `Value` (§6.2c), so the only way one reaches here is
        // as an operand or call argument: `1.0 + { 2.0 }`, `sqrt({ 2.0 })`.
        // Falling out of the switch would leave `out` unset and emit `()` into
        // the generated code.
        case K::String:
            diag_.error("SE0428", src, e->loc, "text where a number is expected",
                        "not a number",
                        {note("text goes only where a string is declared, and \xc2\xa7""7 does "
                              "nothing with it but copy it (\xc2\xa7""7.2b)")});
            return false;

        case K::Aggregate:
            diag_.error("SE0426", src, e->loc, "a brace list inside an expression",
                        "an operand here is a scalar",
                        {note("a brace list initialises a record, field by field, and "
                              "is never computed with (\xc2\xa7""6.2c)")});
            return false;
    }

    if (!std::isfinite(out.v) && !(e->kind == K::Name && e->text == "inf")) {
        diag_.error("SE0413", src, e->loc, "elaboration produced a non-finite value",
                    "not finite",
                    {note("division by zero, a domain error, or an overflow (§7.3)")});
        return false;
    }
    return true;
}

bool Elaborator::eval_call(const ast::Expr* e, const Source& src, const Env& env,
                           Value& out) {
    const std::string& f = e->text;
    std::vector<Value> a;
    for (const ast::ExprPtr& arg : e->args) {
        Value v;
        if (!eval(arg.get(), src, env, v)) return false;
        if (!require_number(v, src, arg->loc, ("an argument of `" + f + "`").c_str()))
            return false;
        a.push_back(v);
    }

    auto arity = [&](std::size_t n) {
        if (a.size() == n) return true;
        diag_.error("SE0412", src, e->loc,
                    "`" + f + "` takes " + std::to_string(n) + " argument" +
                        (n == 1 ? "" : "s"),
                    "given " + std::to_string(a.size()));
        return false;
    };
    auto want_dimensionless = [&](std::size_t i) {
        if (a[i].unit.dimensionless()) return true;
        diag_.error("SE0412", src, e->args[i]->loc,
                    "`" + f + "` requires a dimensionless argument",
                    "`(" + a[i].unit.str() + ")`",
                    {note("`asin`/`acos`/`atan` take a ratio and RETURN an angle; "
                          "`log*` and `exp` are dimensionless in and out (§7.3)")});
        return false;
    };
    // §4.5 made angle a base dimension, so `sin` now takes an angle rather than
    // a bare ratio. A bare value is still accepted and read as radians — `pi/4`
    // is the canonical argument and carries no unit of its own.
    auto want_angle = [&](std::size_t i) {
        if (a[i].bare) return true;
        if (compatible(a[i].unit, unit_rad()))
            return !pi_twice(diag_, a[i], unit_rad(), src, e->args[i]->loc);
        diag_.error("SE0412", src, e->args[i]->loc,
                    "`" + f + "` requires an angle",
                    "`(" + a[i].unit.str() + ")`",
                    {note("the argument is " + a[i].unit.dim_str()),
                     help("angle is a base dimension (§4.5) — write `(rad)`, or a "
                          "`(deg)` literal, which converts here")});
        return false;
    };
    // Two arguments that must agree; the right is converted to the left's unit.
    auto align = [&]() {
        if (a[0].bare && !a[1].bare) a[0].unit = a[1].unit;
        if (a[1].bare && !a[0].bare) a[1].unit = a[0].unit;
        if (!compatible(a[0].unit, a[1].unit)) {
            diag_.error("SE0412", src, e->loc,
                        "`" + f + "` requires compatible arguments",
                        "`(" + a[0].unit.str() + ")` and `(" + a[1].unit.str() + ")`",
                        {note("left is " + a[0].unit.dim_str()),
                         note("right is " + a[1].unit.dim_str())});
            return false;
        }
        if (pi_twice(diag_, a[1], a[0].unit, src, e->args[1]->loc)) return false;
        a[1].v = convert(a[1].v, a[1].unit, a[0].unit);
        a[1].code = ec_convert(a[1].code, a[1].unit, a[0].unit);
        a[1].unit = a[0].unit;
        return true;
    };

    out.bare = true;
    out.constant = true;
    for (const Value& v : a) {
        out.bare = out.bare && v.bare;
        out.constant = out.constant && v.constant;
    }
    out.unit = unit_one();

    // An argument that a builtin consumes in SI — `sin` wants radians whatever
    // the caller wrote, `log` wants a pure ratio. Mirrors the `to_si` the value
    // path applies a few lines below each use.
    auto si = [&](std::size_t i) { return ec_convert(a[i].code, a[i].unit, unit_one()); };
    auto code1 = [&](const char* fn) { out.code = ec_call(fn, {a[0].code}); };
    auto code1_si = [&](const char* fn) { out.code = ec_call(fn, {si(0)}); };
    auto code2 = [&](const char* fn) { out.code = ec_call(fn, {a[0].code, a[1].code}); };

    if (f == "abs" || f == "floor" || f == "ceil" || f == "round") {
        if (!arity(1)) return false;
        out.unit = a[0].unit;
        out.v = f == "abs"     ? std::fabs(a[0].v)
                : f == "floor" ? std::floor(a[0].v)
                : f == "ceil"  ? std::ceil(a[0].v)
                               : std::floor(a[0].v + 0.5);
        if (f == "abs") code1("std::fabs");
        else if (f == "floor") code1("std::floor");
        else if (f == "ceil") code1("std::ceil");
        else out.code = ec_call("std::floor", {ec_bin(a[0].code, "+", ec_num(0.5))});
        return true;
    }
    if (f == "sign") {
        if (!arity(1)) return false;
        out.v = a[0].v > 0 ? 1.0 : (a[0].v < 0 ? -1.0 : 0.0);
        out.bare = true;
        // No `<cmath>` equivalent, so it emits as the conditional it is. This is
        // generated code, not §7 source: §7.4's ban on conditionals constrains
        // what a user may write, not what the emitter may produce for it.
        out.code = ec_atom(ec_bin(ec_bin(a[0].code, ">", ec_num(0.0)), "? 1.0 :",
                                  ec_atom(ec_bin(ec_bin(a[0].code, "<", ec_num(0.0)),
                                                 "? -1.0 :", ec_num(0.0)))));
        return true;
    }
    if (f == "min" || f == "max" || f == "mod" || f == "hypot") {
        if (!arity(2) || !align()) return false;
        out.unit = a[0].unit;
        out.v = f == "min"     ? std::min(a[0].v, a[1].v)
                : f == "max"   ? std::max(a[0].v, a[1].v)
                : f == "hypot" ? std::hypot(a[0].v, a[1].v)
                               : std::fmod(a[0].v, a[1].v);
        if (f == "mod" && a[1].v == 0.0) {
            diag_.error("SE0413", src, e->loc, "`mod` by zero at elaboration", "");
            return false;
        }
        code2(f == "min"     ? "std::min"
              : f == "max"   ? "std::max"
              : f == "hypot" ? "std::hypot"
                             : "std::fmod");
        return true;
    }
    if (f == "atan2") {
        if (!arity(2) || !align()) return false;
        // The arguments' shared unit cancels in the ratio; the result is an angle.
        out.v = std::atan2(a[0].v, a[1].v);
        out.unit = unit_rad();
        out.bare = false;
        code2("std::atan2");
        return true;
    }
    if (f == "sqrt" || f == "cbrt") {
        if (!arity(1)) return false;
        if (a[0].v < 0.0) {
            diag_.error("SE0413", src, e->loc, "`" + f + "` of a negative value", "");
            return false;
        }
        const Rat r = (f == "sqrt") ? rat(1, 2) : rat(1, 3);
        out.unit = unit_pow(a[0].unit, r);
        out.v = (f == "sqrt") ? std::sqrt(a[0].v) : std::cbrt(a[0].v);
        code1(f == "sqrt" ? "std::sqrt" : "std::cbrt");
        return true;
    }
    if (f == "pow") {
        if (!arity(2) || !want_dimensionless(1)) return false;
        // Same rule as `^`: the exponent decides the result's dimension, and a
        // dimension is shape, so it may not move at configuration (§6.2b).
        if (!a[1].constant) {
            diag_.error("SE0412", src, e->args[1]->loc,
                        "the exponent of `pow` must not depend on a setting",
                        "this can change after the binary is built",
                        {note("it multiplies the exponent vector, so an overridable "
                              "exponent would change the result's dimension (§6.2b)"),
                         help("settings are values, not shape (§6.2)")});
            return false;
        }
        const double exp = to_si(a[1].v, a[1].unit);
        Rat r;
        if (as_rational(exp, r)) {
            out.unit = unit_pow(a[0].unit, r);
            out.v = std::pow(a[0].v, exp);
            out.code = ec_call("std::pow", {a[0].code, ec_num(exp)});
        } else if (a[0].unit.dimensionless()) {
            out.v = std::pow(to_si(a[0].v, a[0].unit), exp);
            out.code = ec_call("std::pow", {si(0), ec_num(exp)});
        } else {
            diag_.error("SE0412", src, e->args[1]->loc,
                        "a dimensioned base needs an integer or rational exponent",
                        "not a simple rational");
            return false;
        }
        return true;
    }
    if (f == "exp" || f == "log" || f == "log2" || f == "log10") {
        if (!arity(1) || !want_dimensionless(0)) return false;
        const double x = to_si(a[0].v, a[0].unit);
        if (f != "exp" && x <= 0.0) {
            diag_.error("SE0413", src, e->loc, "`" + f + "` of a non-positive value", "");
            return false;
        }
        out.v = f == "exp"    ? std::exp(x)
                : f == "log"  ? std::log(x)
                : f == "log2" ? std::log2(x)
                              : std::log10(x);
        out.bare = true;
        code1_si(f == "exp" ? "std::exp" : f == "log" ? "std::log"
                          : f == "log2" ? "std::log2"
                                        : "std::log10");
        return true;
    }
    // Angle in, ratio out.
    if (f == "sin" || f == "cos" || f == "tan") {
        if (!arity(1) || !want_angle(0)) return false;
        const double x = to_si(a[0].v, a[0].unit);
        out.v = f == "sin" ? std::sin(x) : f == "cos" ? std::cos(x) : std::tan(x);
        out.bare = true;
        code1_si(f == "sin" ? "std::sin" : f == "cos" ? "std::cos" : "std::tan");
        return true;
    }
    // Ratio in, angle out. `to_si` is a no-op on a dimensionless argument, and
    // `std::asin` already returns radians, so the value needs no conversion —
    // only the unit is attached.
    if (f == "asin" || f == "acos" || f == "atan") {
        if (!arity(1) || !want_dimensionless(0)) return false;
        const double x = to_si(a[0].v, a[0].unit);
        if ((f == "asin" || f == "acos") && (x < -1.0 || x > 1.0)) {
            diag_.error("SE0413", src, e->loc, "`" + f + "` argument outside [-1, 1]", "");
            return false;
        }
        out.v = f == "asin" ? std::asin(x) : f == "acos" ? std::acos(x) : std::atan(x);
        out.unit = unit_rad();
        out.bare = false;
        code1_si(f == "asin" ? "std::asin" : f == "acos" ? "std::acos" : "std::atan");
        return true;
    }

    diag_.error("SE0304", src, e->loc, "unknown builtin function `" + f + "`",
                "not a builtin",
                {note("the set is fixed and small so that elaboration is guaranteed to "
                      "terminate (§7.3, §7.4)")});
    return false;
}

bool Elaborator::require_number(const Value& v, const Source& src, Loc loc, const char* where) {
    if (v.is_text) {
        diag_.error("SE0428", src, loc, std::string("a string setting used as ") + where,
                    "not a number",
                    {note("\xc2\xa7""7 copies text to a string site and does nothing else with "
                          "it (\xc2\xa7""7.2b)")});
        return false;
    }
    if (!v.enm) return true;
    diag_.error("SE0404", src, loc,
                "an enumerator of `" + v.enm->fq + "` used as " + where, "not a number",
                {note("a finite type's values are names: \xc2\xa7""7 can copy one to a site of the "
                      "same type, and do nothing else with it (\xc2\xa7""7.2a)")});
    return false;
}

// §7.2a — an enum site is the one place a bare name can be anything but a
// §7.3 constant, so it is looked up among the enumerators before `eval`
// ever sees it. That order is the rule, not an accident: an enumerator called
// `e` is still the enumerator here, and `e` the constant everywhere else.
bool Elaborator::eval_at(const ast::Expr* e, const Type& target, const Source& src,
                         const Env& env, Value& out) {
    // §7.2b — a string site takes a literal or a `param.` copy of a string
    // setting, and nothing else.
    if (e && target.text) {
        if (e->kind == ast::Expr::Kind::String) {
            out = Value{};
            out.is_text = true;
            out.text = e->text;
            out.cap = static_cast<long>(e->text.size());
            out.code = ec_lit("std::string_view(" + cpp_string(e->text) + ", " +
                              std::to_string(e->text.size()) + ")");
            out.constant = true;
            return true;
        }
        if (e->kind == ast::Expr::Kind::Param) {
            if (!eval(e, src, env, out)) return false;
            if (out.is_text) return true;
        }
        diag_.error("SE0428", src, e->loc,
                    e->kind == ast::Expr::Kind::Param || e->kind == ast::Expr::Kind::Number
                        ? "a number where text is expected"
                        : "an expression where text is expected",
                    "expected a string literal",
                    {note("a string site takes a string literal, or a `param.` string "
                          "setting, and nothing else: \xc2\xa7""7 has no string operations "
                          "(\xc2\xa7""7.2b)")});
        return false;
    }
    if (!e || !target.enm) return eval(e, src, env, out);
    const EnumInfo* enm = target.enm;
    if (e->kind == ast::Expr::Kind::Name) {
        const EnumInfo::Value* ev = enm->find(e->text);
        if (!ev) {
            diag_.error("SE0403", src, e->loc,
                        "`" + e->text + "` is not an enumerator of the finite type `" + enm->fq + "`",
                        "unknown enumerator",
                        {note("`" + enm->fq + "` has " + enm->names())});
            return false;
        }
        out = Value{static_cast<double>(ev->value), unit_one(), true};
        out.code = ec_lit(enm->cpp_name + "::" + ev->name);
        out.constant = true;
        out.enm = enm;
        return true;
    }
    // A `param.` copy is the only other spelling, and `coerce` checks that it
    // names the same enum. Anything else is a number where a name belongs.
    if (e->kind == ast::Expr::Kind::Param) return eval(e, src, env, out);
    diag_.error("SE0404", src, e->loc,
                "a number where an enumerator of the finite type `" + enm->fq + "` is expected",
                "expected an enumerator",
                {note("a site of finite type takes a bare enumerator, or a `param.` setting of "
                      "the same type (\xc2\xa7""7.2a)"),
                 note("`" + enm->fq + "` has " + enm->names())});
    return false;
}

bool Elaborator::coerce(const Value& v, const Type& target, const Source& src, Loc loc,
                        const char* what, double& out, ExprCode* out_code) {
    // §7.2b — text goes only to text, and must fit.
    if (target.text || v.is_text) {
        if (target.text != v.is_text) {
            diag_.error("SE0428", src, loc,
                        std::string(v.is_text ? "text" : "a number") + " for " + what,
                        v.is_text ? "expected a number" : "expected a string literal",
                        {note("text and numbers don't convert into each other "
                              "(\xc2\xa7""7.2b)")});
            return false;
        }
        if (target.capacity > 0 && v.cap > target.capacity) {
            diag_.error("SE0427", src, loc,
                        std::to_string(v.cap) + " bytes for " + what + ", which holds " +
                            std::to_string(target.capacity),
                        "does not fit `string(" + std::to_string(target.capacity) + ")`",
                        {note("a string's capacity counts bytes, and text is never cut on "
                              "its way in (\xc2\xa7""5.1b)"),
                         help("widen the setting, or shorten the text")});
            return false;
        }
        out = 0.0;
        if (out_code) *out_code = v.code;
        return true;
    }
    // §7.2a — an enum has no unit to convert and no rounding to apply: the
    // value is right exactly when it is an enumerator of the same enum.
    if (target.enm || v.enm) {
        if (v.enm != target.enm) {
            const std::string got = v.enm ? "an enumerator of `" + v.enm->fq + "`" : "a number";
            const std::string want = target.enm ? "an enumerator of `" + target.enm->fq + "`"
                                                : "a number";
            diag_.error("SE0404", src, loc, got + " for " + what, "expected " + want,
                        {note("a finite type converts to nothing, not even another one or an "
                              "`int` (\xc2\xa7""5.2a)")});
            return false;
        }
        out = v.v;
        if (out_code) *out_code = v.code;
        return true;
    }
    // §6.2c — a record target never reaches here: `destructure` splits it into
    // leaves first, and each leaf is a scalar. This stays as a backstop, so a
    // new caller that forgets to destructure fails loudly rather than emitting
    // a struct assignment from a `double`.
    if (target.is_record) {
        diag_.error("SE0426", src, loc,
                    std::string(what) + " is a record and cannot take a single value",
                    "expected a brace list",
                    {note("a record setting is written as a brace list, or as another "
                          "setting of the same record type (\xc2\xa7""6.2c)")});
        return false;
    }
    if (v.bare) {
        // §7.2 — a bare literal takes the unit of the site it initialises, so
        // there is nothing to convert on either the number or the expression.
        out = v.v;
        if (out_code) *out_code = v.code;
    } else {
        if (!compatible(v.unit, target.unit)) {
            diag_.error("SE0410", src, loc,
                        std::string("incompatible units for ") + what,
                        "`(" + v.unit.str() + ")` where `(" + target.unit.str() +
                            ")` is declared",
                        unit_notes(v.unit, target.unit, "value is ", "target is "));
            return false;
        }
        if (pi_twice(diag_, v, target.unit, src, loc)) return false;
        out = convert(v.v, v.unit, target.unit);
        if (out_code) *out_code = ec_convert(v.code, v.unit, target.unit);
    }
    if (target.scalar == "int") {
        const double r = std::floor(out + 0.5);
        if (std::fabs(out - r) > 1e-9) {
            diag_.error("SE0402", src, loc,
                        "lossy conversion to an `int` target",
                        "the value is " + std::to_string(out),
                        {note("a literal has no inherent type: it is converted to the "
                              "declared type of the site, and rejected if that is lossy "
                              "(§3.5)")});
            return false;
        }
        out = r;
        // The check above covers the elaborated value; an override reaching an
        // `int` target at configuration has not been through it, so the emitted
        // form rounds rather than letting C++ truncate toward zero. A constant
        // expression is replaced by its literal downstream and needs no rounding.
        if (out_code && !v.constant)
            *out_code = ec_call("std::floor", {ec_bin(*out_code, "+", ec_num(0.5))});
    }
    return true;
}

// §6.4a — an extent. Two things have to be true of it, and they settle at
// different times.
//
// The DIMENSION settles here: an extent counts slots, so it is dimensionless,
// and no override can make `[param.mass]` mean anything. That is SE0432, at
// elaboration, once.
//
// The VALUE does not. `[param.nbq]` is an ordinary §7 expression over ordinary
// overridable settings (§6.2b step 4), so the number elaboration computes is a
// default and not the size anything will be. It is checked here only when the
// expression is constant — nothing upstream can move it, so a bad value is
// bad for good — and otherwise carried into `Sim::configure()`, which rounds
// and rejects with the same rule against whatever a §14 source supplied.
bool Elaborator::extent_of(const ast::Expr* e, Loc loc, const Source& src, const Env& env,
                           const std::string& what, Extent& out) {
    Value v;
    if (!eval(e, src, env, v)) return false;
    if (!require_number(v, src, e->loc, "an extent")) return false;

    double n = v.v;
    if (!v.bare) {
        if (!compatible(v.unit, unit_one())) {
            diag_.error("SE0432", src, loc,
                        "the extent of `" + what + "` must be dimensionless",
                        "`(" + v.unit.str() + ")` is " + v.unit.dim_str(),
                        turns(v.unit).zero()
                            ? std::vector<Attachment>{note("an extent counts slots; it is not a quantity (§6.4a)")}
                            : std::vector<Attachment>{note("an extent counts slots; it is not a quantity (§6.4a)"),
                                                      help("for the steps in a time, divide it by `time_step`")});
            failed_ = true;
            return false;
        }
        n = convert(v.v, v.unit, unit_one());
    }

    out.present = true;
    out.dflt = n;
    if (loc.valid() && loc.length > 0 &&
        loc.offset + loc.length <= src.text().size())
        out.text = src.text().substr(loc.offset, loc.length);

    if (v.constant) {
        const double r = std::floor(n + 0.5);
        if (!(n >= 0.0) || std::fabs(n - r) > 1e-9) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "%g", n);
            diag_.error("SE0432", src, loc,
                        "the extent of `" + what +
                            "` must be a non-negative integer",
                        std::string("this is ") + buf,
                        {note("zero is legal and yields no slots (§6.4a)")});
            failed_ = true;
            return false;
        }
        out.dflt = r;
        out.expr = ec_num(r);
    } else {
        out.expr = v.bare ? v.code : ec_convert(v.code, v.unit, unit_one());
    }
    return true;
}

// ═════════════════════════════════════════════════════════════════════════════
//  The sim file
// ═════════════════════════════════════════════════════════════════════════════

bool Elaborator::time_value(const ast::Expr* e, const Source& src, const char* key,
                            double& out) {
    Value v;
    if (!eval(e, src, Env{}, v)) return false;
    Unit seconds;
    lookup_unit_symbol("s", seconds);
    if (v.bare) {
        diag_.error("SE0410", src, e->loc,
                    std::string("`") + key + "` needs a unit",
                    "no unit given",
                    {help(std::string("write `") + key + " = 1 (ms);` — there is no "
                          "implicit time unit")});
        return false;
    }
    if (!compatible(v.unit, seconds)) {
        diag_.error("SE0410", src, e->loc,
                    std::string("`") + key + "` must be a time",
                    "`(" + v.unit.str() + ")` is " + v.unit.dim_str());
        return false;
    }
    out = to_si(v.v, v.unit);
    return true;
}

void Elaborator::add_layer(const ast::SimFile& sim, const Source& src, const std::string& dir) {
    for (const ast::Include& in : sim.includes) include_file(in, src, dir);
    layers_.push_back({&sim, &src});
    if (no_values_) return;
    for (const ast::Override& o : sim.overrides) {
        OverrideEntry e;
        e.path = o.path.str();
        e.value = o.value.get();
        e.src = &src;
        e.loc = o.loc;
        e.detach = o.detach;
        overrides_.push_back(e);
    }
}

void Elaborator::include_file(const ast::Include& in, const Source& from, const std::string& dir) {
    const std::string path = join_file(dir, in.file);
    const std::string key = file_key(path);
    if (std::find(layer_chain_.begin(), layer_chain_.end(), key) != layer_chain_.end()) {
        std::string chain;
        for (const std::string& f : layer_chain_)
            chain += "`" + f.substr(f.find_last_of('/') + 1) + "` includes ";
        diag_.error("SE0276", from, in.loc, "`" + in.file + "` includes itself",
                    "already being read",
                    {note(chain + "`" + key.substr(key.find_last_of('/') + 1) + "`")});
        failed_ = true;
        return;
    }
    if (!layer_files_.insert(key).second) return;   // a shared piece, already beneath both

    auto src = std::make_unique<Source>();
    std::string error;
    if (!resolver_.load_source(path, *src, error)) {
        diag_.error("SE0304", from, in.loc, "cannot read `" + path + "`", error,
                    {note("an include is looked for beside the file that names it "
                          "(\xc2\xa7""13.2)")});
        failed_ = true;
        return;
    }
    const int before = diag_.error_count();
    Parser parser(*src, diag_);
    std::unique_ptr<ast::SimFile> file = parser.parse_sim_file();
    if (diag_.error_count() != before) failed_ = true;
    const Source& s = *src;
    const ast::SimFile& f = *file;
    include_srcs_.push_back(std::move(src));
    include_asts_.push_back(std::move(file));
    const std::size_t slash = path.find_last_of("/\\");
    layer_chain_.push_back(key);
    add_layer(f, s, slash == std::string::npos ? std::string(".") : path.substr(0, slash));
    layer_chain_.pop_back();
}

const ast::SimLine* Elaborator::sim_line(const char* key, const Source*& src) const {
    for (std::size_t i = layers_.size(); i-- > 0;)
        if (const ast::SimLine* l = layers_[i].sim->line(key)) {
            src = layers_[i].src;
            return l;
        }
    return nullptr;
}

// §13.1 — what the sim says about the run, each line from the last file that
// has it.
bool Elaborator::read_sim_lines(Model& m) {
    const Layer& top = layers_.back();
    const Source* src = nullptr;
    const ast::SimLine* root = sim_line("root", src);
    if (!root)
        diag_.error("SE0262", *top.src, top.sim->loc,
                    "`" + top.sim->name + "` has no `sim.root`, so there is nothing to run",
                    "names no model",
                    {note("a sim without a root is a shared piece: other sims include it, and "
                          "it cannot run by itself (\xc2\xa7""13.2)"),
                     help("write `sim.root = package.Node;`, or run a sim that includes this one")});

    bool have_step = false;
    if (const ast::SimLine* l = sim_line("step", src)) {
        have_step = time_value(l->value.get(), *src, "sim.step", m.step);
        if (have_step && !(m.step > 0.0)) {
            diag_.error("SE0264", *src, l->value_loc, "`sim.step` must be more than zero", "");
            have_step = false;
        }
    } else if (root) {
        diag_.error("SE0262", *top.src, top.sim->loc,
                    "`" + top.sim->name + "` has no `sim.step`", "required here",
                    {note("one global fixed base step (§9.1)"), help("write `sim.step = 1 (ms);`")});
    }

    if (const ast::SimLine* l = sim_line("solver", src)) {
        m.solver = l->word;
        if (!one_of(l->word, kSolvers, 3))
            diag_.error("SE0264", *src, l->value_loc, "unknown solver `" + l->word + "`",
                        "not a solver",
                        {note("the solver is global, not per-node: `euler`, `rk2` "
                              "or `rk4` (§9.5)")});
    }

    // §13.1 — optional: the command line or the host may give it.
    double d = 0.0;
    if (const ast::SimLine* l = sim_line("duration", src);
        l && time_value(l->value.get(), *src, "sim.duration", d) && have_step) {
        const double n = std::floor(d / m.step + 0.5);
        if (n < 0.0 || std::fabs(n * m.step - d) > 1e-9 * d)
            diag_.error("SE0267", *src, l->value_loc,
                        "`sim.duration` is not a whole number of base steps",
                        "not a multiple of the step",
                        {note("the step is " + cpp_number(m.step) + " s, and a run is a whole "
                              "number of ticks (§13.1)")});
        else
            m.duration = d;
    }

    // §10.4 — what every node's `sample_rate` reads.
    base_rate_ = m.step > 0.0 ? 1.0 / m.step : 0.0;
    return root && have_step;
}

// ═════════════════════════════════════════════════════════════════════════════
//  Instantiation
// ═════════════════════════════════════════════════════════════════════════════

// §13.3 — last writer wins. Every match is marked used, not just the winner,
// so a superseded duplicate is not then reported as having hit nothing.
OverrideEntry* Elaborator::find_override(const std::string& path) {
    OverrideEntry* found = nullptr;
    for (OverrideEntry& e : overrides_) {
        if (e.path != path) continue;
        e.used = true;
        found = &e;
    }
    return found;
}

void Elaborator::no_link(const Source& src, Loc loc, const std::string& path,
                         const std::string& what) {
    diag_.error("SE0463", src, loc, "`detach` on `" + path + "`, which has no link to cut",
                "nothing to detach",
                {note(what + "; `detach` marks an override that cuts a setting off from "
                             "the binding or derived default that drives it (\xc2\xa7""13.3)"),
                 help("write `" + path + " = \xe2\x80\xa6;`")});
    failed_ = true;
}

void Elaborator::detach_in_binding(const Source& src, const ast::Binding& b) {
    diag_.error("SE0463", src, b.loc, "`detach` on the binding of `" + b.name + "`",
                "a binding cuts nothing",
                {note("a binding is the author configuring a node, and it may set any "
                      "setting; `detach` marks an override, a line of a sim, "
                      "that cuts a linked setting (\xc2\xa7""13.3)"),
                 help("remove `detach`")});
    failed_ = true;
}

void Elaborator::apply_overrides(const NodeInfo* def, const std::string& path,
                                 std::map<std::string, Pin>& pinned) {
    for (const auto& si : def->settings) {
        // §6.2c — the leaves this setting carries. A line names one of them, or
        // gives the record a brace list, which is a line for each field in it.
        std::vector<Leafling> leaves;
        destructure(bound_type(si.type), nullptr, si.name, si.loc, *def->file->src,
                    "setting `" + si.name + "`", leaves);

        OverrideEntry* whole = si.type.is_record ? find_override(sub(path, si.name)) : nullptr;
        std::vector<Leafling> given;
        if (whole) {
            if (whole->value->kind == ast::Expr::Kind::Aggregate) {
                if (!destructure(bound_type(si.type), whole->value, si.name, whole->loc,
                                 *whole->src, "setting `" + whole->path + "`", given)) {
                    failed_ = true;
                    given.clear();
                }
            } else {
                std::string one;
                for (const Leafling& lf : leaves) {
                    if (!one.empty()) one += ", ";
                    one += "`" + sub(path, lf.key) + "`";
                }
                diag_.error("SE0460", *whole->src, whole->loc,
                            "override `" + whole->path + "` names a record, not a value",
                            "a record has no single value",
                            {note("address one field at a time: " + one),
                             note("or give the fields a brace list, `{ x = 1.0, y = 2.0 }` "
                                  "(\xc2\xa7""6.2c)")});
                failed_ = true;
            }
        }

        for (std::size_t k = 0; k < leaves.size(); ++k) {
            const Leafling& lf = leaves[k];
            OverrideEntry* o = find_override(sub(path, lf.key));
            const ast::Expr* value = o ? o->value : nullptr;
            // Of the field's own line and the record's, the later one.
            if (k < given.size() && given[k].expr && (!o || whole > o)) {
                o = whole;
                value = given[k].expr;
            }
            if (!o) continue;
            Value v;
            double d = 0.0;
            if (eval_at(value, lf.type, *o->src, Env{}, v) &&
                coerce(v, lf.type, *o->src, o->loc,
                       ("setting `" + o->path + "`").c_str(), d)) {
                // §13.3 — an override detaches from the flow-down, so it emits
                // as a literal and the binding that would otherwise drive this
                // setting is simply not run. Evaluated in an empty environment,
                // so there is nothing it could depend on anyway. An enumerator's
                // literal is its own spelling (§7.2a), not its number.
                Pin p{d, (lf.type.enm || lf.type.text) ? v.code : ec_num(d), true, v.text};
                p.overridden = true;
                p.detach = o->detach;
                p.src = o->src;
                p.loc = o->loc;
                // What the override displaces: the parent's binding, unless an
                // earlier override (the root block) already displaced it, in
                // which case the root block's own record of it carries over.
                auto prev = pinned.find(lf.key);
                if (prev != pinned.end()) {
                    p.bound = prev->second.overridden ? prev->second.bound : true;
                    p.link = prev->second.overridden ? prev->second.link : prev->second.code;
                    p.link_constant = prev->second.overridden ? prev->second.link_constant
                                                              : prev->second.constant;
                }
                pinned[lf.key] = std::move(p);
            } else {
                // The override was the diagnostic. `emplace`, so a binding the
                // parent pinned still stands; only a leaf that nothing else
                // binds is filled, and then it is not also reported as SE0420.
                pinned.emplace(lf.key, Pin{0.0, ec_num(0.0), true, {}});
            }
        }
    }
}

// §6.2c — split a value across a record's field tree.
//
// This is where a brace list is consumed. It is deliberately NOT part of `eval`:
// §7.2 says every value is a real number with a dimension, and that stays true
// because an aggregate never becomes a `Value`. It is matched against the
// declared shape here, at the declaration site, and what comes out the other
// side is one ordinary scalar expression per leaf.
bool Elaborator::destructure(const Type& target, const ast::Expr* value,
                             const std::string& key, Loc decl_loc, const Source& src,
                             const std::string& what, std::vector<Leafling>& out) {
    const bool agg = value && value->kind == ast::Expr::Kind::Aggregate;

    if (!target.is_record) {
        if (agg) {
            diag_.error("SE0426", src, value->loc,
                        "a brace list where " + what + " declares a scalar",
                        "`" + target.scalar + "(" + target.unit.str() + ")` is not a record",
                        {note("a brace list initialises a record, field by field "
                              "(\xc2\xa7""6.2c)")});
            return false;
        }
        out.push_back(
            Leafling{key, target, value, value ? value->loc : decl_loc, decl_loc});
        return true;
    }

    const RecordInfo* rec = target.record;
    if (!rec) return false;

    // A whole-record copy — `limit = param.accel_limit`. One spelling reaches
    // every leaf, so the per-leaf references are synthesised rather than
    // written out. Whether the source really has those leaves is settled by the
    // ordinary `param.*` lookup in `eval`, which reports SE0304 against the
    // dotted name and lists what IS in scope.
    if (value && value->kind == ast::Expr::Kind::Param) {
        bool ok = true;
        for (const Field& f : rec->fields) {
            auto e = std::make_unique<ast::Expr>();
            e->kind = ast::Expr::Kind::Param;
            e->text = value->text + "." + f.name;
            e->loc = value->loc;
            const ast::Expr* raw = e.get();
            synth_.push_back(std::move(e));
            ok = destructure(field_type(target, f), raw, key + "." + f.name, decl_loc, src,
                             what, out) && ok;
        }
        return ok;
    }

    if (value && !agg) {
        diag_.error("SE0426", src, value->loc,
                    "a value where " + what + " declares the record `" + rec->fq + "`",
                    "expected a brace list",
                    {note("\xc2\xa7""7 is a scalar language: a record is built field by "
                          "field, not computed (\xc2\xa7""6.2c)")});
        return false;
    }

    // Which expression initialises which field. A field with none is not an
    // error here: it falls through with a null expression, and whether that
    // means "keep the default" or "still required" is the caller's to decide.
    std::vector<const ast::Expr*> supplied(rec->fields.size(), nullptr);
    bool ok = true;

    if (agg && value->field_names.empty()) {
        // Positional: complete, and in the order the `type` declares.
        if (value->args.size() != rec->fields.size()) {
            std::string have;
            for (const Field& f : rec->fields) {
                if (!have.empty()) have += ", ";
                have += f.name;
            }
            diag_.error("SE0423", src, value->loc,
                        "`" + rec->fq + "` has " + std::to_string(rec->fields.size()) +
                            " field(s), but the brace list gives " +
                            std::to_string(value->args.size()),
                        "wrong number of values",
                        {note("fields, in order: " + have),
                         help("a positional brace list must be complete; name the fields "
                              "to give only some of them (\xc2\xa7""6.2c)")});
            ok = false;
        }
        for (std::size_t i = 0; i < value->args.size() && i < rec->fields.size(); ++i)
            supplied[i] = value->args[i].get();
    } else if (agg) {
        // Named: order-free, and may be partial.
        for (std::size_t i = 0; i < value->field_names.size() && i < value->args.size();
             ++i) {
            const std::string& fname = value->field_names[i];
            const Loc floc = i < value->field_locs.size() ? value->field_locs[i]
                                                          : value->loc;
            std::size_t idx = rec->fields.size();
            for (std::size_t j = 0; j < rec->fields.size(); ++j)
                if (rec->fields[j].name == fname) { idx = j; break; }
            if (idx == rec->fields.size()) {
                std::string have;
                for (const Field& f : rec->fields) {
                    if (!have.empty()) have += ", ";
                    have += "`" + f.name + "`";
                }
                diag_.error("SE0424", src, floc,
                            "`" + rec->fq + "` has no field `" + fname + "`",
                            "unknown field", {help("it declares " + have)});
                ok = false;
                continue;
            }
            if (supplied[idx]) {
                diag_.error("SE0425", src, floc,
                            "field `" + fname + "` is given twice", "already given");
                ok = false;
                continue;
            }
            supplied[idx] = value->args[i].get();
        }
    }

    for (std::size_t i = 0; i < rec->fields.size(); ++i)
        ok = destructure(field_type(target, rec->fields[i]), supplied[i],
                         key + "." + rec->fields[i].name, decl_loc, src, what, out) && ok;
    return ok;
}

// §13.3 — the settings an expression reads, root-relative, in order of first
// appearance: what a linked setting is linked to. `ticks` puts each in
// backticks, for a diagnostic.
static std::string link_names(const ExprCode& code, bool ticks) {
    std::vector<std::string> seen;
    for (const ExprTok& t : code) {
        if (t.kind != ExprTok::Kind::Param) continue;
        const std::string n = t.owner.empty() ? t.text : t.owner + "." + t.text;
        if (std::find(seen.begin(), seen.end(), n) == seen.end()) seen.push_back(n);
    }
    std::string out;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        if (i) out += i + 1 == seen.size() ? " and " : ", ";
        out += ticks ? "`" + seen[i] + "`" : seen[i];
    }
    return out.empty() ? std::string("an expression") : out;
}

bool Elaborator::settings_of(const NodeInfo* def,
                             const std::map<std::string, Pin>& pinned,
                             const Source& src, Loc loc, std::vector<SettingValue>& out) {
    const Source& def_src = *def->file->src;
    Env env;

    // §6.2c — every setting expanded to the scalars it actually carries, in
    // declaration order. A scalar setting yields one leaf keyed by its own name,
    // so the walk below is the walk it has always been; a record setting simply
    // contributes more than one node to it.
    bool shape_ok = true;
    std::vector<Leafling> leaves;
    for (const auto& si : def->settings) {
        const std::size_t before = leaves.size();
        if (!destructure(bound_type(si.type), si.default_value, si.name, si.loc, def_src,
                         "setting `" + si.name + "`", leaves)) {
            shape_ok = false;
            for (std::size_t i = before; i < leaves.size(); ++i) leaves[i].errored = true;
        }
    }
    // What each setting will be assigned in the configuration program: a pinned
    // one keeps the expression that pinned it, a derived one gets its coerced
    // default below. Collected here rather than in `out` because the topological
    // walk decides the order and this map preserves it by name.
    std::map<std::string, Pin> resolved;

    // Every setting in scope reads as its own `param` member, whatever produced
    // its value: at configuration the member is what a sibling expression sees,
    // so an override of this setting reaches everything derived from it.
    for (const Leafling& lf : leaves) {
        auto it = pinned.find(lf.key);
        if (it == pinned.end()) continue;
        resolved[lf.key] = it->second;
        // §6.2a — SUBSTITUTED, for the same reason the derived-default path
        // below coerces against `bound()`: a setting may be declared in a unit
        // parameter (`sigma (U)`), and a sibling expression that reads it must
        // see this instance's real unit, not the definition's `(U)`. Leaving it
        // unsubstituted made every setting derived from a pinned unit-parametric
        // setting come out dimensionless, which surfaced as a bogus `SE0410`
        // pointing INTO the library rather than at the binding.
        Value v{it->second.value, lf.type.unit, false};
        v.code = ec_param_value(settings_path_, lf.key, lf.type.scalar, lf.type.enm);
        v.constant = false;
        v.enm = lf.type.enm;
        v.is_text = lf.type.text;
        v.text = it->second.text;
        v.cap = lf.type.capacity;
        env[lf.key] = std::move(v);
    }

    // Topological evaluation of the unpinned defaults (§6.2). The graph is
    // walked depth-first; a back edge is a cycle.
    enum class Mark { White, Grey, Black };
    std::map<std::string, Mark> mark;
    for (const Leafling& lf : leaves)
        mark[lf.key] = env.count(lf.key) ? Mark::Black : Mark::White;

    std::vector<std::string> stack;
    std::function<bool(const Leafling&)> visit = [&](const Leafling& s) -> bool {
        if (mark[s.key] == Mark::Black) return true;
        if (mark[s.key] == Mark::Grey) {
            std::string cycle;
            for (const std::string& n : stack) cycle += n + " -> ";
            cycle += s.key;
            diag_.error("SE0421", def_src, s.decl_loc,
                        "cycle among derived settings of `" + def->def->name + "`",
                        "`" + s.key + "` depends on itself",
                        {note("cycle: " + cycle),
                         note("settings are a dependency graph requiring a topological "
                              "sort, so a cycle has no value (§6.2)")});
            mark[s.key] = Mark::Black;
            return false;
        }
        mark[s.key] = Mark::Grey;
        stack.push_back(s.key);

        bool ok = true;
        if (s.errored) {
            // The shape error is the diagnostic; `unbound` would be a second
            // report of the same mistake.
            ok = false;
        } else if (!s.expr) {
            // §6.2 — no default means required, and every instantiation must
            // bind it. Checked statically, here.
            diag_.error("SE0420", src, loc,
                        "required setting `" + s.key + "` is not bound",
                        "instantiated here",
                        {note("declared with no default, so every instantiation must "
                              "bind it (§6.2)",
                              def->file->path + ":" +
                                  std::to_string(s.decl_loc.line))});
            ok = false;
        } else {
            // Resolve dependencies first.
            std::vector<const ast::Expr*> work{s.expr};
            while (!work.empty()) {
                const ast::Expr* e = work.back();
                work.pop_back();
                if (!e) continue;
                if (e->kind == ast::Expr::Kind::Param) {
                    // §6.2c — `param.offset.x` names a leaf, so the dotted
                    // text IS the graph key and no field walk is needed here.
                    for (const Leafling& other : leaves)
                        if (other.key == e->text && mark[other.key] != Mark::Black)
                            ok = visit(other) && ok;
                }
                work.push_back(e->lhs.get());
                work.push_back(e->rhs.get());
                for (const ast::ExprPtr& arg : e->args) work.push_back(arg.get());
            }
            Value v;
            if (ok && eval_at(s.expr, s.type, def_src, env, v)) {
                // §6.2a — a setting may be declared in a unit parameter
                // (`limit (U)`), so this must coerce against the instance's
                // substituted unit rather than the definition's `(U)`. §6.2c
                // put the substituted unit on the leaf, so it is already right.
                double d = 0.0;
                ExprCode code;
                if (coerce(v, s.type, def_src, s.loc,
                           ("setting `" + s.key + "`").c_str(), d, &code)) {
                    resolved[s.key] = Pin{d, std::move(code), v.constant, v.text};
                    Value bound_v{d, s.type.unit, false};
                    bound_v.code =
                        ec_param_value(settings_path_, s.key, s.type.scalar, s.type.enm);
                    bound_v.constant = false;
                    bound_v.enm = s.type.enm;
                    bound_v.is_text = s.type.text;
                    bound_v.text = v.text;
                    bound_v.cap = s.type.capacity;
                    env[s.key] = std::move(bound_v);
                } else {
                    ok = false;
                }
            } else {
                ok = false;
            }
        }
        stack.pop_back();
        mark[s.key] = Mark::Black;
        return ok;
    };

    bool ok = shape_ok;

    sample_rate_ = base_rate_;   // §10.4

    for (const Leafling& lf : leaves) ok = visit(lf) && ok;

    // §13.3 — an override cuts a link when what it displaced reads another
    // setting: the parent's binding if there was one, or else this node's own
    // default. That has to be written `detach` (SE0462), and a `detach` that
    // cuts nothing is refused (SE0463). A cut setting stays linked in the
    // generated code — the link is emitted and the override's value becomes a
    // preset pin — so a later override at configuration needs `detach` too.
    auto reads_param = [](const ast::Expr* root) {
        std::vector<const ast::Expr*> work{root};
        while (!work.empty()) {
            const ast::Expr* e = work.back();
            work.pop_back();
            if (!e) continue;
            if (e->kind == ast::Expr::Kind::Param) return true;
            work.push_back(e->lhs.get());
            work.push_back(e->rhs.get());
            for (const ast::ExprPtr& arg : e->args) work.push_back(arg.get());
        }
        return false;
    };
    std::map<std::string, ExprCode> cut;
    for (const Leafling& lf : leaves) {
        auto pit = pinned.find(lf.key);
        if (pit == pinned.end() || !pit->second.overridden) continue;
        const Pin& p = pit->second;
        bool linked = false;
        ExprCode link;
        if (p.bound) {
            linked = !p.link_constant;
            link = p.link;
        } else if (lf.expr && !lf.errored && reads_param(lf.expr)) {
            Value v;
            double d = 0.0;
            ExprCode code;
            if (eval_at(lf.expr, lf.type, def_src, env, v) &&
                coerce(v, lf.type, def_src, lf.loc, ("setting `" + lf.key + "`").c_str(), d,
                       &code)) {
                linked = !v.constant;
                link = std::move(code);
            }
        }
        const std::string full = sub(settings_path_, lf.key);
        if (linked && !p.detach) {
            const std::string names = link_names(link, true);
            diag_.error("SE0462", *p.src, p.loc,
                        "override of `" + full + "` cuts its link to " + names,
                        "a linked setting",
                        {note(std::string(p.bound ? "its binding in the parent reads "
                                                  : "its default reads ") +
                              names + "; overridden, it stops following, and a later "
                                      "change there no longer reaches it (\xc2\xa7""13.3)"),
                         help("mark the cut: `detach " + full + " = \xe2\x80\xa6;`")});
            failed_ = true;
        } else if (!linked && p.detach) {
            no_link(*p.src, p.loc, full,
                    p.bound ? "its binding in the parent is a literal"
                    : lf.expr ? "its default is a literal"
                              : "it has no default, and nothing binds it");
        }
        if (linked) cut[lf.key] = std::move(link);
    }

    slots_.clear();
    for (const Leafling& lf : leaves) {
        SettingValue sv;
        sv.name = lf.key;
        // §15.6 promises the manifest reader that `value` is already in `unit`.
        // §6.2c put the substituted unit on the leaf, which for a record field
        // means the field's own unit and not the record's arguments.
        sv.unit = lf.type.unit;
        sv.scalar = lf.type.scalar;
        sv.enm = lf.type.enm;
        auto it = env.find(lf.key);
        sv.value = it == env.end() ? 0.0 : it->second.v;
        sv.is_text = lf.type.text;
        sv.capacity = lf.type.capacity;
        if (it != env.end()) sv.text = it->second.text;

        // §6.2b — the same leaf as one assignment in the configuration program.
        // `leaves` is already in the order the topological walk above settled,
        // so appending here preserves it.
        SettingSlot slot;
        slot.path = sub(settings_path_, lf.key);
        slot.owner = settings_path_;
        slot.name = lf.key;
        // §6.2c — the declaration the leaf belongs to. A dotted `name` addresses
        // INTO a member; it cannot declare one, so a composite's parameter
        // struct needs the setting itself (§15.5).
        slot.decl = lf.key.substr(0, lf.key.find('.'));
        if (const NodeInfo::SettingInfo* si = def->setting(slot.decl))
            slot.decl_type = bound_type(si->type);
        else
            slot.decl_type = lf.type;
        slot.unit = sv.unit;
        slot.scalar = sv.scalar;
        slot.enm = sv.enm;
        slot.value = sv.value;
        slot.is_text = sv.is_text;
        slot.capacity = sv.capacity;
        slot.text = sv.text;
        auto r = resolved.find(lf.key);
        auto c = cut.find(lf.key);
        if (c != cut.end()) {
            slot.expr = c->second;
            slot.constant = false;
            slot.preset = true;
            slot.preset_expr = r != resolved.end() ? r->second.code : ExprCode{};
        } else if (r != resolved.end()) {
            slot.expr = r->second.code;
            slot.constant = r->second.constant;
        } else {
            // A required setting nobody bound: already reported as SE0420, and
            // the program still needs a well-formed entry to stay emittable.
            slot.expr = sv.is_text ? ec_lit("std::string_view()") : ec_num(sv.value);
        }
        slot.linked = !slot.constant;
        if (slot.linked) slot.link = link_names(slot.expr, false);
        auto from = pinned.find(lf.key);
        slot.given_in = (from == pinned.end()                         ? def_src
                         : from->second.overridden && from->second.src ? *from->second.src
                                                                       : src).path();
        slot.placed_in = src.path();
        slots_.push_back(std::move(slot));

        out.push_back(std::move(sv));
    }
    return ok;
}

std::vector<Unit> Elaborator::unit_args_of(const NodeInfo* parent, const NodeInfo* child,
                                           const ast::Instance& inst, const Source& src) {
    const std::size_t want = child->unit_params.size();
    const std::size_t got = inst.unit_args.size();
    std::vector<Unit> out;

    if (want != got) {
        std::string names;
        for (const std::string& p : child->unit_params) {
            if (!names.empty()) names += ", ";
            names += p;
        }
        std::vector<Attachment> att;
        if (want == 0)
            att.push_back(note("`" + child->def->name + "` declares no `units` section"));
        else
            att.push_back(note("`" + child->def->name + "` declares " + std::to_string(want) +
                               " unit parameter" + (want == 1 ? "" : "s") + ": " + names));
        att.push_back(help("unit arguments are positional, after the definition — "
                           "`node x : " + child->def->name + " (m/s^2) { … };`"));
        diag_.error("SE0419", src, got ? inst.unit_args_loc : inst.loc,
                    "`" + child->def->name + "` takes " + std::to_string(want) +
                        " unit argument" + (want == 1 ? "" : "s") + ", given " +
                        std::to_string(got),
                    "wrong number of unit arguments", std::move(att));
        failed_ = true;
        return out;
    }

    for (const ast::UnitPtr& u : inst.unit_args) {
        // §6.2a — evaluated in the ENCLOSING node's parameter scope, so a
        // parametric composite may pass its own `U` down: `ct.Biquad(U)`, or
        // any expression over it. `bound()` then substitutes this instance's
        // own binding, which is already live, and a parameter that names
        // nothing outside falls through to `SE0414` as it always did.
        UnitEval ue(src, diag_, parent->unit_params);
        Unit bound_unit;
        if (!ue.eval(u.get(), bound_unit)) {
            failed_ = true;
            // Keep whatever evaluation salvaged rather than substituting `(-)`.
            // `UnitEval` leaves the best partial unit behind — `(rad)` for
            // `(rad/sec)`, whose numerator was fine — and a record REFERENCE to
            // the same bad spelling keeps that partial (`resolve.cpp`). When the
            // two paths recover differently, a port declared `Vec3(rad/sec)` and
            // the `Merge3(rad/sec)` feeding it disagree, and one `SE0414` grows a
            // spurious `SE0410` about units the author never wrote.
            out.push_back(bound(bound_unit));
            continue;
        }
        bound_unit = bound(bound_unit);
        if (bound_unit.nonradian_angle) {
            // Same reason as `SE0415`: this unit becomes a declared unit of
            // every port that mentions the parameter.
            diag_.error("SE0415", src, inst.unit_args_loc,
                        "`(" + bound_unit.str() + ")` may not be a unit argument",
                        "declare this in radians",
                        {note("a unit argument becomes the declared unit of every port "
                              "that names the parameter (§4.5, §6.2a)")});
            failed_ = true;
        }
        out.push_back(std::move(bound_unit));
    }
    return out;
}

void Elaborator::instantiate(const NodeInfo* def, const std::string& path,
                             std::map<std::string, Pin> pinned, const Source& src,
                             Loc loc, int depth, Model& m,
                             std::vector<Unit> unit_binding) {
    if (depth > 64) {
        diag_.error("SE0312", src, loc,
                    "recursive instantiation of `" + def->fq + "`",
                    "nesting is unbounded here",
                    {note("a composite is flattened at elaboration, so a node that "
                          "transitively contains itself has no finite runtime form "
                          "(§15.2)")});
        failed_ = true;
        return;
    }
    instances_[path] = def;

    // §5.1b — away from the root, a string input only reads, so it states no
    // capacity. The root's own inputs are the host's storage and are checked
    // in `resolve_boundary` (SE0326).
    if (!path.empty() && string_input_reported_.insert(def).second)
        for (const Field& f : def->inputs)
            if (f.type.text && f.type.capacity > 0) {
                diag_.error("SE0324", *def->file->src, f.loc,
                            "a capacity on string input `" + f.name + "` of `" + def->fq +
                                "`, which is not the root",
                            "a reader holds no text",
                            {note("an input reads the producer's storage, so away from the "
                                  "root it has no size of its own and accepts any capacity; "
                                  "only the root's inputs are the host's storage "
                                  "(\xc2\xa7""5.1b)"),
                             help("write `" + f.name + ": string;`")});
                failed_ = true;
            }

    // Swapped in for the duration of this node, and restored on the way out so
    // the recursion into children does not inherit the parent's binding.
    std::vector<Unit> saved_binding;
    saved_binding.swap(unit_binding_);
    unit_binding_ = std::move(unit_binding);
    struct RestoreBinding {
        std::vector<Unit>& live;
        std::vector<Unit>& saved;
        ~RestoreBinding() { live.swap(saved); }
    } restore_binding{unit_binding_, saved_binding};

    apply_overrides(def, path, pinned);
    std::vector<SettingValue> settings;
    settings_path_ = path;
    if (!settings_of(def, pinned, src, loc, settings)) failed_ = true;

    // §6.2b — this node's slice of the configuration program, appended in walk
    // order. Parents are instantiated before their children and a node's own
    // settings are topologically sorted within it, so appending as we go yields
    // a globally valid order with no second sort.
    for (SettingSlot& slot : slots_) m.settings.push_back(std::move(slot));
    slots_.clear();

    for (const SettingValue& s : settings) known_setting_paths_.push_back(sub(path, s.name));

    // A child binding is evaluated in the parent's scope, so `param.*` here
    // reads the PARENT's members — the second of the two owners an ExprTok can
    // name, and what makes an override of a composite setting flow downward.
    Env env;
    for (const SettingValue& s : settings) {
        Value v{s.value, s.unit, false};
        v.code = ec_param_value(path, s.name, s.scalar, s.enm);
        v.constant = false;
        v.enm = s.enm;
        v.is_text = s.is_text;
        v.text = s.text;
        v.cap = s.capacity;
        env[s.name] = std::move(v);
    }

    if (def->composite) {
        const Source& def_src = *def->file->src;

        // §6.9.3 — groups, for the topology printers and nothing else.
        const ast::Structure& st = def->def->structure;
        const std::size_t group_base = m.groups.size();
        for (const ast::Group& g : st.groups) {
            Model::Group mg;
            mg.owner = path;
            mg.label = g.label;
            if (g.parent != static_cast<std::size_t>(-1)) mg.parent = group_base + g.parent;
            mg.file = def->file->path;
            mg.line = g.loc.line;
            mg.doc = doc_comment_at(def->file->ast->doc_lines, g.start_line);
            mg.collapsed = g.diagram.collapse == ast::DiagramHints::Collapse::Collapsed;
            m.groups.push_back(std::move(mg));
        }
        for (const ast::Instance& inst : st.instances)
            if (inst.group != static_cast<std::size_t>(-1))
                m.instance_group[sub(path, inst.name)] = group_base + inst.group;

        // §6.15 — an instance's own `@diagram` wins over its definition's. A
        // leaf child with one was refused at stage 3 (SE0321).
        for (const ast::Instance& inst : st.instances) {
            auto it = def->children.find(inst.name);
            if (it == def->children.end() || !it->second->composite) continue;
            using C = ast::DiagramHints::Collapse;
            const C own = inst.diagram.collapse;
            const C deflt = it->second->def->diagram.collapse;
            if (own == C::Collapsed || (own == C::Unset && deflt == C::Collapsed))
                m.collapsed.insert(sub(path, inst.name));
        }

        // §6.2a — evaluated once per composite and shared with `collect_wires`,
        // which needs them to make endpoint units concrete. Computing them in
        // both places would report every arity error twice.
        std::map<std::string, std::vector<Unit>> child_bindings;
        for (const ast::Instance& inst : def->def->structure.instances) {
            auto it = def->children.find(inst.name);
            if (it == def->children.end()) continue;
            if (it->second->unit_params.empty() && inst.unit_args.empty()) continue;
            child_bindings[inst.name] = unit_args_of(def, it->second, inst, def_src);
        }

        // The child composites' declared ports, for the topology page.
        for (const ast::Instance& inst : st.instances) {
            auto it = def->children.find(inst.name);
            if (it == def->children.end() || !it->second->composite) continue;
            auto bit = child_bindings.find(inst.name);
            auto bound = [&](Field f) {
                if (bit != child_bindings.end()) f.type = bind_type(f.type, bit->second);
                return f;
            };
            Model::CompositePorts cp;
            for (const Field& f : it->second->inputs) cp.ins.push_back(bound(f));
            for (const Field& f : it->second->outputs) cp.outs.push_back(bound(f));
            m.composite_ports[sub(path, inst.name)] = std::move(cp);
        }

        collect_wires(def, path, m, child_bindings);
        for (const ast::Instance& inst : def->def->structure.instances) {
            auto child_it = def->children.find(inst.name);
            if (child_it == def->children.end()) continue;
            const NodeInfo* child = child_it->second;

            std::map<std::string, Pin> child_pinned;
            std::set<std::string> bound;
            for (const ast::Binding& b : inst.bindings) {
                if (b.detach) detach_in_binding(def_src, b);
                const NodeInfo::SettingInfo* target = child->setting(b.name);
                if (!target) {
                    std::vector<Attachment> att;
                    std::string have;
                    for (const auto& s : child->settings) {
                        if (!have.empty()) have += ", ";
                        have += "`" + s.name + "`";
                    }
                    if (!have.empty()) att.push_back(help("`" + child->def->name +
                                                          "` declares " + have));
                    diag_.error("SE0441", def_src, b.loc,
                                "`" + child->def->name + "` has no setting `" + b.name +
                                    "`",
                                "unknown setting", std::move(att));
                    failed_ = true;
                    continue;
                }
                if (!bound.insert(b.name).second) {
                    diag_.error("SE0441", def_src, b.loc,
                                "setting `" + b.name + "` is bound twice", "already bound");
                    failed_ = true;
                    continue;
                }
                // §6.2a — the child's setting may be declared in one of the
                // child's unit parameters, so the binding is checked against
                // the CHILD's substitution, not this composite's.
                Type child_target = target->type;
                auto cb = child_bindings.find(inst.name);
                if (cb != child_bindings.end())
                    child_target = bind_type(target->type, cb->second);

                // §6.2c — a binding may name a record, and then it pins one leaf
                // per field. A scalar binding splits into exactly one leaf,
                // which is the path this has always taken.
                std::vector<Leafling> bl;
                if (!destructure(child_target, b.value.get(), b.name, b.loc, def_src,
                                 "setting `" + b.name + "`", bl)) {
                    failed_ = true;
                    // The binding was meant to bind these, and saying so was the
                    // whole error. Pin every leaf it covers so the child does not
                    // answer one bad brace list with an SE0420 per field; the
                    // values are inert, because the run is already refused.
                    std::vector<Leafling> all;
                    destructure(child_target, nullptr, b.name, b.loc, def_src,
                                "setting `" + b.name + "`", all);
                    for (const Leafling& lf : all)
                        child_pinned.emplace(lf.key, Pin{0.0, ec_num(0.0), true, {}});
                    continue;
                }
                for (const Leafling& lf : bl) {
                    // A partial named list leaves a field unmentioned; that leaf
                    // simply is not pinned, and the child's own default runs.
                    if (!lf.expr) continue;
                    Value v;
                    double d = 0.0;
                    ExprCode code;
                    if (eval_at(lf.expr, lf.type, def_src, env, v) &&
                        coerce(v, lf.type, def_src, lf.loc,
                               ("setting `" + lf.key + "`").c_str(), d, &code)) {
                        child_pinned[lf.key] = Pin{d, std::move(code), v.constant, v.text};
                    } else {
                        failed_ = true;
                        // Bound, just not to anything that evaluates: pinned
                        // inert for the same reason as a bad brace list above,
                        // or a required leaf is reported a second time as SE0420.
                        child_pinned.emplace(lf.key, Pin{0.0, ec_num(0.0), true, {}});
                    }
                }
            }
            auto bit = child_bindings.find(inst.name);
            instantiate(child, sub(path, inst.name), child_pinned, def_src, inst.loc,
                        depth + 1, m,
                        bit == child_bindings.end() ? std::vector<Unit>{} : bit->second);
        }
        return;
    }

    // ─── A leaf ──────────────────────────────────────────────────────────────
    Leaf leaf;
    leaf.path = path;
    leaf.node = def;
    leaf.loc = loc;
    leaf.settings = std::move(settings);

    const Source& def_src = *def->file->src;
    for (const auto& st : def->states) {
        StateSlot slot;
        // §6.2a — a value for a `(U)` state is checked against what this
        // instance binds `U` to, as a setting's is.
        const Type type = bound_type(st.type);
        slot.name = st.name;
        slot.kind = st.kind;
        slot.unit = bound(st.type.unit);
        slot.der_unit = bound(st.der_unit);
        slot.scalar = st.type.scalar;
        slot.enm = st.type.enm;
        slot.given_in = def_src.path();
        slot.placed_in = src.path();
        if (st.extent) extent_of(st.extent, st.extent_loc, def_src, env, sub(path, st.name),
                                 slot.extent);
        if (st.initial) {
            Value v;
            if (eval_at(st.initial, type, def_src, env, v) &&
                coerce(v, type, def_src, st.initial->loc,
                       ("state `" + st.name + "`").c_str(), slot.initial, &slot.expr) &&
                !v.constant) {
                slot.linked = true;
                slot.link = link_names(slot.expr, false);
            }
        }
        // §13.3 — an initial value that reads a setting is linked to it, so an
        // override is a cut and says so, exactly as a derived setting's does.
        auto check_cut = [&](const OverrideEntry& o) {
            if (slot.linked && !o.detach) {
                const std::string names = link_names(slot.expr, true);
                diag_.error("SE0462", *o.src, o.loc,
                            "override of `" + o.path + "` cuts its link to " + names,
                            "a linked initial value",
                            {note("its default reads " + names +
                                  "; overridden, it stops following, and a later change there "
                                  "no longer reaches it (\xc2\xa7""13.3)"),
                             help("mark the cut: `detach " + o.path + " = \xe2\x80\xa6;`")});
                failed_ = true;
            } else if (!slot.linked && o.detach) {
                no_link(*o.src, o.loc, o.path, "its default is a literal");
            }
        };
        // §13.4 — an IC override rides the SAME channel as a setting.
        known_setting_paths_.push_back(sub(path, st.name));
        if (OverrideEntry* o = find_override(sub(path, st.name))) {
            if (slot.extent.present) {
                // §6.4a — there is no path naming the whole array. §7 has
                // no aggregate value to assign to it, and the declared default
                // already covers the uniform case.
                diag_.error("SE0460", *o->src, o->loc,
                            "`" + o->path + "` is an array state and has no whole-array "
                            "value",
                            "an element index is required",
                            {note("an array state is addressed one element at a time, "
                                  "`" + o->path + "[0]` (§13.4)"),
                             note("the declared default already initialises every "
                                  "element (§6.4a)")});
                failed_ = true;
            } else {
                check_cut(*o);
                slot.preset = slot.linked;
                slot.given_in = o->src->path();
                Value v;
                if (eval_at(o->value, type, *o->src, Env{}, v))
                    coerce(v, type, *o->src, o->loc,
                           ("initial condition `" + o->path + "`").c_str(), slot.initial);
            }
        }
        // §13.4 — `bw.w1[3] = 0 (-);`. The index cannot be checked here at
        // all: the extent settles at configuration, and the same source may be
        // valid against one `order` and invalid against another (§6.2b).
        if (slot.extent.present) {
            const std::string base = sub(path, st.name);
            for (OverrideEntry& o : overrides_) {
                std::string seg;
                std::size_t index = 0;
                if (!split_index(o.path, seg, index) || seg != base) continue;
                o.used = true;
                check_cut(o);
                StateSlot::ElementIC ic;
                ic.index = index;
                Value v;
                if (!eval(o.value, *o.src, Env{}, v)) continue;
                if (!coerce(v, type, *o.src, o.loc,
                            ("initial condition `" + o.path + "`").c_str(), ic.value))
                    continue;
                slot.element_ic.push_back(ic);
                Model::ElementRef ref;
                ref.path = o.path;
                ref.continuous = slot.kind == ast::StateKind::Continuous;
                ref.index = index;
                m.element_refs.push_back(std::move(ref));
                element_sites_.push_back({m.element_refs.size() - 1, m.leaves.size(),
                                          leaf.states.size()});
            }
        }
        leaf.states.push_back(std::move(slot));
    }

    // §6.5 — an array var. Node-private storage, so nothing external ever
    // addresses it; all it needs is a size, which lands at configuration with
    // every other extent.
    for (const Field& v : def->vars) {
        if (!v.extent) continue;
        ArrayVar av;
        av.name = v.name;
        if (extent_of(v.extent, v.extent_loc, def_src, env, sub(path, v.name), av.extent))
            leaf.array_vars.push_back(std::move(av));
    }

    // §6.2a — the ports as this instance actually sees them. For a
    // non-parametric node `bound` is the identity, so this is a copy.
    for (const Field& f : def->inputs) {
        Field g = f;
        g.type = bound_type(f.type);
        leaf.ports_in.push_back(std::move(g));
    }
    for (const Field& f : def->outputs) {
        Field g = f;
        g.type = bound_type(f.type);
        leaf.ports_out.push_back(std::move(g));
    }

    leaf_by_path_[path] = m.leaves.size();
    for (const Field& f : def->outputs)
        leaf_outputs_[sub(path, f.name)] = {m.leaves.size(), f.name};
    m.leaves.push_back(std::move(leaf));
}

// ═════════════════════════════════════════════════════════════════════════════
//  Wires
// ═════════════════════════════════════════════════════════════════════════════

bool Elaborator::port_conversion(const Field& from, const Field& to, const Source& src,
                                 Loc loc, double& scale, double& offset,
                                 std::vector<FieldConv>& field_convs) {
    scale = 1.0;
    offset = 0.0;
    field_convs.clear();
    // §5.1a — a buffer goes only into a buffer, and then there is nothing to
    // convert: it has no unit, and a reader accepts any capacity. Checked first
    // so a literal or a setting into a buffer input says "buffer", which is what
    // is wrong, rather than "scalar".
    // §5.1b — text likewise goes only into text, of any capacity.
    if (from.type.text || to.type.text) {
        if (from.type.text && to.type.text) return true;
        auto name = [](const Type& t) {
            return (t.text || t.buffer) ? "`" + bounded_label(t) + "`"
                   : t.is_record        ? std::string("a record")
                   : t.enm              ? "`" + t.enm->fq + "`"
                                        : "`" + t.scalar + "(" + t.unit.str() + ")`";
        };
        diag_.error("SE0410", src, loc, "a string can be wired only to a string",
                    name(from.type) + " -> " + name(to.type),
                    {note("a string is text, not a number, and nothing converts one into "
                          "the other (\xc2\xa7""5.1b)")});
        return false;
    }
    if (from.type.buffer || to.type.buffer) {
        if (from.type.buffer && to.type.buffer) return true;
        auto name = [](const Type& t) {
            return t.buffer      ? "`" + buffer_label(t) + "`"
                   : t.is_record ? std::string("a record")
                   : t.enm       ? "`" + t.enm->fq + "`"
                                 : "`" + t.scalar + "(" + t.unit.str() + ")`";
        };
        diag_.error("SE0410", src, loc, "a buffer can be wired only to a buffer",
                    name(from.type) + " -> " + name(to.type),
                    {note("a buffer is opaque bytes with a size: it is not a number, and "
                          "a literal or a setting cannot stand for one (\xc2\xa7""5.1a)")});
        return false;
    }
    if (from.type.is_record != to.type.is_record) {
        diag_.error("SE0410", src, loc, "a record and a scalar cannot be wired together",
                    std::string(from.type.is_record ? "record -> scalar"
                                                    : "scalar -> record"));
        return false;
    }
    if (from.type.is_record) {
        // A type whose record never resolved arrives here with `is_record` set
        // and `record` null — the name did not resolve (`SE0304`), or one of its
        // unit arguments did not (`SE0414`). That has already been reported, and
        // a wire has nothing to say about a type that does not exist, so stop
        // before the per-field walk below dereferences the null. Silent on
        // purpose: a second diagnostic here would name a record the source
        // never successfully declared.
        if (!from.type.record || !to.type.record) return false;
        // The two ends must be the same record: a wire carries the whole value,
        // and there is no structural conversion between two different shapes.
        if (from.type.record != to.type.record) {
            diag_.error("SE0410", src, loc, "record types do not match",
                        "`" + from.type.record->fq + "` -> `" + to.type.record->fq + "`",
                        {note("a wire carries the whole record (§5.3)")});
            return false;
        }
        // §5.2 binds a parametric record's units at the REFERENCE, so the two
        // ends may have bound them differently. Differing *scales* are what the
        // per-field walk below converts; differing *dimensions* are an error,
        // and it belongs on the argument rather than on each field it reaches —
        // one wrong argument to `Vec3` is one mistake, not three.
        bool args_ok = true;
        for (std::size_t i = 0; i < from.type.unit_args.size(); ++i) {
            const Unit& a = from.type.unit_args[i];
            const Unit& b = to.type.unit_args[i];
            if (compatible(a, b)) continue;
            const std::string& pname = from.type.record->unit_params[i];
            std::vector<Attachment> notes{note("both ports are `" + from.type.record->fq +
                                               "`, but bound `" + pname + "` differently")};
            for (Attachment& n : unit_notes(a, b, "source is ", "destination is "))
                notes.push_back(std::move(n));
            diag_.error("SE0410", src, loc, "incompatible unit arguments across a wire",
                        "`(" + a.str() + ")` -> `(" + b.str() + ")`", std::move(notes));
            args_ok = false;
        }
        if (!args_ok) return false;

        // Compatible arguments, so every field derived from them is compatible
        // too and converts on its own terms — exactly as a scalar port does.
        // `field_type()` performs the substitution, including threading a nested
        // record's arguments down. The per-field error below is a backstop for a
        // field whose unit does not come from the arguments at all.
        bool ok = true;
        std::function<void(const Type&, const Type&, const std::string&)> walk =
            [&](const Type& a, const Type& b, const std::string& prefix) {
                for (const Field& f : a.record->fields) {
                    const Type af = field_type(a, f);
                    const Type bf = field_type(b, f);
                    const std::string name = prefix.empty() ? f.name : prefix + "." + f.name;
                    if (af.is_record) {
                        walk(af, bf, name);
                        continue;
                    }
                    if (!compatible(af.unit, bf.unit)) {
                        std::vector<Attachment> notes{
                            note("field `" + name + "` of `" + a.record->fq + "`")};
                        for (Attachment& n :
                             unit_notes(af.unit, bf.unit, "source is ", "destination is "))
                            notes.push_back(std::move(n));
                        diag_.error("SE0410", src, loc, "incompatible units across a wire",
                                    "`(" + af.unit.str() + ")` -> `(" + bf.unit.str() + ")`",
                                    std::move(notes));
                        ok = false;
                        continue;
                    }
                    FieldConv fc;
                    fc.scale = af.unit.scale / bf.unit.scale;
                    fc.offset = (af.unit.offset - bf.unit.offset) / bf.unit.scale;
                    field_convs.push_back(fc);
                }
            };
        walk(from.type, to.type, "");
        return ok;
    }
    // §5.2a — an enum goes only into the same enum. There is no unit to
    // convert, and no int on either side of it.
    if (from.type.enm != to.type.enm) {
        auto name = [](const Type& t) {
            return t.enm ? "`" + t.enm->fq + "`" : "`" + t.scalar + "(" + t.unit.str() + ")`";
        };
        diag_.error("SE0410", src, loc, "a finite type can be wired only to the same type",
                    name(from.type) + " -> " + name(to.type),
                    {note("a finite type converts to nothing, not even an `int` (\xc2\xa7""5.2a)")});
        return false;
    }
    if (!compatible(from.type.unit, to.type.unit)) {
        diag_.error("SE0410", src, loc, "incompatible units across a wire",
                    "`(" + from.type.unit.str() + ")` -> `(" + to.type.unit.str() + ")`",
                    unit_notes(from.type.unit, to.type.unit, "source is ", "destination is "));
        return false;
    }
    // The conversion folds to a constant and is applied where the value is
    // read into the consumer's `In` view, which is a copy anyway.
    scale = from.type.unit.scale / to.type.unit.scale;
    offset = (from.type.unit.offset - to.type.unit.offset) / to.type.unit.scale;
    return true;
}

void Elaborator::collect_wires(const NodeInfo* def, const std::string& path, Model& m,
                               const std::map<std::string, std::vector<Unit>>& child_binding) {
    (void)m;
    const Source& src = *def->file->src;

    // §6.9.2 — the port a bare endpoint means. Null unless there is exactly
    // one, in which case `check_structure` has already said so (SE0314) and
    // this bails silently rather than reporting the same thing per instance.
    auto sole = [](const std::vector<Field>& ports) -> const Field* {
        return ports.size() == 1 ? &ports[0] : nullptr;
    };

    // Resolves one endpoint to its port and its addressable path. `as_source`
    // flips the polarity of a `self` endpoint, which is the whole content of
    // §6.9.2's rule about the boundary being inverted from the inside.
    auto endpoint = [&](const ast::Endpoint& e, bool as_source, Field& out_field,
                        std::string& key) -> bool {
        const Field* field = nullptr;

        // §6.9.2 — a literal, the cheapest tie-off there is. It resolves to no
        // instance and no port, so it is settled entirely here: a value, a unit,
        // and a key that no port path can collide with.
        if (e.is_literal) {
            if (!as_source) return false;   // the parser rejected it (`SE0215`)
            out_field = Field{};
            out_field.name = e.text;
            out_field.loc = e.loc;
            out_field.type.is_record = false;
            // A bare literal has no unit of its own. §7.2 gives it the unit of
            // the site it initialises, which the caller applies per DESTINATION
            // — the source is resolved once but a fan-out may land on ports
            // that declare different units.
            if (e.unit) {
                UnitEval ue(src, diag_);
                if (!ue.eval(e.unit.get(), out_field.type.unit)) return false;
            }
            key = sub(path, "#lit@" + std::to_string(e.loc.offset));
            literal_sources_[key] = e.value;
            // §5.1b — text, with no unit and the capacity of its own length.
            if (e.is_text) {
                out_field.type.text = true;
                out_field.type.scalar = "std::string_view";
                out_field.type.capacity = static_cast<long>(e.str_value.size());
                literal_texts_[key] = e.str_value;
            }
            return true;
        }

        // §6.2a — a composite may be unit-parametric, so its own boundary ports
        // are substituted against this instance's binding just as a child's are
        // below. `bound_type`, not `bound`: a record port such as
        // `vin: Vec3(U)` carries the parameter in its ARGUMENTS, and
        // substituting only the scalar unit would leave `U` standing.
        if (e.is_self) {
            if (e.segs.empty()) {
                // Bare `self`, so the sole port on the side the arrow needs.
                const Field* only = sole(as_source ? def->inputs : def->outputs);
                if (!only) return false;
                out_field = *only;
                out_field.type = bound_type(only->type);
                key = sub(path, only->name);
                return true;
            }
            const std::string& n = e.segs[0];
            field = as_source ? def->input(n) : def->output(n);
            if (!field) {
                const Field* other = as_source ? def->output(n) : def->input(n);
                if (other)
                    diag_.error("SE0443", src, e.loc,
                                std::string("`self.") + n + "` is " +
                                    (as_source ? "an output" : "an input") +
                                    " and cannot be a wire " +
                                    (as_source ? "source" : "destination"),
                                "wrong direction",
                                {note("seen from the inside, the boundary's polarity is "
                                      "inverted: `self.<input>` is a source and "
                                      "`self.<output>` is a destination (§6.9.2)")});
                else
                    diag_.error("SE0304", src, e.loc,
                                "`" + def->def->name + "` has no port `" + n + "`",
                                "unresolved port");
                return false;
            }
            out_field = *field;
            out_field.type = bound_type(field->type);
            key = sub(path, n);
            return true;
        }
        if (e.segs.empty()) return false;

        // §6.9.2 — a setting of this composite, wired as a source. `check_structure`
        // has already settled the shape: destination and bare `param` are SE0315,
        // so anything reaching here is a source with at least one name after it.
        if (e.segs[0] == "param") {
            if (!as_source || e.segs.size() < 2) return false;
            const NodeInfo::SettingInfo* si = def->setting(e.segs[1]);
            if (!si) {
                diag_.error("SE0304", src, e.loc,
                            "`" + def->def->name + "` has no setting `" + e.segs[1] + "`",
                            "unresolved setting");
                return false;
            }

            // §6.2c — a dotted tail addresses a leaf of a record setting. The
            // leaves are the only real thing, so this is naming a scalar, not
            // taking a field of a wire (which is SE0311 and about ports).
            //
            // Substituted first, for the same reason a boundary port is: a
            // setting of a parametric composite may be declared `(U)`, and the
            // tail below threads the arguments down from an already-bound type.
            Type t = bound_type(si->type);
            std::string name = e.segs[1];
            for (std::size_t k = 2; k < e.segs.size(); ++k) {
                const Field* f = nullptr;
                if (t.is_record && t.record)
                    for (const Field& rf : t.record->fields)
                        if (rf.name == e.segs[k]) { f = &rf; break; }
                if (!f) {
                    diag_.error("SE0304", src, e.loc,
                                t.is_record ? "`" + t.record->fq + "` has no field `" +
                                                  e.segs[k] + "`"
                                            : "setting `" + name + "` is not a record",
                                "unresolved setting");
                    return false;
                }
                t = field_type(t, *f);
                name += "." + e.segs[k];
            }

            out_field = Field{};
            out_field.name = name;
            out_field.type = t;
            out_field.loc = si->loc;
            key = sub(sub(path, "param"), name);
            setting_sources_[key] = ParamSource{path, name};
            return true;
        }

        const std::string& inst = e.segs[0];
        auto it = def->children.find(inst);
        if (it == def->children.end()) {
            diag_.error("SE0304", src, e.loc,
                        "`" + def->def->name + "` has no child instance `" + inst + "`",
                        "unresolved instance");
            return false;
        }
        const NodeInfo* child = it->second;

        // The instance has to be resolved before the port can be, because a
        // bare endpoint's port name IS the child's arity.
        std::string port;
        if (e.segs.size() == 1) {
            const Field* only = sole(as_source ? child->outputs : child->inputs);
            if (!only) return false;
            port = only->name;
        } else {
            port = e.segs[1];
        }

        field = as_source ? child->output(port) : child->input(port);
        if (!field) {
            const Field* other = as_source ? child->input(port) : child->output(port);
            if (other)
                diag_.error("SE0443", src, e.loc,
                            "`" + inst + "." + port + "` is " +
                                (as_source ? "an input" : "an output") +
                                " and cannot be a wire " +
                                (as_source ? "source" : "destination"),
                            "wrong direction",
                            {note("direction is always source -> destination (§6.9.2)")});
            else
                diag_.error("SE0304", src, e.loc,
                            "`" + child->def->name + "` has no port `" + port + "`",
                            "unresolved port");
            return false;
        }
        out_field = *field;
        auto bit = child_binding.find(inst);
        if (bit != child_binding.end())
            out_field.type = bind_type(field->type, bit->second);
        key = sub(sub(path, inst), port);
        return true;
    };

    for (const ast::Wire& w : def->def->structure.wires) {
        Field sf;
        std::string skey;
        if (!endpoint(w.source, /*as_source=*/true, sf, skey)) {
            failed_ = true;
            continue;
        }
        for (const ast::Endpoint& d : w.dests) {
            Field df;
            std::string dkey;
            if (!endpoint(d, /*as_source=*/false, df, dkey)) {
                failed_ = true;
                continue;
            }
            // §7.2 — a bare literal takes the unit of the site it initialises,
            // and the site is the DESTINATION, not the wire: `1.0 --> a.x, b.y`
            // means one metre at an `(m)` port and one millimetre at a `(mm)`
            // one. Adopting the unit here makes the hop an identity conversion,
            // which is exactly what "takes the unit of the site" means.
            //
            // Not adopted when the destination is a record: a scalar literal
            // driving a record port is a real mistake, and leaving the type
            // alone lets `port_conversion` report it (`SE0410`).
            //
            // Nor when it is an enum (§5.2a): a literal endpoint is a number,
            // never an enumerator, and the same check reports it. Nor a buffer
            // (§5.1a), for the same reason.
            Field eff = sf;
            if (w.source.is_literal && !w.source.is_text && !w.source.unit &&
                !df.type.is_record && !df.type.enm && !df.type.buffer && !df.type.text)
                eff.type = df.type;

            Hop hop;
            hop.source = skey;
            hop.dest_type = df.type;
            hop.loc = d.loc;
            hop.src = &src;
            if (!port_conversion(eff, df, src, d.loc, hop.scale, hop.offset, hop.field_convs))
                failed_ = true;

            auto existing = producers_.find(dkey);
            if (existing != producers_.end()) {
                // §6.9.2 — fan-in is what would make the single-writer wire
                // lowering unsound, so it is rejected rather than summed.
                diag_.error("SE0442", src, d.loc,
                            "two sources drive `" + dkey + "`", "second source here",
                            {note("already driven by `" + existing->second.source + "`"),
                             note("fan-out is free, fan-in is forbidden: a wire "
                                  "coincides with the producer's storage (§15.3)"),
                             help("insert an explicit `Sum` node")});
                failed_ = true;
                continue;
            }
            producers_[dkey] = hop;
        }
    }
}

bool Elaborator::trace_source(const std::string& key, InputSource& in,
                              std::string& dead_end) const {
    std::vector<const Hop*> chain;
    std::string k = key;
    for (std::size_t guard = 0; guard <= producers_.size(); ++guard) {
        auto it = producers_.find(k);
        if (it == producers_.end()) break;
        chain.push_back(&it->second);
        k = it->second.source;
    }
    dead_end = k;

    auto out_it = leaf_outputs_.find(k);
    auto par_it = setting_sources_.find(k);
    auto lit_it = literal_sources_.find(k);
    if (out_it != leaf_outputs_.end()) {
        in.kind = InputSource::Kind::Leaf;
        in.producer = out_it->second.first;
        in.port = out_it->second.second;
    } else if (par_it != setting_sources_.end()) {
        // §6.9.2 — the chain terminates on a setting. No producer, so this adds
        // no edge to the §8.5 sort and no storage: the reference is rendered
        // where the value is read.
        in.kind = InputSource::Kind::Param;
        in.expr = ec_param(par_it->second.owner, par_it->second.name);
    } else if (lit_it != literal_sources_.end()) {
        // §6.9.2 — the chain terminates on a literal. Same shape as a setting
        // source, and folded rather than referenced: there is nothing to
        // override, so the value is finished here. The affine fold below is
        // applied to it directly, which is why `converts()` is false by the
        // time the emitter sees it.
        in.kind = InputSource::Kind::Const;
        in.value = lit_it->second;
        auto txt = literal_texts_.find(k);
        if (txt != literal_texts_.end()) {
            in.is_text = true;
            in.text = txt->second;
        }
    } else if (root_inputs_.count(k) != 0) {
        // The chain reached the root's own boundary. `k == key` when the chain
        // is empty, so the leaf that IS the root is the same case.
        in.kind = InputSource::Kind::Boundary;
        in.boundary = "sig.in." + k;
    } else {
        return false;
    }

    // Every hop but the first lands on a composite port: a child's input or
    // the composite's own output. Listed source end first.
    for (std::size_t j = chain.size(); j-- > 1;) in.via.push_back(chain[j - 1]->source);

    double s = 1.0, o = 0.0;
    for (std::size_t j = chain.size(); j-- > 0;) {
        s = chain[j]->scale * s;
        o = chain[j]->scale * o + chain[j]->offset;
    }
    if (in.kind == InputSource::Kind::Const) {
        // §6.9.2 — folded, not referenced. Applying the composed chain to the
        // value here rather than at stage 6 is what makes
        // `0.0 (mm/s^2) --> a --> b` emit one number instead of a product of
        // hop constants.
        in.value = s * in.value + o;
        s = 1.0;
        o = 0.0;
    }
    in.scale = s;
    in.offset = o;

    // A record's fields compose the same way, element-wise. Every hop on one
    // chain carries the same record type (port_conversion has already rejected
    // any that does not), so the vectors agree in length; a hop that reported
    // none simply leaves the identity.
    for (std::size_t j = chain.size(); j-- > 0;) {
        const std::vector<FieldConv>& hop = chain[j]->field_convs;
        if (hop.empty()) continue;
        if (in.field_convs.empty()) in.field_convs.resize(hop.size());
        for (std::size_t f = 0; f < hop.size() && f < in.field_convs.size(); ++f) {
            in.field_convs[f].scale = hop[f].scale * in.field_convs[f].scale;
            in.field_convs[f].offset =
                hop[f].scale * in.field_convs[f].offset + hop[f].offset;
        }
    }
    return true;
}

void Elaborator::resolve_inputs(Model& m) {
    root_inputs_.clear();
    for (const Field& f : m.root->inputs) root_inputs_.insert(f.name);

    for (std::size_t i = 0; i < m.leaves.size(); ++i) {
        Leaf& leaf = m.leaves[i];
        for (const Field& port : leaf.node->inputs) {
            const std::string key = sub(leaf.path, port.name);

            InputSource in;
            std::string dead_end;
            if (!trace_source(key, in, dead_end)) {
                // §6.3 — there is no implicit zero.
                std::vector<Attachment> att;
                if (dead_end != key)
                    att.push_back(note("the wire reaches `" + dead_end +
                                       "`, which nothing drives"));
                att.push_back(note("an unconnected input is an error: there is no "
                                   "implicit zero (§6.3)"));
                diag_.error("SE0430", *leaf.node->file->src, port.loc,
                            "input `" + key + "` is not connected", "declared here", att);
                failed_ = true;
                continue;
            }
            leaf.inputs[port.name] = in;
        }
    }
}

void Elaborator::resolve_boundary(const NodeInfo* root, Model& m) {
    // §5.1a — the root's ports are the host's typed boundary, which has no
    // settled shape for bytes yet (Appendix C 16c).
    bool root_buffer = false;
    // §5.1b — on the root an input is the host's storage, so a string input
    // there states its capacity.
    for (const Field& f : root->inputs) {
        if (!f.type.text || f.type.capacity > 0) continue;
        root_buffer = true;
        diag_.error("SE0326", *root->file->src, f.loc,
                    "string input `" + f.name + "` on the root node `" + root->fq +
                        "` declares no capacity",
                    "the host's storage",
                    {note("on the root an input is the host's storage, not a reader, so it "
                          "says how many bytes it holds (\xc2\xa7""5.1b)"),
                     help("write `" + f.name + ": string(64);` with the longest text the host "
                          "will write")});
        failed_ = true;
    }
    for (const std::vector<Field>* ports : {&root->inputs, &root->outputs})
        for (const Field& f : *ports) {
            if (!f.type.buffer) continue;
            root_buffer = true;
            diag_.error("SE0445", *root->file->src, f.loc,
                        "buffer port `" + f.name + "` on the root node `" + root->fq + "`",
                        "the host boundary",
                        {note("the root's ports become Sim::Inputs / Sim::Outputs and the "
                              "manifest's boundary rows, which do not carry bytes yet "
                              "(\xc2\xa7""5.1a, Appendix C 16c)"),
                         help("keep the buffer inside the model: put the node that "
                              "produces or consumes it under a composite root")});
            failed_ = true;
        }
    if (root_buffer) return;

    for (const Field& f : root->inputs) {
        // The root's inputs become the fields of `Sim::Signals::In`, so the
        // host writes `sim.sig.in.axle_torque` and the manifest addresses the
        // same thing as `in.axle_torque`.
        BoundaryIn b;
        b.ident = f.name;
        b.path = "in." + f.name;
        b.type = f.type;
        m.boundary_in.push_back(std::move(b));
    }

    // The public `Outputs` struct names each root output by its PORT, and reads
    // it through the same chain a consumer's `In` view would (§15.3), so a
    // converting wire into the root boundary converts here too. When the root is
    // a leaf its ports carry the substituted units (§6.2a), so the type comes
    // from there.
    const Leaf* root_leaf = nullptr;
    for (const Leaf& leaf : m.leaves)
        if (leaf.path.empty()) root_leaf = &leaf;
    for (const Field& f : root->outputs) {
        RootOutput r;
        r.name = f.name;
        r.type = f.type;
        if (root_leaf)
            for (const Field& lf : root_leaf->ports_out)
                if (lf.name == f.name) r.type = lf.type;
        std::string dead_end;
        r.driven = trace_source(f.name, r.src, dead_end);
        m.root_outputs.push_back(std::move(r));
    }

    // A root output is named in the manifest by the leaf that actually
    // produces it, because that is the storage the host would read.
    for (const Field& f : root->outputs) {
        std::string k = f.name;
        for (std::size_t guard = 0; guard <= producers_.size(); ++guard) {
            auto it = producers_.find(k);
            if (it == producers_.end()) break;
            k = it->second.source;
        }
        // Records are listed field by field: the manifest is read by a human
        // wiring up a host, and `ws` alone would not tell them anything.
        std::function<void(const std::string&, const std::string&, const Type&)> expand =
            [&](const std::string& path, const std::string& expr, const Type& t) {
                if (!t.is_record) {
                    BoundaryOut b;
                    b.path = path;
                    b.expr = expr;
                    b.type = t;
                    m.boundary_out.push_back(std::move(b));
                    return;
                }
                for (const Field& sf : t.record->fields)
                    expand(path + "." + sf.name,
                           expr.empty() ? expr : expr + "." + sf.name, field_type(t, sf));
            };

        // §6.9.2 — a root output driven straight by a setting or a literal has
        // no producing leaf and so names no signal-block member, but it is
        // every bit as real to the host reading the manifest. The row goes in
        // without an `expr`.
        if (setting_sources_.count(k) || literal_sources_.count(k)) {
            expand(f.name, "", f.type);
            continue;
        }

        auto out_it = leaf_outputs_.find(k);
        if (out_it == leaf_outputs_.end()) continue;   // undriven; simply unread
        const Leaf& leaf = m.leaves[out_it->second.first];
        // §6.2a — the substituted port, so the manifest reports the unit the
        // host actually receives rather than the definition's `(U)`.
        const Field* port = nullptr;
        for (const Field& lf : leaf.ports_out)
            if (lf.name == out_it->second.second) { port = &lf; break; }
        if (!port) continue;

        expand(sub(leaf.path, port->name), "sig." + leaf.ident + "." + port->name,
               port->type);
    }
}

// ═════════════════════════════════════════════════════════════════════════════
//  Recording and logging
// ═════════════════════════════════════════════════════════════════════════════

namespace {

// How many scalars a type contributes when a record is flattened — one for a
// scalar, and the sum of its fields for a record. This is the same depth-first
// declaration order `port_conversion` lays `FieldConv`s out in, which is what
// lets a field path be turned into an index into them.
std::size_t scalar_leaves(const Type& t) {
    if (!t.is_record || !t.record) return 1;
    std::size_t n = 0;
    for (const Field& f : t.record->fields) n += scalar_leaves(field_type(t, f));
    return n;
}

// §13.5 — walks `t0` down `segs`, which name fields of a record. Yields the
// scalar arrived at, its position among the type's flattened scalars, and the
// C++ member suffix that reaches it. False when a segment names no field, or
// when the walk ends on a record: a record is not a column.
bool field_walk(const Type& t0, const std::vector<std::string>& segs, Type& out,
                std::size_t& flat, std::string& suffix) {
    Type t = t0;
    flat = 0;
    suffix.clear();
    for (const std::string& seg : segs) {
        if (!t.is_record || !t.record) return false;
        const Field* hit = nullptr;
        for (const Field& f : t.record->fields) {
            if (f.name == seg) {
                hit = &f;
                break;
            }
            flat += scalar_leaves(field_type(t, f));
        }
        if (!hit) return false;
        suffix += "." + seg;
        t = field_type(t, *hit);
    }
    if (t.is_record) return false;
    out = t;
    return true;
}

}  // namespace

bool Elaborator::resolve_signal(const ast::Path& p, const Source& src, Model& m,
                                RecordedSignal& out) {
    const std::string path = p.str();

    // §13.6 — the engine's own metrics are addressed in the same scheme.
    if (p.segs.size() == 2 && p.segs[0] == "sim") {
        RecordedSignal s;
        s.path = path;
        s.key = path;
        Unit pct;
        lookup_unit_symbol("%", pct);
        s.unit = pct;
        if (p.segs[1] == "utilization") s.expr = "se_run_.realtime.utilization()";
        else if (p.segs[1] == "overrun_pct") s.expr = "se_run_.realtime.overrun_pct()";
        else {
            diag_.error("SE0304", src, p.loc, "unknown engine metric `" + path + "`",
                        "not a metric",
                        {note("`sim.utilization` and `sim.overrun_pct` (§13.6)")});
            failed_ = true;
            return false;
        }
        out = std::move(s);
        return true;
    }

    // §13.5 — a PORT, at any level of nesting. A port is not storage once
    // the hierarchy is flat: a composite evaporates, and a wire coincides
    // with the producer's member (§15.3). So the path is answered by
    // chasing the very chain a leaf's `In` view is built from, and the
    // column carries what the node at that port actually reads — the
    // producer's storage with every hop's conversion applied, reported in
    // the unit the port itself declares.
    //
    // No precedence rule is needed against the accessor path below: §6.11
    // puts instance names and port names in one namespace, and states
    // are separate from OUTPUTS only, so no port path can also be a
    // leaf-member path. The one thing this branch must not claim is a
    // leaf's own output, which is real storage the accessor path reads
    // directly.
    std::string port_owner;
    std::string port_name;
    std::size_t port_at = 0;
    const Field* port_field = nullptr;
    // An index may sit on the port segment itself (`k.v[0]`) as easily as on
    // a field of it, and both are the same mistake. It comes off here, so
    // the lookup below sees `v` either way and can say what is actually
    // wrong instead of failing to find a port called `v[0]`.
    bool port_indexed = false;
    for (std::size_t n = p.segs.size(); n-- > 0;) {
        std::string cand;
        for (std::size_t i = 0; i < n; ++i) cand = sub(cand, p.segs[i]);
        auto it = instances_.find(cand);
        if (it == instances_.end()) continue;
        std::string name = p.segs[n];
        std::size_t ix = 0;
        std::string stem;
        const bool indexed = split_index(name, stem, ix);
        if (indexed) name = stem;
        const Field* f = it->second->input(name);
        const bool is_out = f == nullptr;
        if (!f) f = it->second->output(name);
        if (!f) continue;
        if (is_out && leaf_by_path_.count(cand)) break;
        port_owner = cand;
        port_name = name;
        port_at = n;
        port_field = f;
        port_indexed = indexed;
        break;
    }

    if (port_field) {
        const std::string key = sub(port_owner, port_name);
        std::vector<std::string> tail(p.segs.begin() + port_at + 1, p.segs.end());
        std::string stem;
        std::size_t ix = 0;
        if (port_indexed || (!tail.empty() && split_index(tail.back(), stem, ix))) {
            diag_.error("SE0304", src, p.loc, "`" + path + "` is not an array state",
                        "unexpected index",
                        {note("a port may not be array-shaped (SE0234)")});
            failed_ = true;
            return false;
        }

        // §6.2a — the hop carries the port's SUBSTITUTED type, which for a
        // unit-parametric leaf is the only place the real unit exists. An
        // undriven port has no hop, and is about to be an error anyway.
        auto hop_it = producers_.find(key);
        const Type& pt =
            hop_it != producers_.end() ? hop_it->second.dest_type : port_field->type;

        Type scalar;
        std::size_t flat = 0;
        std::string suffix;
        if (!field_walk(pt, tail, scalar, flat, suffix)) {
            diag_.error("SE0304", src, p.loc,
                        "`" + path + "` does not name a scalar signal",
                        pt.is_record && tail.empty() ? "a record cannot be a CSV column"
                                                     : "no such field");
            failed_ = true;
            return false;
        }

        InputSource in;
        std::string dead_end;
        if (!trace_source(key, in, dead_end)) {
            // §13.5 — unlike the §15.6 manifest, which may quietly omit a
            // root output nothing drives, a recorded signal names a column
            // that has to hold something.
            std::vector<Attachment> att;
            if (dead_end != key)
                att.push_back(note("the wire reaches `" + dead_end +
                                   "`, which nothing drives"));
            att.push_back(note("a recorded port is read through its producer, "
                               "so an undriven one names no value (§13.5)"));
            diag_.error("SE0304", src, p.loc, "nothing drives `" + key + "`",
                        "undriven port", att);
            failed_ = true;
            return false;
        }

        // A record's conversion is per field; a scalar's is the hop's. The
        // two never both apply, because `port_conversion` leaves the whole-
        // port scale at identity for a record.
        double sc = in.scale, of = in.offset;
        if (!in.field_convs.empty() && flat < in.field_convs.size()) {
            sc = in.field_convs[flat].scale;
            of = in.field_convs[flat].offset;
        }

        RecordedSignal s;
        s.path = path;
        s.key = path;   // a port path has one spelling
        s.unit = scalar.unit;
        s.enm = scalar.enm;
        if (in.kind == InputSource::Kind::Param) {
            // §6.9.2 — the chain ended on a setting, which is a live member
            // (§6.2b): the column shows the value configuration settled on,
            // so an override moves it. A record setting's leaves are
            // separate scalars, so the field path spells one of them.
            auto ps = setting_sources_.find(dead_end);
            ExprCode c = ec_param(ps->second.owner, ps->second.name + suffix);
            if (sc != 1.0 || of != 0.0) {
                ExprCode w = ec_lit("(");
                w.insert(w.end(), c.begin(), c.end());
                ExprCode t = ec_lit(") * " + cpp_number(sc) + " + " + cpp_number(of));
                w.insert(w.end(), t.begin(), t.end());
                c = std::move(w);
            }
            s.code = std::move(c);
        } else {
            std::string base;
            if (in.kind == InputSource::Kind::Const && in.is_text) {
                base = "std::string_view(" + cpp_string(in.text) + ", " +
                       std::to_string(in.text.size()) + ")";
                sc = 1.0;
                of = 0.0;
            } else if (in.kind == InputSource::Kind::Const) {
                // Already folded through the whole chain by `trace_source`.
                base = cpp_number(in.value);
                sc = 1.0;
                of = 0.0;
            } else if (in.kind == InputSource::Kind::Boundary) {
                base = in.boundary + suffix;
            } else {
                base = "sig." + m.leaves[in.producer].ident + "." + in.port + suffix;
            }
            s.expr = (sc == 1.0 && of == 0.0)
                         ? base
                         : "(" + base + ") * " + cpp_number(sc) + " + " + cpp_number(of);
            // §13.5 — a buffer's column is its size. A buffer wire never
            // converts, so the identity above is the only form that reaches
            // here.
            if (scalar.buffer) {
                s.expr = base + ".size()";
                s.label = buffer_label(scalar);
            }
            // §13.5 — a string's column is its text.
            if (scalar.text) {
                s.expr = base;
                s.label = "string";
                s.text = true;
            }
        }
        out = std::move(s);
        return true;
    }

    // Longest instance-path prefix wins, so `whl.out.ws.slip` splits at
    // `whl` and the rest is an accessor path.
    std::size_t best = 0;
    std::string leaf_path;
    for (std::size_t n = p.segs.size(); n-- > 0;) {
        std::string candidate;
        for (std::size_t i = 0; i < n; ++i) candidate = sub(candidate, p.segs[i]);
        if (leaf_by_path_.count(candidate)) {
            leaf_path = candidate;
            best = n;
            break;
        }
    }
    if (leaf_path.empty() && !leaf_by_path_.count("")) {
        diag_.error("SE0304", src, p.loc, "no node at `" + path + "`",
                    "unresolved signal path",
                    {note("signals are dotted paths from the root (§13.2)")});
        failed_ = true;
        return false;
    }
    const std::size_t leaf_index = leaf_by_path_[leaf_path];
    const Leaf& leaf = m.leaves[leaf_index];
    std::vector<std::string> rest(p.segs.begin() + best, p.segs.end());
    // §13.5 — `bw.state.w1[3]`. The index comes off the last segment
    // before anything resolves a name, so every lookup below sees `w1`.
    bool has_index = false;
    std::size_t elem_index = 0;
    if (!rest.empty()) {
        std::string stem;
        if (split_index(rest.back(), stem, elem_index)) {
            rest.back() = stem;
            has_index = true;
        }
    }
    if (rest.empty()) {
        diag_.error("SE0304", src, p.loc, "`" + path + "` names a node, not a signal",
                    "not a signal");
        failed_ = true;
        return false;
    }

    std::string kind;
    if (rest[0] == "out" || rest[0] == "state" || rest[0] == "var") {
        kind = rest[0];
        rest.erase(rest.begin());
        if (rest.empty()) {
            diag_.error("SE0304", src, p.loc, "`" + path + "` names no member",
                        "incomplete path");
            failed_ = true;
            return false;
        }
    } else {
        // §13.5 — a bare name is legal when unambiguous, and loud when not.
        const bool is_state = leaf.node->state(rest[0]) != nullptr;
        const bool is_out = leaf.node->output(rest[0]) != nullptr;
        if (is_state && is_out) {
            diag_.error("SE0461", src, p.loc,
                        "`" + path + "` is ambiguous", "both a state and an output",
                        {note("`" + leaf.path + ".state." + rest[0] + "` names the state"),
                         note("`" + leaf.path + ".out." + rest[0] + "` names the output"),
                         note("a node may legitimately have both (§6.11)")});
            failed_ = true;
            return false;
        }
        kind = is_state ? "state" : (is_out ? "out" : "var");
    }

    RecordedSignal s;
    s.path = path;
    s.key = (leaf.path.empty() ? "" : leaf.path + ".") + kind;
    for (const std::string& r : rest) s.key += "." + r;
    if (has_index) s.key += "[" + std::to_string(elem_index) + "]";
    const std::string base = leaf.ident;

    if (kind == "state") {
        const NodeInfo::StateInfo* st = leaf.node->state(rest[0]);
        if (!st || rest.size() != 1) {
            diag_.error("SE0304", src, p.loc, "`" + path + "` names no state",
                        "unresolved");
            failed_ = true;
            return false;
        }
        // Read the block, not the node's view of it. A continuous state is
        // a slot in `x` — the solver's ABI — and a discrete one is a field
        // of `dis`; the node holds only proxies into both (§15.5).
        const StateSlot* ss = nullptr;
        std::size_t state_index = 0;
        for (std::size_t i = 0; i < leaf.states.size(); ++i)
            if (leaf.states[i].name == rest[0]) {
                ss = &leaf.states[i];
                state_index = i;
            }
        if (ss && ss->extent.present != has_index) {
            // Neither direction can be waved through: an array state has no
            // single value to record, and a scalar one has no element 0 to
            // name that would still be true if it grew one.
            diag_.error("SE0304", src, p.loc,
                        ss->extent.present
                            ? "`" + path + "` is an array state and needs an index"
                            : "`" + path + "` is not an array state",
                        ss->extent.present ? "an element index is required"
                                           : "unexpected index",
                        {note(ss->extent.present
                                  ? "an element of an array state is recorded by "
                                    "index, `" + path + "[0]` (§13.5)"
                                  : "only an array-shaped state is indexed "
                                    "(§6.4a)")});
            failed_ = true;
            return false;
        }
        if (st->kind == ast::StateKind::Continuous) {
            if (!m.dynamic_states) {
                s.expr = "x[" + std::to_string(ss ? ss->slot : 0) + "]";
            } else {
                s.expr = "x[se_x_off_[" + std::to_string(ss ? ss->off : 0) + "]" +
                         (has_index ? " + " + std::to_string(elem_index) : "") + "]";
            }
        } else if (ss && ss->extent.present) {
            s.expr = "dis_arr[se_da_off_[" + std::to_string(ss->off) + "] + " +
                     std::to_string(elem_index) + "]";
        } else if (st->kind == ast::StateKind::Finite) {
            // §6.4c — the finite block, read as committed. A row is
            // written before the jump (§9.6 step 5), so it shows the value
            // the tick began with.
            s.expr = "fin." + base + "." + rest[0];
        } else {
            s.expr = "dis." + base + "." + rest[0];
        }
        if (has_index && ss) {
            // Checked at configuration, and only if the channel survives the
            // layering (resolve_record), so a removed one cannot fail a run.
            s.element = true;
            s.elem_continuous = ss->kind == ast::StateKind::Continuous;
            s.elem_leaf = leaf_index;
            s.elem_state = state_index;
            s.elem_index = elem_index;
        }
        // §6.2a — the slot's unit is substituted; the node's is still `(U)`.
        s.unit = ss ? ss->unit : st->type.unit;
        s.enm = st->type.enm;
    } else {
        if (has_index) {
            // §6.4a — only a state is array-shaped in the recordable
            // surface. A port may not carry an extent at all (SE0234), and
            // an array var is node-private storage with no path (§6.5).
            diag_.error("SE0304", src, p.loc,
                        "`" + path + "` is not an array state", "unexpected index",
                        {note("a port may not be array-shaped (SE0234), and an "
                              "array var is node-private (§6.5)")});
            failed_ = true;
            return false;
        }
        const Field* f = nullptr;
        if (kind == "out")
            for (const Field& lf : leaf.ports_out)
                if (lf.name == rest[0]) f = &lf;
        if (!f)
            for (const Field& v : leaf.node->vars)
                if (kind == "var" && v.name == rest[0]) f = &v;
        if (!f) {
            diag_.error("SE0304", src, p.loc,
                        "`" + path + "` names no " + kind + " of `" +
                            leaf.node->def->name + "`",
                        "unresolved");
            failed_ = true;
            return false;
        }
        // An output lives in the signal block; a var is deliberately NOT a
        // block member — §6.5 makes it private per-instance storage outside
        // the override channel — so it is still read through the node.
        s.expr = kind == "out" ? "sig." + base + "." + rest[0]
                               : base + ".var." + rest[0];
        Type t = f->type;
        bool ok = true;
        for (std::size_t i = 1; i < rest.size(); ++i) {
            if (!t.is_record) {
                ok = false;
                break;
            }
            const Field* sf = nullptr;
            for (const Field& c : t.record->fields)
                if (c.name == rest[i]) sf = &c;
            if (!sf) {
                ok = false;
                break;
            }
            s.expr += "." + rest[i];
            t = field_type(t, *sf);
        }
        if (!ok || t.is_record) {
            diag_.error("SE0304", src, p.loc,
                        "`" + path + "` does not name a scalar signal",
                        t.is_record ? "a record cannot be a CSV column" : "no such field");
            failed_ = true;
            return false;
        }
        s.unit = t.unit;
        s.enm = t.enm;
        if (t.buffer) {   // §13.5 — its size, headed by its type
            s.expr += ".size()";
            s.label = buffer_label(t);
        }
        if (t.text) {     // §13.5 — its text, headed `string`
            s.label = "string";
            s.text = true;
        }
    }
    out = std::move(s);
    return true;
}

// §13.5 — the layers of edits, in order, to one selection. A channel is its
// key, so a later layer can remove what an earlier one added under another
// spelling; removing one that is not selected is not an error, so a "turn
// these off" source layers on any baseline. A path that names nothing is.
// The selection itself is made by select_record(), once the channel table a
// pattern is matched against exists.
void Elaborator::resolve_record(const std::vector<RecordLayer>& layers, Model& m) {
    m.record.file = "run.csv";
    m.record.every = 1;
    record_picks_.clear();
    for (const RecordLayer& layer : layers) {
        for (const ast::RecordItem& it : layer.block->items) {
            switch (it.kind) {
                case ast::RecordItem::Kind::Clear:
                    record_picks_.clear();
                    break;
                case ast::RecordItem::Kind::File:
                    m.record.file = it.file;
                    break;
                case ast::RecordItem::Kind::Every:
                    m.record.every = it.every < 1 ? 1 : it.every;
                    break;
                case ast::RecordItem::Kind::Add:
                case ast::RecordItem::Kind::Remove: {
                    RecordPick pk;
                    pk.remove = it.kind == ast::RecordItem::Kind::Remove;
                    pk.src = layer.src;
                    for (const std::string& g : it.path.segs)
                        pk.pattern = pk.pattern || g.find('*') != std::string::npos;
                    if (pk.pattern) pk.path = it.path;
                    else if (!resolve_signal(it.path, *layer.src, m, pk.sig)) break;
                    record_picks_.push_back(std::move(pk));
                    break;
                }
            }
        }
    }
}

namespace {

// §13.5 — `*` stands for exactly one whole segment, `**` for one or more.
bool wild_match(const std::vector<std::string>& p, std::size_t i,
                const std::vector<std::string>& s, std::size_t j) {
    if (i == p.size()) return j == s.size();
    if (p[i] == "**") {
        for (std::size_t k = j + 1; k <= s.size(); ++k)
            if (wild_match(p, i + 1, s, k)) return true;
        return false;
    }
    if (j == s.size()) return false;
    return (p[i] == "*" || p[i] == s[j]) && wild_match(p, i + 1, s, j + 1);
}

std::vector<std::string> dotted(const std::string& path) {
    std::vector<std::string> out;
    for (std::size_t at = 0;;) {
        const std::size_t dot = path.find('.', at);
        out.push_back(path.substr(at, dot == std::string::npos ? std::string::npos : dot - at));
        if (dot == std::string::npos) return out;
        at = dot + 1;
    }
}

}  // namespace

void Elaborator::select_record(Model& m) {
    using Column = RecordConfig::Column;
    auto row_of = [&](const std::string& path) {
        for (std::size_t r = 0; r < m.channels.size(); ++r)
            if (m.channels[r].path == path) return r;
        return m.channels.size();
    };
    std::vector<Column> edits;
    for (const RecordPick& pk : record_picks_) {
        if (!pk.pattern) {
            const RecordedSignal& s = pk.sig;
            const std::string key = s.element ? s.key.substr(0, s.key.rfind('[')) : s.key;
            const std::size_t r = row_of(key);
            if (r < m.channels.size())
                edits.push_back({r, s.elem_index, s.path, false, pk.remove});
            continue;
        }
        // The index comes off the last segment: none, `[3]`, or `[*]`.
        std::vector<std::string> segs = pk.path.segs;
        std::string& last = segs.back();
        const std::size_t lb = last.find('[');
        const std::string ix = lb == std::string::npos ? "" : last.substr(lb + 1, last.size() - lb - 2);
        if (lb != std::string::npos) last.erase(lb);
        const std::string shown = pk.path.str();
        bool wild = false;
        for (const std::string& g : segs) wild = wild || g == "*" || g == "**";
        std::size_t before = edits.size();

        if (!wild) {
            // `bw.state.w1[*]`: a path, resolved as one is, bare spelling and all.
            std::string path;
            for (const std::string& g : segs) path += (path.empty() ? "" : ".") + g;
            std::size_t r = row_of(path);
            bool ambiguous = false;
            for (const ChannelAlias& a : m.channel_aliases) {
                if (r < m.channels.size() || a.spelling != path) continue;
                if (!a.other.empty()) {
                    ambiguous = true;
                    diag_.error("SE0461", *pk.src, pk.path.loc, "`" + shown + "` is ambiguous",
                                "both a state and an output",
                                {note("`" + m.channels[a.row].path + "[*]` names the state"),
                                 note("a node may legitimately have both (\xc2\xa7""6.11)")});
                    failed_ = true;
                    break;
                }
                r = a.row;
            }
            if (ambiguous) continue;
            if (r == m.channels.size() || !m.channels[r].array) {
                diag_.error("SE0304", *pk.src, pk.path.loc,
                            r == m.channels.size() ? "no array state at `" + path + "`"
                                                   : "`" + path + "` is not an array state",
                            "`[*]` needs an array state",
                            {note("`[*]` takes every element of an array state, at the extent "
                                  "configuration settles (\xc2\xa7""13.5)")});
                failed_ = true;
                continue;
            }
            edits.push_back({r, 0, path, true, pk.remove});
            continue;
        }

        for (std::size_t r = 0; r < m.channels.size(); ++r) {
            const Channel& ch = m.channels[r];
            if (!wild_match(segs, 0, dotted(ch.path), 0)) continue;
            if (ix.empty()) edits.push_back({r, 0, ch.path, ch.array, pk.remove});
            else if (!ch.array) continue;
            else if (ix == "*") edits.push_back({r, 0, ch.path, true, pk.remove});
            else
                edits.push_back({r, std::strtoull(ix.c_str(), nullptr, 10),
                                 ch.path + "[" + ix + "]", false, pk.remove});
        }
        if (edits.size() == before) {
            diag_.error("SE0304", *pk.src, pk.path.loc,
                        "`" + shown + "` matches " +
                            (ix.empty() ? "no recordable signal" : "no array state"),
                        "matches nothing",
                        {note("`*` stands for one whole segment and `**` for one or more, of "
                              "the canonical paths `--list-signals` prints (\xc2\xa7""13.5)"),
                         note("a pattern never matches a bare spelling: an output is "
                              "`node.out.name`, a state `node.state.name`, a var "
                              "`node.var.name`")});
            failed_ = true;
        }
    }

    // The selection, as far as it can be made here: an add keeps a channel's
    // place, a remove takes it out. An array taken whole is one entry, which
    // a remove of one of its elements cannot touch here; the edits are then
    // what is emitted, and the run replays them at the settled extent.
    std::vector<Column> sel;
    std::vector<std::vector<std::size_t>> except;   // per entry: elements taken out again
    bool exact = true;
    for (const Column& e : edits) {
        auto at = std::find_if(sel.begin(), sel.end(), [&](const Column& c) {
            return c.row == e.row && c.index == e.index && c.all == e.all;
        });
        bool whole = false;   // the row is already taken whole
        for (const Column& c : sel) whole = whole || (c.all && c.row == e.row);
        if (e.remove && e.all) {   // every element: the single ones go too
            for (std::size_t k = sel.size(); k-- > 0;)
                if (sel[k].row == e.row) {
                    sel.erase(sel.begin() + static_cast<std::ptrdiff_t>(k));
                    except.erase(except.begin() + static_cast<std::ptrdiff_t>(k));
                }
        } else if (e.remove) {
            if (at != sel.end()) {
                except.erase(except.begin() + (at - sel.begin()));
                sel.erase(at);
            }
            for (std::size_t k = 0; k < sel.size(); ++k)
                if (sel[k].all && sel[k].row == e.row) except[k].push_back(e.index);
            exact = exact && !whole;
        } else if (at == sel.end()) {
            // A single element of an array already taken whole is selected
            // already, if it is within the extent; only the run knows.
            exact = exact && !whole;
            sel.push_back(e);
            except.emplace_back();
        }
    }
    m.record.columns = exact ? sel : edits;
    // The manifest's list: an array taken whole is `path[*]`.
    m.record.signals.clear();
    for (std::size_t k = 0; k < sel.size(); ++k) {
        RecordedSignal s = m.channels[sel[k].row].sig;
        s.path = sel[k].written + (sel[k].all ? "[*]" : "");
        std::sort(except[k].begin(), except[k].end());
        except[k].erase(std::unique(except[k].begin(), except[k].end()), except[k].end());
        for (std::size_t i : except[k])
            s.except += (s.except.empty() ? "except [" : ", [") + std::to_string(i) + "]";
        m.record.signals.push_back(std::move(s));
    }
    // §13.5 — a table is written only when it would have a channel in it.
    m.record.present = !sel.empty();
}

// §13.5, §14.1 — every channel the compiled model can record. Each candidate
// path is resolved exactly as a written one would be, but quietly: one that
// fails here (an undriven port) is simply not a channel. The order is the
// tree's, so a listing reads top-down: each composite's ports before the
// leaves inside it, then each leaf's inputs, outputs, states and vars, then the
// engine's metrics.
void Elaborator::build_channels(const Source& src, Model& m) {
    // An array state is resolved at a sentinel index, and the index in the
    // expression becomes the runtime's `i`.
    static const std::string kSentinel = "987654321";
    struct Cand {
        std::string path;
        std::string leaf;              // a leaf member: its leaf, kind and member
        std::string kind;
        std::string member;            // "omega", "ws.slip"; empty for a port
    };
    std::vector<Cand> cands;
    auto join = [](const std::string& a, const std::string& b) {
        return a.empty() ? b : a + "." + b;
    };
    std::function<void(const std::string&, const Type&, const Cand&)> scalars =
        [&](const std::string& p, const Type& t, const Cand& like) {
            if (!t.is_record) {
                Cand c = like;
                c.path = p;
                cands.push_back(c);
                return;
            }
            if (!t.record) return;   // never resolved, and already reported
            for (const Field& f : t.record->fields) {
                Cand c = like;
                if (!c.member.empty()) c.member += "." + f.name;
                scalars(p + "." + f.name, field_type(t, f), c);
            }
        };
    std::set<std::string> done;
    auto composite = [&](const std::string& path) {
        if (!done.insert(path).second) return;
        const std::vector<Field>* ins = nullptr;
        const std::vector<Field>* outs = nullptr;
        if (path.empty()) {
            ins = &m.root->inputs;
            outs = &m.root->outputs;
        } else {
            auto it = m.composite_ports.find(path);
            if (it == m.composite_ports.end()) return;
            ins = &it->second.ins;
            outs = &it->second.outs;
        }
        for (const Field& f : *ins) scalars(join(path, f.name), f.type, Cand{});
        for (const Field& f : *outs) scalars(join(path, f.name), f.type, Cand{});
    };
    for (const Leaf& leaf : m.leaves) {
        if (m.root->composite) composite("");
        for (std::size_t dot = leaf.path.find('.'); dot != std::string::npos;
             dot = leaf.path.find('.', dot + 1)) {
            const std::string up = leaf.path.substr(0, dot);
            auto it = instances_.find(up);
            if (it != instances_.end() && it->second->composite) composite(up);
        }
        for (const Field& f : leaf.ports_in) scalars(join(leaf.path, f.name), f.type, Cand{});
        for (const Field& f : leaf.ports_out)
            scalars(join(leaf.path, "out." + f.name), f.type, Cand{"", leaf.path, "out", f.name});
        for (const StateSlot& st : leaf.states)
            cands.push_back(Cand{join(leaf.path, "state." + st.name) +
                                     (st.extent.present ? "[" + kSentinel + "]" : ""),
                                 leaf.path, "state", st.name});
        for (const Field& v : leaf.node->vars) {
            bool array = false;
            for (const ArrayVar& av : leaf.array_vars) array = array || av.name == v.name;
            if (!array)   // §6.5 — an array var is node-private, with no path
                scalars(join(leaf.path, "var." + v.name), v.type,
                        Cand{"", leaf.path, "var", v.name});
        }
    }
    cands.push_back(Cand{"sim.utilization", "", "", ""});
    cands.push_back(Cand{"sim.overrun_pct", "", "", ""});

    const bool failed = failed_;
    diag_.mute(true);
    std::vector<const Cand*> made;
    for (const Cand& c : cands) {
        ast::Path p;
        for (std::size_t at = 0;;) {
            const std::size_t dot = c.path.find('.', at);
            p.segs.push_back(c.path.substr(at, dot == std::string::npos ? std::string::npos
                                                                          : dot - at));
            if (dot == std::string::npos) break;
            at = dot + 1;
        }
        RecordedSignal s;
        if (!resolve_signal(p, src, m, s)) continue;
        Channel ch;
        if (s.element) {
            ch.array = true;
            ch.path = s.key.substr(0, s.key.rfind('['));
            ch.leaf = s.elem_leaf;
            ch.state = s.elem_state;
            const std::size_t at = s.expr.find(kSentinel);
            if (at != std::string::npos) s.expr.replace(at, kSentinel.size(), "i");
        } else {
            ch.path = s.key;
        }
        ch.sig = std::move(s);
        m.channels.push_back(std::move(ch));
        made.push_back(&c);
    }
    diag_.mute(false);
    failed_ = failed;

    // The bare spellings. A state and an output of one name make the bare
    // form ambiguous, and the runtime says so as SE0461 does.
    auto row_of = [&](const std::string& path) {
        for (std::size_t r = 0; r < m.channels.size(); ++r)
            if (m.channels[r].path == path) return r;
        return m.channels.size();
    };
    std::set<std::string> taken;
    for (const Channel& ch : m.channels) taken.insert(ch.path);
    for (std::size_t r = 0; r < made.size(); ++r) {
        const Cand& c = *made[r];
        if (c.kind.empty()) continue;
        const std::string bare = join(c.leaf, c.member);
        if (taken.count(bare)) continue;
        const std::string first = c.member.substr(0, c.member.find('.'));
        const NodeInfo* node = m.leaves[leaf_by_path_[c.leaf]].node;
        const bool both = node->state(first) && node->output(first);
        if (!both) {
            m.channel_aliases.push_back({bare, r, ""});
        } else if (c.kind == "out") {
            const std::size_t st = row_of(join(c.leaf, "state." + first));
            if (st < m.channels.size())
                m.channel_aliases.push_back({bare, st, m.channels[r].path});
        }
        taken.insert(bare);
    }

    // The sim's selection, as rows.
    select_record(m);
}

// §13.7 — the same layering for the log: `file` and `level` are single values,
// and each `levels` line sets one path, replacing an earlier line for it.
void Elaborator::resolve_log(const std::vector<LogLayer>& layers, Model& m) {
    m.log.present = !layers.empty();
    for (const LogLayer& layer : layers) {
        for (const ast::LogItem& it : layer.block->items) {
            if (it.kind == ast::LogItem::Kind::File) {
                m.log.file = it.text;
                continue;
            }
            if (!one_of(it.text, kLevels, 5)) {
                diag_.error("SE0264", *layer.src, it.loc, "unknown log level `" + it.text + "`",
                            "not a level",
                            {note("`trace`, `debug`, `info`, `warn`, `error` (§13.7)")});
                continue;
            }
            if (it.kind == ast::LogItem::Kind::Level) {
                m.log.level = it.text;
                continue;
            }
            const std::string path = it.path.str();
            auto at = std::find_if(m.log.levels.begin(), m.log.levels.end(),
                                   [&](const std::pair<std::string, std::string>& kv) {
                                       return kv.first == path;
                                   });
            if (at != m.log.levels.end()) at->second = it.text;
            else m.log.levels.push_back({path, it.text});
        }
    }
}

// §13.8 — the file is one value, the last writer winning, and its name is kept
// as written, because the run opens it where it runs, not where this source is.
// A hold belongs to the input and not to the file, so a later `file =` keeps it.
void Elaborator::resolve_inputs_file(const std::vector<InputsLayer>& layers, Model& m) {
    m.inputs.present = !layers.empty();
    std::vector<std::string> names;   // as a table's columns name them
    std::function<void(const std::string&, const Type&)> flatten = [&](const std::string& name,
                                                                       const Type& t) {
        if (!t.is_record) {
            names.push_back(name);
            return;
        }
        for (const Field& f : t.record->fields) flatten(name + "." + f.name, field_type(t, f));
    };
    for (const BoundaryIn& b : m.boundary_in) flatten(b.ident, b.type);

    for (const InputsLayer& layer : layers) {
        for (const ast::InputsItem& it : layer.block->items) {
            if (it.kind == ast::InputsItem::Kind::File) {
                m.inputs.file = it.file;
                continue;
            }
            if (it.kind == ast::InputsItem::Kind::Clear) {
                m.inputs.holds.clear();
                continue;
            }
            const std::string path = it.path.str();
            if (std::find(names.begin(), names.end(), path) == names.end()) {
                std::vector<Attachment> att;
                std::string best, fields;
                int best_d = 4;
                for (const std::string& n : names) {
                    if (n.compare(0, path.size() + 1, path + ".") == 0)
                        fields += (fields.empty() ? "`" : ", `") + n + "`";
                    const int d = path_distance(path, n);
                    if (d < best_d) {
                        best_d = d;
                        best = n;
                    }
                }
                if (!fields.empty())
                    att.push_back(help("hold each field that steps: " + fields));
                else if (!best.empty())
                    att.push_back(help("did you mean `" + best + "`?"));
                att.push_back(note("`hold` names a root input as a column of the file does (§13.8)"));
                diag_.error("SE0304", *layer.src, it.path.loc,
                            fields.empty() ? "no root input `" + path + "`"
                                           : "`" + path + "` is a record, held field by field",
                            fields.empty() ? "not a root input" : "a record", std::move(att));
                failed_ = true;
                continue;
            }
            std::vector<std::string>& h = m.inputs.holds;
            if (std::find(h.begin(), h.end(), path) == h.end()) h.push_back(path);
        }
    }
}

// ═════════════════════════════════════════════════════════════════════════════
//  Driver
// ═════════════════════════════════════════════════════════════════════════════

bool Elaborator::eval_cell(const ast::Expr* e, const Type& target, const std::string& key,
                           const Source& src, Loc loc, const std::string& what,
                           std::vector<CellLeaf>& out) {
    std::vector<Leafling> leaves;
    if (!destructure(target, e, key, loc, src, what, leaves)) return false;
    bool ok = true;
    for (const Leafling& lf : leaves) {
        if (!lf.expr) {
            diag_.error("SE0423", src, e ? e->loc : loc,
                        "this cell gives no value for `" + lf.key + "`", "field missing",
                        {note("every row supplies every column in full; there are no holes "
                              "(\xc2\xa7""6.13)")});
            ok = false;
            continue;
        }
        Value v;
        if (!eval_at(lf.expr, lf.type, src, Env{}, v)) {
            ok = false;
            continue;
        }
        double d = 0.0;
        // A record column names the field that failed; a scalar one is the field.
        const std::string site = lf.key == key ? what : what + ", field `" + lf.key + "`";
        if (!coerce(v, lf.type, src, lf.loc, site.c_str(), d)) {
            ok = false;
            continue;
        }
        out.push_back(CellLeaf{lf.key, lf.type.unit, lf.type.scalar, d, lf.type.enm});
    }
    return ok;
}

bool Elaborator::run(const ast::SimFile& sim, const Source& sim_src,
                     const std::string& sim_dir, Model& m) {
    m.name = sim.name;

    const int before = diag_.error_count();
    if (!sim_src.path().empty()) {
        const std::string key = file_key(sim_src.path());
        layer_files_.insert(key);
        layer_chain_.push_back(key);
    }
    add_layer(sim, sim_src, sim_dir);
    layer_chain_.clear();
    read_sim_lines(m);

    const Source* root_src = nullptr;
    const ast::SimLine* root_line = sim_line("root", root_src);
    if (!root_line) return false;

    m.root = resolver_.resolve_root(root_line->root.str(), *root_src, root_line->value_loc);
    if (!m.root) return false;
    m.program = &resolver_.program();
    m.root_namespace = m.root->file->package;

    // §6.13 — a node test's preamble binds the node as a parent would. A sim's
    // own lines are overrides, applied inside instantiate().
    std::map<std::string, Pin> pinned;
    std::set<std::string> bound;
    for (const ast::Binding& b : root_bindings_) {
        if (b.detach) detach_in_binding(sim_src, b);
        const NodeInfo::SettingInfo* target = m.root->setting(b.name);
        if (!target) {
            diag_.error("SE0441", sim_src, b.loc,
                        "`" + m.root->def->name + "` has no setting `" + b.name + "`",
                        "unknown setting");
            continue;
        }
        if (!bound.insert(b.name).second) {
            diag_.error("SE0441", sim_src, b.loc,
                        "setting `" + b.name + "` is bound twice", "already bound");
            continue;
        }
        // §6.2c — a record is bound the same way a `structure` binding does it,
        // and the node's units are the preamble's.
        const Type ttype = bind_type(target->type, root_units_);
        std::vector<Leafling> bl;
        if (!destructure(ttype, b.value.get(), b.name, b.loc, sim_src,
                         "setting `" + b.name + "`", bl)) {
            std::vector<Leafling> all;
            destructure(ttype, nullptr, b.name, b.loc, sim_src,
                        "setting `" + b.name + "`", all);
            for (const Leafling& lf : all)
                pinned.emplace(lf.key, Pin{0.0, ec_num(0.0), true, {}});
            continue;
        }
        for (const Leafling& lf : bl) {
            if (!lf.expr) continue;
            Value v;
            double d = 0.0;
            ExprCode code;
            if (eval_at(lf.expr, lf.type, sim_src, Env{}, v) &&
                coerce(v, lf.type, sim_src, lf.loc, ("setting `" + lf.key + "`").c_str(),
                       d, &code)) {
                // Evaluated in an empty environment — there is no enclosing node
                // whose settings it could read — so it always folds.
                Pin p{d, std::move(code), v.constant, v.text};
                p.src = &sim_src;
                p.loc = b.loc;
                pinned[lf.key] = std::move(p);
            } else {
                // Bound but not evaluable: inert, as for a bad brace list above,
                // so a required leaf is not reported again as SE0420.
                pinned.emplace(lf.key, Pin{0.0, ec_num(0.0), true, {}});
            }
        }
    }

    instantiate(m.root, "", pinned, *root_src, root_line->value_loc, 0, m, root_units_);
    if (m.leaves.empty()) {
        diag_.error("SE0511", *root_src, root_line->value_loc,
                    "the model has no leaf nodes", "nothing to run",
                    {note("a composite leaves no runtime trace at all (§15.2)")});
        return false;
    }

    // §I5 — generated identifiers are entirely the generator's business, so
    // uniqueness is guaranteed here by construction rather than by a language
    // rule the user has to know about.
    //
    // A leaf `c` also owns `c_next` and `c_der`, the views its `next()` and
    // `derivative()` write through, so all three have to be free: of the other
    // leaves, and of the generator's own names, since a leaf `seed` would
    // otherwise bring a view `seed_next` into a class with a function by that
    // name.
    auto reserved = [](const std::string& id) {
        return is_cpp_keyword(id) || is_generated_name(id) || id.compare(0, 3, "se_") == 0;
    };
    std::set<std::string> used;
    for (Leaf& leaf : m.leaves) {
        // The root itself may be a leaf, in which case its model path is empty
        // — §13.2 addresses from the root without naming it.
        std::string base = leaf.path.empty() ? "root" : ident_of(leaf.path);
        // An instance name is a path segment, never a body's name for
        // anything, so a C++ keyword is legal there (§6.11), and so is a name
        // the generated class uses for itself. The identifier simply steps
        // around it: `delete` at the root becomes `delete_`, and `x` `x_`.
        // Every name the generator makes up for itself begins `se_`, a prefix
        // no suffix can get out of, so such a leaf is `leaf_se_run_` instead.
        // So is `se` itself: `se_next` and every `se_<n>` begin `se_` too, and
        // the search below would never find one free.
        if ((base + "_").compare(0, 3, "se_") == 0) base = "leaf_" + base;
        else if (reserved(base)) base += "_";
        auto taken = [&](const std::string& id) {
            for (const std::string& v : {id, id + "_next", id + "_der"})
                if (used.count(v) || reserved(v)) return true;
            return false;
        };
        leaf.ident = base;
        for (int n = 1; taken(leaf.ident); ++n) leaf.ident = base + "_" + std::to_string(n);
        used.insert({leaf.ident, leaf.ident + "_next", leaf.ident + "_der"});
    }

    resolve_inputs(m);
    resolve_boundary(m.root, m);

    // §6.4a — one array state anywhere in the model switches the WHOLE
    // model to the dynamic lowering (§15.5a). It has to be model-wide: `x` is
    // one block, and a block cannot be half `constexpr`.
    for (const Leaf& leaf : m.leaves)
        for (const StateSlot& st : leaf.states)
            if (st.extent.present) m.dynamic_states = true;

    if (!m.dynamic_states) {
        std::size_t slot = 0;
        for (Leaf& leaf : m.leaves)
            for (StateSlot& st : leaf.states)
                if (st.kind == ast::StateKind::Continuous) st.slot = slot++;
        m.n_states = slot;
    } else {
        // Positions are a configuration result now, so what is assigned here is
        // only each state's ROW in the offset table the generated `configure()`
        // fills. A scalar state gets a row too, with an extent of one: two code
        // paths for "where does this state live" would be two chances to
        // disagree.
        std::size_t ci = 0, di = 0;
        for (Leaf& leaf : m.leaves)
            for (StateSlot& st : leaf.states) {
                if (st.kind == ast::StateKind::Continuous) st.off = ci++;
                else if (st.extent.present) st.off = di++;
            }
        m.n_cont_slots = ci;
        m.n_disc_arr_slots = di;
        m.n_states = 0;   // not known until §6.2b step 4
    }

    // §13.2 — each file's sections edit what the files beneath it left.
    std::vector<RecordLayer> record_layers;
    std::vector<LogLayer> log_layers;
    std::vector<InputsLayer> inputs_layers;
    for (const Layer& l : layers_) {
        for (const ast::RecordBlock& b : l.sim->records) record_layers.push_back({&b, l.src});
        for (const ast::LogBlock& b : l.sim->logs) log_layers.push_back({&b, l.src});
        for (const ast::InputsBlock& b : l.sim->inputs) inputs_layers.push_back({&b, l.src});
    }
    resolve_record(record_layers, m);
    resolve_log(log_layers, m);
    resolve_inputs_file(inputs_layers, m);
    // Only a model that elaborated cleanly has a table worth building: a type
    // that failed to resolve has no fields to walk.
    if (diag_.error_count() == before && !failed_) build_channels(sim_src, m);

    // Every element reference the model made, now that the offset table it
    // indexes into exists.
    for (const ElementSite& site : element_sites_)
        m.element_refs[site.ref].off = m.leaves[site.leaf].states[site.state].off;

    // Every override must have landed on something. A typo here is otherwise
    // completely silent, which is the worst possible failure for the layer
    // that parameter sweeps generate.
    for (const OverrideEntry& o : overrides_) {
        if (o.used) continue;
        std::vector<Attachment> att;
        auto inst = instances_.find(o.path);
        if (inst != instances_.end()) {
            att.push_back(note("`" + o.path + "` names a node, not a setting"));
        } else {
            const std::size_t dot = o.path.rfind('.');
            const std::string prefix = dot == std::string::npos ? "" : o.path.substr(0, dot);
            const std::string name = dot == std::string::npos ? o.path : o.path.substr(dot + 1);
            auto owner = instances_.find(prefix);
            if (owner != instances_.end() && owner->second->output(name))
                att.push_back(note("`" + o.path +
                                   "` names an output, and outputs are computed (§13.3)"));
        }
        // A typo here is otherwise completely silent, so spend the budget on
        // pointing at what was probably meant.
        std::string best;
        int best_d = 4;
        for (const std::string& known : known_setting_paths_) {
            const int d = path_distance(o.path, known);
            if (d < best_d) {
                best_d = d;
                best = known;
            }
        }
        if (!best.empty()) att.push_back(help("did you mean `" + best + "`?"));
        att.push_back(note("overrides address a setting or a state by a dotted path from "
                           "the root (§13.2, §13.4)"));
        for (const char* key : {"root", "step", "solver", "duration"})
            if (o.path == key) att.push_back(help("the run's own line is `sim." + o.path + "`"));
        diag_.error("SE0460", *o.src, o.loc, "override `" + o.path + "` matches nothing",
                    "no such setting or state", std::move(att));
        failed_ = true;
    }

    return !failed_ && diag_.error_count() == before;
}

}  // namespace se
