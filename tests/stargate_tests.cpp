// Copyright 2026 Luis Llamas. SPDX-License-Identifier: Apache-2.0
// Behaviour checks for the renderer, run on the PC with ctest.
#include "Stargate.h"
#include <cstdlib>
#include <iostream>
#include <vector>

using gate::GateState;
using gate::Stargate;

static void require(bool ok, const char* message) {
    if (!ok) { std::cerr << "FAILED: " << message << '\n'; std::exit(1); }
}

static int blue(uint16_t c) { return c & 31; }

static void run(Stargate& g, int ms) {
    for (int t = 0; t < ms; t += 40) g.update(40);
}

int main() {
    constexpr int W = 240, H = 240;
    const int cx = W / 2, cy = H / 2;
    const int dialMs = config::Chevrons * int(config::SpinMs + config::LockMs);

    Stargate g;
    std::vector<uint16_t> frame(size_t(W) * H + 2, 0xBEEF);
    uint16_t* pixels = frame.data() + 1;

    require(!g.composeRows(0, H, pixels), "compose before begin");
    require(!g.begin(10, H) && !g.begin(481, H), "invalid sizes rejected");
    require(g.begin(W, H), "allocation");
    require(!g.composeRows(0, H + 1, pixels) && !g.composeRows(-1, 2, pixels) && !g.composeRows(0, H, nullptr),
            "bad arguments rejected");

    // Idle: the room shows through the ring, no blue water.
    run(g, 500);
    require(g.state() == GateState::Idle, "starts idle");
    require(g.composeRows(0, H, pixels), "compose");
    const uint16_t idleCentre = pixels[size_t(cy) * W + cx];
    g.ripple();
    require(!g.touch(cx, cy) && g.takeEvents() == 0, "no ripple when closed");

    // Turning the knob while idle moves the symbol ring.
    const std::vector<uint16_t> before(frame);
    g.turnRing(0.1f);
    run(g, 500);
    g.composeRows(0, H, pixels);
    require(std::vector<uint16_t>(frame) != before, "knob turns the ring");

    // Dialing locks every chevron in order, then bursts.
    g.dial();
    require(g.state() == GateState::Dialing, "dial starts");
    uint8_t events = 0;
    for (int t = 0; t < dialMs - 40; t += 40) { g.update(40); events |= g.takeEvents(); }
    require(events & gate::EvSpinStart && events & gate::EvEngage && events & gate::EvLock, "dialing events");
    run(g, 80);
    require(g.lockedChevrons() >= config::Chevrons && g.state() == GateState::Kawoosh, "dialed chevrons locked");
    events = 0;
    for (int t = 0; t < 600; t += 40) { g.update(40); events |= g.takeEvents(); }
    require(g.lockedChevrons() == 9 && (events & gate::EvKawoosh), "all chevrons lit, then the burst");
    require(g.composeRows(0, H, pixels), "compose the burst");

    // Open: the centre is lit blue water.
    run(g, 2000);
    require(g.state() == GateState::Open, "open after the burst");
    g.composeRows(0, H, pixels);
    require(frame.front() == 0xBEEF && frame.back() == 0xBEEF, "no buffer overrun");
    require(pixels[size_t(cy) * W + cx] != idleCentre && blue(pixels[size_t(cy) * W + cx]) > 8, "blue horizon");

    // Touches ripple the water only on the horizon.
    require(!g.touch(2, 2), "touch outside the horizon ignored");
    require(g.touch(cx + 20, cy - 10) && (g.takeEvents() & gate::EvRipple), "touch ripples the horizon");
    g.ripple();
    require(g.takeEvents() & gate::EvRipple, "random ripple while open");

    // 2x strips stay in bounds.
    std::vector<uint16_t> big(size_t(W) * 2 * 4 + 1, 0xBEEF);
    require(g.composeRows(20, 2, big.data(), 2, true) && big.back() == 0xBEEF, "2x strip bounds");

    // Style switch changes the picture.
    const std::vector<uint16_t> classic(frame);
    g.nextStyle();
    require(g.style() == gate::Style::Atlantis, "next style");
    g.composeRows(0, H, pixels);
    require(std::vector<uint16_t>(frame) != classic, "style changes the scene");
    g.nextStyle();
    require(g.style() == gate::Style::Classic, "styles wrap around");

    // Shutdown releases the chevrons and returns to idle.
    g.shutdown();
    require(g.state() == GateState::Closing, "closing");
    run(g, 1200);
    require(g.state() == GateState::Idle && g.lockedChevrons() == 0, "back to idle");

    // Aborting a dial releases the chevrons at once.
    g.dial();
    run(g, int(config::SpinMs + config::LockMs) * 2);
    require(g.lockedChevrons() > 0, "some chevrons locked");
    g.shutdown();
    require(g.state() == GateState::Idle && g.lockedChevrons() == 0, "dial aborted");

    // Determinism (the simulator relies on it) and a failed re-begin.
    Stargate a, b;
    std::vector<uint16_t> fa(size_t(W) * H), fb(fa.size());
    require(a.begin(W, H) && b.begin(W, H), "determinism allocation");
    a.dial(); b.dial();
    run(a, dialMs + 3000); run(b, dialMs + 3000);
    a.composeRows(0, H, fa.data()); b.composeRows(0, H, fb.data());
    require(fa == fb, "deterministic");
    require(!a.begin(1, 1) && a.composeRows(0, H, fa.data()), "renderer survives a failed begin");

    // Half resolution (Core2 path) works too.
    Stargate half;
    std::vector<uint16_t> fh(160 * 120);
    require(half.begin(160, 120) && half.composeRows(0, 120, fh.data()), "160x120 (Core2 at half size)");
    Stargate wide;
    std::vector<uint16_t> fw(240 * 135);
    require(wide.begin(240, 135) && wide.composeRows(0, 135, fw.data()), "240x135 (StickC Plus)");

    std::cout << "All stargate checks passed\n";
    return 0;
}
