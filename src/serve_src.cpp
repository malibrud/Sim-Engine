// ─────────────────────────────────────────────────────────────────────────────
//  The web monitor, embedded so that `sec` is self-contained (section 14.3).
//
//  Like the runtime (runtime_src.cpp) it is NEVER generated: `sec --emit`
//  writes the same se_serve.hpp beside every main.cpp, which includes it when
//  the program is run with --debug or --monitor. Two texts live here:
//
//    kServeHpp     the C++ header: the web thread, the WebSocket and JSON
//                  code, and the host that drives the Sim from the sim thread;
//    kMonitorPage  the page it serves, plain HTML, CSS and JavaScript.
//
//  se_serve_hpp() pastes the page into the header as raw string literals of
//  at most 8 KB, since one literal longer than about 16 KB is more than MSVC
//  takes. Editing either text here changes every future emission. Keep each
//  raw-string piece below that limit too: split with `)SESV" R"SESV(`.
// ─────────────────────────────────────────────────────────────────────────────
#include "emit.hpp"

#include <algorithm>
#include <string>

namespace se {

namespace {

const char kServeHpp[] =
    R"SESV(// ─────────────────────────────────────────────────────────────────────────────
//  se_serve.hpp — THE WEB MONITOR — fixed, hand-written, NEVER generated
//
//  The same text for every model, written by `sec --emit` beside main.cpp,
//  which includes it (section 14.3). It is a host of the public `Sim` and
//  nothing else: everything it does to a run is a call main.cpp could make.
//
//      model.exe --monitor 8080 ...   the run goes as it would without the
//                                     flag; a browser watches it, read-only
//      model.exe --debug 8080 ...     the run waits for a browser to start
//                                     it, and the browser drives it
//
//  Two threads. The thread that called run() is the SIM THREAD: it is the
//  only one that touches the Sim, and it never waits on the network. A WEB
//  THREAD owns every socket: it serves the page, speaks WebSocket and parses
//  JSON. They meet in one small block (Shared) guarded by a mutex that the
//  sim thread only ever try_locks while a run is going, so a slow or stalled
//  browser costs a run nothing: what does not fit is dropped, not waited for.
//
//  What crosses to the browser is for watching, not logging: each update
//  carries, per channel, the value at the last tick and the min and max over
//  every tick since the previous update, so a spike between updates widens
//  the band instead of vanishing. The recording (section 13.5) is the log.
//
//  No dependency beyond the platform's sockets and the C++ library: SHA-1
//  and base64 for the WebSocket handshake, and a small JSON reader, are
//  written out below.
// ─────────────────────────────────────────────────────────────────────────────
#ifndef SE_SERVE_HPP
#define SE_SERVE_HPP

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  if defined(_MSC_VER)
#    pragma comment(lib, "ws2_32.lib")
#  endif
#else
#  include <arpa/inet.h>
#  include <netdb.h>
#  include <netinet/in.h>
#  include <netinet/tcp.h>
#  include <sys/select.h>
#  include <sys/socket.h>
#  include <fcntl.h>
#  include <unistd.h>
#  include <cerrno>
#endif
#ifdef ERROR
#  undef ERROR   // wingdi.h; a common enumerator name
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace se_serve {

// ─── The four flags ──────────────────────────────────────────────────────────
//
// main.cpp hands each argument to parse() before its own; parse() takes the
// ones that are its own and leaves the rest. A mistake is kept in `error`
// and reported by run(), so main.cpp needs one line for the lot.
struct Options {
    enum class Mode { Off, Debug, Monitor };

    explicit Options(const char* model_name) : model(model_name) {}

    const char* model;               // for messages and the page's title
    Mode        mode = Mode::Off;
    std::string host = "127.0.0.1";  // where to listen
    int         port = 0;
    std::string token;               // empty: none required
    bool        token_given = false; // --token or --token-file
    std::string error;

    // True when run() has something to do, a complaint included.
    bool wanted() const { return mode != Mode::Off || token_given || !error.empty(); }

    bool parse(int argc, char** argv, int& i) {
        const std::string arg = argv[i];
        if (arg == "--debug" || arg == "--monitor") {
            const Mode m = arg == "--debug" ? Mode::Debug : Mode::Monitor;
            if (mode != Mode::Off && error.empty())
                error = "give one of --debug and --monitor, once";
            mode = m;
            if (i + 1 >= argc) {
                if (error.empty()) error = arg + " needs a port, as " + arg + " 8080";
                return true;
            }
            address(argv[++i], arg);
            return true;
        }
        if (arg == "--token" || arg == "--token-file") {
            if (i + 1 >= argc) {
                if (error.empty()) error = arg + " needs a value";
                return true;
            }
            const std::string v = argv[++i];
            token_given = true;
            if (arg == "--token") token = v;
            else read_token_file(v);
            if (token.empty() && error.empty()) error = arg + ": the token is empty";
            return true;
        }
        return false;
    }

private:
    // `8080` listens on this machine only; `HOST:8080` where HOST says.
    void address(const std::string& text, const std::string& flag) {
        std::string p = text;
        const std::size_t colon = text.rfind(':');
        if (colon != std::string::npos) {
            host = text.substr(0, colon);
            p = text.substr(colon + 1);
            if (host == "localhost") host = "127.0.0.1";
            if (host.empty()) host = "0.0.0.0";
        }
        char* end = nullptr;
        const long n = std::strtol(p.c_str(), &end, 10);
        if (p.empty() || *end || n < 1 || n > 65535) {
            if (error.empty()) error = flag + " " + text + ": not a port, or HOST:PORT";
            return;
        }
        port = static_cast<int>(n);
    }

    // The first line of the file, so the token stays out of process lists.
    void read_token_file(const std::string& path) {
        std::ifstream f(path);
        if (!f) {
            if (error.empty()) error = "--token-file: cannot read " + path;
            return;
        }
        std::getline(f, token);
        while (!token.empty() && (token.back() == '\r' || token.back() == ' ' ||
                                  token.back() == '\t'))
            token.pop_back();
        while (!token.empty() && (token.front() == ' ' || token.front() == '\t'))
            token.erase(0, 1);
    }
};

namespace detail {

using clock = std::chrono::steady_clock;

inline double seconds(clock::duration d) { return std::chrono::duration<double>(d).count(); }

// ─── JSON, written ───────────────────────────────────────────────────────────

inline void put_string(std::string& o, const std::string& s) {
    o += '"';
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"':  o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) {
                    char u[8];
                    std::snprintf(u, sizeof u, "\\u%04x", c);
                    o += u;
                } else {
                    o += ch;
                }
        }
    }
    o += '"';
}

// NaN and infinity have no JSON spelling; null is what the page shows as a gap.
inline void put_number(std::string& o, double v, int digits = 17) {
    if (!std::isfinite(v)) {
        o += "null";
        return;
    }
    char b[40];
    std::snprintf(b, sizeof b, "%.*g", digits, v);
    o += b;
}

// A sample, which unlike a setting may have run off to infinity or NaN: the
// page should say so rather than show a gap, so these go as strings.
inline void put_sample(std::string& o, double v) {
    if (std::isnan(v)) o += "\"nan\"";
    else if (std::isinf(v)) o += v > 0 ? "\"inf\"" : "\"-inf\"";
    else put_number(o, v, 9);
}

inline void put_key(std::string& o, const char* k) {
    put_string(o, k);
    o += ':';
}

// ─── JSON, read ──────────────────────────────────────────────────────────────
//
// Only what a command needs: objects, arrays, strings, numbers, true, false
// and null, nested no deeper than 32.

struct Json {
    enum class T { Null, Bool, Num, Str, Arr, Obj };
    T t = T::Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<Json> a;
    // An object's members, in order: keys[i] names vals[i]. Two vectors, not
    // one of pairs, because a pair of a type still being defined is not
    // allowed, where a vector of one is (C++17).
    std::vector<std::string> keys;
    std::vector<Json> vals;

    const Json* get(const char* key) const {
        for (std::size_t i = 0; i < keys.size(); ++i)
            if (keys[i] == key) return &vals[i];
        return nullptr;
    }
    std::string str(const char* key, const std::string& fallback = std::string()) const {
        const Json* v = get(key);
        return v && v->t == T::Str ? v->s : fallback;
    }
    double num(const char* key, double fallback) const {
        const Json* v = get(key);
        return v && v->t == T::Num ? v->n : fallback;
    }
    bool flag(const char* key) const {
        const Json* v = get(key);
        return v && v->t == T::Bool && v->b;
    }
};

class JsonReader {
public:
    explicit JsonReader(const std::string& text) : p_(text.c_str()), end_(p_ + text.size()) {}

    bool read(Json& out) {
        if (!value(out, 0)) return false;
        space();
        return p_ == end_;
    }

private:
    void space() {
        while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) ++p_;
    }
    bool word(const char* w) {
        const std::size_t n = std::strlen(w);
        if (static_cast<std::size_t>(end_ - p_) < n || std::strncmp(p_, w, n) != 0) return false;
        p_ += n;
        return true;
    }
    static void utf8(std::string& s, unsigned long c) {
        if (c < 0x80) {
            s += static_cast<char>(c);
        } else if (c < 0x800) {
            s += static_cast<char>(0xC0 | (c >> 6));
            s += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            s += static_cast<char>(0xE0 | (c >> 12));
            s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            s += static_cast<char>(0xF0 | (c >> 18));
            s += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    bool hex4(unsigned long& c) {
        if (end_ - p_ < 4) return false;
        c = 0;
        for (int k = 0; k < 4; ++k, ++p_) {
            const char h = *p_;
            c <<= 4;
            if (h >= '0' && h <= '9') c |= static_cast<unsigned long>(h - '0');
            else if (h >= 'a' && h <= 'f') c |= static_cast<unsigned long>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') c |= static_cast<unsigned long>(h - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool string(std::string& s) {
        if (p_ >= end_ || *p_ != '"') return false;
        ++p_;
        while (p_ < end_ && *p_ != '"') {
            if (*p_ != '\\') {
                s += *p_++;
                continue;
            }
            if (++p_ >= end_) return false;
            const char e = *p_++;
            switch (e) {
                case '"': case '\\': case '/': s += e; break;
                case 'b': s += '\b'; break;
)SESV"
    R"SESV(                case 'f': s += '\f'; break;
                case 'n': s += '\n'; break;
                case 'r': s += '\r'; break;
                case 't': s += '\t'; break;
                case 'u': {
                    unsigned long c = 0;
                    if (!hex4(c)) return false;
                    if (c >= 0xD800 && c < 0xDC00 && end_ - p_ >= 6 && p_[0] == '\\' &&
                        p_[1] == 'u') {
                        p_ += 2;
                        unsigned long lo = 0;
                        if (!hex4(lo)) return false;
                        c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    utf8(s, c);
                    break;
                }
                default: return false;
            }
        }
        if (p_ >= end_) return false;
        ++p_;
        return true;
    }
    bool value(Json& v, int depth) {
        if (depth > 32) return false;
        space();
        if (p_ >= end_) return false;
        const char c = *p_;
        if (c == '{') {
            ++p_;
            v.t = Json::T::Obj;
            space();
            if (p_ < end_ && *p_ == '}') { ++p_; return true; }
            for (;;) {
                space();
                std::string k;
                if (!string(k)) return false;
                space();
                if (p_ >= end_ || *p_ != ':') return false;
                ++p_;
                Json item;
                if (!value(item, depth + 1)) return false;
                v.keys.push_back(std::move(k));
                v.vals.push_back(std::move(item));
                space();
                if (p_ < end_ && *p_ == ',') { ++p_; continue; }
                if (p_ < end_ && *p_ == '}') { ++p_; return true; }
                return false;
            }
        }
        if (c == '[') {
            ++p_;
            v.t = Json::T::Arr;
            space();
            if (p_ < end_ && *p_ == ']') { ++p_; return true; }
            for (;;) {
                Json item;
                if (!value(item, depth + 1)) return false;
                v.a.push_back(std::move(item));
                space();
                if (p_ < end_ && *p_ == ',') { ++p_; continue; }
                if (p_ < end_ && *p_ == ']') { ++p_; return true; }
                return false;
            }
        }
        if (c == '"') {
            v.t = Json::T::Str;
            return string(v.s);
        }
        if (word("true"))  { v.t = Json::T::Bool; v.b = true;  return true; }
        if (word("false")) { v.t = Json::T::Bool; v.b = false; return true; }
        if (word("null"))  { v.t = Json::T::Null; return true; }
        std::string num;
        while (p_ < end_ && (std::strchr("+-.eE", *p_) || (*p_ >= '0' && *p_ <= '9')))
            num += *p_++;
        if (num.empty()) return false;
        char* stop = nullptr;
        v.t = Json::T::Num;
        v.n = std::strtod(num.c_str(), &stop);
        return *stop == '\0';
    }

    const char* p_;
    const char* end_;
};

// ─── SHA-1 and base64, for the WebSocket handshake (RFC 6455 section 4.2.2) ──

inline std::string sha1(const std::string& msg) {
    std::uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    std::string m = msg;
    const std::uint64_t bits = static_cast<std::uint64_t>(msg.size()) * 8u;
    m += static_cast<char>(0x80);
    while (m.size() % 64 != 56) m += '\0';
    for (int k = 7; k >= 0; --k) m += static_cast<char>((bits >> (8 * k)) & 0xFFu);
    auto rol = [](std::uint32_t x, int n) { return (x << n) | (x >> (32 - n)); };
    for (std::size_t blk = 0; blk < m.size(); blk += 64) {
        std::uint32_t w[80];
        for (int k = 0; k < 16; ++k) {
            const std::size_t at = blk + 4 * static_cast<std::size_t>(k);
            w[k] = (static_cast<std::uint32_t>(static_cast<unsigned char>(m[at])) << 24) |
                   (static_cast<std::uint32_t>(static_cast<unsigned char>(m[at + 1])) << 16) |
                   (static_cast<std::uint32_t>(static_cast<unsigned char>(m[at + 2])) << 8) |
                   static_cast<std::uint32_t>(static_cast<unsigned char>(m[at + 3]));
        }
        for (int k = 16; k < 80; ++k) w[k] = rol(w[k - 3] ^ w[k - 8] ^ w[k - 14] ^ w[k - 16], 1);
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int k = 0; k < 80; ++k) {
            std::uint32_t f, q;
            if (k < 20)      { f = (b & c) | (~b & d);          q = 0x5A827999u; }
            else if (k < 40) { f = b ^ c ^ d;                   q = 0x6ED9EBA1u; }
            else if (k < 60) { f = (b & c) | (b & d) | (c & d); q = 0x8F1BBCDCu; }
            else             { f = b ^ c ^ d;                   q = 0xCA62C1D6u; }
            const std::uint32_t t = rol(a, 5) + f + e + q + w[k];
            e = d;
            d = c;
            c = rol(b, 30);
            b = a;
            a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    std::string out;
    for (const std::uint32_t v : h)
        for (int k = 3; k >= 0; --k) out += static_cast<char>((v >> (8 * k)) & 0xFFu);
    return out;
}

inline std::string base64(const std::string& in) {
    static const char* const abc =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    std::size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const std::uint32_t v = (static_cast<std::uint32_t>(static_cast<unsigned char>(in[i])) << 16) |
                                (static_cast<std::uint32_t>(static_cast<unsigned char>(in[i + 1])) << 8) |
                                static_cast<std::uint32_t>(static_cast<unsigned char>(in[i + 2]));
        out += abc[(v >> 18) & 63];
        out += abc[(v >> 12) & 63];
        out += abc[(v >> 6) & 63];
        out += abc[v & 63];
    }
    if (i < in.size()) {
        std::uint32_t v = static_cast<std::uint32_t>(static_cast<unsigned char>(in[i])) << 16;
        if (i + 1 < in.size()) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(in[i + 1])) << 8;
        out += abc[(v >> 18) & 63];
        out += abc[(v >> 12) & 63];
        out += i + 1 < in.size() ? abc[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

inline std::string accept_key(const std::string& key) {
    return base64(sha1(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
}

// Compared in time that does not depend on where they first differ.
inline bool same_secret(const std::string& a, const std::string& b) {
    unsigned char d = a.size() == b.size() ? 0 : 1;
    const std::size_t n = std::max(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i)
        d |= static_cast<unsigned char>((i < a.size() ? a[i] : 0) ^ (i < b.size() ? b[i] : 0));
    return d == 0;
}

inline std::string make_token() {
    std::random_device rd;
    std::string t;
    for (int k = 0; k < 4; ++k) {
        char b[9];
        std::snprintf(b, sizeof b, "%08x", static_cast<unsigned>(rd()));
        t += b;
    }
    return t;
}

// ─── Sockets ─────────────────────────────────────────────────────────────────

#if defined(_WIN32)
using sock_t = SOCKET;
const sock_t no_sock = INVALID_SOCKET;
inline void close_sock(sock_t s) { closesocket(s); }
inline bool would_block() { return WSAGetLastError() == WSAEWOULDBLOCK; }
inline void nonblocking(sock_t s) {
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
}
inline int send_some(sock_t s, const char* p, std::size_t n) {
    return send(s, p, static_cast<int>(std::min<std::size_t>(n, 1 << 20)), 0);
}
inline int recv_some(sock_t s, char* p, std::size_t n) {
    return recv(s, p, static_cast<int>(n), 0);
}
#else
using sock_t = int;
const sock_t no_sock = -1;
inline void close_sock(sock_t s) { ::close(s); }
inline bool would_block() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
inline void nonblocking(sock_t s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK); }
#  if defined(MSG_NOSIGNAL)
const int send_flags = MSG_NOSIGNAL;   // a peer gone mid-send is an error, not SIGPIPE
#  else
const int send_flags = 0;
#  endif
inline int send_some(sock_t s, const char* p, std::size_t n) {
    return static_cast<int>(::send(s, p, std::min<std::size_t>(n, 1 << 20), send_flags));
}
inline int recv_some(sock_t s, char* p, std::size_t n) {
    return static_cast<int>(::recv(s, p, n, 0));
}
#endif

inline std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

// The query parameter `t`, which carries the token.
inline std::string query_token(const std::string& target) {
    const std::size_t q = target.find('?');
    if (q == std::string::npos) return std::string();
    std::string query = target.substr(q + 1);
    for (std::size_t at = 0; at <= query.size();) {
        std::size_t amp = query.find('&', at);
        if (amp == std::string::npos) amp = query.size();
        const std::string kv = query.substr(at, amp - at);
        if (kv.compare(0, 2, "t=") == 0) return kv.substr(2);
        at = amp + 1;
    }
    return std::string();
}

// ─── What the two threads share ──────────────────────────────────────────────

// A command from a browser, parsed. `conn` names the connection it came on;
// `open` and `closed` are the web thread's news of a connection itself.
struct Command {
    int conn = 0;
    enum class Kind { Message, Open, Closed } kind = Kind::Message;
    Json msg;
};

// A message for browsers: one connection, or every one (conn 0). A message
// that is `droppable` is left out for a connection that is already behind.
struct Outgoing {
    int conn = 0;
    bool droppable = false;
    std::string text;
};

struct Shared {
    std::mutex            m;
    std::vector<Command>  inbox;
    std::vector<Outgoing> outbox;
    std::atomic<bool>     quit{false};
    std::atomic<int>      backlog{0};   // bytes the web thread has yet to send
};

// ─── The web thread ──────────────────────────────────────────────────────────

class WebServer {
public:
    WebServer(Shared& shared, const Options& opt, const char* page)
        : shared_(shared), opt_(opt), page_(page) {}

    ~WebServer() { stop(); }

    // Listen, or say why not.
    bool listen(std::string& why) {
        addrinfo hints;
        std::memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_flags = AI_PASSIVE;
        addrinfo* res = nullptr;
        const std::string port = std::to_string(opt_.port);
        if (getaddrinfo(opt_.host.c_str(), port.c_str(), &hints, &res) != 0 || !res) {
            why = "cannot resolve " + opt_.host;
            return false;
        }
        listener_ = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
        if (listener_ == no_sock) {
            freeaddrinfo(res);
            why = "cannot open a socket";
            return false;
        }
#if defined(_WIN32)
        BOOL excl = TRUE;
        setsockopt(listener_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&excl),
                   sizeof excl);
#else
        int reuse = 1;
        setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse);
#endif
        const bool bound = bind(listener_, res->ai_addr, static_cast<int>(res->ai_addrlen)) == 0;
        freeaddrinfo(res);
        if (!bound || ::listen(listener_, 16) != 0) {
            close_sock(listener_);
            listener_ = no_sock;
            why = "cannot listen on " + opt_.host + ":" + port + " (is the port in use?)";
            return false;
)SESV"
    R"SESV(        }
        nonblocking(listener_);
        return true;
    }

    void start() { thread_ = std::thread([this] { loop(); }); }

    void stop() {
        shared_.quit = true;
        if (thread_.joinable()) thread_.join();
        for (Conn& c : conns_) close_sock(c.s);
        conns_.clear();
        if (listener_ != no_sock) close_sock(listener_);
        listener_ = no_sock;
    }

private:
    struct Conn {
        sock_t s = no_sock;
        int id = 0;
        bool ws = false;          // past the handshake
        bool closing = false;     // close once `out` is sent
        std::string in;
        std::string out;
        std::string frag;         // a fragmented message, so far
        clock::time_point born = clock::now();
    };

    void loop() {
        while (!shared_.quit) {
            take_outbox();
            fd_set rd, wr;
            FD_ZERO(&rd);
            FD_ZERO(&wr);
            FD_SET(listener_, &rd);
            sock_t top = listener_;
            for (const Conn& c : conns_) {
                FD_SET(c.s, &rd);
                if (!c.out.empty()) FD_SET(c.s, &wr);
                top = std::max(top, c.s);
            }
            timeval tv;
            tv.tv_sec = 0;
            tv.tv_usec = 15000;
            const int n = select(static_cast<int>(top + 1), &rd, &wr, nullptr, &tv);
            if (n < 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            if (FD_ISSET(listener_, &rd)) accept_all();
            for (Conn& c : conns_) {
                if (c.s == no_sock) continue;
                if (FD_ISSET(c.s, &rd)) receive(c);
                if (c.s != no_sock && FD_ISSET(c.s, &wr)) transmit(c);
                if (c.s != no_sock && !c.ws &&
                    seconds(clock::now() - c.born) > 10.0)   // a request never finished
                    drop(c);
            }
            conns_.erase(std::remove_if(conns_.begin(), conns_.end(),
                                        [](const Conn& c) { return c.s == no_sock; }),
                         conns_.end());
            int pending = 0;
            for (const Conn& c : conns_) pending += static_cast<int>(c.out.size());
            shared_.backlog = pending;
        }
        // Say goodbye to every browser that is still listening.
        take_outbox();
        for (Conn& c : conns_)
            if (c.ws && c.s != no_sock) {
                c.out += frame(8, std::string("\x03\xe8", 2));   // 1000: normal closure
                transmit(c);
            }
    }

    void accept_all() {
        for (;;) {
            sock_t s = accept(listener_, nullptr, nullptr);
            if (s == no_sock) return;
            nonblocking(s);
            int one = 1;
            setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof one);
            Conn c;
            c.s = s;
            c.id = ++next_id_;
            conns_.push_back(std::move(c));
        }
    }

    void receive(Conn& c) {
        char buf[16384];
        for (;;) {
            const int n = recv_some(c.s, buf, sizeof buf);
            if (n > 0) {
                c.in.append(buf, static_cast<std::size_t>(n));
                if (c.in.size() > (8u << 20)) { drop(c); return; }
                continue;
            }
            if (n < 0 && would_block()) break;
            drop(c);   // closed by the peer, or failed
            return;
        }
        if (c.ws) frames(c);
        else request(c);
    }

    void transmit(Conn& c) {
        while (!c.out.empty()) {
            const int n = send_some(c.s, c.out.data(), c.out.size());
            if (n > 0) {
                c.out.erase(0, static_cast<std::size_t>(n));
                continue;
            }
            if (n < 0 && would_block()) return;
            drop(c);
            return;
        }
        if (c.closing) drop(c);
    }

    void drop(Conn& c) {
        if (c.s == no_sock) return;
        close_sock(c.s);
        c.s = no_sock;
        if (c.ws) {
            Command cmd;
            cmd.conn = c.id;
            cmd.kind = Command::Kind::Closed;
            std::lock_guard<std::mutex> lock(shared_.m);
            shared_.inbox.push_back(std::move(cmd));
        }
    }

    // ── HTTP: the page, or the upgrade to WebSocket ──────────────────────────

    void reply(Conn& c, const char* status, const std::string& type, const std::string& body) {
        c.out += std::string("HTTP/1.1 ") + status + "\r\nContent-Type: " + type +
                 "\r\nContent-Length: " + std::to_string(body.size()) +
                 "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + body;
        c.closing = true;
        c.in.clear();
    }

    void request(Conn& c) {
        const std::size_t end = c.in.find("\r\n\r\n");
        if (end == std::string::npos) {
            if (c.in.size() > 16384) reply(c, "431 Request Header Fields Too Large", "text/plain", "");
            return;
        }
        const std::string head = c.in.substr(0, end);
        c.in.erase(0, end + 4);
        const std::size_t eol = head.find("\r\n");
        const std::string line = head.substr(0, eol);
        std::map<std::string, std::string> h;
        for (std::size_t at = eol; at != std::string::npos && at < head.size();) {
            const std::size_t next = head.find("\r\n", at + 2);
            const std::string field = head.substr(at + 2, next == std::string::npos
                                                               ? std::string::npos
                                                               : next - at - 2);
            const std::size_t colon = field.find(':');
            if (colon != std::string::npos) {
                std::string v = field.substr(colon + 1);
                while (!v.empty() && v.front() == ' ') v.erase(0, 1);
                h[lower(field.substr(0, colon))] = v;
            }
            at = next;
        }
        const std::size_t sp1 = line.find(' ');
        const std::size_t sp2 = line.find(' ', sp1 + 1);
        if (sp1 == std::string::npos || sp2 == std::string::npos) {
            reply(c, "400 Bad Request", "text/plain", "bad request\n");
            return;
        }
        const std::string method = line.substr(0, sp1);
        const std::string target = line.substr(sp1 + 1, sp2 - sp1 - 1);
        const std::string path = target.substr(0, target.find('?'));
        if (method != "GET") {
            reply(c, "405 Method Not Allowed", "text/plain", "GET only\n");
            return;
        }
        if (!opt_.token.empty() && !same_secret(query_token(target), opt_.token)) {
            reply(c, "403 Forbidden", "text/plain; charset=utf-8",
                  std::string(opt_.model) + ": this monitor needs its token: open the address "
                  "it printed when it started, ending ?t=...\n");
            return;
        }
        if (path == "/" || path == "/index.html") {
            reply(c, "200 OK", "text/html; charset=utf-8", page_);
            return;
        }
        if (path != "/ws" || lower(h["upgrade"]) != "websocket" || h["sec-websocket-key"].empty()) {
            reply(c, "404 Not Found", "text/plain", "not found\n");
            return;
        }
        // A browser says where the page that opened the socket came from. A
        // page from anywhere else (one you happened to visit, say) must not
        // drive this run, so its Origin has to name this server. A client
        // that is not a browser sends none.
        const std::string origin = h["origin"];
        if (!origin.empty()) {
            const std::size_t scheme = origin.find("://");
            const std::string from = scheme == std::string::npos ? origin : origin.substr(scheme + 3);
            if (lower(from) != lower(h["host"])) {
                reply(c, "403 Forbidden", "text/plain", "cross-origin WebSocket refused\n");
                return;
            }
        }
        c.out += "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                 "Connection: Upgrade\r\nSec-WebSocket-Accept: " +
                 accept_key(h["sec-websocket-key"]) + "\r\n\r\n";
        c.ws = true;
        Command cmd;
        cmd.conn = c.id;
        cmd.kind = Command::Kind::Open;
        {
            std::lock_guard<std::mutex> lock(shared_.m);
            shared_.inbox.push_back(std::move(cmd));
        }
        if (!c.in.empty()) frames(c);
    }

    // ── WebSocket frames (RFC 6455 section 5) ────────────────────────────────

    static std::string frame(int opcode, const std::string& payload) {
        std::string f;
        f += static_cast<char>(0x80 | opcode);
        const std::uint64_t n = payload.size();
        if (n < 126) {
            f += static_cast<char>(n);
        } else if (n < 65536) {
            f += static_cast<char>(126);
            f += static_cast<char>((n >> 8) & 0xFF);
            f += static_cast<char>(n & 0xFF);
        } else {
            f += static_cast<char>(127);
            for (int k = 7; k >= 0; --k) f += static_cast<char>((n >> (8 * k)) & 0xFF);
        }
        return f + payload;
    }

    void frames(Conn& c) {
        while (c.s != no_sock && c.in.size() >= 2) {
            const unsigned char b0 = static_cast<unsigned char>(c.in[0]);
            const unsigned char b1 = static_cast<unsigned char>(c.in[1]);
            const bool fin = (b0 & 0x80) != 0;
            const int opcode = b0 & 0x0F;
            if (!(b1 & 0x80)) { close_with(c, 1002); return; }   // a client must mask
            std::uint64_t n = b1 & 0x7F;
            std::size_t at = 2;
            if (n == 126) {
                if (c.in.size() < 4) return;
                n = (static_cast<std::uint64_t>(static_cast<unsigned char>(c.in[2])) << 8) |
                    static_cast<unsigned char>(c.in[3]);
                at = 4;
            } else if (n == 127) {
                if (c.in.size() < 10) return;
                n = 0;
                for (int k = 0; k < 8; ++k) n = (n << 8) | static_cast<unsigned char>(c.in[2 + static_cast<std::size_t>(k)]);
                at = 10;
            }
            if (n > (4u << 20)) { close_with(c, 1009); return; }
            if (c.in.size() < at + 4 + n) return;
            const char* mask = c.in.data() + at;
            std::string data = c.in.substr(at + 4, static_cast<std::size_t>(n));
            for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<char>(data[i] ^ mask[i % 4]);
            c.in.erase(0, at + 4 + static_cast<std::size_t>(n));

            if (opcode == 8) {                       // close: answer, then go
                c.out += frame(8, data.substr(0, 2));
                c.closing = true;
                return;
            }
            if (opcode == 9) { c.out += frame(10, data); continue; }   // ping
            if (opcode == 10) continue;                                // pong
            if (opcode == 2) { close_with(c, 1003); return; }          // binary: not ours
            if (opcode != 0 && opcode != 1) { close_with(c, 1002); return; }
            c.frag += data;
            if (c.frag.size() > (4u << 20)) { close_with(c, 1009); return; }
            if (!fin) continue;
            Command cmd;
            cmd.conn = c.id;
            JsonReader reader(c.frag);
            const bool ok = reader.read(cmd.msg) && cmd.msg.t == Json::T::Obj;
            c.frag.clear();
            if (!ok) {
                std::string e = "{\"type\":\"reply\",\"ok\":false,\"error\":\"not a JSON object\"}";
                c.out += frame(1, e);
                continue;
            }
            std::lock_guard<std::mutex> lock(shared_.m);
            shared_.inbox.push_back(std::move(cmd));
        }
    }

    void close_with(Conn& c, int code) {
        std::string p;
)SESV"
    R"SESV(        p += static_cast<char>((code >> 8) & 0xFF);
        p += static_cast<char>(code & 0xFF);
        c.out += frame(8, p);
        c.closing = true;
    }

    // What the sim thread has written, framed onto each connection. A
    // connection already 1 MB behind skips the droppable messages: it would
    // rather see the next update late than every update later still.
    void take_outbox() {
        std::vector<Outgoing> out;
        {
            std::lock_guard<std::mutex> lock(shared_.m);
            out.swap(shared_.outbox);
        }
        for (const Outgoing& o : out)
            for (Conn& c : conns_) {
                if (!c.ws || c.s == no_sock || c.closing) continue;
                if (o.conn != 0 && o.conn != c.id) continue;
                if (o.droppable && c.out.size() > (1u << 20)) continue;
                c.out += frame(1, o.text);
            }
    }

    Shared&            shared_;
    const Options&     opt_;
    std::string        page_;
    sock_t             listener_ = no_sock;
    std::vector<Conn>  conns_;
    int                next_id_ = 0;
    std::thread        thread_;
};

// ─── The sim thread ──────────────────────────────────────────────────────────
//
// Everything here runs on the thread that called run(), between ticks.

// Does a section 13.5 pattern match a canonical channel path? A wildcard is
// a whole segment: `*` one, `**` one or more. A pattern segment with no index
// takes every element of an array (`bw.state.*` reaches `bw.state.w1[2]`);
// `[*]` takes every index, `[3]` that one.
inline std::vector<std::string> segments(const std::string& p) {
    std::vector<std::string> s;
    for (std::size_t at = 0; at <= p.size();) {
        std::size_t dot = p.find('.', at);
        if (dot == std::string::npos) dot = p.size();
        s.push_back(p.substr(at, dot - at));
        at = dot + 1;
    }
    return s;
}

inline bool segment_matches(const std::string& pat, const std::string& seg) {
    const std::size_t pb = pat.find('['), sb = seg.find('[');
    const std::string pn = pat.substr(0, pb), sn = seg.substr(0, sb);
    const std::string pi = pb == std::string::npos ? "" : pat.substr(pb);
    const std::string si = sb == std::string::npos ? "" : seg.substr(sb);
    if (pn != "*" && pn != sn) return false;
    if (pi.empty() || pi == "[*]") return true;
    return pi == si;
}

inline bool path_matches(const std::vector<std::string>& pat, std::size_t i,
                         const std::vector<std::string>& seg, std::size_t j) {
    if (i == pat.size()) return j == seg.size();
    if (pat[i] == "**") {
        for (std::size_t k = j + 1; k <= seg.size(); ++k)
            if (path_matches(pat, i + 1, seg, k)) return true;
        return false;
    }
    return j < seg.size() && segment_matches(pat[i], seg[j]) && path_matches(pat, i + 1, seg, j + 1);
}

inline bool is_pattern(const std::string& p) {
    for (const std::string& s : segments(p))
        if (s == "**" || s.substr(0, s.find('[')) == "*" || s.find("[*]") != std::string::npos)
            return true;
    return false;
}

inline const char* level_name(int l) {
    static const char* const names[] = {"trace", "debug", "info", "warn", "error"};
    return l >= 0 && l < 5 ? names[l] : "?";
}

template <class Sim>
class Host {
public:
    enum class State { Configured, Running, Paused, Finished };

    Host(Sim& sim, const Options& opt, Shared& shared, std::uint64_t frame)
        : sim_(sim), opt_(opt), shared_(shared), frame_(frame) {
        sim_.log_capture(true);
        if (debug_mode()) recipe_ = sim_.dump_settings();   // as the command line left it
    }

    // ── --monitor: the run as main.cpp would make it, watched ────────────────
    int monitor() {
        start_run();
        while (state_ == State::Running) {
            const std::uint64_t n = frame_ ? frame_ : 1;
            for (std::uint64_t k = 0; k < n && !sim_.done(); ++k) step_once();
            service();
            if (sim_.done()) break;
            if (frame_) sim_.sync_realtime();
        }
        if (state_ != State::Finished) finish_run();
        // Let the last state reach the browsers before the program ends.
        exchange(true);
        const clock::time_point give_up = clock::now() + std::chrono::milliseconds(500);
        while (clock::now() < give_up && (!outbox_empty() || shared_.backlog > 0))
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return code_;
    }

    // ── --debug: the browser drives ──────────────────────────────────────────
    int debug() {
        while (!quit_) {
            if (state_ == State::Running) {
                // A frame, paced; or, flat out, a slice of ticks short enough
                // that a command never waits long for its turn.
                const std::uint64_t n = frame_ ? frame_ : 4096;
                const clock::time_point slice = clock::now();
                for (std::uint64_t k = 0; k < n && state_ == State::Running; ++k) {
                    step_once();
                    if (sim_.done()) break;
                    if (!frame_ && (k & 63) == 63 &&
                        seconds(clock::now() - slice) > 0.005) break;
                }
                if (state_ == State::Running && sim_.done()) finish_run();
                else if (state_ == State::Running && frame_) sim_.sync_realtime();
                exchange(false);
                service();
            } else {
                exchange(true);
                service();
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        if (state_ == State::Running || state_ == State::Paused) {
            sim_.stop("the monitor shut down");
            finish_run();
        }
        exchange(true);
        const clock::time_point give_up = clock::now() + std::chrono::milliseconds(300);
        while (clock::now() < give_up && (!outbox_empty() || shared_.backlog > 0))
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return code_;
    }

private:
    // One channel a browser watches, and what it has done since the last update.
    struct Watch {
        std::string path;
        int    handle = -1;
        bool   text = false;
        double last = 0.0, lo = 0.0, hi = 0.0;
        std::uint64_t n = 0;   // ticks since the last update
        bool seen = false;     // a value that is not NaN among them
    };
    struct Viewer {
        int id = 0;
        double period = 0.1;                 // s of wall time between updates
        clock::time_point next = clock::now();
        std::vector<std::string> patterns;   // as given, kept for a new Sim
        std::vector<Watch> watch;
    };
    // An armed breakpoint: pause at the tick the condition becomes true.
    struct Break {
        int id = 0;
        std::string path, op;
        double a = 0.0, b = 0.0;
        int handle = -1;
        bool was = false;
        bool holds(double v) const {
            if (std::isnan(v)) return false;
            if (op == ">") return v > a;
            if (op == ">=") return v >= a;
            if (op == "<") return v < a;
            if (op == "<=") return v <= a;
            if (op == "outside") return v < a || v > b;
            if (op == "inside") return v >= a && v <= b;
            return false;
        }
    };

    static const char* state_name(State s) {
        switch (s) {
            case State::Configured: return "configured";
            case State::Running:    return "running";
            case State::Paused:     return "paused";
            case State::Finished:   return "finished";
        }
        return "?";
    }

    bool debug_mode() const { return opt_.mode == Options::Mode::Debug; }

    // ── the run ──────────────────────────────────────────────────────────────

    void start_run() {
        if (debug_mode()) recipe_ = sim_.dump_settings();   // what a restart starts from
        error_.clear();
        if (!sim_.init()) {
            last_wall_ = 0.0;
            error_ = sim_.error();
            std::fprintf(stderr, "%s: %s\n", opt_.model, sim_.error());
            code_ = sim_.finish();
            state_ = State::Finished;
            drain_log();
            send_state();
            return;
        }
        run_began_ = clock::now();
        paused_for_ = 0.0;
        stop_at_ = 0;
        state_ = State::Running;
        resolve_all();
        send_state();
    }

    void step_once() {
        sim_.inputs() = typename Sim::Inputs{};   // as main.cpp holds them: at zero
        sampled_ = sim_.time();                   // the instant this tick samples
        sim_.tick();
        after_tick();
    }

    // The run's wall time, less the time it spent paused. A finished run
    // keeps the reading taken as it finished.
    double wall_time() const {
        if (state_ == State::Running) return seconds(clock::now() - run_began_) - paused_for_;
        if (state_ == State::Paused) return seconds(paused_at_ - run_began_) - paused_for_;
        if (state_ == State::Finished) return last_wall_;
        return 0.0;
    }

    void finish_run() {
        last_wall_ = wall_time();
        if (state_ == State::Paused) sim_.resume_realtime();
        code_ = sim_.finish();
        const char* e = sim_.error();
        error_ = e ? e : "";
        state_ = State::Finished;
        flush_updates();
        drain_log();
        send_state();
    }

    void pause_run() {
        if (state_ != State::Running) return;
        sim_.pause_realtime();
        paused_at_ = clock::now();
        state_ = State::Paused;
        stop_at_ = 0;
        flush_updates();
        send_state();
    }

    void resume_run(std::uint64_t until) {
        if (state_ != State::Paused) return;
        sim_.resume_realtime();
        paused_for_ += seconds(clock::now() - paused_at_);
        stop_at_ = until;
        state_ = State::Running;
        send_state();
    }

    // A fresh Sim, configured as the last run began; the old one finished.
    void restart() {
        if (state_ == State::Running || state_ == State::Paused) {
            sim_.stop("restarted from the monitor");
            finish_run();
        }
        sim_ = Sim{};
        sim_.log_capture(true);
        if (!sim_.load_settings(recipe_.c_str(), "restart")) error_ = sim_.error();
        else error_.clear();
        state_ = State::Configured;
        code_ = 0;
        sampled_ = 0.0;
        renew_handles();
        send_state();
        send_config(0);
    }

    // Handles belong to one Sim: a new one resolves them all again.
    void renew_handles() {
        handles_.clear();
        for (Viewer& v : viewers_) resolve(v, nullptr);
        for (Break& b : breaks_) {
            b.handle = handle_of(b.path);
            b.was = false;
        }
    }

    // ── after every tick ─────────────────────────────────────────────────────

    void after_tick() {
        for (Viewer& v : viewers_)
            for (Watch& w : v.watch) {
                ++w.n;
                if (w.text) continue;
                const double x = sim_.read(w.handle);
                w.last = x;
                if (std::isnan(x)) continue;   // shown as the last value, not in the band
                if (!w.seen) { w.lo = w.hi = x; w.seen = true; }
                w.lo = std::min(w.lo, x);
                w.hi = std::max(w.hi, x);
            }
        if (!breaks_.empty() && state_ == State::Running) {
)SESV"
    R"SESV(            for (Break& b : breaks_) {
                const double x = sim_.read(b.handle);
                const bool now = b.holds(x);
                if (now && !b.was && !sim_.done()) {
                    std::string m = "{\"type\":\"break\",\"id\":" + std::to_string(b.id) + ",";
                    put_key(m, "path"); put_string(m, b.path); m += ',';
                    put_key(m, "value"); put_number(m, x); m += ',';
                    put_key(m, "t"); put_number(m, sampled_); m += '}';
                    queue(0, m, false);
                    b.was = now;
                    pause_run();
                    break;
                }
                b.was = now;
            }
        }
        if (stop_at_ && sim_.tick_index() >= stop_at_ && state_ == State::Running && !sim_.done())
            pause_run();
        exchange(false);
    }

    // ── the exchange with the web thread ─────────────────────────────────────

    void queue(int conn, const std::string& text, bool droppable) {
        Outgoing o;
        o.conn = conn;
        o.droppable = droppable;
        o.text = text;
        pending_out_.push_back(std::move(o));
    }

    bool outbox_empty() {
        std::lock_guard<std::mutex> lock(shared_.m);
        return shared_.outbox.empty() && pending_out_.empty();
    }

    // Updates, health and the log go out at their own pace; commands come in,
    // to be handled by service() between frames and never in the middle of a
    // tick. While a run is going (`wait` false) the lock is only tried, and at
    // most every 2 ms: a busy web thread costs a tick nothing.
    void exchange(bool wait) {
        const clock::time_point now = clock::now();
        drain_log();
        for (Viewer& v : viewers_)
            if (now >= v.next) {
                send_update(v);
                v.next = now + std::chrono::duration_cast<clock::duration>(
                                   std::chrono::duration<double>(v.period));
            }
        if (now >= next_health_) {
            send_health();
            next_health_ = now + std::chrono::milliseconds(500);
        }
        if (!wait && now - last_exchange_ < std::chrono::milliseconds(2)) return;
        {
            std::unique_lock<std::mutex> lock(shared_.m, std::defer_lock);
            if (wait) lock.lock();
            else if (!lock.try_lock()) return;
            for (Command& c : shared_.inbox) commands_.push_back(std::move(c));
            shared_.inbox.clear();
            if (shared_.outbox.empty()) shared_.outbox.swap(pending_out_);
            else {
                for (Outgoing& o : pending_out_) shared_.outbox.push_back(std::move(o));
                pending_out_.clear();
            }
        }
        last_exchange_ = now;
    }

    void service() {
        std::vector<Command> in;
        in.swap(commands_);
        for (Command& c : in) handle(c);
    }

    void drain_log() {
        typename Sim::LogLine line;
        while (sim_.log_next(line)) {
            const int lv = static_cast<int>(line.level);
            // The console still gets every line it would have, as it would.
            std::fprintf(stderr, "[%12.6f] %-5s %s: %s\n", line.time, level_name(lv),
                         line.path.c_str(), line.text.c_str());
            std::string m = "{\"type\":\"log\",";
            put_key(m, "level"); put_string(m, level_name(lv)); m += ',';
            put_key(m, "path"); put_string(m, line.path); m += ',';
            put_key(m, "t"); put_number(m, line.time, 9); m += ',';
            put_key(m, "text"); put_string(m, line.text); m += '}';
            log_tail_.push_back(m);
            if (log_tail_.size() > 200) log_tail_.pop_front();
            queue(0, m, false);
        }
    }

    // ── messages to the browser ──────────────────────────────────────────────

    void send_update(Viewer& v) {
        bool any = false;
        std::string m = "{\"type\":\"update\",";
        put_key(m, "t"); put_number(m, sampled_, 12); m += ',';
        put_key(m, "ch"); m += '{';
        bool first = true;
        for (Watch& w : v.watch) {
            if (w.n == 0) continue;
            any = true;
            if (!first) m += ',';
            first = false;
            put_string(m, w.path);
            m += ':';
            if (w.text) {
                const char* s = sim_.read_text(w.handle);
                put_string(m, s ? s : "");
            } else {
                const double nan = std::numeric_limits<double>::quiet_NaN();
                m += '[';
                put_sample(m, w.last); m += ',';
                put_sample(m, w.seen ? w.lo : nan); m += ',';
                put_sample(m, w.seen ? w.hi : nan); m += ']';
            }
            w.n = 0;
            w.seen = false;
        }
        m += "}}";
        if (any) queue(v.id, m, true);
    }

    void flush_updates() {
        for (Viewer& v : viewers_) send_update(v);
    }

    // The current values, as one update, for a viewer who has just chosen
    // them while nothing is ticking. A running run needs none: its next
    // update is a period away. A handle taken since the last tick reads NaN
    // until a tick samples it (section 14.1), so a NaN is left out rather
    // than shown as the channel's value.
    void send_snapshot(Viewer& v) {
        if (state_ != State::Paused && state_ != State::Finished) return;
        for (Watch& w : v.watch) {
            if (w.text) { w.n = 1; continue; }
            const double x = sim_.read(w.handle);
            if (std::isnan(x)) continue;
            w.n = 1;
            w.last = w.lo = w.hi = x;
            w.seen = true;
        }
        send_update(v);
    }

    void send_health() {
        std::string m = "{\"type\":\"health\",";
        put_key(m, "state"); put_string(m, state_name(state_)); m += ',';
        put_key(m, "t"); put_number(m, sampled_, 12); m += ',';
        put_key(m, "tick"); m += std::to_string(sim_.tick_index()); m += ',';
        put_key(m, "ticks"); m += sim_.tick_count() == UINT64_MAX ? "null" : std::to_string(sim_.tick_count()); m += ',';
        put_key(m, "wall"); put_number(m, wall_time(), 9); m += ',';
        put_key(m, "frame"); m += std::to_string(frame_); m += ',';
        const typename Sim::RealtimeStats r = sim_.realtime_stats();
        put_key(m, "rt"); m += '{';
        put_key(m, "util"); put_number(m, r.utilization, 6); m += ',';
        put_key(m, "overrun_pct"); put_number(m, r.overrun_pct, 6); m += ',';
        put_key(m, "lag"); put_number(m, r.lag, 6); m += ',';
        put_key(m, "frames"); m += std::to_string(r.frames); m += ',';
        put_key(m, "overruns"); m += std::to_string(r.overruns); m += "}}";
        queue(0, m, true);
    }

    void send_state() {
        std::string m = "{\"type\":\"state\",";
        put_key(m, "state"); put_string(m, state_name(state_)); m += ',';
        put_key(m, "t"); put_number(m, sampled_, 12); m += ',';
        put_key(m, "tick"); m += std::to_string(sim_.tick_index()); m += ',';
        put_key(m, "ticks"); m += sim_.tick_count() == UINT64_MAX ? "null" : std::to_string(sim_.tick_count()); m += ',';
        put_key(m, "frame"); m += std::to_string(frame_); m += ',';
        put_key(m, "wall"); put_number(m, wall_time(), 9); m += ',';
        put_key(m, "code"); m += std::to_string(code_); m += ',';
        put_key(m, "error"); put_string(m, error_); m += '}';
        queue(0, m, false);
        next_health_ = clock::now();
    }

    // The configuration a browser edits: the settings, the recipe and the
    // channels. Sent on connect and after every change.
    std::string config_body() {
        std::string m;
        put_key(m, "settings"); m += '[';
        bool first = true;
        for (const typename Sim::SettingInfo& s : sim_.settings_list()) {
            if (!first) m += ',';
            first = false;
            m += '{';
            put_key(m, "p"); put_string(m, s.path); m += ',';
            put_key(m, "k");
            put_string(m, s.kind == Sim::SettingKind::Setting ? "setting"
                          : s.kind == Sim::SettingKind::Run   ? "run" : "initial");
            m += ',';
            put_key(m, "u"); put_string(m, s.unit); m += ',';
            put_key(m, "ty"); put_string(m, s.type); m += ',';
            put_key(m, "v"); put_number(m, s.value); m += ',';
            put_key(m, "x"); put_string(m, s.text); m += ',';
            put_key(m, "s"); m += s.structural ? "true" : "false"; m += ',';
            put_key(m, "l"); m += s.linked ? "true" : "false"; m += '}';
        }
        m += "],";
        put_key(m, "channels"); m += '[';
        first = true;
        for (const typename Sim::ChannelInfo& c : sim_.channels_list()) {
            if (!first) m += ',';
            first = false;
            m += '{';
            put_key(m, "p"); put_string(m, c.path); m += ',';
            put_key(m, "u"); put_string(m, c.unit); m += ',';
            put_key(m, "r"); m += c.selected ? "true" : "false"; m += '}';
        }
        m += "],";
        put_key(m, "dump"); put_string(m, sim_.dump_settings()); m += ',';
        put_key(m, "inputs"); put_string(m, sim_.inputs_file()); m += ',';
        put_key(m, "record"); put_string(m, sim_.record_file());
        return m;
    }

    void send_config(int conn) {
        queue(conn, "{\"type\":\"config\"," + config_body() + "}", false);
    }

    void send_hello(int conn) {
        std::string m = "{\"type\":\"hello\",";
        put_key(m, "model"); put_string(m, opt_.model); m += ',';
        put_key(m, "mode"); put_string(m, debug_mode() ? "debug" : "monitor"); m += ',';
        put_key(m, "step"); put_number(m, Sim::step_seconds); m += ',';
        m += config_body();
        m += '}';
        queue(conn, m, false);
        for (const std::string& line : log_tail_) queue(conn, line, false);
        send_state();
    }

    void answer(int conn, const Json& msg, const std::string& error,
                const std::string& data = std::string()) {
        std::string m = "{\"type\":\"reply\",";
        put_key(m, "id"); put_number(m, msg.num("id", 0)); m += ',';
        put_key(m, "cmd"); put_string(m, msg.str("cmd")); m += ',';
        put_key(m, "ok"); m += error.empty() ? "true" : "false";
        if (!error.empty()) { m += ','; put_key(m, "error"); put_string(m, error); }
        if (!data.empty()) { m += ','; put_key(m, "data"); put_string(m, data); }
        m += '}';
        queue(conn, m, false);
    }

    // ── the channels a viewer watches ────────────────────────────────────────

    int handle_of(const std::string& path) {
        const auto it = handles_.find(path);
        if (it != handles_.end()) return it->second;
        const int h = sim_.channel_handle(path.c_str());
        if (h >= 0) handles_[path] = h;   // a handle is resolved once (section 14.1)
        return h;
    }

    // The viewer's patterns, expanded against the channel table; false and
    // a reason if one names nothing.
    bool resolve(Viewer& v, std::string* why) {
        std::vector<Watch> out;
        std::vector<std::string> seen;
        const std::vector<typename Sim::ChannelInfo> table = sim_.channels_list();
        for (const std::string& p : v.patterns) {
            std::vector<std::pair<std::string, std::string>> hits;   // path, unit
            if (is_pattern(p)) {
                const std::vector<std::string> pat = segments(p);
                for (const typename Sim::ChannelInfo& c : table)
                    if (path_matches(pat, 0, segments(c.path), 0)) hits.emplace_back(c.path, c.unit);
            } else {
                std::string unit;
                for (const typename Sim::ChannelInfo& c : table)
                    if (c.path == p) unit = c.unit;
                hits.emplace_back(p, unit);
            }
)SESV"
    R"SESV(            if (hits.empty()) {
                if (why) *why = p + ": the pattern matches no channel";
                return false;
            }
            for (const auto& hit : hits) {
                if (std::find(seen.begin(), seen.end(), hit.first) != seen.end()) continue;
                Watch w;
                w.path = hit.first;
                w.handle = handle_of(hit.first);
                if (w.handle < 0) {
                    if (why) *why = sim_.error();
                    return false;
                }
                w.text = hit.second.compare(0, 6, "string") == 0;
                seen.push_back(hit.first);
                out.push_back(std::move(w));
            }
        }
        v.watch = std::move(out);
        return true;
    }

    void resolve_all() {
        for (Viewer& v : viewers_) resolve(v, nullptr);
        for (Break& b : breaks_) b.handle = handle_of(b.path);
    }

    Viewer* viewer(int id) {
        for (Viewer& v : viewers_)
            if (v.id == id) return &v;
        return nullptr;
    }

    // ── commands ─────────────────────────────────────────────────────────────

    void handle(Command& c) {
        if (c.kind == Command::Kind::Open) {
            Viewer v;
            v.id = c.conn;
            viewers_.push_back(std::move(v));
            send_hello(c.conn);
            return;
        }
        if (c.kind == Command::Kind::Closed) {
            viewers_.erase(std::remove_if(viewers_.begin(), viewers_.end(),
                                          [&](const Viewer& v) { return v.id == c.conn; }),
                           viewers_.end());
            return;
        }
        const Json& m = c.msg;
        const std::string cmd = m.str("cmd");
        Viewer* v = viewer(c.conn);
        if (!v) return;

        // What any viewer may do: choose what to watch, and read.
        if (cmd == "subscribe") {
            Viewer trial = *v;
            trial.patterns.clear();
            if (const Json* ps = m.get("patterns"))
                for (const Json& p : ps->a)
                    if (p.t == Json::T::Str && !p.s.empty()) trial.patterns.push_back(p.s);
            const double hz = m.num("hz", 1.0 / v->period);
            trial.period = 1.0 / std::min(std::max(hz, 0.5), 30.0);
            std::string why;
            if (!resolve(trial, &why)) { answer(c.conn, m, why); return; }
            *v = std::move(trial);
            answer(c.conn, m, "");
            send_snapshot(*v);
            return;
        }
        if (cmd == "dump") { answer(c.conn, m, "", sim_.dump_settings()); return; }
        if (cmd == "list") { answer(c.conn, m, "", sim_.list_signals()); return; }

        if (!debug_mode()) {
            answer(c.conn, m, "read-only: this run is watched with --monitor");
            return;
        }

        // ── debug: the run ───────────────────────────────────────────────────
        if (cmd == "start") {
            if (state_ != State::Configured) { answer(c.conn, m, "the run has already started"); return; }
            start_run();
            if (state_ == State::Running && m.flag("paused")) pause_run();
            answer(c.conn, m, state_ == State::Finished ? error_ : std::string());
            return;
        }
        if (cmd == "pause") {
            if (state_ != State::Running) { answer(c.conn, m, "the run is not running"); return; }
            pause_run();
            answer(c.conn, m, "");
            return;
        }
        if (cmd == "resume" || cmd == "step" || cmd == "run_to") {
            if (state_ != State::Paused) { answer(c.conn, m, "the run is not paused"); return; }
            std::uint64_t until = 0;
            if (cmd == "step") {
                const double n = m.num("n", 1.0);
                if (!(n >= 1.0)) { answer(c.conn, m, "step: n must be at least 1"); return; }
                until = sim_.tick_index() + static_cast<std::uint64_t>(n);
            } else if (cmd == "run_to") {
                const double t = m.num("t", -1.0);
                const double k = std::ceil(t / Sim::step_seconds - 1e-9);
                if (!(k > static_cast<double>(sim_.tick_index()))) {
                    answer(c.conn, m, "run_to: that time has already passed");
                    return;
                }
                until = static_cast<std::uint64_t>(k);
            }
            if (cmd == "step") {
                // A step is not paced: it is a look, not a run. A breakpoint
                // on the way still stops it.
                resume_run(until);
                while (state_ == State::Running && !sim_.done()) step_once();
                if (state_ == State::Running) finish_run();
                answer(c.conn, m, "");
                return;
            }
            resume_run(until);
            answer(c.conn, m, "");
            return;
        }
        if (cmd == "stop") {
            if (state_ != State::Running && state_ != State::Paused) {
                answer(c.conn, m, "no run is going");
                return;
            }
            sim_.stop("stopped from the monitor");
            finish_run();
            answer(c.conn, m, "");
            return;
        }
        if (cmd == "restart") { restart(); answer(c.conn, m, ""); return; }
        if (cmd == "quit")    { quit_ = true; answer(c.conn, m, ""); return; }

        // ── debug: breakpoints ───────────────────────────────────────────────
        if (cmd == "arm") {
            Break b;
            b.id = static_cast<int>(m.num("bid", 0));
            b.path = m.str("path");
            b.op = m.str("op");
            b.a = m.num("a", 0.0);
            b.b = m.num("b", 0.0);
            static const char* const ops[] = {">", ">=", "<", "<=", "outside", "inside"};
            if (std::find(std::begin(ops), std::end(ops), b.op) == std::end(ops)) {
                answer(c.conn, m, "arm: op is one of > >= < <= outside inside");
                return;
            }
            b.handle = handle_of(b.path);
            if (b.handle < 0) { answer(c.conn, m, sim_.error()); return; }
            b.was = state_ != State::Configured && b.holds(sim_.read(b.handle));
            breaks_.erase(std::remove_if(breaks_.begin(), breaks_.end(),
                                         [&](const Break& x) { return x.id == b.id; }),
                          breaks_.end());
            breaks_.push_back(b);
            answer(c.conn, m, "");
            return;
        }
        if (cmd == "disarm") {
            const int id = static_cast<int>(m.num("bid", 0));
            breaks_.erase(std::remove_if(breaks_.begin(), breaks_.end(),
                                         [&](const Break& x) { return x.id == id; }),
                          breaks_.end());
            answer(c.conn, m, "");
            return;
        }

        // ── debug: configuration, before Start ───────────────────────────────
        if (cmd == "set" || cmd == "load" || cmd == "inputs" || cmd == "record" ||
            cmd == "unrecord" || cmd == "record_file" || cmd == "realtime") {
            if (state_ != State::Configured) {
                answer(c.conn, m, "settings are fixed once a run has begun: restart to change them");
                return;
            }
            std::string error;
            if (cmd == "set") {
                const std::string path = m.str("path"), value = m.str("value");
                const typename Sim::Cut cut = m.flag("detach") ? Sim::Cut::Detach : Sim::Cut::None;
                if (!sim_.set(path.c_str(), value.c_str(), cut)) error = sim_.error();
            } else if (cmd == "load") {
                // A refused source stands until the Sim is gone (section 14.1),
                // so a refusal here goes back to the Sim as it was.
                const std::string before = sim_.dump_settings();
                const std::string text = m.str("text"), origin = m.str("origin", "monitor");
                if (!sim_.load_settings(text.c_str(), origin.c_str())) {
                    error = sim_.error();
                    sim_ = Sim{};
                    sim_.log_capture(true);
                    sim_.load_settings(before.c_str(), "monitor");
                    renew_handles();
                }
            } else if (cmd == "inputs") {
                if (!sim_.inputs_file(m.str("file").c_str())) error = sim_.error();
            } else if (cmd == "record") {
                if (!sim_.record(m.str("path").c_str())) error = sim_.error();
            } else if (cmd == "unrecord") {
                if (!sim_.unrecord(m.str("path").c_str())) error = sim_.error();
            } else if (cmd == "record_file") {
                if (!sim_.record_file(m.str("file").c_str())) error = sim_.error();
            } else if (cmd == "realtime") {
                const double sync = m.num("sync", 0.0);
                const double n = std::round(sync / Sim::step_seconds);
                if (sync == 0.0) frame_ = 0;
                else if (!(sync > 0.0) || n < 1.0 ||
                         std::fabs(n * Sim::step_seconds - sync) > 1e-9 * sync)
                    error = "realtime: not a whole number of steps";
                else frame_ = static_cast<std::uint64_t>(n);
            }
            answer(c.conn, m, error);
            send_config(0);
            send_state();
            for (Viewer& w : viewers_) resolve(w, nullptr);
            return;
        }
        answer(c.conn, m, "unknown command: " + cmd);
    }

    Sim&            sim_;
    const Options&  opt_;
    Shared&         shared_;
    std::uint64_t   frame_;            // ticks between sync_realtime(); 0 flat out
    State           state_ = State::Configured;
    int             code_ = 0;
    std::string     error_;
    std::string     recipe_;
    bool            quit_ = false;
    std::uint64_t   stop_at_ = 0;      // pause when tick_index() reaches it
    clock::time_point run_began_ = clock::now();
    clock::time_point paused_at_ = clock::now();
    double          paused_for_ = 0.0;
    double          last_wall_ = 0.0;
    double          sampled_ = 0.0;    // s, the instant the last tick sampled
    clock::time_point next_health_ = clock::now();
    clock::time_point last_exchange_ = clock::now();
    std::vector<Viewer> viewers_;
    std::vector<Break>  breaks_;
    std::map<std::string, int> handles_;
    std::deque<std::string> log_tail_;
    std::vector<Outgoing> pending_out_;
    std::vector<Command>  commands_;   // taken in, not yet handled
};

// The page, in pieces no longer than a compiler takes in one literal.
inline std::string page() {
    static const char* const parts[] = {
@PAGE_CHUNKS@
    };
    std::string p;
    for (const char* part : parts) p += part;
    return p;
}

#if defined(_WIN32)
struct Winsock {
    bool ok;
    Winsock() {
        WSADATA w;
        ok = WSAStartup(MAKEWORD(2, 2), &w) == 0;
    }
    ~Winsock() {
        if (ok) WSACleanup();
    }
};
#else
struct Winsock {
    bool ok = true;
};
#endif

// Only the usual loopback address counts as this machine alone. Anything
// else, another loopback address included, gets a token.
inline bool local_host(const std::string& h) { return h == "127.0.0.1"; }

}  // namespace detail

// ─── The one call main.cpp makes ─────────────────────────────────────────────
//
// `frame` is main.cpp's: the ticks between sync_realtime() calls, or 0 for a
// run that goes flat out. Returns what main() should: the run's exit code,
)SESV"
    R"SESV(// or 2 when the monitor could not start.
template <class Sim>
int run(Sim& sim, const Options& given, std::uint64_t frame) {
    Options opt = given;
    if (opt.error.empty() && opt.mode == Options::Mode::Off)
        opt.error = "--token and --token-file go with --debug or --monitor";
    if (!opt.error.empty()) {
        std::fprintf(stderr, "%s: %s\n", opt.model, opt.error.c_str());
        return 2;
    }
    detail::Winsock winsock;
    if (!winsock.ok) {
        std::fprintf(stderr, "%s: cannot start Winsock\n", opt.model);
        return 2;
    }
    // Off this machine, nobody watches without the token: one is made up
    // when none was given, and printed in the address.
    const bool made = opt.token.empty() && !detail::local_host(opt.host);
    if (made) opt.token = detail::make_token();

    detail::Shared shared;
    detail::WebServer web(shared, opt, detail::page().c_str());
    std::string why;
    if (!web.listen(why)) {
        std::fprintf(stderr, "%s: %s\n", opt.model, why.c_str());
        return 2;
    }
    std::string where = opt.host;
    if (where == "0.0.0.0") {
        char name[256] = {0};
        where = gethostname(name, sizeof name - 1) == 0 && name[0] ? name : "localhost";
    }
    std::string url = "http://" + where + ":" + std::to_string(opt.port) + "/";
    if (made) url += "?t=" + opt.token;
    std::fprintf(stderr, "%s: %s at %s%s\n", opt.model,
                 opt.mode == Options::Mode::Debug ? "debugging" : "monitoring", url.c_str(),
                 !made && !opt.token.empty() ? " (add ?t= and your token)" : "");
    std::fflush(stderr);
    web.start();
    int code = 0;
    {
        detail::Host<Sim> host(sim, opt, shared, frame);
        code = opt.mode == Options::Mode::Debug ? host.debug() : host.monitor();
    }
    web.stop();
    return code;
}

}  // namespace se_serve

#endif  // SE_SERVE_HPP
)SESV";

const char kMonitorPage[] =
    R"SEPAGE(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>sim monitor</title>
<style>
/* The web monitor's page (section 14.3): the same bytes for every model. It
   learns the model over its WebSocket; nothing here is generated. */
:root {
  --bg: #f6f7f9; --panel: #ffffff; --ink: #1d2330; --muted: #667085; --line: #e2e5ea;
  --accent: #2563eb; --band: rgba(37, 99, 235, 0.16); --grid: #eceef2;
  --ok: #16a34a; --warn: #d97706; --bad: #dc2626; --pause: #7c3aed;
  --mono: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace;
}
@media (prefers-color-scheme: dark) {
  :root {
    --bg: #0f1218; --panel: #171b23; --ink: #e5e8ee; --muted: #8b93a3; --line: #2a303b;
    --accent: #60a5fa; --band: rgba(96, 165, 250, 0.20); --grid: #222833;
    --ok: #4ade80; --warn: #fbbf24; --bad: #f87171; --pause: #a78bfa;
  }
}
* { box-sizing: border-box; }
html, body { margin: 0; height: 100%; }
body { background: var(--bg); color: var(--ink); font: 13px/1.4 system-ui, -apple-system, "Segoe UI", sans-serif; }
button, input, select, textarea { font: inherit; color: inherit; }
button { background: var(--panel); border: 1px solid var(--line); border-radius: 6px; padding: 4px 10px; cursor: pointer; }
button:hover:not(:disabled) { border-color: var(--accent); }
button:disabled { opacity: 0.4; cursor: default; }
button.primary { background: var(--accent); border-color: var(--accent); color: #fff; }
input, select, textarea { background: var(--bg); border: 1px solid var(--line); border-radius: 6px; padding: 3px 6px; }
input:focus, select:focus, textarea:focus { outline: 2px solid var(--accent); outline-offset: -1px; }
.mono { font-family: var(--mono); }
.muted { color: var(--muted); }

header { display: flex; flex-wrap: wrap; align-items: center; gap: 8px 18px; padding: 8px 16px; background: var(--panel); border-bottom: 1px solid var(--line); }
header h1 { font-size: 15px; margin: 0; }
.badge { font-size: 11px; font-weight: 600; letter-spacing: 0.04em; text-transform: uppercase; padding: 2px 8px; border-radius: 99px; border: 1px solid var(--line); }
.state-running { color: var(--ok); border-color: var(--ok); }
.state-paused { color: var(--pause); border-color: var(--pause); }
.state-finished { color: var(--muted); }
.state-configured { color: var(--warn); border-color: var(--warn); }
.state-bad { color: var(--bad); border-color: var(--bad); }
.stat { display: flex; flex-direction: column; min-width: 70px; }
.stat b { font-family: var(--mono); font-weight: 500; }
.stat span { font-size: 11px; color: var(--muted); }
.progress { width: 120px; height: 4px; background: var(--grid); border-radius: 2px; overflow: hidden; }
.progress div { height: 100%; width: 0; background: var(--accent); }
.dot { width: 9px; height: 9px; border-radius: 50%; background: var(--bad); display: inline-block; }
.dot.on { background: var(--ok); }
.grow { flex: 1; }
#banner { display: none; padding: 8px 16px; background: var(--panel); border-bottom: 1px solid var(--line); }
#banner.show { display: block; }
#banner.bad { color: var(--bad); }

main { display: grid; grid-template-columns: 300px 1fr; height: calc(100% - 52px); }
aside { border-right: 1px solid var(--line); background: var(--panel); display: flex; flex-direction: column; min-height: 0; }
.tabs { display: flex; border-bottom: 1px solid var(--line); }
.tabs button { flex: 1; border: 0; border-radius: 0; background: transparent; padding: 8px 4px; border-bottom: 2px solid transparent; }
.tabs button.on { border-bottom-color: var(--accent); color: var(--accent); }
.tab { display: none; overflow: auto; padding: 10px; flex: 1; min-height: 0; }
.tab.on { display: block; }
.row { display: flex; gap: 6px; align-items: center; margin: 4px 0; }
.row input[type=text], .row input:not([type]) { flex: 1; min-width: 0; }
label.check { display: flex; gap: 6px; align-items: center; padding: 2px 0; cursor: pointer; word-break: break-all; }
label.check .u { color: var(--muted); font-size: 11px; margin-left: auto; white-space: nowrap; }
h3 { font-size: 11px; text-transform: uppercase; letter-spacing: 0.05em; color: var(--muted); margin: 14px 0 6px; }
h3:first-child { margin-top: 2px; }

section.work { overflow: auto; padding: 12px 16px; min-width: 0; }
.toolbar { display: flex; flex-wrap: wrap; gap: 6px; align-items: center; margin-bottom: 10px; }
.toolbar .sep { width: 1px; height: 22px; background: var(--line); margin: 0 4px; }
.charts { display: grid; grid-template-columns: repeat(auto-fill, minmax(420px, 1fr)); gap: 10px; }
.chart { background: var(--panel); border: 1px solid var(--line); border-radius: 8px; padding: 8px 10px 4px; }
.chart.alarm { border-color: var(--bad); box-shadow: 0 0 0 1px var(--bad) inset; }
.chart .title { display: flex; gap: 8px; align-items: baseline; }
.chart .title b { font-family: var(--mono); font-weight: 500; word-break: break-all; }
.chart .title .v { margin-left: auto; font-family: var(--mono); }
.chart canvas { width: 100%; height: 150px; display: block; cursor: crosshair; }
.empty { color: var(--muted); padding: 30px; text-align: center; border: 1px dashed var(--line); border-radius: 8px; }

table { border-collapse: collapse; width: 100%; }
th, td { text-align: left; padding: 4px 6px; border-bottom: 1px solid var(--line); vertical-align: middle; }
th { font-weight: 600; color: var(--muted); font-size: 11px; text-transform: uppercase; letter-spacing: 0.04em; }
td.num { font-family: var(--mono); text-align: right; white-space: nowrap; }
tr.alarm td { color: var(--bad); }
.limit { display: flex; gap: 4px; align-items: center; }
.limit select { padding: 1px 2px; }
.limit input { width: 70px; }
#settable td input { width: 100%; }
#settable td.p { font-family: var(--mono); word-break: break-all; }
.tag { font-size: 10px; color: var(--muted); border: 1px solid var(--line); border-radius: 4px; padding: 0 4px; margin-left: 4px; }
#log { font-family: var(--mono); font-size: 12px; white-space: pre-wrap; word-break: break-all; }
#log .warn { color: var(--warn); }
#log .error { color: var(--bad); }
#log .trace, #log .debug { color: var(--muted); }
pre.dump { font-family: var(--mono); font-size: 12px; background: var(--bg); border: 1px solid var(--line); border-radius: 6px; padding: 8px; overflow: auto; max-height: 360px; white-space: pre; }
textarea { width: 100%; min-height: 110px; font-family: var(--mono); font-size: 12px; }
.err { color: var(--bad); }
.debug-only { display: none; }
body.debug .debug-only { display: revert; }
body.debug button.debug-only, body.debug .tabs button.debug-only { display: inline-block; }

@media (max-width: 760px) {
  main { grid-template-columns: 1fr; height: auto; }
  aside { border-right: 0; border-bottom: 1px solid var(--line); max-height: 50vh; }
  .charts { grid-template-columns: 1fr; }
  section.work { padding: 12px 16px; }
}
</style>
</head>
<body>
<header>
  <h1 id="model">connecting…</h1>
  <span class="badge" id="mode">-</span>
  <span class="badge" id="state">-</span>
  <div class="stat"><b id="simt">-</b><span>sim time</span></div>
  <div class="stat"><div class="progress"><div id="prog"></div></div><span id="progtext">-</span></div>
  <div class="stat"><b id="wall">-</b><span>wall time</span></div>
  <div class="stat" id="rtbox"><b id="rt">-</b><span>utilization · overruns</span></div>
  <div class="stat"><b id="alarms">0</b><span>alarms</span></div>
  <div class="grow"></div>
  <span class="muted" id="connlabel">offline</span><span class="dot" id="conn"></span>
</header>
<div id="banner"></div>
<main>
  <aside>
    <div class="tabs">
      <button data-tab="channels" class="on">Channels</button>
      <button data-tab="run" class="debug-only">Run</button>
      <button data-tab="settings" class="debug-only">Settings</button>
      <button data-tab="logtab">Log</button>
    </div>
    <div class="tab on" id="channels">
      <div class="row"><input id="filter" placeholder="filter channels"></div>
      <div class="row"><input id="pattern" placeholder="pattern, e.g. ctl.out.* or **.state.*"><button id="addpat">Add</button></div>
      <div id="patterns"></div>
      <div id="chanlist"></div>
    </div>
    <div class="tab" id="run">
      <h3>Run length</h3>
      <div class="row"><input id="duration" placeholder="e.g. 20 (s)"><button id="setdur">Set</button></div>
      <h3>Real time</h3>
      <div class="row"><input id="sync" placeholder="frame, e.g. 0.01; blank: flat out"><button id="setsync">Set</button></div>
      <h3>Inputs file</h3>
      <div class="row"><input id="inputs" placeholder="drive.csv; blank: none"><button id="setinputs">Set</button></div>
      <h3>Recording</h3>
      <div class="row"><input id="recfile" placeholder="file"><button id="setrec">Set</button></div>
      <div class="row"><input id="recpat" placeholder="channel or pattern"><button id="recadd">Record</button><button id="recdel">Drop</button></div>
      <h3>Load settings</h3>
      <textarea id="loadtext" placeholder="lines of a sim (section 13): settings, record, log, inputs"></textarea>
      <div class="row"><input type="file" id="loadfile" accept=".se-sim,.txt"><button id="loadbtn">Load</button></div>
      <h3>The recipe <button id="copydump" style="float:right">Copy</button></h3>
      <pre class="dump" id="dump"></pre>
    </div>
    <div class="tab" id="settings">
      <div class="row"><input id="sfilter" placeholder="filter settings"></div>
      <table id="settable"><thead><tr><th>Path</th><th>Value</th></tr></thead><tbody></tbody></table>
    </div>
    <div class="tab" id="logtab"><div id="log"></div></div>
  </aside>
  <section class="work">
    <div class="toolbar">
      <button class="debug-only primary" id="b-start">Start</button>
      <button class="debug-only" id="b-startp">Start paused</button>
      <button class="debug-only" id="b-pause">Pause</button>
      <button class="debug-only" id="b-resume">Resume</button>
      <span class="debug-only"><input id="stepn" value="1" size="5" title="ticks"> <button id="b-step">Step</button></span>
      <span class="debug-only"><input id="runto" placeholder="t (s)" size="7"> <button id="b-runto">Run to</button></span>
      <button class="debug-only" id="b-stop">Stop</button>
      <button class="debug-only" id="b-restart">Restart</button>
      <button class="debug-only" id="b-quit">Shut down</button>
      <span class="sep debug-only"></span>
      <label>Window <select id="win"><option value="5">5 s</option><option value="10" selected>10 s</option><option value="30">30 s</option><option value="60">60 s</option><option value="300">5 min</option><option value="0">all</option></select></label>
      <label>Rate <select id="hz"><option>2</option><option>5</option><option selected>10</option><option>20</option></select> Hz</label>
      <span class="err" id="cmderr"></span>
    </div>
    <div class="charts" id="charts"><div class="empty">Pick channels on the left to watch them.</div></div>
    <h3>Values</h3>
    <table id="values"><thead><tr><th>Channel</th><th style="text-align:right">Last</th><th style="text-align:right">Min</th><th style="text-align:right">Max</th><th>Limit</th></tr></thead><tbody></tbody></table>
  </section>
</main>
<script>
"use strict";
const $ = (id) => document.getElementById(id);
const token = new URLSearchParams(location.search).get("t");

let ws = null, nextId = 1, live = false, ended = false;
let hello = null, mode = "monitor", step = 0, state = "-", ticks = 0, frame = 0;
let channels = [], settings = [];
let latest = 0;                 // s, the newest sample's instant
const series = new Map();       // path -> what is drawn for it
let wanted = [];                // what is subscribed: paths and patterns, in order
let patterns = [];              // the patterns among them
let cursorT = null, dirty = true;
let breakId = 1;

)SEPAGE"
    R"SEPAGE(// ── the connection ──────────────────────────────────────────────────────────
function connect() {
  const url = (location.protocol === "https:" ? "wss://" : "ws://") + location.host + "/ws" +
              (token ? "?t=" + encodeURIComponent(token) : "");
  ws = new WebSocket(url);
  ws.onopen = () => { live = true; showConn(); };
  ws.onclose = () => {
    live = false; showConn();
    if (ended) { banner("The program has ended. This page shows the run as it last saw it.", false); return; }
    setTimeout(connect, 1000);
  };
  ws.onmessage = (e) => receive(JSON.parse(e.data));
}
function send(cmd, args) {
  if (!ws || ws.readyState !== 1) return;
  ws.send(JSON.stringify(Object.assign({ id: nextId++, cmd }, args || {})));
}
function showConn() {
  $("conn").classList.toggle("on", live);
  $("connlabel").textContent = live ? "live" : (ended ? "ended" : "offline");
}
function banner(text, bad) {
  const b = $("banner");
  b.textContent = text || "";
  b.className = text ? "show" + (bad ? " bad" : "") : "";
}

function receive(m) {
  switch (m.type) {
    case "hello":
      hello = m; mode = m.mode; step = m.step;
      document.body.classList.toggle("debug", mode === "debug");
      document.title = m.model + " · " + mode;
      $("model").textContent = m.model;
      $("mode").textContent = mode;
      takeConfig(m);
      if (wanted.length) subscribe();
      break;
    case "config": takeConfig(m); break;
    case "state": takeState(m); break;
    case "health": takeHealth(m); break;
    case "update": takeUpdate(m); break;
    case "log": addLog(m); break;
    case "break":
      banner("Breakpoint: " + m.path + " = " + fmt(m.value) + " at t = " + fmt(m.t) + " s", false);
      break;
    case "reply":
      $("cmderr").textContent = m.ok ? "" : m.error;
      if (m.ok && m.cmd === "copy") break;
      break;
  }
}

// ── the model's configuration ───────────────────────────────────────────────
function takeConfig(m) {
  channels = m.channels || [];
  settings = m.settings || [];
  $("dump").textContent = m.dump || "";
  $("inputs").value = m.inputs || "";
  $("recfile").value = m.record || "";
  const dur = settings.find((s) => s.p === "sim.duration");
  if (dur && document.activeElement !== $("duration")) $("duration").value = dur.v != null ? fmt(dur.v) + " (s)" : "";
  renderChannels();
  renderSettings();
}

function takeState(m) {
  const was = state;
  state = m.state; ticks = m.ticks; frame = m.frame;
  if (state === "configured" && was !== "configured") clearData();
  if (typeof m.wall === "number") $("wall").textContent = fmt(m.wall, 4) + " s";
  const pill = $("state");
  pill.textContent = state + (state === "finished" && m.code ? " · failed" : "");
  pill.className = "badge state-" + (state === "finished" && m.code ? "bad" : state);
  if (state === "finished") {
    if (mode === "monitor") ended = true;
    banner(m.error ? "Run " + (m.code ? "failed" : "ended") + ": " + m.error : "", !!m.code);
  } else if (state === "running") {
    banner("");
  } else if (state === "configured") {
    banner(m.error ? m.error : "", !!m.error);
  }
  if (document.activeElement !== $("sync")) $("sync").value = frame ? fmt(frame * step) : "";
  setButtons();
  renderSettings();
}

function takeHealth(h) {
  $("simt").textContent = fmt(h.t, 4) + " s";
  const total = (h.ticks || 0) * step;
  const pct = total > 0 ? Math.min(100, 100 * (h.t + step) / total) : 0;
  $("prog").style.width = pct.toFixed(1) + "%";
  $("progtext").textContent = h.ticks != null ? "of " + fmt(total, 4) + " s" : "no end";
  $("wall").textContent = fmt(h.wall, 4) + " s";
  const paced = h.frame > 0 && h.rt.frames > 0;
  $("rt").textContent = paced ? h.rt.util.toFixed(1) + "% · " + h.rt.overruns : (h.frame > 0 ? "-" : "flat out");
  if (h.state !== state) takeState({ state: h.state, ticks: h.ticks, frame: h.frame, code: 0, error: "" });
}

function setButtons() {
  const on = (id, yes) => { $(id).disabled = !yes; };
  on("b-start", state === "configured");
  on("b-startp", state === "configured");
  on("b-pause", state === "running");
  on("b-resume", state === "paused");
  on("b-step", state === "paused");
  on("b-runto", state === "paused");
  on("b-stop", state === "running" || state === "paused");
  on("b-restart", state !== "-");
  const edit = state === "configured";
  for (const id of ["setdur", "setsync", "setinputs", "setrec", "recadd", "recdel", "loadbtn"]) on(id, edit);
}

// ── channels ────────────────────────────────────────────────────────────────
function renderChannels() {
  const f = $("filter").value.trim().toLowerCase();
  const list = $("chanlist");
  list.textContent = "";
  let shown = 0;
  for (const c of channels) {
    if (f && !c.p.toLowerCase().includes(f)) continue;
    if (++shown > 600) { list.append(note("… " + (channels.length - 600) + " more: filter to see them")); break; }
    const l = document.createElement("label");
    l.className = "check";
    const box = document.createElement("input");
    box.type = "checkbox";
    box.checked = wanted.includes(c.p);
    box.onchange = () => toggle(c.p, box.checked);
    const name = document.createElement("span");
    name.className = "mono";
    name.textContent = c.p;
    const u = document.createElement("span");
    u.className = "u";
    u.textContent = c.u === "-" ? "" : c.u;
    l.append(box, name, u);
    list.append(l);
  }
  const pl = $("patterns");
  pl.textContent = "";
  for (const p of patterns) {
    const r = document.createElement("div");
    r.className = "row";
    const name = document.createElement("span");
    name.className = "mono grow";
    name.textContent = p;
    const x = document.createElement("button");
    x.textContent = "Remove";
    x.onclick = () => { patterns = patterns.filter((q) => q !== p); wanted = wanted.filter((q) => q !== p); subscribe(); renderChannels(); };
    r.append(name, x);
    pl.append(r);
  }
}
function note(text) { const d = document.createElement("div"); d.className = "muted"; d.textContent = text; return d; }
function toggle(path, on) {
  if (on && !wanted.includes(path)) wanted.push(path);
  if (!on) wanted = wanted.filter((p) => p !== path);
  subscribe();
}
function subscribe() {
  send("subscribe", { patterns: wanted, hz: Number($("hz").value) });
  // Series the subscription no longer covers go; new ones arrive with data.
  for (const p of [...series.keys()]) if (!covered(p)) dropSeries(p);
  dirty = true;
}
function covered(path) {
  if (wanted.includes(path)) return true;
  return patterns.some((p) => matches(p, path));
}
// Section 13.5: a wildcard is a whole segment, * one and ** one or more.
function matches(pattern, path) {
  const P = pattern.split("."), S = path.split(".");
  const seg = (p, s) => {
    const pn = p.split("[")[0], sn = s.split("[")[0];
    const pi = p.includes("[") ? p.slice(p.indexOf("[")) : "";
    const si = s.includes("[") ? s.slice(s.indexOf("[")) : "";
    if (pn !== "*" && pn !== sn) return false;
    return !pi || pi === "[*]" || pi === si;
  };
  const go = (i, j) => {
    if (i === P.length) return j === S.length;
    if (P[i] === "**") { for (let k = j + 1; k <= S.length; k++) if (go(i + 1, k)) return true; return false; }
    return j < S.length && seg(P[i], S[j]) && go(i + 1, j + 1);
  };
  return go(0, 0);
}

// ── data ────────────────────────────────────────────────────────────────────
const CAP = 40000;   // samples kept per channel
function seriesFor(path) {
  let s = series.get(path);
  if (s) return s;
  const info = channels.find((c) => c.p === path);
  s = { path, unit: info ? info.u : "", t: [], v: [], lo: [], hi: [], text: null,
        limit: null, alarm: false, brk: false, el: null, canvas: null, val: null, raw: null };
  series.set(path, s);
  makeChart(s);
  return s;
}
function dropSeries(path) {
  const s = series.get(path);
  if (!s) return;
  if (s.brk) send("disarm", { bid: s.brk });
  if (s.el) s.el.remove();
  series.delete(path);
  if (!series.size) $("charts").innerHTML = '<div class="empty">Pick channels on the left to watch them.</div>';
  renderValues(true);
}
function clearData() {
  for (const s of series.values()) { s.t = []; s.v = []; s.lo = []; s.hi = []; s.text = null; s.alarm = false; }
  latest = 0; dirty = true;
  countAlarms();
}
function takeUpdate(m) {
  if (m.t < latest - 1e-12) clearData();   // a new run began
  latest = m.t;
  for (const path in m.ch) {
    const s = seriesFor(path);
    const x = m.ch[path];
    if (typeof x === "string") { s.text = x; continue; }
    // Infinity and NaN arrive as strings: drawn as gaps, shown as what they are.
    const [v, lo, hi] = x.map((y) => (typeof y === "number" ? y : null));
    s.raw = x[0];
    s.t.push(m.t); s.v.push(v); s.lo.push(lo); s.hi.push(hi);
    if (s.t.length > CAP) { const k = s.t.length - CAP; s.t.splice(0, k); s.v.splice(0, k); s.lo.splice(0, k); s.hi.splice(0, k); }
    if (s.limit && !s.alarm && breaches(s.limit, lo, hi)) { s.alarm = true; countAlarms(); }
  }
  dirty = true;
}
// A limit is checked against the band, so a crossing between updates counts.
function breaches(l, lo, hi) {
  if (lo === null || hi === null) return false;
  switch (l.op) {
    case ">": return hi > l.a;
    case ">=": return hi >= l.a;
    case "<": return lo < l.a;
    case "<=": return lo <= l.a;
    case "outside": return lo < l.a || hi > l.b;
    case "inside": return hi >= l.a && lo <= l.b;
  }
  return false;
}
function countAlarms() {
  let n = 0;
  for (const s of series.values()) { if (s.alarm) n++; if (s.el) s.el.classList.toggle("alarm", s.alarm); }
  $("alarms").textContent = n;
  $("alarms").style.color = n ? "var(--bad)" : "";
}

// ── charts ──────────────────────────────────────────────────────────────────
function makeChart(s) {
  const charts = $("charts");
  const empty = charts.querySelector(".empty");
  if (empty) empty.remove();
  const el = document.createElement("div");
  el.className = "chart";
  const title = document.createElement("div");
  title.className = "title";
  const b = document.createElement("b");
  b.textContent = s.path;
  const u = document.createElement("span");
  u.className = "muted";
  u.textContent = s.unit && s.unit !== "-" ? s.unit : "";
  const v = document.createElement("span");
  v.className = "v";
  title.append(b, u, v);
  const c = document.createElement("canvas");
  c.onmousemove = (e) => { cursorT = tAt(c, e.offsetX); dirty = true; };
  c.onmouseleave = () => { cursorT = null; dirty = true; };
  el.append(title, c);
  charts.append(el);
  s.el = el; s.canvas = c; s.val = v;
}
let view = { t0: 0, t1: 1, left: 52, right: 8 };
function tAt(c, x) {
  const w = c.clientWidth - view.left - view.right;
  return view.t0 + (x - view.left) / Math.max(w, 1) * (view.t1 - view.t0);
}
function niceTicks(lo, hi, n) {
  const span = hi - lo;
  if (!(span > 0)) return [lo];
  const raw = span / n, mag = Math.pow(10, Math.floor(Math.log10(raw)));
  const k = raw / mag, stepv = (k < 1.5 ? 1 : k < 3 ? 2 : k < 7 ? 5 : 10) * mag;
  const out = [];
  for (let x = Math.ceil(lo / stepv) * stepv; x <= hi + stepv * 1e-9; x += stepv) out.push(Math.abs(x) < stepv * 1e-9 ? 0 : x);
  return out;
}
function css(name) { return getComputedStyle(document.documentElement).getPropertyValue(name).trim(); }
function draw() {
  if (!dirty) return;
  dirty = false;
  const win = Number($("win").value);
  let first = Infinity;
)SEPAGE"
    R"SEPAGE(  for (const s of series.values()) if (s.t.length) first = Math.min(first, s.t[0]);
  if (!isFinite(first)) first = 0;
  view.t1 = Math.max(latest, first + (win || 1) * 0.01);
  view.t0 = win ? Math.max(first, view.t1 - win) : first;
  if (win && view.t1 - view.t0 < win) view.t1 = view.t0 + win;
  const colors = { ink: css("--ink"), muted: css("--muted"), grid: css("--grid"), line: css("--accent"), band: css("--band"), bad: css("--bad") };
  for (const s of series.values()) drawOne(s, colors);
}
function drawOne(s, k) {
  const c = s.canvas, dpr = window.devicePixelRatio || 1;
  const W = c.clientWidth, H = c.clientHeight;
  if (!W || !H) return;
  if (c.width !== Math.round(W * dpr) || c.height !== Math.round(H * dpr)) { c.width = Math.round(W * dpr); c.height = Math.round(H * dpr); }
  const g = c.getContext("2d");
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, W, H);
  const L = view.left, R = W - view.right, T = 6, B = H - 18;
  const t0 = view.t0, t1 = view.t1;
  // The samples in view, binned to the pixel columns they fall in.
  let i0 = 0;
  while (i0 < s.t.length && s.t[i0] < t0) i0++;
  if (i0 > 0) i0--;
  const cols = [];
  const px = (t) => L + (t - t0) / (t1 - t0) * (R - L);
  let ymin = Infinity, ymax = -Infinity;
  for (let i = i0; i < s.t.length; i++) {
    const v = s.v[i], lo = s.lo[i], hi = s.hi[i];
    if (v === null) { cols.push(null); continue; }
    const x = Math.round(px(s.t[i]));
    const last = cols.length ? cols[cols.length - 1] : null;
    if (last && last.x === x) { last.lo = Math.min(last.lo, lo); last.hi = Math.max(last.hi, hi); last.v = v; }
    else cols.push({ x, v, lo, hi });
    if (s.t[i] >= t0) { ymin = Math.min(ymin, lo); ymax = Math.max(ymax, hi); }
  }
  if (s.limit) {
    ymin = Math.min(ymin, s.limit.a); ymax = Math.max(ymax, s.limit.a);
    if (s.limit.op === "outside" || s.limit.op === "inside") { ymin = Math.min(ymin, s.limit.b); ymax = Math.max(ymax, s.limit.b); }
  }
  if (!isFinite(ymin)) { ymin = -1; ymax = 1; }
  if (ymax - ymin < 1e-12 * Math.max(1, Math.abs(ymax))) { const d = Math.abs(ymax) * 0.05 || 1; ymin -= d; ymax += d; }
  const pad = (ymax - ymin) * 0.06; ymin -= pad; ymax += pad;
  const py = (y) => B - (y - ymin) / (ymax - ymin) * (B - T);
  // Grid and labels.
  g.font = "11px " + css("--mono");
  g.lineWidth = 1;
  g.strokeStyle = k.grid; g.fillStyle = k.muted;
  g.textAlign = "right"; g.textBaseline = "middle";
  for (const y of niceTicks(ymin, ymax, 4)) {
    const Y = Math.round(py(y)) + 0.5;
    g.beginPath(); g.moveTo(L, Y); g.lineTo(R, Y); g.stroke();
    g.fillText(short(y), L - 6, Y);
  }
  g.textAlign = "center"; g.textBaseline = "top";
  for (const t of niceTicks(t0, t1, 5)) {
    const X = Math.round(px(t)) + 0.5;
    g.beginPath(); g.moveTo(X, T); g.lineTo(X, B); g.stroke();
    g.fillText(short(t), X, B + 4);
  }
  g.save();
  g.beginPath(); g.rect(L, T, R - L, B - T); g.clip();
  // The band: min to max over every tick between updates.
  g.fillStyle = k.band;
  let run = [];
  const flush = () => {
    if (run.length) {
      g.beginPath();
      run.forEach((p, j) => j ? g.lineTo(p.x, py(p.hi)) : g.moveTo(p.x, py(p.hi)));
      for (let j = run.length - 1; j >= 0; j--) g.lineTo(run[j].x, py(run[j].lo));
      g.closePath(); g.fill();
    }
    run = [];
  };
  for (const p of cols) { if (p) run.push(p); else flush(); }
  flush();
  // The last value at each update.
  g.strokeStyle = k.line; g.lineWidth = 1.5;
  g.beginPath();
  let pen = false;
  for (const p of cols) {
    if (!p) { pen = false; continue; }
    if (pen) g.lineTo(p.x, py(p.v)); else g.moveTo(p.x, py(p.v));
    pen = true;
  }
  g.stroke();
  // The limit.
  if (s.limit) {
    g.strokeStyle = k.bad; g.setLineDash([4, 3]); g.lineWidth = 1;
    const lines = s.limit.op === "outside" || s.limit.op === "inside" ? [s.limit.a, s.limit.b] : [s.limit.a];
    for (const y of lines) { const Y = Math.round(py(y)) + 0.5; g.beginPath(); g.moveTo(L, Y); g.lineTo(R, Y); g.stroke(); }
    g.setLineDash([]);
  }
  g.restore();
  // The cursor, shared by every chart.
  let shown = s.v.length ? s.v[s.v.length - 1] : null;
  if (cursorT !== null && cursorT >= t0 && cursorT <= t1 && s.t.length) {
    let j = 0;
    while (j + 1 < s.t.length && s.t[j + 1] <= cursorT) j++;
    const X = Math.round(px(cursorT)) + 0.5;
    g.strokeStyle = k.muted; g.lineWidth = 1;
    g.beginPath(); g.moveTo(X, T); g.lineTo(X, B); g.stroke();
    shown = s.v[j];
    s.val.textContent = (shown === null ? "-" : fmt(shown)) + "  @ " + fmt(s.t[j], 4) + " s";
  } else {
    s.val.textContent = s.text !== null ? JSON.stringify(s.text) : (shown === null ? odd(s.raw) : fmt(shown));
  }
}
function frameLoop() { draw(); requestAnimationFrame(frameLoop); }

// ── the values table, with limits ───────────────────────────────────────────
let valuesAt = 0;
function renderValues(force) {
  const now = performance.now();
  if (!force && now - valuesAt < 500) return;
  valuesAt = now;
  const body = $("values").tBodies[0];
  const rows = new Map([...body.rows].map((r) => [r.dataset.path, r]));
  for (const [path, r] of rows) if (!series.has(path)) r.remove();
  for (const s of series.values()) {
    let r = rows.get(s.path);
    if (!r) { r = valueRow(s); body.append(r); }
    const n = s.v.length;
    const cells = r.cells;
    cells[1].textContent = s.text !== null ? s.text : n ? (s.v[n - 1] === null ? odd(s.raw) : fmt(s.v[n - 1])) : "-";
    const los = s.lo.slice(-600).filter((x) => x !== null), his = s.hi.slice(-600).filter((x) => x !== null);
    cells[2].textContent = los.length ? fmt(Math.min(...los)) : "-";
    cells[3].textContent = his.length ? fmt(Math.max(...his)) : "-";
    r.classList.toggle("alarm", s.alarm);
  }
}
function valueRow(s) {
  const r = document.createElement("tr");
  r.dataset.path = s.path;
  const name = document.createElement("td");
  name.className = "mono";
  name.textContent = s.path;
  r.append(name);
  for (let i = 0; i < 3; i++) { const td = document.createElement("td"); td.className = "num"; r.append(td); }
  const lim = document.createElement("td");
  const box = document.createElement("div");
  box.className = "limit";
  const op = document.createElement("select");
  for (const o of ["", ">", ">=", "<", "<=", "outside", "inside"]) { const e = document.createElement("option"); e.value = o; e.textContent = o || "none"; op.append(e); }
  const a = document.createElement("input"); a.placeholder = "value";
  const b = document.createElement("input"); b.placeholder = "high"; b.style.display = "none";
  const brkL = document.createElement("label");
  brkL.className = "debug-only";
  const brk = document.createElement("input"); brk.type = "checkbox";
  brkL.append(brk, document.createTextNode(" break"));
  const clear = document.createElement("button"); clear.textContent = "Clear alarm";
  const apply = () => {
    b.style.display = op.value === "outside" || op.value === "inside" ? "" : "none";
    const av = parseFloat(a.value), bv = parseFloat(b.value);
    const two = op.value === "outside" || op.value === "inside";
    s.limit = op.value && isFinite(av) && (!two || isFinite(bv)) ? { op: op.value, a: av, b: bv } : null;
    s.alarm = false; countAlarms();
    if (s.brk) { send("disarm", { bid: s.brk }); s.brk = false; }
    if (brk.checked && s.limit) { s.brk = breakId++; send("arm", { bid: s.brk, path: s.path, op: s.limit.op, a: s.limit.a, b: s.limit.b || 0 }); }
    dirty = true;
  };
  op.onchange = apply; a.onchange = apply; b.onchange = apply; brk.onchange = apply;
  clear.onclick = () => { s.alarm = false; countAlarms(); renderValues(true); };
  box.append(op, a, b, brkL, clear);
  lim.append(box);
  r.append(lim);
  return r;
}

// ── settings (debug) ────────────────────────────────────────────────────────
function renderSettings() {
  const body = $("settable").tBodies[0];
  const f = $("sfilter").value.trim().toLowerCase();
  if (body.contains(document.activeElement)) return;   // not under the user's cursor
  body.textContent = "";
  const edit = state === "configured";
  let shown = 0;
  for (const s of settings) {
    if (f && !s.p.toLowerCase().includes(f)) continue;
    if (++shown > 500) { const r = body.insertRow(); r.insertCell().append(note("… filter to see the rest")); break; }
    const r = body.insertRow();
    const p = r.insertCell();
    p.className = "p";
    p.textContent = s.p;
    if (s.k === "initial") p.append(tag("ic"));
    if (s.l) p.append(tag("linked"));
    if (s.s) p.append(tag("structural"));
    const v = r.insertCell();
    const inp = document.createElement("input");
    const text = s.ty.startsWith("string");
    inp.value = text ? s.x : fmt(s.v) + (s.u && s.u !== "-" ? " (" + s.u + ")" : "");
    inp.disabled = !edit || s.s;
    inp.className = "mono";
    inp.onchange = () => {
      let detach = false;
      if (s.l && !confirm(s.p + " follows another setting. Cut it off and set it here?")) { renderSettings(); return; }
      if (s.l) detach = true;
      send("set", { path: s.p, value: inp.value, detach });
    };
    v.append(inp);
  }
}
function tag(t) { const e = document.createElement("span"); e.className = "tag"; e.textContent = t; return e; }

// ── the log ─────────────────────────────────────────────────────────────────
function addLog(m) {
  const log = $("log");
  const line = document.createElement("div");
  line.className = m.level;
  line.textContent = "[" + m.t.toFixed(6).padStart(12) + "] " + m.level.padEnd(5) + " " + m.path + ": " + m.text;
  log.append(line);
  while (log.childNodes.length > 500) log.firstChild.remove();
  if (m.level === "warn" || m.level === "error") $("log").parentElement.scrollTop = 1e9;
}

// ── numbers ─────────────────────────────────────────────────────────────────
function fmt(x, digits) {
  if (x === null || x === undefined || !isFinite(x)) return "-";
  if (x === 0) return "0";
  const a = Math.abs(x);
  if (a >= 1e6 || a < 1e-4) return x.toExponential(4);
  return Number(x.toPrecision(digits || 6)).toString();
}
function odd(raw) {
  return raw === "inf" ? "∞" : raw === "-inf" ? "−∞" : raw === "nan" ? "NaN" : "-";
}
function short(x) {
  const a = Math.abs(x);
  if (a !== 0 && (a >= 1e5 || a < 1e-3)) return x.toExponential(1);
  return Number(x.toPrecision(4)).toString();
}

// ── wiring ──────────────────────────────────────────────────────────────────
for (const b of document.querySelectorAll(".tabs button")) {
  b.onclick = () => {
    for (const x of document.querySelectorAll(".tabs button")) x.classList.toggle("on", x === b);
    for (const t of document.querySelectorAll(".tab")) t.classList.toggle("on", t.id === b.dataset.tab);
  };
}
$("filter").oninput = renderChannels;
$("sfilter").oninput = renderSettings;
$("addpat").onclick = () => {
  const p = $("pattern").value.trim();
  if (!p || wanted.includes(p)) return;
  wanted.push(p);
  if (p.includes("*")) patterns.push(p);
  $("pattern").value = "";
  subscribe(); renderChannels();
};
$("pattern").onkeydown = (e) => { if (e.key === "Enter") $("addpat").click(); };
$("hz").onchange = subscribe;
$("win").onchange = () => { dirty = true; };
window.onresize = () => { dirty = true; };
$("b-start").onclick = () => send("start");
$("b-startp").onclick = () => send("start", { paused: true });
$("b-pause").onclick = () => send("pause");
$("b-resume").onclick = () => send("resume");
)SEPAGE"
    R"SEPAGE($("b-step").onclick = () => send("step", { n: Math.max(1, parseInt($("stepn").value, 10) || 1) });
$("b-runto").onclick = () => send("run_to", { t: parseFloat($("runto").value) });
$("b-stop").onclick = () => send("stop");
$("b-restart").onclick = () => send("restart");
$("b-quit").onclick = () => { if (confirm("Shut the program down?")) { ended = true; send("quit"); } };
$("setdur").onclick = () => send("set", { path: "sim.duration", value: $("duration").value });
$("setsync").onclick = () => send("realtime", { sync: parseFloat($("sync").value) || 0 });
$("setinputs").onclick = () => send("inputs", { file: $("inputs").value.trim() });
$("setrec").onclick = () => send("record_file", { file: $("recfile").value.trim() });
$("recadd").onclick = () => send("record", { path: $("recpat").value.trim() });
$("recdel").onclick = () => send("unrecord", { path: $("recpat").value.trim() });
$("loadbtn").onclick = () => send("load", { text: $("loadtext").value, origin: $("loadfile").files[0] ? $("loadfile").files[0].name : "monitor" });
$("loadfile").onchange = () => {
  const f = $("loadfile").files[0];
  if (f) f.text().then((t) => { $("loadtext").value = t; });
};
$("copydump").onclick = () => { if (navigator.clipboard) navigator.clipboard.writeText($("dump").textContent); };
setInterval(() => renderValues(false), 500);
setButtons();
connect();
frameLoop();
</script>
</body>
</html>
)SEPAGE";

}  // namespace

// The header, with the page pasted in where it says @PAGE_CHUNKS@: one raw
// string literal per piece, each cut at a line end, none longer than 8 KB.
const std::string& se_serve_hpp() {
    static const std::string text = [] {
        const std::string page = kMonitorPage;
        std::string chunks;
        for (std::size_t at = 0; at < page.size();) {
            std::size_t end = std::min(page.size(), at + 8000);
            if (end < page.size()) {
                const std::size_t nl = page.rfind('\n', end);
                if (nl != std::string::npos && nl > at) end = nl + 1;
            }
            chunks += "        R\"SEPG(" + page.substr(at, end - at) + ")SEPG\",\n";
            at = end;
        }
        std::string t = kServeHpp;
        const std::string key = "@PAGE_CHUNKS@\n";
        const std::size_t k = t.find(key);
        if (k != std::string::npos) t.replace(k, key.size(), chunks);
        return t;
    }();
    return text;
}

}  // namespace se
