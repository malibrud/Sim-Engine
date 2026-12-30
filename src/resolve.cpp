// ─────────────────────────────────────────────────────────────────────────────
//  Stage 3 — resolution.  SPECIFICATION.md §2, §5, §6.
// ─────────────────────────────────────────────────────────────────────────────
#include "resolve.hpp"

#include <cstdio>
#include <filesystem>
#include <set>

#include "dump.hpp"
#include "parser.hpp"

namespace se {
namespace {

// A member name the generated code already uses for an object in scope of
// every body (§6.11, Appendix B).
bool is_reserved_member(const std::string& n) {
    static const char* const kReserved[] = {"param", "in",  "out", "state", "der",
                                            "next",  "var", "log", "sim"};
    for (const char* r : kReserved)
        if (n == r) return true;
    return false;
}

// "se.sig.ct" -> {"se", "sig", "ct"}
std::vector<std::string> raw_segments(const std::string& dotted) {
    std::vector<std::string> out(1);
    for (char c : dotted) {
        if (c == '.') out.emplace_back();
        else out.back() += c;
    }
    return out;
}

std::string join_path(const std::string& dir, const std::string& rel) {
    if (dir.empty() || dir == ".") return rel;
    if (dir.back() == '/' || dir.back() == '\\') return dir + rel;
    return dir + "/" + rel;
}

std::string package_dir(const std::string& pkg) {
    std::string s = pkg;
    for (char& c : s)
        if (c == '.') c = '/';
    return s;
}

bool file_exists(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}

// A C++ namespace path for a package: `std.mech` -> `std::mech`.
std::string cpp_namespace(const std::string& pkg) {
    std::string s;
    for (char c : pkg) {
        if (c == '.') s += "::";
        else s += c;
    }
    return s;
}

std::string drop_last(const ast::Path& p) {
    std::string s;
    for (std::size_t i = 0; i + 1 < p.segs.size(); ++i) {
        if (i) s += '.';
        s += p.segs[i];
    }
    return s;
}

// §5.1a — a buffer is opaque bytes, so it has no place where a value must be a
// number (a setting, a state) or part of a fixed field tree (a record field).
// True when it reported one.
bool buffer_refused(Diagnostics& diag, const Source& src, const ast::TypeRef& t,
                    const char* what, const char* why) {
    if (!t.is_buffer) return false;
    diag.error("SE0325", src, t.loc, std::string("a ") + what + " may not be a buffer",
               "a buffer", {note(why), note("a buffer goes on an input, an output or a var "
                                            "(\xc2\xa7""5.1a)")});
    return true;
}

// §5.1b — text is configuration or a message, not the evolving condition of a
// system, and a record stays a bundle of numbers. A string SETTING is legal.
bool string_refused(Diagnostics& diag, const Source& src, const ast::TypeRef& t,
                    const char* what, const char* why) {
    if (!t.is_string) return false;
    diag.error("SE0325", src, t.loc, std::string("a ") + what + " may not be a string",
               "a string", {note(why), note("a string goes on a setting, an input, an output "
                                            "or a var (\xc2\xa7""5.1b)")});
    return true;
}

}  // namespace

// ─── NodeInfo helpers ────────────────────────────────────────────────────────

const ast::Method* NodeInfo::method(ast::Method::Which w) const {
    if (!def) return nullptr;
    for (const ast::Method& m : def->methods)
        if (m.which == w) return &m;
    return nullptr;
}

const Field* NodeInfo::input(const std::string& n) const {
    for (const Field& f : inputs)
        if (f.name == n) return &f;
    return nullptr;
}

const Field* NodeInfo::output(const std::string& n) const {
    for (const Field& f : outputs)
        if (f.name == n) return &f;
    return nullptr;
}

const NodeInfo::StateInfo* NodeInfo::state(const std::string& n) const {
    for (const StateInfo& s : states)
        if (s.name == n) return &s;
    return nullptr;
}

const NodeInfo::SettingInfo* NodeInfo::setting(const std::string& n) const {
    for (const SettingInfo& s : settings)
        if (s.name == n) return &s;
    return nullptr;
}

bool NodeInfo::has_kind(ast::StateKind k) const {
    for (const StateInfo& s : states)
        if (s.kind == k) return true;
    return false;
}

bool Leaf::has_kind(ast::StateKind k) const {
    for (const StateSlot& s : states)
        if (s.kind == k) return true;
    return false;
}

// ─── Resolver ────────────────────────────────────────────────────────────────

Resolver::Resolver(Diagnostics& diag, std::vector<std::string> roots)
    : diag_(diag), roots_(std::move(roots)) {}

const NodeInfo* Resolver::resolve_root(const std::string& fq, const Source& src, Loc loc) {
    const std::size_t dot = fq.rfind('.');
    if (dot == std::string::npos) {
        diag_.error("SE0304", src, loc,
                    "root node `" + fq + "` is not a qualified name",
                    "expected `package.Node`",
                    {note("the root is named by its package path, which is its "
                          "directory path inside a root (§2.1)")});
        return nullptr;
    }
    const std::string pkg = fq.substr(0, dot);
    const std::string name = fq.substr(dot + 1);

    FileInfo* file = load_file(pkg, name, src, loc);
    if (!file) return nullptr;

    for (const ast::NodeDef& def : file->ast->nodes) {
        if (def.name != name) continue;
        NodeInfo* info = resolve_node(*file, def, fq, cpp_namespace(pkg) + "::" + name);
        return info;
    }
    diag_.error("SE0302", src, loc,
                "`" + fq + "` names no node",
                "no public declaration matching the file name",
                {note("a `.se` file's one public declaration must be named after "
                      "the file (§2.3)", file->path)});
    return nullptr;
}

// ─── Loading ─────────────────────────────────────────────────────────────────

bool Resolver::load_source(const std::string& path, Source& out, std::string& error) {
    std::string text;
    if (working_copy_ && working_copy_(path, text)) {
        out = Source(path, std::move(text));
        return true;
    }
    return Source::load(path, out, error);
}

bool Resolver::find_in_roots(const std::string& rel, std::string& path,
                             const Source& from, Loc loc) {
    std::vector<std::string> hits;
    for (const std::string& root : roots_) {
        const std::string p = join_path(root, rel);
        std::string text;       // one being written may have no file yet
        if (file_exists(p) || (working_copy_ && working_copy_(p, text))) hits.push_back(p);
    }
    if (hits.empty()) return false;
    if (hits.size() > 1) {
        std::vector<Attachment> att;
        for (const std::string& h : hits) att.push_back(note("found here", h));
        att.push_back(help("remove one root, or mark the shadowing root `override` "
                           "in the manifest so the shadowing is a declared act (§2.1)"));
        diag_.error("SE0305", from, loc,
                    "`" + rel + "` resolves in more than one root",
                    "ambiguous", std::move(att));
    }
    path = hits.front();
    return true;
}

FileInfo* Resolver::load_file(const std::string& pkg, const std::string& name,
                              const Source& from, Loc loc) {
    const std::string key = pkg + "/" + name;
    auto it = by_file_key_.find(key);
    if (it != by_file_key_.end()) return it->second;

    const std::string rel = package_dir(pkg) + "/" + name + ".se";
    std::string path;
    if (!find_in_roots(rel, path, from, loc)) {
        std::vector<Attachment> att;
        att.push_back(note("looked for `" + rel + "` in each root"));
        for (const std::string& root : roots_) att.push_back(note("root", root));
        diag_.error("SE0304", from, loc,
                    "cannot find `" + pkg + "." + name + "`",
                    "no such file in any root", std::move(att));
        by_file_key_[key] = nullptr;
        return nullptr;
    }

    auto file = std::make_unique<FileInfo>();
    file->path = path;
    file->src = std::make_unique<Source>();
    std::string error;
    if (!load_source(path, *file->src, error)) {
        diag_.error("SE0304", from, loc, "cannot read `" + path + "`: " + error, "");
        by_file_key_[key] = nullptr;
        return nullptr;
    }

    Parser parser(*file->src, diag_);
    file->ast = parser.parse_model_file();
    file->package = file->ast->package.str();
    file->public_name = name;

    // §2.2 — the declaration is redundant with the location and checked
    // against it. Location remains the identity.
    if (file->ast->has_package && file->package != pkg) {
        diag_.error("SE0301", *file->src, file->ast->package.loc,
                    "`package " + file->package + "` disagrees with this file's location",
                    "declared here",
                    {note("the file resolved as package `" + pkg + "`", path),
                     help("the declared path must equal the directory path "
                          "relative to the root that resolved it (§2.2)")});
    }

    // §6.11 — a package segment is a C++ namespace.
    for (const std::string& seg : raw_segments(pkg))
        cpp_name_ok(*file->src, seg, file->ast->package.loc, "package segment");

    // §2.6 — a file-level `declarations` block is the package's shared C++,
    // guarded per package, and only the manifest speaks for the package. In
    // a node's file it would be a second, unguarded copy of what the node's own
    // block already does.
    if (file->ast->sec_declarations.present) {
        diag_.error("SE0322", *file->src, file->ast->sec_declarations.loc,
                    "a file-level `declarations` block belongs in `package.se`",
                    "outside a package manifest",
                    {note("a manifest's `declarations` is shared by every node of the "
                          "package, and emitted once per package (§2.6)"),
                     help("move it into `" + package_dir(pkg) +
                          "/package.se`, or into this node's own `declarations` (§6.6)")});
    }

    FileInfo* raw = file.get();
    program_.files.push_back(std::move(file));
    by_file_key_[key] = raw;

    bind_imports(*raw);
    collect_build(raw->ast->build, path, rel);
    for (const ast::NodeDef& def : raw->ast->nodes) collect_build(def.build, path, rel);
    load_package_manifest(pkg);
    return raw;
}

void Resolver::load_package_manifest(const std::string& pkg) {
    if (manifest_loaded_.count(pkg)) return;
    manifest_loaded_[pkg] = true;

    const std::string rel = package_dir(pkg) + "/package.se";
    std::string path;
    for (const std::string& root : roots_) {
        const std::string p = join_path(root, rel);
        if (file_exists(p)) {
            path = p;
            break;
        }
    }
    if (path.empty()) return;

    auto file = std::make_unique<FileInfo>();
    file->path = path;
    file->src = std::make_unique<Source>();
    std::string error;
    if (!load_source(path, *file->src, error)) return;

    Parser parser(*file->src, diag_);
    file->ast = parser.parse_model_file();
    file->package = file->ast->package.str();
    file->public_name = "package";
    collect_build(file->ast->build, path, rel);
    program_.files.push_back(std::move(file));
}

bool Resolver::bind_imports(FileInfo& file) {
    bool ok = true;
    std::set<std::string> local;
    for (const ast::NodeDef& d : file.ast->nodes) local.insert(d.name);
    for (const ast::TypeDef& d : file.ast->types) local.insert(d.name);
    for (const ast::EnumDef& d : file.ast->enums) local.insert(d.name);

    for (const ast::UseDecl& u : file.ast->uses) {
        if (u.path.segs.empty()) continue;
        const std::string last = u.path.segs.back();

        std::vector<Attachment> att;
        const bool collides_local = local.count(last) != 0;
        const bool collides_import =
            file.symbol_imports.count(last) || file.alias_imports.count(last);
        if (collides_local || collides_import) {
            att.push_back(note(collides_local
                                   ? "a declaration in this file is already named `" +
                                         last + "`"
                                   : "another `use` already binds `" + last + "`"));
            att.push_back(help("there are no wildcard imports and no renaming, so "
                               "spell this reference fully qualified instead (§2.4)"));
            diag_.error("SE0303", *file.src, u.loc,
                        "imported name `" + last + "` collides", "already bound",
                        std::move(att));
            ok = false;
            continue;
        }

        // A `use` whose last segment starts with an upper-case letter is read
        // as a per-symbol import and anything else as a package alias. That is
        // a convention, not a rule: both forms are recorded, and lookup tries
        // the symbol table first, so a lower-case node name still resolves.
        file.symbol_imports[last] = u.path.str();
        file.alias_imports[last] = u.path.str();
    }
    return ok;
}

bool link_is_file(const std::string& argument) {
    return argument.find_first_of("/\\") != std::string::npos;
}

std::string link_argument(const std::string& argument, bool windows) {
    if (!link_is_file(argument)) return windows ? argument + ".lib" : "-l" + argument;
    if (!windows) return argument;
    std::string s = argument;           // to link.exe a leading `/` is an option
    for (char& c : s)
        if (c == '/') c = '\\';
    std::string end = s.size() > 4 ? s.substr(s.size() - 4) : "";
    for (char& c : end) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return end == ".lib" ? s : s + ".lib";
}

// §12.1 — a path in a `build` block starts at the root that its file is in. It
// is made absolute here, where that root is still known. One that is absolute on
// either platform stays, since a declaration may be `when` the other one.
static std::string from_root(const std::string& argument, const std::string& path,
                             const std::string& rel) {
    namespace fs = std::filesystem;
    if (argument.empty() || argument[0] == '/' || argument[0] == '\\' ||
        (argument.size() > 1 && argument[1] == ':'))
        return argument;
    std::string asked = argument;
    for (char& c : asked)
        if (c == '\\') c = '/';
    std::error_code ec;
    const fs::path root = fs::u8path(path.substr(0, path.size() - rel.size()));
    const fs::path full = fs::absolute(root.empty() ? fs::path(".") : root, ec);
    if (ec) return argument;
    std::string s = (full / fs::u8path(asked)).lexically_normal().generic_u8string();
    while (s.size() > 3 && s.back() == '/') s.pop_back();
    return s;
}

void Resolver::collect_build(const std::vector<ast::BuildStmt>& stmts, const std::string& path,
                             const std::string& rel) {
    for (ast::BuildStmt s : stmts) {
        if (s.primitive == "include_dir" || (s.primitive == "link" && link_is_file(s.argument)))
            s.argument = from_root(s.argument, path, rel);
        bool dup = false;
        for (const ast::BuildStmt& have : program_.build) {
            if (have.primitive == s.primitive && have.argument == s.argument &&
                have.when == s.when) {
                dup = true;
                break;
            }
        }
        if (!dup) program_.build.push_back(s);
    }
}

// ─── Name binding ────────────────────────────────────────────────────────────

const ast::NodeDef* Resolver::private_node(const FileInfo& from, const std::string& name) {
    if (name == from.public_name) return nullptr;
    for (const ast::NodeDef& d : from.ast->nodes)
        if (d.name == name) return &d;
    return nullptr;
}

const ast::TypeDef* Resolver::private_type(const FileInfo& from, const std::string& name) {
    if (name == from.public_name) return nullptr;
    for (const ast::TypeDef& d : from.ast->types)
        if (d.name == name) return &d;
    return nullptr;
}

const ast::EnumDef* Resolver::private_enum(const FileInfo& from, const std::string& name) {
    if (name == from.public_name) return nullptr;
    for (const ast::EnumDef& d : from.ast->enums)
        if (d.name == name) return &d;
    return nullptr;
}

bool Resolver::split_reference(const FileInfo& from, const ast::Path& p,
                               std::string& pkg, std::string& name) {
    if (p.segs.empty()) return false;
    name = p.segs.back();

    if (p.segs.size() == 1) {
        auto sym = from.symbol_imports.find(name);
        if (sym != from.symbol_imports.end()) {
            const std::string& fq = sym->second;
            const std::size_t dot = fq.rfind('.');
            if (dot == std::string::npos) return false;
            pkg = fq.substr(0, dot);
            name = fq.substr(dot + 1);
            return true;
        }
        pkg = from.package;   // same package (§2.4: no `use` needed)
        return true;
    }

    // `alias.Member` — resolve the head against the alias imports, else read
    // the whole thing as fully qualified.
    auto alias = from.alias_imports.find(p.segs.front());
    if (alias != from.alias_imports.end()) {
        pkg = alias->second;
        for (std::size_t i = 1; i + 1 < p.segs.size(); ++i) pkg += "." + p.segs[i];
        return true;
    }
    pkg = drop_last(p);
    return true;
}

const NodeInfo* Resolver::resolve_node_ref(const FileInfo& from, const ast::Path& p,
                                           const Source& src, Loc loc) {
    if (p.segs.size() == 1) {
        if (const ast::NodeDef* priv = private_node(from, p.segs[0])) {
            return resolve_node(const_cast<FileInfo&>(from), *priv,
                                from.package + "." + from.public_name + "#" + priv->name,
                                cpp_namespace(from.package) +
                                    "::" + from.public_name + "_priv::" + priv->name);
        }
    }
    std::string pkg, name;
    if (!split_reference(from, p, pkg, name)) return nullptr;

    FileInfo* file = load_file(pkg, name, src, loc);
    if (!file) return nullptr;
    for (const ast::NodeDef& def : file->ast->nodes) {
        if (def.name != name) continue;
        return resolve_node(*file, def, pkg + "." + name,
                            cpp_namespace(pkg) + "::" + name);
    }
    diag_.error("SE0304", src, loc, "`" + p.str() + "` names no node",
                "unresolved",
                {note("this file declares no public `node " + name + "`", file->path)});
    return nullptr;
}

bool Resolver::resolve_named_type_ref(const FileInfo& from, const ast::Path& p,
                                      const Source& src, Loc loc, const RecordInfo*& rec,
                                      const EnumInfo*& enm) {
    rec = nullptr;
    enm = nullptr;
    if (p.segs.size() == 1) {
        const std::string priv_fq = from.package + "." + from.public_name + "#" + p.segs[0];
        const std::string priv_cpp = cpp_namespace(from.package) + "::" + from.public_name +
                                     "_priv::" + p.segs[0];
        if (const ast::TypeDef* priv = private_type(from, p.segs[0])) {
            rec = resolve_record(const_cast<FileInfo&>(from), *priv, priv_fq, priv_cpp);
            return rec != nullptr;
        }
        if (const ast::EnumDef* priv = private_enum(from, p.segs[0])) {
            enm = resolve_enum(const_cast<FileInfo&>(from), *priv, priv_fq, priv_cpp);
            return enm != nullptr;
        }
    }
    std::string pkg, name;
    if (!split_reference(from, p, pkg, name)) return false;

    FileInfo* file = load_file(pkg, name, src, loc);
    if (!file) return false;
    for (const ast::TypeDef& def : file->ast->types) {
        if (def.name != name) continue;
        rec = resolve_record(*file, def, pkg + "." + name, cpp_namespace(pkg) + "::" + name);
        return rec != nullptr;
    }
    for (const ast::EnumDef& def : file->ast->enums) {
        if (def.name != name) continue;
        enm = resolve_enum(*file, def, pkg + "." + name, cpp_namespace(pkg) + "::" + name);
        return enm != nullptr;
    }
    diag_.error("SE0304", src, loc, "`" + p.str() + "` names no type",
                "unresolved",
                {note("this file declares no public `type " + name + "` or `finite " + name +
                          "`",
                      file->path)});
    return false;
}

// ─── Building the resolved forms ─────────────────────────────────────────────

bool Resolver::resolve_type(const FileInfo& file, const ast::TypeRef& ref, Type& out) {
    out.loc = ref.loc;
    if (ref.is_buffer) {
        // §5.1a — storage is `buffer<N>`, a reader the view. Which one a site
        // must be is the caller's rule (SE0323/SE0324), since only it knows
        // whether the declaration is an output, an input or a var.
        out.is_record = false;
        out.buffer = true;
        out.capacity = ref.capacity;
        out.scalar = ref.capacity > 0 ? "se_rt::buffer<" + std::to_string(ref.capacity) + ">"
                                      : "se_rt::buffer_view";
        out.unit = Unit{};
        return true;
    }
    if (ref.is_string) {
        // §5.1b — the same split: storage is `string<N>`, a reader the view.
        out.is_record = false;
        out.text = true;
        out.capacity = ref.capacity;
        out.scalar = ref.capacity > 0 ? "se_rt::string<" + std::to_string(ref.capacity) + ">"
                                      : "std::string_view";
        out.unit = Unit{};
        return true;
    }
    if (ref.is_scalar) {
        out.is_record = false;
        out.scalar = ref.scalar.empty() ? "double" : ref.scalar;
        UnitEval eval(*file.src, diag_, unit_params_);
        if (!eval.eval(ref.unit.get(), out.unit)) return false;
        // §4.5 — radians are the only DECLARABLE angle unit. A literal suffix
        // may still be `(deg)`; it converts here and is gone. This is the one
        // place the restriction belongs, because a declared unit is what a body
        // reads through an accessor.
        if (out.unit.nonradian_angle) {
            // Point at the unit expression, not the declaration, so the caret
            // spans the offending symbol the way `SE0414` does.
            diag_.error("SE0415", *file.src, ref.unit ? ref.unit->loc : ref.loc,
                        "`(" + out.unit.str() + ")` may not be a declared unit",
                        "declare this in radians",
                        {note("units are erased in bodies (§4.4), so `sin(state.theta)` "
                              "on a degree-valued accessor is silently wrong, and no "
                              "dimensional system can catch it"),
                         help("declare the radian unit and convert at the literal — "
                              "`theta (rad): double = 90 (deg);`")});
            return false;
        }
        // §5.1 — `bool` needs no rule here any more: it declares zero unit
        // parameters, so the parser's arity check has already rejected any
        // attempt to give it one.
        return true;
    }
    out.is_record = true;
    // §5.2 — evaluate the arguments in the REFERRING scope, before resolving the
    // record. `Vec3(A*B)` inside a node with `units {A; B;}` yields parametric
    // arguments, which are bound again when that node is instantiated; the
    // record's own parameters are a different scope entirely.
    bool args_ok = true;
    {
        UnitEval eval(*file.src, diag_, unit_params_);
        for (const ast::UnitPtr& u : ref.unit_args) {
            Unit evaluated;
            // A failed argument does NOT return here. `UnitEval::eval` leaves
            // `evaluated` dimensionless on failure, so pushing it anyway keeps
            // the arity right and lets the record below resolve — and both
            // matter, because a reported error does not stop elaboration
            // (`--max-errors`), and a `Type` carrying `is_record` with a null
            // `record` reaches §5.2's per-field wire walk and crashes it. A
            // crash there replaces a good diagnostic with no diagnostic at all,
            // which is the same reason `unit_bind` tolerates a short binding.
            if (!eval.eval(u.get(), evaluated)) args_ok = false;
            out.unit_args.push_back(evaluated);
        }
    }
    const RecordInfo* rec = nullptr;
    const EnumInfo* enm = nullptr;
    // An unresolved name stays `is_record` with a null record, as it always did
    // before enums existed; the stages after this one already tolerate that.
    if (!resolve_named_type_ref(file, ref.record, *file.src, ref.loc, rec, enm)) return false;
    if (enm) {
        // §5.2a — an enum is a scalar with no dimension, so it takes `bool`'s
        // arity: none. A record's arity error is the nearest code in kind.
        out.is_record = false;
        out.enm = enm;
        out.scalar = enm->cpp_name;
        out.unit_args.clear();
        if (!ref.unit_args.empty()) {
            diag_.error("SE0313", *file.src, ref.unit_args_loc,
                        "`" + enm->fq + "` takes no unit argument, " +
                            std::to_string(ref.unit_args.size()) + " given",
                        std::to_string(ref.unit_args.size()) + " given",
                        {note("a finite type's values are names, and a name has no dimension "
                              "(§5.2a)"),
                         help("write `" + ref.record.str() + "` with no parentheses")});
            return false;
        }
        return true;
    }
    out.record = rec;

    const std::size_t want = out.record->unit_params.size();
    const std::size_t got = out.unit_args.size();
    if (want != got) {
        std::vector<Attachment> att;
        if (want == 0) {
            att.push_back(note("`" + out.record->fq + "` declares no `units` section, so "
                               "its field units are fixed at its declaration"));
        } else {
            std::string names;
            for (std::size_t i = 0; i < want; ++i) {
                if (i) names += ", ";
                names += "`" + out.record->unit_params[i] + "`";
            }
            att.push_back(note("`" + out.record->fq + "` declares " + std::to_string(want) +
                               (want == 1 ? " unit parameter: " : " unit parameters: ") +
                               names));
            att.push_back(help("write `" + ref.record.str() + "(" +
                               (want == 1 ? "unit" : "unit, ...") +
                               ")` — a record binds its units at every reference, since "
                               "it is never instantiated (§5.2)"));
        }
        diag_.error("SE0313", *file.src, got ? ref.unit_args_loc : ref.loc,
                    "`" + out.record->fq + "` takes " + std::to_string(want) +
                        " unit argument" + (want == 1 ? "" : "s") + ", " +
                        std::to_string(got) + " given",
                    std::to_string(got) + " given", std::move(att));
        return false;
    }
    return args_ok;
}

RecordInfo* Resolver::resolve_record(FileInfo& file, const ast::TypeDef& def,
                                     const std::string& fq, const std::string& cpp_name) {
    // A record is defined independently of any node and memoized across all of
    // them, so it must not see the unit parameters of whichever node happened
    // to reference it first. It resolves under its OWN parameters instead
    // (§5.2), which `unit_bind` substitutes at each reference.
    std::vector<std::string> saved;
    saved.swap(unit_params_);
    struct Restore {
        std::vector<std::string>& live;
        std::vector<std::string>& saved;
        ~Restore() { live.swap(saved); }
    } restore{unit_params_, saved};

    auto memo = record_by_def_.find(&def);
    if (memo != record_by_def_.end()) {
        RecordInfo* info = memo->second;
        if (info->resolving) {
            diag_.error("SE0310", *file.src, def.loc,
                        "cycle in record field types through `" + fq + "`",
                        "a record cannot contain itself",
                        {help("a record travels a wire as one value, so a cyclic "
                              "field graph has no finite layout (§5.2)")});
            info->resolving = false;
        }
        return info;
    }

    auto owned = std::make_unique<RecordInfo>();
    RecordInfo* info = owned.get();
    info->fq = fq;
    info->cpp_name = cpp_name;
    info->def = &def;
    info->file = &file;
    info->unit_params = resolve_unit_params(file, def.sec_units, def.unit_params);
    unit_params_ = info->unit_params;
    info->resolving = true;
    program_.records[fq] = std::move(owned);
    record_by_def_[&def] = info;

    cpp_name_ok(*file.src, def.name, def.loc, "type");
    for (const ast::FieldDecl& f : def.fields) {
        cpp_name_ok(*file.src, f.name, f.loc, "record field");
        Field field;
        field.name = f.name;
        field.loc = f.loc;
        if (buffer_refused(diag_, *file.src, f.type, "record field",
                           "a record lowers to a plain struct of numbers with a unit each, "
                           "and is listed field by field in the manifest (\xc2\xa7""5.2)") ||
            string_refused(diag_, *file.src, f.type, "record field",
                           "a record is a bundle of numbers that converts field by field "
                           "(\xc2\xa7""5.2)"))
            continue;
        resolve_type(file, f.type, field.type);
        info->fields.push_back(std::move(field));
    }
    info->resolving = false;
    info->resolved = true;
    program_.record_order.push_back(info);   // post-order: contained first
    return info;
}

// §5.2a. The parser has already numbered the enumerators, C's way, so what is
// left is the three things only a whole declaration can show.
EnumInfo* Resolver::resolve_enum(FileInfo& file, const ast::EnumDef& def, const std::string& fq,
                                 const std::string& cpp_name) {
    auto memo = enum_by_def_.find(&def);
    if (memo != enum_by_def_.end()) return memo->second;

    auto owned = std::make_unique<EnumInfo>();
    EnumInfo* info = owned.get();
    info->fq = fq;
    info->cpp_name = cpp_name;
    info->def = &def;
    info->file = &file;
    program_.enums[fq] = std::move(owned);
    program_.enum_order.push_back(info);
    enum_by_def_[&def] = info;

    cpp_name_ok(*file.src, def.name, def.loc, "finite type");
    for (const ast::Enumerator& e : def.enumerators)
        cpp_name_ok(*file.src, e.name, e.loc, "enumerator");
    if (def.enumerators.empty())
        diag_.error("SE0319", *file.src, def.loc, "finite type `" + def.name + "` has no enumerators",
                    "empty",
                    {note("a state or setting of this type could hold no value (§5.2a)")});
    for (std::size_t i = 0; i < def.enumerators.size(); ++i) {
        const ast::Enumerator& e = def.enumerators[i];
        bool bad = false;
        for (std::size_t j = 0; j < i && !bad; ++j) {
            const ast::Enumerator& prior = def.enumerators[j];
            if (prior.name == e.name) {
                diag_.error("SE0317", *file.src, e.loc,
                            "duplicate enumerator `" + e.name + "` in `" + def.name + "`",
                            "declared twice",
                            {note("first here", file.path + ":" + std::to_string(prior.loc.line))});
                bad = true;
            } else if (prior.value == e.value) {
                diag_.error("SE0318", *file.src, e.loc,
                            "`" + e.name + "` and `" + prior.name + "` share the value " +
                                std::to_string(e.value),
                            e.explicit_value ? "the same value" : "counted on to the same value",
                            {note("a recorded column is decoded by value (§13.5), so two "
                                  "names for one value would make it ambiguous"),
                             note("`" + prior.name + "` is here",
                                  file.path + ":" + std::to_string(prior.loc.line))});
                bad = true;
            }
        }
        if (!bad) info->values.push_back({e.name, e.value});
    }
    return info;
}

std::vector<std::string> Resolver::resolve_unit_params(
    const FileInfo& file, const ast::SectionMark& sec,
    const std::vector<ast::UnitParamDecl>& params) {
    std::vector<std::string> out;
    if (!sec.present) return out;

    for (const ast::UnitParamDecl& p : params) {
        // A parameter shadows Appendix A inside this node (§6.2a), so letting
        // one be called `m` would silently retype every length in the file.
        Unit clash;
        if (lookup_unit_symbol(p.name, clash)) {
            diag_.error("SE0416", *file.src, p.loc,
                        "unit parameter `" + p.name + "` is already a unit symbol",
                        "shadows Appendix A",
                        {note("a unit parameter shadows real units inside its node, so "
                              "`(" + p.name + ")` would stop meaning what it says")});
            continue;
        }
        bool dup = false;
        for (const std::string& seen : out) dup = dup || seen == p.name;
        if (dup) {
            diag_.error("SE0417", *file.src, p.loc,
                        "duplicate unit parameter `" + p.name + "`", "declared twice");
            continue;
        }
        out.push_back(p.name);
    }
    return out;
}

NodeInfo* Resolver::resolve_node(FileInfo& file, const ast::NodeDef& def,
                                 const std::string& fq, const std::string& cpp_name) {
    auto memo = node_by_def_.find(&def);
    if (memo != node_by_def_.end()) return memo->second;

    auto owned = std::make_unique<NodeInfo>();
    NodeInfo* info = owned.get();
    info->fq = fq;
    info->cpp_name = cpp_name;
    info->def = &def;
    info->file = &file;
    info->composite = def.is_composite();
    program_.nodes[fq] = std::move(owned);
    node_by_def_[&def] = info;
    cpp_name_ok(*file.src, def.name, def.loc, "node");

    // §6.2a — the unit parameters must be known before any declaration in this
    // node is resolved, since every port unit may reference them.
    info->unit_params = resolve_unit_params(file, def.sec_units, def.unit_params);
    unit_params_ = info->unit_params;
    struct ClearParams {
        std::vector<std::string>& v;
        ~ClearParams() { v.clear(); }
    } clear_params{unit_params_};

    // §6.1 — one node concept, kind inferred, never both.
    if (def.is_composite() && def.has_code()) {
        diag_.error("SE0320", *file.src, def.loc,
                    "node `" + def.name + "` has both code and a `structure` block",
                    "leaf or composite, never both",
                    {note("a composite just groups and aggregates: its state is the "
                          "union of its descendants' and it leaves no runtime trace "
                          "at all (§6.1, §15.2)"),
                     help("move the code into a child leaf node")});
    }
    // §6.15 — only a composite has a box to collapse.
    if (!def.is_composite() && def.diagram.collapse != ast::DiagramHints::Collapse::Unset)
        diag_.error("SE0321", *file.src, def.diagram.collapse_loc,
                    "`collapsed` on node `" + def.name + "`, which is not a composite",
                    "a leaf is drawn as one box already",
                    {note("`@diagram(collapsed)` starts a composite's box closed on the "
                          "topology page (§6.15)")});

    for (const ast::SettingDecl& s : def.settings) {
        NodeInfo::SettingInfo si;
        si.name = s.name;
        si.loc = s.loc;
        si.default_value = s.default_value.get();
        if (buffer_refused(diag_, *file.src, s.type, "setting",
                           "a setting's value is a \xc2\xa7""7 expression, and \xc2\xa7""7 is a "
                           "language of numbers with dimensions"))
            continue;
        resolve_type(file, s.type, si.type);
        // §5.1b — a string setting holds its text, so it is storage and says
        // how many bytes it can hold.
        if (s.type.is_string && s.type.capacity == 0)
            diag_.error("SE0323", *file.src, s.type.loc,
                        "string setting `" + s.name + "` declares no capacity",
                        "storage needs a size",
                        {note("a setting holds its own text, so it says how many bytes it "
                              "can (\xc2\xa7""5.1b)"),
                         help("write `" + s.name + ": string(64);` with the longest text it "
                              "must hold")});
        info->settings.push_back(std::move(si));
    }

    Unit seconds;
    lookup_unit_symbol("s", seconds);

    for (const ast::StateDecl& s : def.states) {
        NodeInfo::StateInfo st;
        st.name = s.name;
        st.kind = s.kind;
        st.initial = s.initial.get();
        st.extent = s.extent.get();
        st.extent_loc = s.extent_loc;
        st.loc = s.loc;
        if (buffer_refused(diag_, *file.src, s.type, "state",
                           "a state has an initial condition and an override path, both "
                           "numbers (\xc2\xa7""6.4); keep the bytes in a var") ||
            string_refused(diag_, *file.src, s.type, "state",
                           "text a node keeps from one step to the next lives in a var"))
            continue;
        const bool typed = resolve_type(file, s.type, st.type);
        // §5.2 — moved here from the parser once a named type could also be an
        // enum (§5.2a), which a state may be; only resolution knows which.
        if (typed && st.type.is_record) {
            diag_.error("SE0232", *file.src, s.type.loc, "a state may not be a record type", "",
                        {note("the solver ABI is a flat `double` vector (§5.2)")});
            continue;
        }
        // §6.4a — an array state is `double`, both kinds. That is what lets
        // the two share one flat-block lowering: a continuous array is a run of
        // slots in `x`, and a discrete one is a run in `dis_arr`, which exists
        // precisely because a run-time-sized member cannot live in `dis`
        // (§15.5). `int`/`bool` states remain available, unextended.
        //
        // §6.4c — a finite state is never an array: there is no finite array
        // block, and a state machine's state is one name. The same code covers
        // it, since the rule it breaks is the same one.
        if (st.extent && st.kind == ast::StateKind::Finite) {
            diag_.error("SE0433", *file.src, s.extent_loc,
                        "a `finite` state cannot be array-shaped", "an extent",
                        {note("a state machine's state is one value (§6.4c)"),
                         help("declare one `finite` state per machine")});
        } else if (st.extent && (st.type.is_record || st.type.scalar != "double")) {
            diag_.error("SE0433", *file.src, s.extent_loc,
                        "an array-shaped state must be `double`",
                        "declared `" + std::string(st.type.is_record ? "record"
                                                                    : st.type.scalar) +
                            "`",
                        {note("both blocks an extent can land in are flat `double` "
                              "arrays (§15.5)"),
                         help("drop the extent, or make the element type `double`")});
        }
        // §6.4 — the counterpart from the other side: a state machine's state
        // has finitely many values.
        if (st.kind == ast::StateKind::Finite && !st.type.is_record && !st.type.enm &&
            st.type.scalar != "int" && st.type.scalar != "bool") {
            diag_.error("SE0434", *file.src, s.loc,
                        "a `finite` state must be `bool`, `int` or a finite type",
                        "declared `" + st.type.scalar + "`",
                        {note("a finite state is the state of a state machine, which has "
                              "finitely many values (§6.4)"),
                         help("make it `discrete` if it is a sampled value, or "
                              "`continuous` if it is integrated")});
        }
        if (st.kind == ast::StateKind::Continuous &&
            (st.type.is_record || st.type.scalar != "double")) {
            diag_.error("SE0431", *file.src, s.loc,
                        "a `continuous` state must be `double`",
                        "declared `" + std::string(st.type.is_record ? "record"
                                                                     : st.type.scalar) +
                            "`",
                        {note("the solver's ABI is one flat `double` array (§15.5)"),
                         help("make it `discrete` if it is not integrated")});
        }
        // §4.3 — the derivative unit is derived, never declared.
        st.der_unit = unit_div(st.type.unit, seconds);
        info->states.push_back(std::move(st));
    }

    struct {
        const std::vector<ast::FieldDecl>* from;
        std::vector<Field>* to;
        const char* what;
    } const groups[] = {{&def.inputs, &info->inputs, "input"},
                        {&def.outputs, &info->outputs, "output"},
                        {&def.vars, &info->vars, "var"}};
    for (const auto& g : groups) {
        for (const ast::FieldDecl& f : *g.from) {
            Field field;
            field.name = f.name;
            field.loc = f.loc;
            field.extent = f.extent.get();
            field.extent_loc = f.extent_loc;
            resolve_type(file, f.type, field.type);
            // §5.1a — a capacity exactly where there is storage: a leaf's
            // output (the wire's own member, §15.3) and a var. Everything else
            // only reads, or passes through a composite that evaporates (§15.2).
            // §5.1b — a string follows the same rule, except that a string
            // INPUT is storage on the root and a reader everywhere else. Which
            // one it is depends on where the node is used, so elaboration
            // checks it (SE0324 / SE0326) once the root is known.
            if (f.type.is_string && g.to != &info->inputs) {
                const bool storage =
                    g.to == &info->vars || (g.to == &info->outputs && !def.is_composite());
                if (storage && f.type.capacity == 0) {
                    diag_.error("SE0323", *file.src, f.type.loc,
                                std::string("string ") + g.what + " `" + f.name +
                                    "` declares no capacity",
                                "storage needs a size",
                                {note("a leaf's output is the wire's storage and a var is the "
                                      "node's own, so each holds the text and says how many "
                                      "bytes it can (\xc2\xa7""5.1b)"),
                                 help("write `" + f.name + ": string(64);` with the longest "
                                      "text it must hold")});
                } else if (!storage && f.type.capacity > 0) {
                    diag_.error("SE0324", *file.src, f.type.capacity_loc,
                                "a capacity on a composite's output string",
                                "a reader holds no text",
                                {note("a composite's port is a pass-through, so it has no size "
                                      "of its own; it accepts any capacity (\xc2\xa7""5.1b)"),
                                 help("write `" + f.name + ": string;`")});
                }
            }
            if (f.type.is_buffer) {
                const bool storage =
                    g.to == &info->vars || (g.to == &info->outputs && !def.is_composite());
                const std::string kind = g.to == &info->vars ? "a var"
                                         : g.to == &info->inputs
                                             ? std::string("an input")
                                             : std::string("a composite's output");
                if (storage && f.type.capacity == 0) {
                    diag_.error("SE0323", *file.src, f.type.loc,
                                std::string("buffer ") + g.what + " `" + f.name +
                                    "` declares no capacity",
                                "storage needs a size",
                                {note(std::string("a leaf's output is the wire's storage and a "
                                                  "var is the node's own, so each holds the "
                                                  "bytes and says how many it can (\xc2\xa7""5.1a)")),
                                 help("write `" + f.name + ": buffer(1500);` with the largest "
                                      "payload it must hold")});
                } else if (!storage && f.type.capacity > 0) {
                    diag_.error("SE0324", *file.src, f.type.capacity_loc,
                                "a capacity on " + kind + " buffer", "a reader holds no bytes",
                                {note("an input reads the producer's storage, and a "
                                      "composite's port is a pass-through, so neither has a "
                                      "size of its own; it accepts any capacity (\xc2\xa7""5.1a)"),
                                 help("write `" + f.name + ": buffer;`")});
                }
            }
            // §6.5 — a var carries an extent on the same terms as a state,
            // and the same element rule with it. The parser has already refused
            // one on a port or a record field (SE0234), so only `vars` reaches
            // here with `extent` set.
            if (field.extent && (field.type.is_record || field.type.scalar != "double")) {
                diag_.error("SE0433", *file.src, f.extent_loc,
                            "an array-shaped var must be `double`",
                            "declared `" + std::string(field.type.is_record ? "record"
                                                       : field.type.buffer
                                                           ? buffer_label(field.type)
                                                           : field.type.scalar) +
                                "`",
                            {note("an array var holds the per-element coefficients an "
                                  "array state is filtered by (§6.5)"),
                             help("drop the extent, or make the element type `double`")});
            }
            g.to->push_back(std::move(field));
        }
    }

    for (const ast::Instance& inst : def.structure.instances) {
        const NodeInfo* child =
            resolve_node_ref(file, inst.definition, *file.src, inst.definition.loc);
        if (child) info->children[inst.name] = child;
        // §6.15 — as for a definition. Kind is syntactic (§6.1), so a child
        // still being resolved (SE0312) already knows it.
        if (child && child->def && !child->def->is_composite() &&
            inst.diagram.collapse != ast::DiagramHints::Collapse::Unset) {
            const bool c = inst.diagram.collapse == ast::DiagramHints::Collapse::Collapsed;
            diag_.error("SE0321", *file.src, inst.diagram.collapse_loc,
                        std::string("`") + (c ? "collapsed" : "expanded") + "` on instance `" +
                            inst.name + "`, whose node `" + child->fq + "` is not a composite",
                        "a leaf is drawn as one box already",
                        {note("`@diagram(" + std::string(c ? "collapsed" : "expanded") +
                              ")` sets whether a composite's box starts closed on the "
                              "topology page (§6.15)")});
        }
    }

    resolve_output_groups(*info);
    check_node(*info);
    return info;
}

// ─── Checks ──────────────────────────────────────────────────────────────────

// §8.3a — the output methods, and what each writes. It is also the one place a
// method defined twice is caught (SE0352, §6.12): `method()` takes the first
// it finds, so a second `derivative()` used to vanish without a word. An output
// group is a different method from the bare `output()`, keyed by what it names,
// so it is checked against the other groups instead.
void Resolver::resolve_output_groups(NodeInfo& info) {
    if (!info.def) return;
    const Source& src = *info.file->src;
    // A method as its author wrote its head: `output default`, or its name.
    auto head = [](const ast::Method& m) {
        return m.is_default ? std::string("output default") : std::string(m.name());
    };
    std::map<std::pair<ast::Method::Which, bool>, const ast::Method*> bare_of;
    std::map<std::string, const ast::Method*> claimed;   // output -> its group
    const std::size_t none = static_cast<std::size_t>(-1);
    std::size_t bare = none;                             // the bare `output()`'s index

    for (const ast::Method& m : info.def->methods) {
        if (!m.writes.empty()) {
            info.grouped = true;
            NodeInfo::OutputGroup g;
            g.method = &m;
            g.cpp = "output_" + m.writes.front();
            for (std::size_t i = 0; i < m.writes.size(); ++i) {
                const std::string& w = m.writes[i];
                const Loc loc = i < m.write_locs.size() ? m.write_locs[i] : m.loc;
                if (!info.output(w)) {
                    std::vector<Attachment> att;
                    att.push_back(note("an output group lists the outputs it writes, "
                                       "bare (§8.3a)"));
                    if (!info.outputs.empty()) {
                        std::string have = "declared outputs: ";
                        for (std::size_t k = 0; k < info.outputs.size(); ++k) {
                            if (k) have += ", ";
                            have += "`" + info.outputs[k].name + "`";
                        }
                        att.push_back(help(have));
                    }
                    diag_.error("SE0353", src, loc,
                                "`" + w + "` is not a declared output of `" +
                                    info.def->name + "`",
                                "not an output", std::move(att));
                    continue;
                }
                auto [it, fresh] = claimed.emplace(w, &m);
                if (!fresh) {
                    const bool same = it->second == &m;
                    diag_.error("SE0354", src, loc,
                                same ? "output `" + w + "` listed twice in one group"
                                     : "output `" + w + "` is written by two output groups",
                                same ? "listed twice" : "claimed again",
                                {note(same ? std::string("a group's list is a set of "
                                                         "outputs (§8.3a)")
                                           : "each output is written by exactly one "
                                             "method (§8.3a)",
                                      same ? std::string()
                                           : info.file->path + ":" +
                                                 std::to_string(it->second->loc.line))});
                    continue;
                }
                g.writes.push_back(w);
            }
            info.out_groups.push_back(std::move(g));
            continue;
        }
        // `output()` and `output default()` are distinct methods here, so a
        // leaf with both is told which one is wrong (SE0356, SE0357) rather
        // than that it defines one twice.
        auto [it, fresh] = bare_of.emplace(std::make_pair(m.which, m.is_default), &m);
        if (!fresh) {
            diag_.error("SE0352", src, m.loc,
                        "`" + head(m) + "()` is defined twice in `" + info.def->name + "`",
                        "second definition",
                        {note("a lifecycle method is defined at most once (§6.12)",
                              info.file->path + ":" + std::to_string(it->second->loc.line))});
            continue;
        }
        if (m.which == ast::Method::Which::Output) {
            // The default takes the slot if both appear: the bare one is an
            // error beside groups, and the default one is without them.
            if (bare != none && !m.is_default) continue;
            const NodeInfo::OutputGroup g{&m, {}, m.is_default ? "output_default" : "output"};
            if (bare != none) {
                info.out_groups[bare] = g;
            } else {
                bare = info.out_groups.size();
                info.out_groups.push_back(g);
            }
        }
    }

    // §8.3a — `default` marks the catch-all exactly when groups exist.
    auto params_of = [](const ast::Method& m) {
        std::string p;
        for (std::size_t i = 0; i < m.params.size(); ++i) p += (i ? ", " : "") + m.params[i];
        return p;
    };
    for (const auto& [key, m] : bare_of) {
        if (key.first != ast::Method::Which::Output) continue;
        if (info.grouped && !key.second)
            diag_.error("SE0356", src, m->loc, "a bare `output()` beside output groups",
                        "not marked as the default",
                        {note("beside groups, the method that writes the outputs no group "
                              "names says so (§8.3a)"),
                         help("write `output default(" + params_of(*m) + ") { ... }`")});
        if (!info.grouped && key.second)
            diag_.error("SE0357", src, m->loc,
                        "`output default()` in a node with no output groups",
                        "the default of nothing",
                        {note("`default` marks the method that writes what the groups of "
                              "a node leave; `" + info.def->name + "` has no groups, so its "
                              "one output method writes every output (§8.3a)"),
                         help("write `output(" + params_of(*m) + ") { ... }`")});
    }

    // The default method writes the rest, in declaration order.
    if (bare == none) return;
    NodeInfo::OutputGroup& rest = info.out_groups[bare];
    for (const Field& f : info.outputs)
        if (!claimed.count(f.name)) rest.writes.push_back(f.name);
    if (info.grouped && rest.writes.empty() && !info.outputs.empty())
        diag_.error("SE0355", src, rest.method->loc,
                    "`" + head(*rest.method) + "()` has nothing left to write",
                    "nothing to write",
                    {note("`output default()` writes the outputs no group names, and the "
                          "groups of `" + info.def->name + "` name all of them (§8.3a)"),
                     help("remove it, or move an output out of a group's list")});
}

void Resolver::check_node(const NodeInfo& info) {
    check_members(info);
    check_methods(info);
    check_structure(info);
}

bool Resolver::cpp_name_ok(const Source& src, const std::string& name, Loc loc,
                           const char* what) {
    if (!is_cpp_keyword(name)) return true;
    diag_.error("SE0332", src, loc, "`" + name + "` is a C++ keyword",
                std::string(what) + " named `" + name + "`",
                {note("the generated C++ spells this name as written, because the compiler "
                      "never parses or rewrites a body (I1, §6.11)"),
                 help("choose another name; `" + name + "_` or a longer word both work")});
    return false;
}

void Resolver::check_members(const NodeInfo& info) {
    const Source& src = *info.file->src;
    // §6.11 — one namespace for settings, inputs, outputs, vars, natives and
    // instance names. States sit in a separate namespace FROM OUTPUTS ONLY.
    std::map<std::string, Loc> seen;
    auto claim = [&](const std::string& name, Loc loc, const char* what) {
        // §6.11 — an instance name reaches C++ only through a generated
        // identifier, which steps around a keyword itself (I5); every other
        // member is spelled verbatim in bodies.
        if (std::string(what) != "instance" && !cpp_name_ok(src, name, loc, what)) return;
        if (is_reserved_member(name)) {
            diag_.error("SE0331", src, loc,
                        "member `" + name + "` shadows a generated accessor",
                        std::string(what) + " named `" + name + "`",
                        {note("the generated code puts an object called `" + name +
                              "` in scope of every body, because the compiler never "
                              "parses C++ and so cannot rename yours (I1, §15.1)")});
            return;
        }
        auto it = seen.find(name);
        if (it != seen.end()) {
            diag_.error("SE0330", src, loc,
                        "duplicate member name `" + name + "`",
                        std::string(what) + " named `" + name + "`",
                        {note("first declared here",
                              info.file->path + ":" + std::to_string(it->second.line))});
            return;
        }
        seen[name] = loc;
    };

    for (const auto& s : info.settings) claim(s.name, s.loc, "setting");
    for (const Field& f : info.inputs) claim(f.name, f.loc, "input");
    for (const Field& f : info.vars) claim(f.name, f.loc, "var");
    for (const ast::NativeDecl& n : info.def->natives) claim(n.name, n.loc, "native");
    for (const auto& inst : info.def->structure.instances)
        claim(inst.name, inst.loc, "instance");
    // Outputs and states share a name legitimately — `velocity` as both an
    // integrated state and a published output is the commonest node shape in
    // this domain — so each is checked against the shared set but not against
    // the other.
    std::map<std::string, Loc> outs;
    for (const Field& f : info.outputs) {
        claim(f.name, f.loc, "output");
        outs[f.name] = f.loc;
    }
    for (const auto& s : info.states) {
        auto it = outs.find(s.name);
        if (it != outs.end()) seen.erase(s.name);   // legal pairing
        claim(s.name, s.loc, "state");
        if (it != outs.end()) seen[s.name] = it->second;
    }
}

void Resolver::check_methods(const NodeInfo& info) {
    const Source& src = *info.file->src;
    const ast::NodeDef& def = *info.def;

    // The bare `output()`, not a group: groups are §8.3a's business.
    const ast::Method* out_m = nullptr;
    for (const NodeInfo::OutputGroup& g : info.out_groups)
        if (g.method->writes.empty()) out_m = g.method;
    const ast::Method* der_m = info.method(ast::Method::Which::Derivative);
    const ast::Method* next_m = info.method(ast::Method::Which::Next);

    // §6.12 — typo safety, per kind, in both directions.
    if (!info.composite) {
        if (!info.outputs.empty() && info.out_groups.empty())
            diag_.error("SE0340", src, def.loc,
                        "node `" + def.name + "` declares outputs but no `output()`",
                        "no `output()`",
                        {note("nothing else could compute them (§6.12)")});
        else if (info.grouped) {
            // §8.3a — groups and no bare `output()` to take the rest.
            std::string missing;
            std::size_t n = 0;
            for (const Field& f : info.outputs) {
                bool written = false;
                for (const NodeInfo::OutputGroup& g : info.out_groups)
                    written = written || g.writes_port(f.name);
                if (written) continue;
                missing += std::string(n++ ? ", " : "") + "`" + f.name + "`";
            }
            if (n)
                diag_.error("SE0340", src, def.loc,
                            "no output method of `" + def.name + "` computes " + missing,
                            n == 1 ? "an output nothing writes" : "outputs nothing writes",
                            {note("each output is written by exactly one method: the group "
                                  "that names it, or else `output default()` (§8.3a)"),
                             help("name " + std::string(n == 1 ? "it" : "them") +
                                  " in a group, or add an `output default(...)` to write "
                                  "the rest")});
        }
        if (info.has_continuous() && !der_m)
            diag_.error("SE0341", src, def.loc,
                        "node `" + def.name +
                            "` has a `continuous` state but no `derivative()`",
                        "no `derivative()`",
                        {note("a continuous state is written through `der.` in "
                              "`derivative()` (§6.4)")});
        // §6.12 — a continuous state has `derivative()` to move it, so a jump is
        // optional. The other two kinds have nothing else that could ever change
        // them. `next()` itself is legal anywhere: it is also the per-tick hook.
        if ((info.has_discrete() || info.has_finite()) && !next_m)
            diag_.error("SE0342", src, def.loc,
                        "node `" + def.name + "` has a `" +
                            (info.has_discrete() ? "discrete" : "finite") +
                            "` state but no `next()`",
                        "no `next()`",
                        {note("a discrete or finite state changes only through `next.` "
                              "in `next()` (§6.4)")});
    }
    if (der_m && !info.has_continuous())
        diag_.error("SE0343", src, der_m->loc,
                    "`derivative()` in a node with no `continuous` states",
                    "nothing to write",
                    {note("`derivative()` may write only `der.`, and `Der` is empty here")});
    // A group in such a node is SE0353 on its first name instead.
    if (out_m && info.outputs.empty())
        diag_.error("SE0344", src, out_m->loc,
                    "`output()` in a node with no outputs", "nothing to write",
                    {note("`output()` may write only `out.`, and `Out` is empty here")});

    // §8.3 — a method's parameter list is exactly the set of inputs it reads.
    // `init()` takes none (SE0241) and `final(ctx)`'s one parameter is the run
    // context, not an input (§10.3), so neither is checked here.
    for (const ast::Method& m : def.methods) {
        if (m.which == ast::Method::Which::Init || m.which == ast::Method::Which::Final)
            continue;
        std::set<std::string> seen;
        for (std::size_t i = 0; i < m.params.size(); ++i) {
            const std::string& p = m.params[i];
            const Loc loc = i < m.param_locs.size() ? m.param_locs[i] : m.loc;
            if (!seen.insert(p).second) {
                diag_.error("SE0351", src, loc,
                            "duplicate parameter `" + p + "` on `" +
                                std::string(m.name()) + "()`",
                            "listed twice");
                continue;
            }
            if (!info.input(p)) {
                std::vector<Attachment> att;
                att.push_back(note("the list names inputs, bare — it is the set of "
                                   "inputs this method reads (§8.3)"));
                if (!info.inputs.empty()) {
                    std::string have = "declared inputs: ";
                    for (std::size_t k = 0; k < info.inputs.size(); ++k) {
                        if (k) have += ", ";
                        have += "`" + info.inputs[k].name + "`";
                    }
                    att.push_back(help(have));
                }
                diag_.error("SE0350", src, loc,
                            "`" + p + "` is not a declared input of `" + def.name + "`",
                            "not an input", std::move(att));
            }
        }
    }
}

void Resolver::check_structure(const NodeInfo& info) {
    if (!info.composite) return;
    const Source& src = *info.file->src;
    for (const ast::Wire& w : info.def->structure.wires) {
        // `as_source` is needed for the bare case only, but it is the same
        // polarity rule `collect_wires` applies: seen from the inside, `self`
        // is inverted, so `self` as a source offers this node's INPUTS.
        auto check = [&](const ast::Endpoint& e, bool as_source) {
            // §6.9.2 — a literal source. There is nothing here for stage 3 to
            // resolve: it names no instance and no port, and its unit is a
            // stage-4 question. Unlike `param` (SE0315 below) its shape needed
            // no rule here either, because a literal is recognisable without
            // resolving anything and the parser rejected a literal destination
            // outright (`SE0215`).
            if (e.is_literal) return;

            if (!e.is_self && e.segs.empty()) return;   // the parser cannot produce this

            // §6.9.2 — a setting of this composite as a wire SOURCE. `param` can
            // never name a child instance (`SE0331`), so the head is
            // unambiguous, and the shape rules are settled here; which setting
            // it names, and whether that setting exists, is stage 4.
            if (!e.is_self && e.segs[0] == "param") {
                if (!as_source) {
                    diag_.error("SE0315", src, e.loc, "a wire may not drive a setting",
                                "`" + e.str() + "` is a destination",
                                {note("a setting is configuration, not signal: it moves "
                                      "at configuration and nowhere else (§6.2b)"),
                                 help("to compute a value, wire it to an input instead")});
                    return;
                }
                if (e.segs.size() == 1)
                    diag_.error("SE0315", src, e.loc, "`param` names no setting",
                                "needs a setting name",
                                {note("there is no sole-setting rule: a bare endpoint "
                                      "defaults only over PORTS (§6.9.2)"),
                                 help("name the setting, as in `param.gain`")});
                // A dotted tail addresses into a record setting (§6.2c), which
                // is legal; the SE0311 field-level rule below is about ports.
                return;
            }

            // §6.9.2 — a bare endpoint names no port, and takes the sole port
            // on the side the arrow needs. This is where the arity is known:
            // the definition is resolved and its children are bound (above),
            // and this runs once per definition rather than once per
            // instantiation, so a 4x-instantiated composite reports once.
            if (e.is_self ? e.segs.empty() : e.segs.size() == 1) {
                const NodeInfo* target = &info;
                if (!e.is_self) {
                    auto it = info.children.find(e.segs[0]);
                    // An unresolved instance is `SE0304` at stage 4; saying
                    // nothing here leaves that one error rather than two.
                    if (it == info.children.end() || !it->second) return;
                    target = it->second;
                }
                // A node reached recursively is memoised before its members
                // are resolved, so its ports are momentarily empty. That is
                // `SE0312`, and it should not also draw an arity error.
                if (target->inputs.empty() && target->outputs.empty()) return;

                const bool want_out = e.is_self ? !as_source : as_source;
                const std::vector<Field>& ports = want_out ? target->outputs : target->inputs;
                if (ports.size() == 1) return;

                const char* side = want_out ? "output" : "input";
                std::string msg = "`" + e.str() + "` has ";
                if (ports.empty())
                    msg += std::string("no ") + side + "s, so it cannot be a wire " +
                           (as_source ? "source" : "destination");
                else
                    msg += std::to_string(ports.size()) + " " + side +
                           "s, so a bare endpoint cannot pick one";

                std::vector<Attachment> att;
                if (!ports.empty()) {
                    std::string have = "it declares ";
                    for (std::size_t k = 0; k < ports.size(); ++k) {
                        if (k) have += ", ";
                        have += "`" + ports[k].name + "`";
                    }
                    att.push_back(help(have));
                }
                att.push_back(note("a bare endpoint names the sole port on the side the "
                                   "arrow needs (§6.9.2)"));
                if (e.is_self)
                    att.push_back(note("seen from the inside the boundary's polarity is "
                                       "inverted: bare `self` as a " +
                                       std::string(as_source ? "source" : "destination") +
                                       " means this node's sole " + side + " (§6.9.2)"));
                diag_.error("SE0314", src, e.loc, msg,
                            ports.empty() ? "nothing to connect" : "needs a port name",
                            std::move(att));
                return;
            }

            // §5.3 — the grammar admits a field-level endpoint so the eventual
            // decision is not a grammar change; the semantics reject it today.
            const std::size_t after_instance = e.is_self ? e.segs.size() : e.segs.size() - 1;
            if (after_instance > 1)
                diag_.error("SE0311", src, e.loc,
                            "field-level wire endpoints are not supported",
                            "`" + e.str() + "`",
                            {note("a wire carries the whole record (§5.3)"),
                             help("wire the record and read the field in the body")});
        };
        check(w.source, /*as_source=*/true);
        for (const ast::Endpoint& d : w.dests) check(d, /*as_source=*/false);
    }
}

}  // namespace se
