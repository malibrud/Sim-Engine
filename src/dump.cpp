#include "dump.hpp"

#include <ostream>
#include <string>

namespace se {

namespace {

std::string indent(int n) { return std::string(static_cast<std::size_t>(n) * 2, ' '); }

std::string trim_1line(const std::string& s, std::size_t max = 48) {
    std::string one;
    bool space = false;
    for (char c : s) {
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
            space = true;
            continue;
        }
        if (space && !one.empty()) one.push_back(' ');
        space = false;
        one.push_back(c);
    }
    if (one.size() > max) {
        one.resize(max - 3);
        one += "...";
    }
    return one;
}

// Renders exactly as the source spells it: `name: type(unit)`, one shape for
// scalars and records alike (§5.1). `bool` takes no argument list.
void dump_type(std::ostream& o, const ast::TypeRef& t) {
    if (t.is_buffer || t.is_string) {   // §5.1a / §5.1b — a capacity, or bare
        o << (t.is_string ? ": string" : ": buffer");
        if (t.capacity > 0) o << "(" << t.capacity << ")";
        return;
    }
    if (t.is_scalar) {
        o << ": " << t.scalar;
        if (t.scalar != "bool") o << "(" << unit_to_string(t.unit.get()) << ")";
        return;
    }
    o << ": " << t.record.str();
    // §5.2 — a parametric record binds its units at the reference site.
    for (std::size_t k = 0; k < t.unit_args.size(); ++k)
        o << (k ? ", " : "(") << unit_to_string(t.unit_args[k].get());
    if (!t.unit_args.empty()) o << ")";
}

void dump_expr_field(std::ostream& o, const char* label, const ast::Expr* e) {
    if (!e) return;
    o << " " << label << "=" << expr_to_string(e);
}

void dump_verbatim(std::ostream& o, int d, const char* label, const Verbatim& v) {
    if (!v.present) return;
    o << indent(d) << label << " @line " << v.first_line << " (" << v.text.size()
      << " bytes): \"" << trim_1line(v.text) << "\"\n";
}

// §6.15 — annotations as written, normalised, after the declaration they
// lead. Nothing is printed for a declaration without any, so every older
// golden reads as it did.
void dump_annotations(std::ostream& o, const std::vector<ast::Annotation>& as) {
    for (const ast::Annotation& a : as) {
        o << "  @" << a.name;
        if (a.args.empty()) continue;
        o << "(";
        for (std::size_t k = 0; k < a.args.size(); ++k) {
            const ast::AnnotationArg& arg = a.args[k];
            o << (k ? ", " : "") << arg.key;
            if (arg.kind == ast::AnnotationArg::Kind::String) o << " = \"" << arg.value << "\"";
            else if (arg.kind != ast::AnnotationArg::Kind::Flag) o << " = " << arg.value;
        }
        o << ")";
    }
}

void dump_bindings(std::ostream& o, int d, const std::vector<ast::Binding>& bs) {
    for (const ast::Binding& b : bs)
        o << indent(d) << (b.detach ? "detach " : "") << b.name << " = "
          << expr_to_string(b.value.get()) << "\n";
}

}  // namespace

// ─── Rendering ───────────────────────────────────────────────────────────────

std::string unit_to_string(const ast::UnitExpr* u) {
    if (!u) return "?";
    using K = ast::UnitExpr::Kind;
    // `*` and `/` are left-associative and equal precedence (§4.1), so only a
    // compound right operand needs parentheses: (1/(kg*m^2)) must not print as
    // (1/kg*m^2), which means something else entirely.
    auto rhs_str = [](const ast::UnitExpr* r) {
        const std::string s = unit_to_string(r);
        return (r && (r->kind == K::Mul || r->kind == K::Div)) ? "(" + s + ")" : s;
    };
    switch (u->kind) {
        case K::Dimensionless: return "-";
        case K::One:           return "1";
        case K::Symbol:        return u->symbol;
        case K::Mul:           return unit_to_string(u->lhs.get()) + "*" + rhs_str(u->rhs.get());
        case K::Div:           return unit_to_string(u->lhs.get()) + "/" + rhs_str(u->rhs.get());
        case K::Pow: {
            std::string s = unit_to_string(u->base.get()) + "^";
            if (u->exp_den != 1)
                s += "(" + std::to_string(u->exp_num) + "/" + std::to_string(u->exp_den) + ")";
            else
                s += std::to_string(u->exp_num);
            return s;
        }
    }
    return "?";
}

std::string expr_to_string(const ast::Expr* e) {
    if (!e) return "?";
    using K = ast::Expr::Kind;
    switch (e->kind) {
        case K::Number: {
            std::string s = e->text;
            if (e->unit) s += " (" + unit_to_string(e->unit.get()) + ")";
            return s;
        }
        case K::Param:  return "param." + e->text;
        case K::String: return ast::string_literal(e->text);
        case K::Name:   return e->text;
        case K::Unary:  return std::string(1, e->op) + expr_to_string(e->lhs.get());
        case K::Binary: return "(" + expr_to_string(e->lhs.get()) + " " +
                               std::string(1, e->op) + " " +
                               expr_to_string(e->rhs.get()) + ")";
        case K::Call: {
            std::string s = e->text + "(";
            for (std::size_t i = 0; i < e->args.size(); ++i) {
                if (i) s += ", ";
                s += expr_to_string(e->args[i].get());
            }
            return s + ")";
        }
        // §6.2c — a record brace list. Named fields print as written, so the
        // dump distinguishes the two spellings rather than normalising them: a
        // partial named list and a positional one are different declarations.
        case K::Aggregate: {
            std::string s = "{";
            for (std::size_t i = 0; i < e->args.size(); ++i) {
                s += i ? ", " : " ";
                if (i < e->field_names.size()) s += e->field_names[i] + " = ";
                s += expr_to_string(e->args[i].get());
            }
            return s + (e->args.empty() ? "}" : " }");
        }
    }
    return "?";
}

// ─── Model file ──────────────────────────────────────────────────────────────

void dump(std::ostream& o, const ast::ModelFile& f) {
    o << "model-file\n";
    if (f.has_package) o << indent(1) << "package " << f.package.str() << "\n";
    for (const ast::UseDecl& u : f.uses) o << indent(1) << "use " << u.path.str() << "\n";

    if (!f.build.empty()) {
        o << indent(1) << "build (package manifest)\n";
        for (const ast::BuildStmt& b : f.build) {
            o << indent(2) << b.primitive << " \"" << b.argument << "\"";
            if (!b.when.empty()) o << " when " << b.when;
            o << "\n";
        }
    }

    for (const ast::TypeDef& t : f.types) {
        o << indent(1) << "type " << t.name << "  [line " << t.loc.line << "]\n";
        if (t.sec_units.present) {
            o << indent(2) << "units\n";
            for (const ast::UnitParamDecl& u : t.unit_params)
                o << indent(3) << u.name << "\n";
        }
        for (const ast::FieldDecl& fd : t.fields) {
            o << indent(2) << fd.name;
            dump_type(o, fd.type);
            o << "\n";
        }
    }

    for (const ast::EnumDef& e : f.enums) {
        o << indent(1) << "finite " << e.name << "  [line " << e.loc.line << "]\n";
        for (const ast::Enumerator& en : e.enumerators)
            o << indent(2) << en.name << " = " << en.value << "\n";
    }

    for (const ast::NodeDef& n : f.nodes) {
        o << indent(1) << "node " << n.name << "  [line " << n.loc.line << "]  kind="
          << (n.is_composite() ? "composite" : (n.has_code() ? "leaf" : "stub"));
        dump_annotations(o, n.annotations);
        o << "\n";

        if (n.sec_units.present) {
            o << indent(2) << "units\n";
            for (const ast::UnitParamDecl& u : n.unit_params)
                o << indent(3) << u.name << "\n";
        }
        if (n.sec_settings.present) {
            o << indent(2) << "settings\n";
            for (const ast::SettingDecl& s : n.settings) {
                o << indent(3) << s.name;
                dump_type(o, s.type);
                if (s.default_value)
                    o << " = " << expr_to_string(s.default_value.get());
                else
                    o << "  [required]";
                o << "\n";
            }
        }
        if (n.sec_inputs.present) {
            o << indent(2) << "inputs\n";
            for (const ast::FieldDecl& p : n.inputs) {
                o << indent(3) << p.name;
                dump_type(o, p.type);
                o << "\n";
            }
        }
        if (n.sec_outputs.present) {
            o << indent(2) << "outputs\n";
            for (const ast::FieldDecl& p : n.outputs) {
                o << indent(3) << p.name;
                dump_type(o, p.type);
                o << "\n";
            }
        }
        if (n.sec_states.present) {
            o << indent(2) << "states\n";
            for (const ast::StateDecl& s : n.states) {
                {
                    std::string k = ast::state_kind_name(s.kind);
                    k.resize(11, ' ');
                    o << indent(3) << k << s.name;
                }
                dump_type(o, s.type);
                dump_expr_field(o, "extent", s.extent.get());
                dump_expr_field(o, "ic", s.initial.get());
                o << "\n";
            }
        }
        if (n.sec_vars.present) {
            o << indent(2) << "vars\n";
            for (const ast::FieldDecl& v : n.vars) {
                o << indent(3) << v.name;
                dump_type(o, v.type);
                dump_expr_field(o, "extent", v.extent.get());
                o << "\n";
            }
        }
        if (n.sec_native.present) {
            o << indent(2) << "native\n";
            for (const ast::NativeDecl& nd : n.natives)
                o << indent(3) << nd.name << ": `" << nd.cpp_type << "`\n";
        }
        if (n.sec_build.present) {
            o << indent(2) << "build\n";
            for (const ast::BuildStmt& b : n.build) {
                o << indent(3) << b.primitive << " \"" << b.argument << "\"";
                if (!b.when.empty()) o << " when " << b.when;
                o << "\n";
            }
        }
        if (n.sec_declarations.present) dump_verbatim(o, 2, "declarations", n.declarations);

        if (n.sec_structure.present) {
            o << indent(2) << "structure\n";
            // §6.9.3 — groups by index, and each member names its innermost.
            constexpr std::size_t none = static_cast<std::size_t>(-1);
            for (std::size_t k = 0; k < n.structure.groups.size(); ++k) {
                const ast::Group& g = n.structure.groups[k];
                o << indent(3) << "group #" << k << " \"" << g.label << "\"";
                if (g.parent != none) o << " in #" << g.parent;
                dump_annotations(o, g.annotations);
                o << "\n";
            }
            for (const ast::Instance& i : n.structure.instances) {
                o << indent(3) << "node " << i.name << " : " << i.definition.str();
                for (std::size_t k = 0; k < i.unit_args.size(); ++k)
                    o << (k ? ", " : " (") << unit_to_string(i.unit_args[k].get());
                if (!i.unit_args.empty()) o << ")";
                if (i.group != none) o << "   [group #" << i.group << "]";
                dump_annotations(o, i.annotations);
                o << "\n";
                dump_bindings(o, 4, i.bindings);
            }
            for (const ast::Wire& w : n.structure.wires) {
                o << indent(3) << w.source.str() << " -->";
                for (std::size_t k = 0; k < w.dests.size(); ++k)
                    o << (k ? "," : "") << " " << w.dests[k].str();
                o << "\n";
            }
        }

        if (n.sec_layout.present) {
            o << indent(2) << "layout\n";
            for (const ast::LayoutEntry& e : n.layout.entries)
                o << indent(3) << e.name << " at " << e.x << ", " << e.y << "\n";
        }

        for (const ast::Method& m : n.methods) {
            o << indent(2) << m.name();
            if (m.is_default) o << " default";                  // §8.3a
            for (std::size_t k = 0; k < m.writes.size(); ++k)
                o << (k ? ", " : " ") << m.writes[k];
            o << "(";
            for (std::size_t k = 0; k < m.params.size(); ++k)
                o << (k ? ", " : "") << m.params[k];
            o << ")";
            if (m.which == ast::Method::Which::Output) {
                o << (m.params.empty() ? "   [no feedthrough — sort root]"
                                       : "   [feedthrough]");
            }
            o << "\n";
            dump_verbatim(o, 3, "body", m.body);
        }
        for (const ast::Helper& h : n.helpers) {
            o << indent(2) << "helper `" << trim_1line(h.signature.text) << "`\n";
            dump_verbatim(o, 3, "body", h.body);
        }
    }
}

// ─── Sim file ────────────────────────────────────────────────────────────────

// §13.5, §13.7 — the bodies a `.sim` entry and a settings section share, one
// line per edit, in order.
static void dump_record_body(std::ostream& o, int depth, const ast::RecordBlock& b) {
    for (const ast::RecordItem& it : b.items) {
        o << indent(depth);
        switch (it.kind) {
            case ast::RecordItem::Kind::Clear:  o << "clear"; break;
            case ast::RecordItem::Kind::Add:    o << "add " << it.path.str(); break;
            case ast::RecordItem::Kind::Remove: o << "remove " << it.path.str(); break;
            case ast::RecordItem::Kind::File:   o << "file: \"" << it.file << "\""; break;
            case ast::RecordItem::Kind::Every:  o << "every: " << it.every; break;
        }
        o << "\n";
    }
}

static void dump_log_body(std::ostream& o, int depth, const ast::LogBlock& b) {
    for (const ast::LogItem& it : b.items) {
        o << indent(depth);
        switch (it.kind) {
            case ast::LogItem::Kind::File:      o << "file: \"" << it.text << "\""; break;
            case ast::LogItem::Kind::Level:     o << "level: " << it.text; break;
            case ast::LogItem::Kind::PathLevel: o << "level " << it.path.str() << ": " << it.text; break;
        }
        o << "\n";
    }
}

// §13.8 — the inputs body.
static void dump_inputs_body(std::ostream& o, int depth, const ast::InputsBlock& b) {
    for (const ast::InputsItem& it : b.items) {
        o << indent(depth);
        switch (it.kind) {
            case ast::InputsItem::Kind::File:  o << "file: \"" << it.file << "\""; break;
            case ast::InputsItem::Kind::Hold:  o << "hold " << it.path.str(); break;
            case ast::InputsItem::Kind::Clear: o << "clear"; break;
        }
        o << "\n";
    }
}

void dump(std::ostream& o, const ast::SimFile& f) {
    o << "sim-file " << f.name << "\n";
    for (const ast::SimEntry& e : f.entries) {
        switch (e.kind) {
            case ast::SimEntry::Kind::Root:
                o << indent(1) << "root: " << e.root.str() << "\n";
                dump_bindings(o, 2, e.bindings);
                break;
            case ast::SimEntry::Kind::Value:
                o << indent(1) << e.key << ": " << expr_to_string(e.value.get()) << "\n";
                break;
            case ast::SimEntry::Kind::Word:
                o << indent(1) << e.key << ": " << e.word << "\n";
                break;
            case ast::SimEntry::Kind::Text:
                o << indent(1) << e.key << ": \"" << e.text << "\"\n";
                break;
            case ast::SimEntry::Kind::Record:
                o << indent(1) << "record\n";
                dump_record_body(o, 2, e.record);
                break;
            case ast::SimEntry::Kind::Log:
                o << indent(1) << "log\n";
                dump_log_body(o, 2, e.log);
                break;
            case ast::SimEntry::Kind::Inputs:
                o << indent(1) << "inputs\n";
                dump_inputs_body(o, 2, e.inputs);
                break;
        }
    }
}

// ─── Settings source ─────────────────────────────────────────────────────────

void dump(std::ostream& o, const ast::SettingsFile& f) {
    o << "settings-source\n";
    for (const ast::Override& ov : f.overrides)
        o << indent(1) << (ov.detach ? "detach " : "") << ov.path.str() << " = "
          << expr_to_string(ov.value.get()) << "\n";
    for (const ast::RecordBlock& b : f.records) {
        o << indent(1) << "record\n";
        dump_record_body(o, 2, b);
    }
    for (const ast::LogBlock& b : f.logs) {
        o << indent(1) << "log\n";
        dump_log_body(o, 2, b);
    }
    for (const ast::InputsBlock& b : f.inputs) {
        o << indent(1) << "inputs\n";
        dump_inputs_body(o, 2, b);
    }
}

}  // namespace se
