// ─────────────────────────────────────────────────────────────────────────────
//  Stage 6 — emission.  SPECIFICATION.md §11, §12.4, §15.
//
//  Writes, into one output directory, which it creates if it is not there:
//
//      <stem>.hpp             the public interface: class Sim, with the root
//                             node's settings, inputs and outputs, and the
//                             configure / start / step / finish calls
//      <stem>.cpp             everything behind it that the model shapes: the
//                             node classes, Sim::Impl and the schedule
//      se_runtime.hpp         the engine runtime, the same in every model,
//                             which <stem>.cpp #includes
//      main.cpp               an example host, using <stem>.hpp alone
//      se_sim.h, <stem>_c.cpp the C interface (§14.2)
//      se_serve.hpp, se_pipe.hpp   main.cpp's web monitor and pipe
//      modelDescription.xml, <stem>_fmi.cpp, se_fmi.hpp
//                             what an FMU adds to the C interface (§14.5)
//      <stem>.units.txt       the unit manifest — load-bearing, not docs (§15.6)
//      <stem>.topology.html   the signal-flow graph, interactive: laid out in
//                             the browser, with each node's settings, states
//                             and wiring a click away
//      <stem>.topology.md     the same graph as a Mermaid diagram in a
//                             markdown fence
//      build.ps1 / build.sh   the reference build (§12.4): run, exe, lib,
//                             dynamic, fmu, test, clean, all; into build/<config>/
//
//  <stem> is the sim's name unless `--stem` says otherwise. The header holds
//  the interface and nothing else, so a host that includes it — or links the
//  library built from <stem>.cpp — depends on no layout it cannot see.
//
//  The emitter owns every generated identifier (I5) and every line of the
//  class shape; the only text it does not own is the verbatim regions of §11,
//  which are copied through byte for byte with `#line` on both sides.
// ─────────────────────────────────────────────────────────────────────────────
#ifndef SE_EMIT_HPP
#define SE_EMIT_HPP

#include <string>

#include "diag.hpp"
#include "model.hpp"

namespace se {

struct EmitOptions {
    std::string out_dir = ".";
    // Empty means the sim's name: `Drivetrain.hpp`, `Drivetrain.cpp`,
    // `Drivetrain.units.txt`, and the products built from them.
    std::string stem;
    bool write_main = true;
    // `sec --test`: the program in this file #includes <stem>.cpp itself, so
    // the build scripts compile it alone and no main.cpp is written.
    std::string unity_main;
    bool write_build = true;
    // The topology formats (`--topology=html,mermaid`): the interactive page,
    // and the Mermaid diagram in a markdown fence. Both by default.
    bool topology_html = true;
    bool topology_mermaid = true;
    bool quiet = false;
};

bool emit(Diagnostics& diag, const Model& m, const EmitOptions& opt);

// The fixed engine runtime, embedded in the compiler, with its version tag
// filled in (see runtime_src.cpp).
const std::string& se_runtime_hpp();

// §14.3 — the web monitor, the same header for every model, which main.cpp
// includes (see serve_src.cpp).
const std::string& se_serve_hpp();

// §14.4 — the pipe host, the same header for every model, which main.cpp
// includes (see pipe_src.cpp).
const std::string& se_pipe_hpp();

// §5.1b — the bounded string type, guarded, which the public header carries
// as well as the runtime (see runtime_src.cpp).
const char* se_string_type();

// The interactive topology page, with the model pasted in (see
// topology_page.cpp). `json` is the topology; `base_json` is a JSON string
// naming the directory relative source paths are relative to.
std::string topology_page(const std::string& name, const std::string& json,
                          const std::string& base_json);

}  // namespace se

#endif  // SE_EMIT_HPP
