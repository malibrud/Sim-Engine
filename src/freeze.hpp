#pragma once
// ─────────────────────────────────────────────────────────────────────────────
//  Roots files (§2.1) and frozen projects (§2.1a).
//
//  `se.roots` lists where a project's packages are. Freezing copies every
//  listed folder that is outside the project, and the standard library, into
//  `frozen/`, and writes `se.frozen` beside `se.roots`: while that file exists
//  it is read instead, and the installed standard library is not a root.
//
//  The compiler driver and the composer both use this, so what one freezes the
//  other builds. File names and messages are UTF-8 throughout.
// ─────────────────────────────────────────────────────────────────────────────

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace se {

// One of the two files, read. Nothing is reported from here: each caller has
// its own way to say what is wrong with a line.
struct RootsFile {
    enum class Wrong { Unreadable, Override, NoFolder, NotUnderstood };
    struct Entry {
        std::filesystem::path dir;   // absolute if `file` is
        bool copy = false;           // a frozen copy, not a folder of the project
    };
    struct Error {
        Wrong what;
        int line = 0;
        std::string text;            // the line, without its comment
    };
    std::filesystem::path file;      // empty: there is none
    bool frozen = false;             // it is an `se.frozen`
    std::string version;             // of the `sec` that froze it
    std::vector<Entry> roots;
    std::vector<Error> errors;
};

RootsFile read_roots(const std::filesystem::path& file);

// The one that counts for a file in `start`: the nearest at or above it, and
// `se.frozen` before an `se.roots` in the same directory. Empty: none.
std::filesystem::path find_roots(const std::filesystem::path& start);

// What a warning says about a project frozen by another version, or "".
std::string version_warning(const RootsFile& roots);

struct FreezeResult {
    bool ok = false;
    std::string error;                  // why nothing was done
    std::vector<std::string> changed;   // copies changed by hand, which is why, unless forced
    std::vector<std::string> copied;    // "frozen/x from <folder>"
    std::vector<std::string> skipped;   // folders of a library that were left out
    std::filesystem::path project;
    std::size_t files = 0;
    std::uintmax_t bytes = 0;
};

// Freezes the project that `start` is in, or freezes it again. With no roots
// file at or above `start`, `top` is the project and its only root. `force`
// replaces copies that were changed by hand.
FreezeResult freeze(const std::filesystem::path& start, const std::filesystem::path& top,
                    const std::filesystem::path& stdlib, bool force);

// Back to the live folders: removes `se.frozen` and the copies.
FreezeResult unfreeze(const std::filesystem::path& start, bool force);

}  // namespace se
