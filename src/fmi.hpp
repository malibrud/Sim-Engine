// ─────────────────────────────────────────────────────────────────────────────
//  A model as an FMU has it — SPECIFICATION.md §14.5. The emitter fills in the
//  variables; fmi_src.cpp writes them down, once for the host and once for C++.
// ─────────────────────────────────────────────────────────────────────────────
#ifndef SE_FMI_MODEL_HPP
#define SE_FMI_MODEL_HPP

#include <string>
#include <vector>

#include "model.hpp"
#include "units.hpp"

namespace se {

struct FmiVar {
    enum class Type { Real, Integer, Boolean, String };
    enum class Kind { Parameter, Constant, Input, Output, Channel };
    std::string name;                  // unique among them all
    std::string path;                  // what the C interface calls it
    std::string description;
    Type type = Type::Real;
    Kind kind = Kind::Channel;
    int port = -1;                     // an input's or an output's number (§14.2)
    bool linked = false;               // a setting that follows another (§13.3)
    bool has_unit = false;
    Unit unit;
    const EnumInfo* enm = nullptr;     // `type` is then Integer
    double start = 0.0;
    std::string text;                  // a string's start
    std::vector<std::size_t> reached_by;   // an output: the inputs with no state in between
};
struct FmiModel {
    std::string name;
    std::string identifier;            // what its library is called
    std::string description;
    double step = 0.0, duration = 0.0;
    std::vector<FmiVar> vars;
};

const std::string& se_fmi_hpp();
// One for each model that is not the same, and the same wherever it was generated.
std::string fmi_guid(const std::string& of);
std::string fmi_description(const FmiModel& m, const std::string& guid);
std::string fmi_source(const FmiModel& m, const std::string& stem, const std::string& guid);

}  // namespace se

#endif  // SE_FMI_MODEL_HPP
