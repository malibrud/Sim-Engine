// ─────────────────────────────────────────────────────────────────────────────
//  se.net's TCP nodes over loopback, against the generated TcpLoop. The model
//  holds a TcpClient talking to an echoing TcpServer, and a server and two
//  clients whose peers this host plays with se_net_detail::TcpSocket, the
//  package's own wrapper.
//
//  What a host can rely on:
//
//    1. A client and a server connect, and a stream goes each way whole and in
//       order: the server's reassembler sees the client's counter with no
//       skips, and the client's sees the echo the same way.
//    2. `data` is empty on a quiet step, non-empty only while the link is
//       OPEN, and `count` is its size.
//    3. The server serves one client at a time: a second is turned away while
//       the first is served. When the first leaves, the link shows CLOSED for
//       exactly one step and then WAITING, and the next client is served,
//       with `peer_port` its port. A message the first left half-sent does not
//       spoil the next client's stream.
//    4. A peer's last bytes and its close, arriving together, come out on a
//       step that still reads OPEN, and CLOSED follows.
//    5. A client dials until its peer listens, and once the peer closes, its
//       link is CLOSED for good: it does not dial again.
//    6. A peer that stops reading makes a flooding client drop whole payloads,
//       with a warning, and the run goes on.
//    7. A client with no host, an unknown host, a max_read out of range, and a
//       server on a port already taken all stop the run at init().
//
//  Built and run by tests/run.ps1 (and tests/linux.sh), from the emitted
//  TcpLoop directory. Ports 47011 to 47014 on 127.0.0.1. Exit status 0 means
//  every check passed.
// ─────────────────────────────────────────────────────────────────────────────
#include "TcpLoop.cpp"

#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    std::fprintf(stderr, "tcp_host: FAIL %s\n", what.c_str());
    ++failures;
}

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

int occurrences(const std::string& text, const std::string& part) {
    int n = 0;
    for (std::size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++n;
    return n;
}

std::string str(const char* p) { return p ? std::string(p) : std::string("(null)"); }

using Sim = tcploop::Sim;
using se_net_detail::Dial;
using se_net_detail::Io;
using se_net_detail::TcpSocket;

// TcpLink, as read() reports a finite output: its enumerator's position.
const double WAITING = 0, OPEN = 1, CLOSED = 2;

void nap() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }

// Ticks, giving loopback a moment before each, until `done` or `limit` ticks.
// A moment is a millisecond asked for and, on Windows, nearer 11 taken, so
// the limits here are kept to what each check needs.
bool tick_until(Sim& sim, int limit, const std::function<bool()>& done) {
    for (int i = 0; i < limit; ++i) {
        nap();
        sim.tick();
        if (done()) return true;
    }
    return false;
}

std::string drain_log(Sim& sim) {
    std::string log;
    Sim::LogLine line;
    while (sim.log_next(line)) log += line.text + "\n";
    return log;
}

sockaddr_in loopback(int port) {
    sockaddr_in a;
    std::memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(static_cast<std::uint16_t>(port));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return a;
}

// A host-side client: dials, and finishes dialling while the model ticks.
bool dial(Sim& sim, TcpSocket& s, int port) {
    const sockaddr_in to = loopback(port);
    Dial d = s.dial(to);
    for (int i = 0; d == Dial::Pending && i < 2000; ++i) {
        nap();
        sim.tick();
        d = s.dialling();
    }
    return d == Dial::Open;
}

// The four little-endian bytes of `v`, as the model's Counter sends them.
std::string counter(int v) {
    const std::uint32_t u = static_cast<std::uint32_t>(v);
    return std::string{static_cast<char>(u & 0xff), static_cast<char>((u >> 8) & 0xff),
                       static_cast<char>((u >> 16) & 0xff), static_cast<char>((u >> 24) & 0xff)};
}

bool send_all(TcpSocket& s, const std::string& bytes) {
    std::size_t off = 0;
    for (int i = 0; off < bytes.size() && i < 1000; ++i) {
        std::size_t sent = 0;
        if (s.write(bytes.data() + off, bytes.size() - off, sent) == Io::Error) return false;
        off += sent;
        if (off < bytes.size()) nap();
    }
    return off == bytes.size();
}

// Whatever the socket holds now, and how its stream stands.
Io read_now(TcpSocket& s, std::size_t& total) {
    char buf[4096];
    total = 0;
    for (;;) {
        std::size_t n = 0;
        const Io r = s.read(buf, sizeof buf, n);
        if (r != Io::Done) return r;
        total += n;
    }
}

}  // namespace

int main() {
    // ── 1, 2: the model's own client and server ─────────────────────────────
    {
        Sim sim;
        sim.log_capture(true);
        const int cli = sim.channel_handle("cli.out.link");
        const int srv = sim.channel_handle("srv.out.link");
        const int cli_n = sim.channel_handle("cli.out.count");
        const int srv_n = sim.channel_handle("srv.out.count");
        const int at_srv = sim.channel_handle("re_srv.out.last");
        const int at_cli = sim.channel_handle("re_cli.out.last");
        const int skips_srv = sim.channel_handle("re_srv.out.skips");
        const int skips_cli = sim.channel_handle("re_cli.out.skips");
        const int srv_data = sim.channel_handle("srv.out.data");   // a buffer reads as its size
        const int peer = sim.channel_handle("srv.out.peer");
        const int port = sim.channel_handle("srv.out.peer_port");
        const int k = sim.channel_handle("src.out.k");
        check(cli >= 0 && srv >= 0 && cli_n >= 0 && srv_n >= 0 && at_srv >= 0 && at_cli >= 0 &&
                  skips_srv >= 0 && skips_cli >= 0 && srv_data >= 0 && peer >= 0 && port >= 0 && k >= 0,
              "every channel takes a handle: " + std::string(sim.error()));
        check(sim.init(), "init: " + std::string(sim.error()));

        sim.tick();
        check(sim.read(cli) == WAITING && sim.read(srv) == WAITING,
              "both links start WAITING: " + std::to_string(sim.read(cli)) + ", " +
                  std::to_string(sim.read(srv)));
        check(str(sim.read_text(peer)).empty() && sim.read(port) == 0.0,
              "and the server has no peer before anyone has connected");

        check(tick_until(sim, 3000, [&] { return sim.read(cli) == OPEN && sim.read(srv) == OPEN; }),
              "the client connects to the server");
        bool data_only_open = true, saw_data = false, sized = true;
        for (int i = 0; i < 100; ++i) {
            nap();
            sim.tick();
            for (const auto& [n, l] : {std::pair<int, int>{cli_n, cli}, std::pair<int, int>{srv_n, srv}}) {
                if (sim.read(n) > 0 && sim.read(l) != OPEN) data_only_open = false;
                if (sim.read(n) > 0) saw_data = true;
            }
            if (sim.read(srv_data) != sim.read(srv_n)) sized = false;
        }
        check(saw_data && data_only_open, "bytes arrive, and only while the link is OPEN");
        check(sized, "and `count` is `data`'s size");
        const int sent = static_cast<int>(sim.read(k));
        const int got = static_cast<int>(sim.read(at_srv));
        const int back = static_cast<int>(sim.read(at_cli));
        check(got > sent - 50 && got <= sent, "the server has the client's counter: " +
                                                   std::to_string(got) + " of " + std::to_string(sent));
        check(back > sent - 50 && back <= got, "and the client has the echo: " + std::to_string(back));
        check(sim.read(skips_srv) == 0 && sim.read(skips_cli) == 0,
              "both streams are whole and in order: " + std::to_string(sim.read(skips_srv)) +
                  " and " + std::to_string(sim.read(skips_cli)) + " skips");
        check(str(sim.read_text(peer)) == "127.0.0.1" && sim.read(port) > 0.0,
              "the server's peer is the client: " + str(sim.read_text(peer)));
        check(sim.finish() == 0, "a clean run");
        const std::string log = drain_log(sim);
        check(!has(log, "failed") && !has(log, "dropped"), "nothing failed or dropped:\n" + log);
    }

    // ── 3, 4: one client at a time, in turn ─────────────────────────────────
    {
        Sim sim;
        sim.log_capture(true);
        const int link = sim.channel_handle("hsrv.out.link");
        const int n = sim.channel_handle("hsrv.out.count");
        const int data = sim.channel_handle("hsrv.out.data");   // a buffer reads as its size
        const int last = sim.channel_handle("re_hsrv.out.last");
        const int skips = sim.channel_handle("re_hsrv.out.skips");
        const int port = sim.channel_handle("hsrv.out.peer_port");
        check(sim.init(), "init: " + std::string(sim.error()));

        TcpSocket a;
        check(dial(sim, a, 47012), "a first client connects: " + a.error_text());
        check(tick_until(sim, 500, [&] { return sim.read(link) == OPEN; }), "and is served");
        check(sim.read(port) == a.local_port(), "peer_port is its port: " +
                                                    std::to_string(sim.read(port)));
        tick_until(sim, 20, [] { return false; });
        check(sim.read(link) == OPEN && sim.read(n) == 0 && sim.read(data) == 0,
              "a quiet step is OPEN with nothing in `data`");

        TcpSocket b;
        dial(sim, b, 47012);   // the system accepts it; the server then shows it out
        std::size_t got = 0;
        Io said = Io::WouldBlock;
        tick_until(sim, 500, [&] {
            said = read_now(b, got);
            return said == Io::Closed || said == Io::Error;
        });
        check(said == Io::Closed || said == Io::Error, "a second client is turned away");
        check(sim.read(port) == a.local_port(), "and the first is still the one served");

        check(send_all(a, counter(100) + counter(101) + counter(102)), "the first sends");
        check(tick_until(sim, 500, [&] { return sim.read(last) == 102; }),
              "the server takes its counters: " + std::to_string(sim.read(last)));

        // The last bytes and the close in one read: a whole counter, half of
        // the next, then the end of the stream.
        check(send_all(a, counter(103) + counter(104).substr(0, 2)), "the first sends its last");
        a.close();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::vector<double> links;
        bool last_bytes_open = false;
        for (int i = 0; i < 6; ++i) {
            sim.tick();
            links.push_back(sim.read(link));
            if (sim.read(n) == 6 && sim.read(link) == OPEN) last_bytes_open = true;
        }
        check(last_bytes_open, "its last bytes come out on a step that reads OPEN");
        std::string seq;
        for (const double l : links) seq += " " + std::to_string(static_cast<int>(l));
        check(has(seq, " 1 2 0"), "then CLOSED for one step, then WAITING:" + seq);
        check(occurrences(seq, " 2") == 1, "CLOSED for exactly one step:" + seq);

        TcpSocket c;
        check(dial(sim, c, 47012), "a third client connects");
        check(tick_until(sim, 500, [&] { return sim.read(link) == OPEN; }), "and is served");
        check(sim.read(port) == c.local_port(), "peer_port is now its port");
        check(send_all(c, counter(500) + counter(501)), "it sends");
        check(tick_until(sim, 500, [&] { return sim.read(last) == 501; }),
              "the server takes the third client's counters, not glued to the first's half: " +
                  std::to_string(sim.read(last)));
        check(sim.read(skips) == 0, "with no skips: " + std::to_string(sim.read(skips)));
        sim.finish();
        const std::string log = drain_log(sim);
        check(occurrences(log, "turned away") == 1, "the turned-away client is logged once:\n" + log);
        check(occurrences(log, "closed the connection") == 1, "the first's close is logged:\n" + log);
    }

    // ── 5: a client dials until its peer listens, and a close is final ──────
    {
        Sim sim;
        sim.log_capture(true);
        const int link = sim.channel_handle("hcli.out.link");
        const int last = sim.channel_handle("re_hcli.out.last");
        check(sim.init(), "init: " + std::string(sim.error()));
        tick_until(sim, 30, [] { return false; });
        check(sim.read(link) == WAITING, "with no one listening, the client is WAITING");

        TcpSocket listener, peer;
        check(listener.listen(47013), "the host listens: " + listener.error_text());
        sockaddr_in from;
        bool accepted = false;
        check(tick_until(sim, 10000, [&] {
                  if (!accepted) accepted = listener.accept(peer, from) == Io::Done;
                  return accepted && sim.read(link) == OPEN;
              }),
              "and the client connects once it does");
        check(send_all(peer, counter(300)), "the host sends");
        peer.close();
        int seen = -1;
        check(tick_until(sim, 500, [&] {
                  if (sim.read(last) > seen) seen = static_cast<int>(sim.read(last));
                  return sim.read(link) == CLOSED;
              }),
              "and closes, and the client's link is CLOSED");
        check(seen == 300, "after the last bytes came through: " + std::to_string(seen));
        tick_until(sim, 50, [] { return false; });
        check(sim.read(link) == CLOSED, "for good");
        check(sim.read(last) == -1, "and the reassembler cleared when the link stopped being OPEN");
        TcpSocket again;
        check(listener.accept(again, from) == Io::WouldBlock, "the client does not dial again");
        sim.finish();
        const std::string log = drain_log(sim);
        check(occurrences(log, "47013 is not answering yet") <= 1,
              "a refused dial is logged once:\n" + log);
    }

    // ── 6: a peer that stops reading ────────────────────────────────────────
    {
        Sim sim;
        sim.log_capture(true);
        const int link = sim.channel_handle("bcli.out.link");
        check(sim.init(), "init: " + std::string(sim.error()));
        TcpSocket listener, peer;
        check(listener.listen(47014), "the host listens: " + listener.error_text());
        sockaddr_in from;
        bool accepted = false;
        check(tick_until(sim, 10000, [&] {
                  if (!accepted) accepted = listener.accept(peer, from) == Io::Done;
                  return accepted && sim.read(link) == OPEN;
              }),
              "the flooding client connects");
        std::string log;
        for (int i = 0; i < 5000 && !has(log, "dropped"); ++i) {
            sim.tick();
            log += drain_log(sim);
        }
        check(has(log, "dropped a 60000-byte payload"), "a full queue drops a whole payload:\n" + log);
        check(occurrences(log, "dropped") == 1, "logged once for a run of drops");
        check(sim.read(link) == OPEN, "and the link is still OPEN");
        sim.finish();
    }

    // ── 7: what stops a run at init() ───────────────────────────────────────
    {
        Sim sim;
        sim.log_capture(true);
        check(sim.set("hcli.host", ""), "an empty host is a valid value");
        check(!sim.init(), "but a client with no host stops the run at init()");
        check(has(sim.error(), "TcpClient has no host to talk to"), "naming why: " +
                                                                    std::string(sim.error()));
        check(sim.finish() != 0, "and the run is not clean");
    }
    {
        Sim sim;
        sim.log_capture(true);
        check(sim.set("hcli.host", "no-such-host.invalid"), "a host name is text");
        check(!sim.init(), "but one that does not resolve stops the run");
        check(has(sim.error(), "cannot find no-such-host.invalid"), "naming it: " +
                                                                   std::string(sim.error()));
        sim.finish();
    }
    {
        Sim sim;
        sim.log_capture(true);
        check(sim.set("hsrv.max_read", 0.0), "a max_read of 0 is an int");
        check(!sim.init(), "but the server refuses it");
        check(has(sim.error(), "1 <= max_read <= 65536 at hsrv"), "as a contract: " +
                                                                 std::string(sim.error()));
        sim.finish();
    }
    {
        Sim first;
        first.log_capture(true);
        check(first.init(), "a first run listens on the ports");
        Sim second;
        second.log_capture(true);
        check(!second.init(), "a second, on the same ports, cannot");
        check(has(second.error(), "is not available: bind"), "and says so: " +
                                                             std::string(second.error()));
        second.finish();
        first.finish();
    }

    if (failures == 0) std::printf("tcp_host: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
