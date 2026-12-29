#include "freeze.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>
#include <system_error>

#include "version.hpp"

namespace se {
namespace {

namespace fs = std::filesystem;

const char* const kRoots = "se.roots";
const char* const kFrozen = "se.frozen";
const char* const kCopies = "frozen";
const char* const kList = "files.txt";   // in kCopies: each file and its hash

std::string text(const fs::path& p) { return p.generic_u8string(); }

std::string trimmed(const std::string& s) {
    const std::size_t b = s.find_first_not_of(" \t\r");
    return b == std::string::npos ? "" : s.substr(b, s.find_last_not_of(" \t\r") - b + 1);
}

// True for `dir` itself and for everything below it. Both canonical.
bool within(const fs::path& p, const fs::path& dir) {
    const fs::path rel = p.lexically_relative(dir);
    return !rel.empty() && *rel.begin() != "..";
}

bool has_model(const fs::path& dir) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".se") return true;
    return false;
}

// The files of a library, relative to it. Left out: what begins with a dot, as
// a version control system's own files do; a roots file, whose lines would lead
// elsewhere from a copy, and the copies one stands for; and a `build` or `out`
// with no model in it. Only the last kind, and links to folders, are worth
// telling about: a package may name a file in there for its C++.
bool walk(const fs::path& dir, std::vector<std::string>& files, std::vector<std::string>& skipped,
          std::string& error) {
    std::error_code ec;
    fs::recursive_directory_iterator it(dir, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        const fs::path& p = it->path();
        const std::string name = p.filename().u8string();
        const std::string rel = text(p.lexically_relative(dir));
        std::error_code is;
        if (it->is_directory(is)) {
            bool out = name[0] == '.' || (name == kCopies && fs::exists(p.parent_path() / kFrozen, is));
            const bool linked = it->is_symlink(is);
            if (!out && (linked || ((name == "build" || name == "out") && !has_model(p)))) {
                skipped.push_back(rel);
                out = true;
            }
            if (out) it.disable_recursion_pending();
            continue;
        }
        if (name[0] == '.' || name == kRoots || name == kFrozen) continue;
        if (it->is_regular_file(is)) files.push_back(rel);
    }
    if (ec) {
        error = "cannot read all of " + text(dir) + ": " + ec.message();
        return false;
    }
    std::sort(files.begin(), files.end());
    return true;
}

// FNV-1a over all but the carriage returns, so a checkout that changes the
// line endings of a copy has not changed the copy.
bool hash_file(const fs::path& p, std::string& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::uint64_t h = 14695981039346656037ull;
    char buf[65536];
    while (in.read(buf, sizeof buf), in.gcount() > 0)
        for (std::streamsize i = 0; i < in.gcount(); ++i)
            if (buf[i] != '\r') h = (h ^ static_cast<unsigned char>(buf[i])) * 1099511628211ull;
    if (in.bad()) return false;
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(h));
    out = hex;
    return true;
}

// How the copies differ from what was frozen, in words, one file each.
std::vector<std::string> changes(const fs::path& copies) {
    std::vector<std::string> out;
    std::map<std::string, std::string> was;
    std::ifstream in(copies / kList);
    if (!in) return {std::string(kCopies) + "/" + kList + " is gone, so changes can't be told"};
    for (std::string line; std::getline(in, line);)
        if (line = trimmed(line); line.size() > 17 && line[0] != '#') was[line.substr(17)] = line.substr(0, 16);
    std::vector<std::string> files, skipped;
    std::string error;
    if (!walk(copies, files, skipped, error)) return {error};
    for (const std::string& f : files) {
        if (f == kList) continue;
        const auto it = was.find(f);
        std::string h;
        if (it == was.end()) out.push_back(f + " was added");
        else if (!hash_file(copies / fs::u8path(f), h) || h != it->second) out.push_back(f + " was changed");
        if (it != was.end()) was.erase(it);
    }
    for (const auto& gone : was) out.push_back(gone.first + " is gone");
    return out;
}

bool write_text(const fs::path& p, const std::string& s) {
    std::ofstream o(p, std::ios::binary);
    o << s;
    o.close();
    return !o.fail();
}

}  // namespace

fs::path find_roots(const fs::path& start) {
    std::error_code ec;
    fs::path dir = fs::absolute(start, ec).lexically_normal();
    if (ec) return {};
    for (;;) {
        for (const char* name : {kFrozen, kRoots})
            if (fs::is_regular_file(dir / name, ec)) return dir / name;
        const fs::path up = dir.parent_path();
        if (up.empty() || up == dir) return {};
        dir = up;
    }
}

RootsFile read_roots(const fs::path& file) {
    RootsFile out;
    out.file = file;
    out.frozen = file.filename() == kFrozen;
    std::ifstream in(file);
    if (!in) {
        out.errors.push_back({RootsFile::Wrong::Unreadable, 0, ""});
        return out;
    }
    std::string line;
    for (int n = 1; std::getline(in, line); ++n) {
        line = trimmed(line.substr(0, line.find('#')));
        if (line.empty()) continue;
        std::string dir = line;
        bool copy = false;
        if (out.frozen) {
            const std::size_t gap = line.find(' ');
            const std::string word = line.substr(0, gap);
            dir = gap == std::string::npos ? "" : trimmed(line.substr(gap));
            copy = word == "copy";
            if (word == "sec" && !dir.empty()) {
                out.version = dir;
                continue;
            }
            if (dir.empty() || (word != "root" && !copy)) {
                out.errors.push_back({RootsFile::Wrong::NotUnderstood, n, line});
                continue;
            }
        } else if (line.rfind("override ", 0) == 0) {
            out.errors.push_back({RootsFile::Wrong::Override, n, line});
            continue;
        }
        const fs::path at = (file.parent_path() / fs::u8path(dir)).lexically_normal();
        std::error_code ec;
        if (fs::is_directory(at, ec)) out.roots.push_back({at, copy});
        else out.errors.push_back({RootsFile::Wrong::NoFolder, n, dir});
    }
    return out;
}

std::string version_warning(const RootsFile& roots) {
    if (!roots.frozen || roots.version == kVersion) return "";
    return "this project was frozen with sec " + (roots.version.empty() ? "of an unknown version" : roots.version) +
           ", and this is sec " + kVersion + ", which may build it differently";
}

FreezeResult freeze(const fs::path& start, const fs::path& top, const fs::path& stdlib, bool force) {
    FreezeResult r;
    std::error_code ec;
    auto fail = [&](const std::string& why) {
        r.error = why;
        return r;
    };

    // The project, and what it lists: its `se.roots`, frozen or not.
    const fs::path found = find_roots(start);
    r.project = fs::canonical(found.empty() ? top : found.parent_path(), ec);
    if (ec) return fail("there is no folder " + text(top));
    if (found.empty() && !within(fs::weakly_canonical(start, ec), r.project))
        return fail(text(start) + " is not in " + text(r.project) +
                    ". Start from the project's top folder, or put an se.roots there");
    std::vector<fs::path> roots;
    if (fs::is_regular_file(r.project / kRoots, ec)) {
        const RootsFile list = read_roots(r.project / kRoots);
        if (!list.errors.empty()) {
            const RootsFile::Error& e = list.errors.front();
            return fail(e.what == RootsFile::Wrong::NoFolder ? "se.roots lists `" + e.text + "`, which is not there"
                        : e.what == RootsFile::Wrong::Override ? "`override` in se.roots is not implemented yet"
                                                               : "se.roots cannot be read");
        }
        for (const RootsFile::Entry& e : list.roots) roots.push_back(e.dir);
    }
    if (roots.empty()) roots.push_back(r.project);
    if (stdlib.empty() || !fs::is_directory(stdlib / "se", ec)) return fail("the standard library was not found");
    roots.push_back(stdlib);

    const fs::path copies = r.project / kCopies, fresh = r.project / "frozen.new", old = r.project / "frozen.old";
    struct Copy {
        fs::path from;
        std::string name;
    };
    std::vector<Copy> todo;
    std::vector<fs::path> seen;
    std::vector<std::string> lines;
    for (const fs::path& root : roots) {
        const fs::path dir = fs::canonical(root, ec);
        if (ec) return fail("cannot read " + text(root));
        if (std::find(seen.begin(), seen.end(), dir) != seen.end()) continue;
        seen.push_back(dir);
        if (within(dir, copies)) return fail("se.roots lists a folder in frozen/. List the live one instead");
        if (within(dir, r.project)) {
            lines.push_back("root " + text(dir.lexically_relative(r.project)));
            continue;
        }
        if (within(r.project, dir))
            return fail("this project is inside " + text(dir) + ", which it lists as a library. Freeze from there, or move it out");
        std::string base = root == stdlib ? "stdlib" : dir.filename().u8string();
        if (base.empty() || base[0] == '.' || base.find('#') != std::string::npos) base = "library";
        std::string name = base;
        for (int n = 2; name == kList || std::any_of(todo.begin(), todo.end(), [&](const Copy& c) {
                 // Compared without case, which not every file system tells apart.
                 return c.name.size() == name.size() &&
                        std::equal(name.begin(), name.end(), c.name.begin(), [](unsigned char a, unsigned char b) {
                            return std::tolower(a) == std::tolower(b);
                        });
             }); ++n)
            name = base + "-" + std::to_string(n);
        todo.push_back({dir, name});
        lines.push_back("copy " + std::string(kCopies) + "/" + name);
    }

    // What is there already: copies of an earlier freeze, or something else.
    const bool again = fs::exists(copies, ec);
    if (again) {
        if (!fs::exists(r.project / kFrozen, ec) && !fs::exists(copies / kList, ec))
            return fail("there is a folder `frozen` here that Freeze did not make. Rename it first");
        r.changed = changes(copies);
        if (!r.changed.empty() && !force) return fail("frozen copies were changed by hand");
    }
    for (const fs::path& left : {fresh, old})
        if (fs::exists(left, ec))
            return fail(text(left) + " is left over from a freeze that was interrupted. Look at it, then delete it");

    // All of it beside the old copies first, so that a failure changes nothing.
    auto give_up = [&](const std::string& why) {
        std::error_code gone;
        fs::remove_all(fresh, gone);
        return fail(why);
    };
    if (!fs::create_directory(fresh, ec)) return fail("cannot write in " + text(r.project));
    std::string list = "# What Freeze copied, to tell when a copy is changed by hand.\n";
    for (const Copy& c : todo) {
        std::vector<std::string> files, skipped;
        std::string error;
        if (!walk(c.from, files, skipped, error)) return give_up(error);
        for (const std::string& s : skipped) r.skipped.push_back(text(c.from) + "/" + s);
        fs::create_directories(fresh / fs::u8path(c.name), ec);
        for (const std::string& f : files) {
            const fs::path to = fresh / fs::u8path(c.name) / fs::u8path(f);
            fs::create_directories(to.parent_path(), ec);
            std::string h;
            if (!fs::copy_file(c.from / fs::u8path(f), to, ec) || !hash_file(to, h))
                return give_up("cannot copy " + text(c.from) + "/" + f + (ec ? ": " + ec.message() : ""));
            list += h + " " + c.name + "/" + f + "\n";
            r.bytes += fs::file_size(to, ec);
            ++r.files;
        }
        r.copied.push_back(std::string(kCopies) + "/" + c.name + " from " + text(c.from));
    }
    std::string says =
        "# Written by Freeze. While this file is here, the project is built from the copies in\n"
        "# frozen/, not from the folders in se.roots or the installed standard library.\n"
        "# `sec --freeze` copies them again, `sec --unfreeze` goes back to the live ones.\n"
        "sec " + std::string(kVersion) + "\n";
    for (const std::string& l : lines) says += l + "\n";
    const fs::path said = fresh / kFrozen;   // moved out last: from then on it counts
    if (!write_text(fresh / kList, list) || !write_text(said, says)) return give_up("cannot write in " + text(fresh));

    if (again) {
        fs::rename(copies, old, ec);
        if (ec) return give_up("cannot replace " + text(copies) + ": " + ec.message());
    }
    auto put_back = [&](const std::string& why) {
        std::error_code e;
        fs::remove_all(copies, e);
        if (again) fs::rename(old, copies, e);
        return give_up(why);
    };
    fs::rename(fresh, copies, ec);
    if (ec) return put_back("cannot make " + text(copies) + ": " + ec.message());
    fs::rename(copies / kFrozen, r.project / kFrozen, ec);
    if (ec) return put_back("cannot write " + text(r.project / kFrozen) + ": " + ec.message());
    if (again) fs::remove_all(old, ec);
    r.ok = true;
    return r;
}

FreezeResult unfreeze(const fs::path& start, bool force) {
    FreezeResult r;
    std::error_code ec;
    const fs::path file = find_roots(start);
    if (file.filename() != kFrozen) {
        r.error = "this project is not frozen";
        return r;
    }
    r.project = file.parent_path();
    const fs::path copies = r.project / kCopies;
    if (fs::exists(copies, ec)) {
        r.changed = changes(copies);
        if (!r.changed.empty() && !force) {
            r.error = "frozen copies were changed by hand";
            return r;
        }
    }
    if (!fs::remove(file, ec)) {
        r.error = "cannot remove " + text(file) + (ec ? ": " + ec.message() : "");
        return r;
    }
    fs::remove_all(copies, ec);
    if (ec) r.skipped.push_back(text(copies));   // it no longer counts, but some of it is still there
    r.ok = true;
    return r;
}

}  // namespace se
