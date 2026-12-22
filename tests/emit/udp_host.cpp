// ─────────────────────────────────────────────────────────────────────────────
//  se.net over loopback, against the generated UdpLoop: a UdpSender streaming
//  to a UdpReceiver, a UdpClient talking to a UdpServer that echoes what it
//  receives back to whoever sent it, and a UdpSender fed an empty payload,
//  with a UdpReceiver on its port.
//
//  What a host can rely on:
//
//    1. A sender's datagrams arrive, in order, at its rate: at 300 Hz on a
//       1 kHz model, exactly the steps where floor(k * 0.3) goes up, which
//       is 4, 3, 3, 4, 3, 3 ... steps apart.
//    2. A client's datagrams reach the server, and the server's replies come
//       back to the client: full duplex, over one connected socket.
//    3. The server knows who it is talking to: `peer` is the client's address
//       and `peer_port` its port, and before anyone has written both are
//       empty and the server sends nothing.
//    4. A sender with no host, a sender faster than the model, a port out of
//       range, a max_drain of 0, and a server on a port already taken all
//       stop the run at init().
//    5. `enabled = 0` switches a node off: it opens no socket, so a run with
//       every node off starts while another holds every port, and it sends
//       and receives nothing, with an age of 0. It still checks its
//       settings: a port out of range stops a run even with the node off.
//    6. A sender's empty payload puts nothing on the wire: the receiver on
//       its port hears nothing all run.
//
//  Built and run by tests/run.ps1, from the emitted UdpLoop directory. Exit
//  status 0 means every check passed.
// ─────────────────────────────────────────────────────────────────────────────
#include "UdpLoop.cpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    std::fprintf(stderr, "udp_host: FAIL %s\n", what.c_str());
    ++failures;
}

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

std::string str(const char* p) { return p ? std::string(p) : std::string("(null)"); }

// Whether UdpSender at `rate` sends on step k of a model at `step`: the same
// rule, in the same arithmetic, as its next().
bool sends(std::uint64_t k, double rate, double step) {
    if (k == 0) return true;
    const double r = rate * step;
    return std::floor(static_cast<double>(k) * r + 1e-9) !=
           std::floor(static_cast<double>(k - 1) * r + 1e-9);
}

using Sim = udploop::Sim;

}  // namespace

int main() {
    {
        Sim sim;
        sim.log_capture(true);
        const int k = sim.channel_handle("src.out.k");
        const int rx = sim.channel_handle("dec_rx.out.v");
        const int cli = sim.channel_handle("dec_cli.out.v");
        const int srv = sim.channel_handle("dec_srv.out.v");
        const int peer = sim.channel_handle("srv.out.peer");
        const int port = sim.channel_handle("srv.out.peer_port");
        const int rx0_count = sim.channel_handle("rx0.out.count");
        const int rx0_status = sim.channel_handle("rx0.out.status");
        check(k >= 0 && rx >= 0 && cli >= 0 && srv >= 0 && peer >= 0 && port >= 0 &&
                  rx0_count >= 0 && rx0_status >= 0,
              "every channel takes a handle: " + std::string(sim.error()));
        check(sim.init(), "init: " + std::string(sim.error()));

        // Before anyone has written, the server has no peer.
        sim.tick();
        check(str(sim.read_text(peer)).empty(), "no peer before anyone has written: " +
                                                   str(sim.read_text(peer)));
        check(sim.read(port) == 0.0, "and no peer port");
        check(sim.read(cli) == -1.0, "and nothing has come back to the client");

        // Each datagram carries the step it was sent on, so the distinct values
        // the receiver shows are the steps the sender sent on.
        std::vector<int> got;
        bool in_order = true;
        int empties = 0;   // what reached rx0 from the empty sender: 6
        bool rx0_quiet = true;
        while (!sim.done()) {
            // Loopback is fast but not instant: give each datagram a moment to
            // land before the next tick drains the socket.
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            sim.tick();
            empties += static_cast<int>(sim.read(rx0_count));
            if (sim.read(rx0_status) != static_cast<double>(se::net::RxStatus::NO_DATA))
                rx0_quiet = false;
            const int v = static_cast<int>(sim.read(rx));
            if (v < 0) continue;
            if (!got.empty() && v < got.back()) in_order = false;
            if (got.empty() || v != got.back()) got.push_back(v);
        }
        const int sent = static_cast<int>(sim.read(k));
        check(empties == 0 && rx0_quiet, "an empty payload sends nothing: " +
                                             std::to_string(empties) + " datagrams reached rx0");
        check(in_order, "the receiver's counter never goes backwards");
        std::string off_rate;
        for (const int v : got)
            if (!sends(static_cast<std::uint64_t>(v), 300.0, 0.001)) off_rate += " " + std::to_string(v);
        check(off_rate.empty(), "every datagram was sent on a step the 300 Hz rule picks; not:" +
                                    off_rate);
        std::string first;
        for (int s = 0; s <= 20; ++s)
            if (sends(static_cast<std::uint64_t>(s), 300.0, 0.001)) first += " " + std::to_string(s);
        check(first == " 0 4 7 10 14 17 20", "the rule spaces 300 Hz 4, 3, 3 steps apart:" + first);
        int owed = 0;
        for (int s = 0; s <= sent; ++s) owed += sends(static_cast<std::uint64_t>(s), 300.0, 0.001);
        check(static_cast<int>(got.size()) >= owed - 3 && static_cast<int>(got.size()) <= owed,
              "and about 300 a second arrived: " + std::to_string(got.size()) + " of " +
                  std::to_string(owed) + " in " + std::to_string(sent) + " steps");
        check(owed == 1 + (sent * 3) / 10, "the rate is exact over the run, not 250 or 333: " +
                                               std::to_string(owed) + " in steps 0.." +
                                               std::to_string(sent));
        const int at_srv = static_cast<int>(sim.read(srv));
        const int back = static_cast<int>(sim.read(cli));
        check(at_srv > sent - 20, "the client's datagrams reach the server: " + std::to_string(at_srv));
        check(back > sent - 20 && back <= at_srv, "the server's echo comes back to the client: " +
                                                      std::to_string(back));
        check(str(sim.read_text(peer)) == "127.0.0.1", "the server's peer is the client's address: " +
                                                          str(sim.read_text(peer)));
        check(sim.read(port) == 47004.0, "and its port, the client's local_port");
        check(sim.finish() == 0, "a clean run");
        std::string log;
        Sim::LogLine line;
        while (sim.log_next(line)) log += line.text + "\n";
        check(!has(log, "failed"), "no send or receive failed:\n" + log);
    }

    // ── 4: what stops a run at init() ────────────────────────────────────────
    {
        Sim sim;
        sim.log_capture(true);
        check(sim.set("tx.host", ""), "an empty host is a valid value");
        check(!sim.init(), "but a sender with no host stops the run at init()");
        check(has(sim.error(), "UdpSender has no host to send to"), "naming why: " +
                                                                    std::string(sim.error()));
        check(sim.finish() != 0, "and the run is not clean");
    }
    {
        Sim sim;
        sim.log_capture(true);
        check(sim.set("tx.rate", 2000.0), "a rate above the model's is a number");
        check(!sim.init(), "but the sender refuses it");
        check(has(sim.error(), "0 < rate <= sample_rate at tx"), "as a contract: " +
                                                                  std::string(sim.error()));
        sim.finish();
    }
    {
        Sim sim;
        sim.log_capture(true);
        check(sim.set("srv.port", 70000.0), "a port out of range is an int");
        check(!sim.init(), "but the server refuses it");
        check(has(sim.error(), "1 <= port <= 65535 at srv"), "as a contract: " +
                                                             std::string(sim.error()));
        sim.finish();
    }
    {
        Sim sim;
        sim.log_capture(true);
        check(sim.set("rx.max_drain", 0.0), "a max_drain of 0 is an int");
        check(!sim.init(), "but the receiver refuses it");
        check(has(sim.error(), "max_drain > 0 at rx"), "as a contract: " + std::string(sim.error()));
        sim.finish();
    }
    {
        Sim first;
        first.log_capture(true);
        check(first.init(), "a first run binds the ports");
        Sim second;
        second.log_capture(true);
        check(!second.init(), "a second, on the same ports, cannot bind");
        check(has(second.error(), "is not available: bind"), "and says so: " +
                                                             std::string(second.error()));
        second.finish();
        first.finish();
    }

    // ── 5: enabled = 0 ───────────────────────────────────────────────────────
    const char* const all[] = {"tx", "rx", "cli", "srv", "tx0", "rx0"};
    {
        Sim first;
        first.log_capture(true);
        check(first.init(), "a first run binds the ports");
        Sim off;
        off.log_capture(true);
        for (const char* n : all)
            check(off.set((std::string(n) + ".enabled").c_str(), 0.0),
                  std::string(n) + ".enabled takes 0");
        // Handles before init(): one taken later reads NaN until it is sampled.
        const int rx = off.channel_handle("dec_rx.out.v");
        const int cli = off.channel_handle("dec_cli.out.v");
        const int srv = off.channel_handle("dec_srv.out.v");
        const int peer = off.channel_handle("srv.out.peer_port");
        struct Rx { int age, status, count; };
        std::vector<Rx> rxs;
        for (const char* n : {"rx", "cli", "srv", "rx0"}) {
            const std::string node(n);
            rxs.push_back({off.channel_handle((node + ".out.age").c_str()),
                           off.channel_handle((node + ".out.status").c_str()),
                           off.channel_handle((node + ".out.count").c_str())});
        }
        check(off.init(), "a run with every node off binds nothing, so it starts while another "
                          "holds the ports: " + std::string(off.error()));
        const double no_data = static_cast<double>(se::net::RxStatus::NO_DATA);
        bool aged = false, stirred = false;
        for (int i = 0; i < 50; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            off.tick();
            first.tick();   // the first run's traffic stays on its own sockets
            for (const Rx& r : rxs) {
                if (off.read(r.age) != 0.0) aged = true;
                if (off.read(r.status) != no_data || off.read(r.count) != 0.0) stirred = true;
            }
        }
        check(!aged, "a node switched off reports an age of 0 on every tick");
        check(!stirred, "and NO_DATA with a count of 0, never ERROR");
        check(off.read(rx) == -1.0 && off.read(cli) == -1.0 && off.read(srv) == -1.0,
              "nothing was received");
        check(off.read(peer) == 0.0, "the server has no peer");
        check(off.finish() == 0, "a clean run");
        std::string log;
        Sim::LogLine line;
        while (off.log_next(line)) log += line.text + "\n";
        for (const char* says : {"UDP sender to 127.0.0.1:47002 is disabled",
                                 "UDP receiver on port 47002 is disabled",
                                 "UDP client to localhost:47003 is disabled",
                                 "UDP server on port 47003 is disabled"})
            check(has(log, says), std::string("the log says \"") + says + "\":\n" + log);
        check(!has(log, "failed"), "and nothing tried a socket it never opened:\n" + log);
        first.finish();
    }
    {
        Sim sim;
        sim.log_capture(true);
        check(sim.set("srv.enabled", 0.0) && sim.set("srv.port", 70000.0),
              "a server switched off, on a port out of range");
        check(!sim.init(), "still has its settings checked");
        check(has(sim.error(), "1 <= port <= 65535 at srv"), "as a contract: " +
                                                             std::string(sim.error()));
        sim.finish();
    }

    if (failures == 0) std::printf("udp_host: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
