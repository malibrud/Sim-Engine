// ─────────────────────────────────────────────────────────────────────────────
//  The pipe host, embedded so that `sec` is self-contained (section 14.4).
//
//  Like the web monitor (serve_src.cpp) it is NEVER generated: `sec --emit`
//  writes the same se_pipe.hpp beside every main.cpp, which hands it the run
//  when the program is given --pipe. Editing the text here changes every
//  future emission. Keep each raw-string piece below 16 KB, about the most
//  that MSVC takes: split with `)SEPIPE" R"SEPIPE(`.
// ─────────────────────────────────────────────────────────────────────────────
#include "emit.hpp"

#include <string>

namespace se {

namespace {

const char kPipeHpp[] =
    R"SEPIPE(// ─────────────────────────────────────────────────────────────────────────────
//  se_pipe.hpp — THE PIPE HOST — fixed, hand-written, NEVER generated
//
//  The same text for every model, written by `sec --emit` beside main.cpp,
//  which includes it (section 14.4). It is a host of the public `Sim` and
//  nothing else, as main.cpp is.
//
//      model.exe --pipe ...    another program runs the model: it writes
//                              commands to its standard input, one JSON object
//                              a line, and reads answers from its standard
//                              output the same way
//
//  The other program keeps time. The model moves only while a `step` is being
//  carried out, and every command is answered by exactly one `reply`. What
//  comes before that reply, samples and log lines, belongs to the command.
//
//  Standard output carries the protocol and nothing else: whatever the model
//  itself prints there goes to standard error instead.
// ─────────────────────────────────────────────────────────────────────────────
#ifndef SE_PIPE_HPP
#define SE_PIPE_HPP

#include "se_serve.hpp"   // its JSON, and its channel patterns

#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(_WIN32)
#  include <fcntl.h>
#  include <io.h>
#  include <share.h>
#else
#  include <fcntl.h>
#  include <unistd.h>
#  include <cerrno>
#endif

namespace se_pipe {

// Raised when a program written for the older one would go wrong. A new
// command, or a new field in an answer, does not raise it.
constexpr int protocol = 1;

using se_serve::detail::Json;
using se_serve::detail::put_key;
using se_serve::detail::put_string;

// The shortest text that reads back as the same double. JSON has no spelling
// for the values that are not finite, so those are strings.
inline void put_value(std::string& o, double v) {
    if (std::isnan(v)) { o += "\"nan\""; return; }
    if (std::isinf(v)) { o += v > 0 ? "\"inf\"" : "\"-inf\""; return; }
#if defined(__cpp_lib_to_chars)
    char b[40];
    const std::to_chars_result r = std::to_chars(b, b + sizeof b, v);
    o.append(b, r.ptr);
#else
    se_serve::detail::put_number(o, v);
#endif
}

// ─── The root's ports, by name ───────────────────────────────────────────────
//
// main.cpp lists them, one line each. A value crosses as a number, a bool as 0
// or 1 and a finite type as its enumerator's number, which is how the recording
// writes them (section 13.5); a string crosses as a string.

struct Name {
    const char* name;
    long        value;
};

struct Port {
    enum class Is { Number, Whole, Bool, Finite, Text };
    std::string       name, unit;
    Is                is = Is::Number;
    std::vector<Name> names;                              // a finite type's values
    std::size_t       capacity = 0;                       // a text input's, in bytes
    void*             to = nullptr;                       // an input's place in the Sim
    const void*       from = nullptr;                     // an output's
    void            (*put)(void*, double) = nullptr;
    void            (*put_text)(void*, std::string_view) = nullptr;
    double          (*get)(const void*) = nullptr;
    std::string_view (*get_text)(const void*) = nullptr;

    // Why `v` cannot be this input, or "" with what to write in `x` or `s`.
    std::string read(const Json& v, double& x, std::string& s) const {
        if (is == Is::Text) {
            if (v.t != Json::T::Str) return name + ": takes a string";
            if (v.s.size() > capacity)
                return name + ": " + std::to_string(v.s.size()) + " bytes, and it holds " +
                       std::to_string(capacity);
            s = v.s;
            return "";
        }
        if (v.t == Json::T::Num) x = v.n;
        else if (v.t == Json::T::Bool && is == Is::Bool) x = v.b ? 1.0 : 0.0;
        else if (v.t == Json::T::Str && is == Is::Finite) {
            for (const Name& n : names)
                if (v.s == n.name) { x = static_cast<double>(n.value); return ""; }
            return name + ": no value named " + v.s + choices();
        } else if (v.t == Json::T::Str && is == Is::Number && v.s == "nan") x = std::nan("");
        else if (v.t == Json::T::Str && is == Is::Number && v.s == "inf") x = HUGE_VAL;
        else if (v.t == Json::T::Str && is == Is::Number && v.s == "-inf") x = -HUGE_VAL;
        else return name + ": takes a number";
        if (is == Is::Whole && !(x == std::floor(x) && std::fabs(x) <= 2147483647.0))
            return name + ": takes a whole number";
        if (is == Is::Bool && x != 0.0 && x != 1.0) return name + ": takes true or false";
        if (is == Is::Finite) {
            for (const Name& n : names)
                if (x == static_cast<double>(n.value)) return "";
            return name + ": no such value" + choices();
        }
        return "";
    }
    std::string choices() const {
        std::string s;
        for (const Name& n : names)
            s += (s.empty() ? ", of " : ", ") + std::string(n.name) + " " + std::to_string(n.value);
        return s;
    }
};

struct Ports {
    std::vector<Port> ins, outs;

    template <class T>
    void in(const char* name, const char* unit, T& at, std::initializer_list<Name> names = {}) {
        Port p = port<T>(name, unit, names);
        p.to = &at;
        p.put = [](void* a, double v) {
            if constexpr (std::is_same_v<T, bool>) *static_cast<T*>(a) = v != 0.0;
            else if constexpr (std::is_enum_v<T>) *static_cast<T*>(a) = static_cast<T>(static_cast<int>(v));
            else *static_cast<T*>(a) = static_cast<T>(v);
        };
        ins.push_back(std::move(p));
    }
    template <class T>
    void in_text(const char* name, std::size_t capacity, T& at) {
        Port p = port<double>(name, "string", {});
        p.is = Port::Is::Text;
        p.capacity = capacity;
        p.to = &at;
        p.put_text = [](void* a, std::string_view v) { *static_cast<T*>(a) = v; };
        ins.push_back(std::move(p));
    }
    template <class T>
    void out(const char* name, const char* unit, const T& at, std::initializer_list<Name> names = {}) {
        Port p = port<T>(name, unit, names);
        p.from = &at;
        p.get = [](const void* a) {
            if constexpr (std::is_enum_v<T>) return static_cast<double>(static_cast<int>(*static_cast<const T*>(a)));
            else return static_cast<double>(*static_cast<const T*>(a));
        };
        outs.push_back(std::move(p));
    }
    template <class T>
    void out_text(const char* name, const T& at) {
        Port p = port<double>(name, "string", {});
        p.is = Port::Is::Text;
        p.from = &at;
        p.get_text = [](const void* a) { return std::string_view(*static_cast<const T*>(a)); };
        outs.push_back(std::move(p));
    }

private:
    template <class T>
    static Port port(const char* name, const char* unit, std::initializer_list<Name> names) {
        Port p;
        p.name = name;
        p.unit = unit;
        p.names = names;
        p.is = std::is_same_v<T, bool>      ? Port::Is::Bool
               : std::is_enum_v<T>          ? Port::Is::Finite
               : std::is_floating_point_v<T> ? Port::Is::Number
                                             : Port::Is::Whole;
        return p;
    }
};

// ─── The two ends of the pipe ────────────────────────────────────────────────

class Wire {
public:
    // Takes standard input and output for the protocol. The model is left with
    // an empty input, and with standard error for an output.
    bool take() {
        std::fflush(stdout);
#if defined(_WIN32)
        in_ = _dup(0);
        out_ = _dup(1);
        if (in_ < 0 || out_ < 0) return false;
        _setmode(in_, _O_BINARY);
        _setmode(out_, _O_BINARY);
        int none = -1;
        if (_sopen_s(&none, "NUL", _O_RDWR, _SH_DENYNO, 0) == 0) { _dup2(none, 0); _close(none); }
        if (_dup2(2, 1) != 0) return false;
#else
        std::signal(SIGPIPE, SIG_IGN);   // a reader that left is an error to handle, not a death
        in_ = ::dup(0);
        out_ = ::dup(1);
        if (in_ < 0 || out_ < 0) return false;
        const int none = ::open("/dev/null", O_RDWR);
        if (none >= 0) { ::dup2(none, 0); ::close(none); }
        if (::dup2(2, 1) < 0) return false;
#endif
        return true;
    }

    // The next line, without its end; false once the other side has closed.
    bool read(std::string& line) {
        for (;;) {
            const std::size_t nl = got_.find('\n', seen_);
            if (nl != std::string::npos) {
                line.assign(got_, 0, nl);
                got_.erase(0, nl + 1);
                seen_ = 0;
                return true;
            }
            seen_ = got_.size();
            char part[65536];
            const long n = some(part, sizeof part);
            if (n <= 0) return false;
            got_.append(part, static_cast<std::size_t>(n));
        }
    }

    void write(const std::string& message) {
        text_ += message;
        text_ += '\n';
        if (text_.size() > 32768) flush();
    }
    void flush() {
        std::size_t at = 0;
        while (at < text_.size() && !gone_) {
            const std::size_t left = text_.size() - at;
#if defined(_WIN32)
            const long n = _write(out_, text_.data() + at,
                                  static_cast<unsigned>(left < 65536 ? left : 65536));
#else
            const long n = static_cast<long>(::write(out_, text_.data() + at, left));
            if (n < 0 && errno == EINTR) continue;
#endif
            if (n <= 0) gone_ = true;
            else at += static_cast<std::size_t>(n);
        }
        text_.clear();
    }
    bool gone() const { return gone_; }   // nobody reads the answers any more

private:
    long some(char* p, std::size_t n) {
#if defined(_WIN32)
        return _read(in_, p, static_cast<unsigned>(n));
#else
        for (;;) {
            const long r = static_cast<long>(::read(in_, p, n));
            if (r >= 0 || errno != EINTR) return r;
        }
#endif
    }

    int         in_ = -1, out_ = -1;
    std::string got_, text_;
    std::size_t seen_ = 0;
    bool        gone_ = false;
};

)SEPIPE"
    R"SEPIPE(// ─── The host ────────────────────────────────────────────────────────────────

template <class Sim>
class Host {
public:
    using NamePorts = void (*)(Ports&, Sim&);

    Host(Sim& sim, const char* model, NamePorts name_ports, std::uint64_t frame)
        : sim_(sim), model_(model), name_ports_(name_ports), frame_(frame) {}

    int run() {
        if (!wire_.take()) {
            std::fprintf(stderr, "%s: --pipe: no standard input or output to use\n", model_);
            return 2;
        }
        sim_.log_capture(true);
        name_ports_(ports_, sim_);
        recipe_ = sim_.dump_settings();   // as the command line left it
        hello();
        wire_.flush();

        std::string line;
        bool first = true;
        while (!quit_ && !wire_.gone() && wire_.read(line)) {
            // Some shells begin what they send with a byte order mark.
            if (first && line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);
            first = false;
            if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
            handle(line);
            wire_.flush();
        }
        if (state_ == State::Running) {
            sim_.stop("the pipe closed");
            finish_run();
            wire_.flush();
        }
        return code_;
    }

private:
    enum class State { Configured, Running, Finished };

    struct Watch {
        std::string path, unit;
        int  handle = -1;
        bool text = false;
    };

    // ── the run ──────────────────────────────────────────────────────────────

    void finish_run() {
        code_ = sim_.finish();
        const char* e = sim_.error();
        error_ = e ? e : "";
        state_ = State::Finished;
        drain_log();
    }

    // A fresh Sim, configured by `recipe`. False if it would not take it.
    bool renew(const std::string& recipe) {
        sim_ = Sim{};
        sim_.log_capture(true);
        const bool ok = sim_.load_settings(recipe.c_str(), "restart");
        ports_ = Ports{};
        name_ports_(ports_, sim_);        // they lived in the Sim that is gone
        for (Watch& w : watch_) w.handle = sim_.channel_handle(w.path.c_str());
        return ok;
    }

    void drain_log() {
        typename Sim::LogLine line;
        while (sim_.log_next(line)) {
            std::string m = "{\"type\":\"log\",";
            put_key(m, "t"); put_value(m, line.time); m += ',';
            put_key(m, "level");
            put_string(m, se_serve::detail::level_name(static_cast<int>(line.level))); m += ',';
            put_key(m, "path"); put_string(m, line.path); m += ',';
            put_key(m, "text"); put_string(m, line.text); m += '}';
            wire_.write(m);
        }
    }

    // ── messages ─────────────────────────────────────────────────────────────

    static void put_ports(std::string& m, const std::vector<Port>& ports) {
        static const char* const types[] = {"double", "int", "bool", "finite", "string"};
        m += '[';
        for (std::size_t i = 0; i < ports.size(); ++i) {
            const Port& p = ports[i];
            m += i ? ",{" : "{";
            put_key(m, "name"); put_string(m, p.name); m += ',';
            put_key(m, "unit"); put_string(m, p.unit); m += ',';
            put_key(m, "type"); put_string(m, types[static_cast<int>(p.is)]);
            if (!p.names.empty()) {
                m += ',';
                put_key(m, "values"); m += '{';
                for (std::size_t k = 0; k < p.names.size(); ++k) {
                    if (k) m += ',';
                    put_key(m, p.names[k].name);
                    m += std::to_string(p.names[k].value);
                }
                m += '}';
            }
            m += '}';
        }
        m += ']';
    }

    void put_settings(std::string& m) {
        m += '[';
        bool first = true;
        for (const typename Sim::SettingInfo& s : sim_.settings_list()) {
            m += first ? "{" : ",{";
            first = false;
            put_key(m, "path"); put_string(m, s.path); m += ',';
            put_key(m, "kind");
            put_string(m, s.kind == Sim::SettingKind::Setting ? "setting"
                          : s.kind == Sim::SettingKind::Run   ? "run" : "initial");
            m += ',';
            put_key(m, "unit"); put_string(m, s.unit); m += ',';
            put_key(m, "type"); put_string(m, s.type); m += ',';
            put_key(m, "value");
            if (s.type.compare(0, 6, "string") == 0) put_string(m, s.text);
            else put_value(m, s.value);
            if (s.structural) m += ",\"structural\":true";
            if (s.linked) m += ",\"linked\":true";
            m += '}';
        }
        m += ']';
    }

    void hello() {
        std::string m = "{\"type\":\"hello\",";
        put_key(m, "protocol"); m += std::to_string(protocol); m += ',';
        put_key(m, "model"); put_string(m, model_); m += ',';
        put_key(m, "step"); put_value(m, Sim::step_seconds); m += ',';
        put_key(m, "inputs"); put_ports(m, ports_.ins); m += ',';
        put_key(m, "outputs"); put_ports(m, ports_.outs); m += ',';
        put_key(m, "settings"); put_settings(m); m += '}';
        wire_.write(m);
    }

    // What the last tick sampled, and when.
    void put_sampled(std::string& m) {
        put_key(m, "t"); put_value(m, sampled_); m += ',';
        put_key(m, "out"); m += '{';
        bool first = true;
        for (const Port& p : ports_.outs) {
            if (!first) m += ',';
            first = false;
            put_string(m, p.name);
            m += ':';
            if (p.is == Port::Is::Text) put_string(m, std::string(p.get_text(p.from)));
            else put_value(m, p.get(p.from));
        }
        m += '}';
        if (watch_.empty()) return;
        m += ',';
        put_key(m, "watch"); m += '{';
        first = true;
        for (const Watch& w : watch_) {
            if (!first) m += ',';
            first = false;
            put_string(m, w.path);
            m += ':';
            if (w.text) {
                const char* s = sim_.read_text(w.handle);
                put_string(m, s ? s : "");
            } else {
                put_value(m, sim_.read(w.handle));
            }
        }
        m += '}';
    }

    // Where the run stands, at the end of an answer.
    void put_standing(std::string& m) {
        const bool done = state_ == State::Finished;
        put_key(m, "done"); m += done ? "true," : "false,";
        if (!done) {
            put_key(m, "next"); put_value(m, sim_.time());
            return;
        }
        put_key(m, "code"); m += std::to_string(code_); m += ',';
        put_key(m, "message"); put_string(m, error_);
    }

    std::string open_reply(const Json& msg, bool ok) {
        std::string m = "{\"type\":\"reply\",";
        const Json* id = msg.get("id");
        if (id && (id->t == Json::T::Num || id->t == Json::T::Str)) {
            put_key(m, "id");
            if (id->t == Json::T::Num) put_value(m, id->n);
            else put_string(m, id->s);
            m += ',';
        }
        m += ok ? "\"ok\":true" : "\"ok\":false";
        return m;
    }
    void refuse(const Json& msg, const std::string& why) {
        drain_log();
        std::string m = open_reply(msg, false) + ",";
        put_key(m, "error"); put_string(m, why); m += '}';
        wire_.write(m);
    }
    // `body`, when there is one, is members ready to follow a comma.
    void reply(const Json& msg, const std::string& body = std::string()) {
        drain_log();
        std::string m = open_reply(msg, true);
        if (!body.empty()) m += "," + body;
        m += '}';
        wire_.write(m);
    }

    // ── commands ─────────────────────────────────────────────────────────────

    // A field the command does not have is refused: a misspelt one that did
    // nothing would be a long search.
    static std::string stranger(const Json& m, std::initializer_list<const char*> fields) {
        for (const std::string& k : m.keys) {
            bool known = k == "cmd" || k == "id";
            for (const char* f : fields) known = known || k == f;
            if (!known) return m.str("cmd") + ": there is no field " + k;
        }
        return "";
    }

    // A count of ticks: a whole number, at least 1.
    static bool count(const Json& v, std::uint64_t& n) {
        if (v.t != Json::T::Num || !(v.n >= 1.0) || v.n > 9e15 || v.n != std::floor(v.n)) return false;
        n = static_cast<std::uint64_t>(v.n);
        return true;
    }

    void handle(const std::string& line) {
        Json m;
        se_serve::detail::JsonReader reader(line);
        if (!reader.read(m) || m.t != Json::T::Obj) {
            refuse(Json{}, "not a JSON object on one line");
            return;
        }
        const std::string cmd = m.str("cmd");
        std::string why;
        auto takes = [&](std::initializer_list<const char*> fields) {
            why = stranger(m, fields);
            return why.empty();
        };

        if (cmd == "step") {
            if (takes({"n", "to", "every", "in"})) { step(m); return; }
        } else if (cmd == "set") {
            if (takes({"path", "value", "detach"}) && configurable(why) && set(m, why)) { reply(m); return; }
        } else if (cmd == "load") {
            if (takes({"text", "origin"}) && configurable(why) && load(m, why)) { reply(m); return; }
        } else if (cmd == "start") {
            if (takes({})) { start(m); return; }
        } else if (cmd == "watch") {
            if (takes({"channels"}) && watch(m, why)) { reply(m, "\"channels\":" + watched()); return; }
        } else if (cmd == "stop") {
            if (takes({})) {
                if (state_ == State::Running) {
                    sim_.stop("stopped over the pipe");
                    finish_run();
                    std::string b;
                    put_standing(b);
                    reply(m, b);
                    return;
                }
                why = "stop: no run is going";
            }
        } else if (cmd == "restart") {
            if (takes({})) {
                if (state_ == State::Running) {
                    sim_.stop("restarted over the pipe");
                    finish_run();
                }
                // Before a start the recipe is still being written.
                if (state_ == State::Configured) recipe_ = sim_.dump_settings();
                const bool ok = renew(recipe_);
                state_ = State::Configured;
                code_ = 0;
                error_.clear();
                if (ok) { reply(m); return; }
                why = sim_.error();
            }
        } else if (cmd == "settings") {
            if (takes({})) {
                std::string b;
                put_key(b, "settings"); put_settings(b);
                reply(m, b);
                return;
            }
        } else if (cmd == "channels") {
            if (takes({})) {
                std::string b;
                put_key(b, "channels"); b += '[';
                bool first = true;
                for (const typename Sim::ChannelInfo& c : sim_.channels_list()) {
                    b += first ? "{" : ",{";
                    first = false;
                    put_key(b, "path"); put_string(b, c.path); b += ',';
                    put_key(b, "unit"); put_string(b, c.unit); b += ',';
                    put_key(b, "recorded"); b += c.selected ? "true}" : "false}";
                }
                b += ']';
                reply(m, b);
                return;
            }
        } else if (cmd == "dump") {
            if (takes({})) {
                std::string b;
                put_key(b, "text"); put_string(b, sim_.dump_settings());
                reply(m, b);
                return;
            }
        } else if (cmd == "quit") {
            if (takes({})) {
                quit_ = true;
                if (state_ == State::Running) {
                    sim_.stop("stopped over the pipe");
                    finish_run();
                }
                reply(m);
                return;
            }
        } else {
            why = cmd.empty() ? "a command needs a cmd" : "there is no command " + cmd;
        }
        refuse(m, why);
    }

    bool configurable(std::string& why) const {
        if (state_ == State::Configured) return true;
        why = "settings are fixed once a run has begun: restart to change them";
        return false;
    }

)SEPIPE"
    R"SEPIPE(    bool set(const Json& m, std::string& why) {
        const std::string path = m.str("path");
        const Json* v = m.get("value");
        const typename Sim::Cut cut = m.flag("detach") ? Sim::Cut::Detach : Sim::Cut::None;
        bool ok = false;
        // A number is in the setting's own unit. A string is what a settings
        // file would say, a unit included.
        if (v && v->t == Json::T::Num) ok = sim_.set(path.c_str(), v->n, cut);
        else if (v && v->t == Json::T::Str) ok = sim_.set(path.c_str(), v->s.c_str(), cut);
        else if (v && v->t == Json::T::Bool) ok = sim_.set(path.c_str(), v->b ? 1.0 : 0.0, cut);
        else { why = "set: value is a number, a string, true or false"; return false; }
        if (!ok) why = sim_.error();
        return ok;
    }

    bool load(const Json& m, std::string& why) {
        const Json* text = m.get("text");
        if (!text || text->t != Json::T::Str) { why = "load: text is a string"; return false; }
        // A refused source stands until the Sim is gone (section 14.1), so a
        // refusal here goes back to the Sim as it was.
        const std::string before = sim_.dump_settings();
        const std::string origin = m.str("origin", "load");
        if (sim_.load_settings(text->s.c_str(), origin.c_str())) return true;
        why = sim_.error();
        renew(before);
        return false;
    }

    void start(const Json& m) {
        if (state_ != State::Configured) {
            refuse(m, state_ == State::Running ? "start: the run has already started"
                                               : "start: the run is over: restart to run again");
            return;
        }
        recipe_ = sim_.dump_settings();   // what a restart starts from
        if (!sim_.init()) {
            const std::string why = sim_.error();
            finish_run();
            refuse(m, why);
            return;
        }
        state_ = State::Running;
        if (sim_.done()) finish_run();
        std::string b;
        put_standing(b);
        reply(m, b);
    }

    bool watch(const Json& m, std::string& why) {
        const Json* list = m.get("channels");
        if (!list || list->t != Json::T::Arr) { why = "watch: channels is a list of paths"; return false; }
        const std::vector<typename Sim::ChannelInfo> table = sim_.channels_list();
        std::vector<Watch> out;
        for (const Json& p : list->a) {
            if (p.t != Json::T::Str) { why = "watch: channels is a list of paths"; return false; }
            std::vector<Watch> hits;
            if (se_serve::detail::is_pattern(p.s)) {
                const std::vector<std::string> pattern = se_serve::detail::segments(p.s);
                for (const typename Sim::ChannelInfo& c : table)
                    if (se_serve::detail::path_matches(pattern, 0, se_serve::detail::segments(c.path), 0))
                        hits.push_back({c.path, c.unit, -1, false});
                if (hits.empty()) { why = p.s + ": the pattern matches no channel"; return false; }
            } else {
                Watch w{p.s, "", -1, false};
                for (const typename Sim::ChannelInfo& c : table)
                    if (c.path == p.s) w.unit = c.unit;
                hits.push_back(std::move(w));
            }
            for (Watch& w : hits) {
                bool have = false;
                for (const Watch& o : out) have = have || o.path == w.path;
                if (have) continue;
                // One that is watched already keeps its handle.
                for (const Watch& o : watch_)
                    if (o.path == w.path) w.handle = o.handle;
                if (w.handle < 0) w.handle = sim_.channel_handle(w.path.c_str());
                if (w.handle < 0) { why = sim_.error(); return false; }
                w.text = w.unit.compare(0, 6, "string") == 0;
                out.push_back(std::move(w));
            }
        }
        watch_ = std::move(out);
        return true;
    }
    std::string watched() const {
        std::string b = "[";
        for (std::size_t i = 0; i < watch_.size(); ++i) {
            b += i ? ",{" : "{";
            put_key(b, "path"); put_string(b, watch_[i].path); b += ',';
            put_key(b, "unit"); put_string(b, watch_[i].unit); b += '}';
        }
        return b + "]";
    }

    // Every input is looked at before any is written, so a refused step has
    // changed nothing.
    bool write_inputs(const Json& in, std::string& why) {
        if (in.t != Json::T::Obj) { why = "step: in is an object, a value for each input by name"; return false; }
        struct Value { const Port* port; double x; std::string s; };
        std::vector<Value> values;
        for (std::size_t i = 0; i < in.keys.size(); ++i) {
            const Port* port = nullptr;
            for (const Port& p : ports_.ins)
                if (p.name == in.keys[i]) port = &p;
            if (!port) { why = "there is no input " + in.keys[i]; return false; }
            Value v{port, 0.0, ""};
            why = port->read(in.vals[i], v.x, v.s);
            if (!why.empty()) return false;
            values.push_back(std::move(v));
        }
        for (const Value& v : values) {
            if (v.port->is == Port::Is::Text) v.port->put_text(v.port->to, v.s);
            else v.port->put(v.port->to, v.x);
        }
        return true;
    }

    void step(const Json& m) {
        if (state_ == State::Configured) { refuse(m, "step: start the run first"); return; }
        if (state_ == State::Finished) { refuse(m, "step: the run is over: restart to run again"); return; }
        std::uint64_t n = 1, every = 0;
        const Json *jn = m.get("n"), *to = m.get("to"), *je = m.get("every");
        if (jn && to) { refuse(m, "step: give n or to, not both"); return; }
        if (jn && !count(*jn, n)) { refuse(m, "step: n is a whole number, at least 1"); return; }
        if (je && !count(*je, every)) { refuse(m, "step: every is a whole number of steps, at least 1"); return; }
        std::uint64_t until = sim_.tick_index() + n;
        if (to) {
            // Until that instant has been sampled, so the answer is for it and
            // going to the end of the run ends it.
            const double k = to->t == Json::T::Num ? std::ceil(to->n / Sim::step_seconds - 1e-9) : -1.0;
            if (!(k >= static_cast<double>(sim_.tick_index()) && k < 9e15)) {
                refuse(m, "step: to is a time in seconds, not before the next step's");
                return;
            }
            until = static_cast<std::uint64_t>(k) + 1;
        }
        std::string why;
        if (const Json* in = m.get("in"))
            if (!write_inputs(*in, why)) { refuse(m, why); return; }

        while (sim_.tick_index() < until && !sim_.done() && !wire_.gone()) {
            const std::uint64_t tick = sim_.tick_index();
            sampled_ = sim_.time();
            sim_.tick();
            const bool sample = every && tick % every == 0;
            if (sample || (tick & 1023) == 0) drain_log();
            if (sample) {
                std::string s = "{\"type\":\"sample\",";
                put_sampled(s);
                s += '}';
                wire_.write(s);
            }
            if (frame_ && sim_.tick_index() % frame_ == 0) {
                wire_.flush();            // paced: what there is to see, now
                sim_.sync_realtime();
            }
        }
        if (sim_.done()) finish_run();
        std::string b;
        put_sampled(b);
        b += ',';
        put_standing(b);
        reply(m, b);
    }

    Sim&               sim_;
    const char*        model_;
    NamePorts          name_ports_;
    std::uint64_t      frame_;            // ticks between looks at the clock; 0: flat out
    Wire               wire_;
    Ports              ports_;
    std::vector<Watch> watch_;
    State              state_ = State::Configured;
    std::string        recipe_, error_;
    double             sampled_ = 0.0;    // the instant the last tick sampled
    int                code_ = 0;
    bool               quit_ = false;
};

// Runs `sim`, configured and not yet started, as the program at the other end
// says. Returns the exit code of the last run.
template <class Sim>
int run(Sim& sim, const char* model, void (*name_ports)(Ports&, Sim&), std::uint64_t frame) {
    Host<Sim> host(sim, model, name_ports, frame);
    return host.run();
}

}  // namespace se_pipe

#endif  // SE_PIPE_HPP
)SEPIPE";

}  // namespace

const std::string& se_pipe_hpp() {
    static const std::string text = kPipeHpp;
    return text;
}

}  // namespace se
