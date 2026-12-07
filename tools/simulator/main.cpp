// Copyright 2026 Luis Llamas. SPDX-License-Identifier: Apache-2.0
// Desktop simulator: runs the real renderer (Stargate/Stargate.cpp) with a
// scripted button and tap sequence, and writes PPM frames that
// make_images.ps1 turns into the README GIF and PNGs.
#include "Stargate.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

constexpr int ScreenW = 240, ScreenH = 240;  // M5Stack Dial: round 240x240 display
constexpr int FrameMs = 50;                  // 20 FPS GIF
constexpr int Zoom = 2;                      // screen pixels in the device mock-up
constexpr int Bezel = 46, Margin = 10;

struct Image {
    int w, h;
    std::vector<uint8_t> rgb;
    Image(int W, int H) : w(W), h(H), rgb(size_t(W) * H * 3, 0) {}
    void set(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        uint8_t* p = &rgb[(size_t(y) * w + x) * 3];
        p[0] = r; p[1] = g; p[2] = b;
    }
    void save(const fs::path& path) const {
        std::ofstream out(path, std::ios::binary);
        out << "P6\n" << w << ' ' << h << "\n255\n";
        out.write(reinterpret_cast<const char*>(rgb.data()), std::streamsize(rgb.size()));
        if (!out) throw std::runtime_error("Cannot write " + path.string());
    }
};

inline uint8_t ch(uint16_t c, int i) {
    return i == 0 ? uint8_t((c >> 11) * 255 / 31) : i == 1 ? uint8_t(((c >> 5) & 63) * 255 / 63) : uint8_t((c & 31) * 255 / 31);
}

// Round screen, cut to its circle, with an optional knurled knob around it
// (a generic rotary-knob device, like the M5Stack Dial).
Image round(const std::vector<uint16_t>& screen, int zoom, bool knob) {
    const int sw = ScreenW * zoom;
    const int border = knob ? Bezel + Margin : 0;
    const int size = sw + 2 * border;
    Image img(size, size);
    const float c = (size - 1) * 0.5f, rs = sw * 0.5f, rk = rs + Bezel;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float dx = x - c, dy = y - c, d = std::sqrt(dx * dx + dy * dy);
            uint8_t r = 22, g = 27, b = 34;                                   // page background
            if (d < rs) {
                const int sx = (x - border) / zoom, sy = (y - border) / zoom;
                const uint16_t p = screen[size_t(sy) * ScreenW + sx];
                const float aa = std::min(1.0f, rs - d);                       // smooth screen edge
                r = uint8_t(ch(p, 0) * aa); g = uint8_t(ch(p, 1) * aa); b = uint8_t(ch(p, 2) * aa);
            } else if (knob && d < rk) {
                const float t = (d - rs) / Bezel;
                const float ang = std::atan2(dy, dx);
                float v = t < 0.08f ? 18 : (t < 0.22f ? 70 + 40 * (-dy / d) : 52 + 18 * (-dy / d));
                if (t >= 0.22f && std::fmod(ang * 60 / 3.14159f + 100, 2.0f) < 0.9f) v *= 0.7f;   // knurling
                if (t > 0.94f) v *= 0.6f;
                r = g = uint8_t(v); b = uint8_t(v * 1.08f);
            }
            img.set(x, y, r, g, b);
        }
    }
    return img;
}

// Raw rectangular display output: no circular mask or device mock-up.
Image rectangle(const std::vector<uint16_t>& screen, int w, int h, int zoom) {
    Image img(w * zoom, h * zoom);
    for (int y = 0; y < img.h; ++y) for (int x = 0; x < img.w; ++x) {
        const uint16_t p = screen[size_t(y / zoom) * w + x / zoom];
        img.set(x, y, ch(p, 0), ch(p, 1), ch(p, 2));
    }
    return img;
}

void saveLayout(const fs::path& out, const char* name, int w, int h, int zoom) {
    gate::Stargate layout;
    if (!layout.begin(uint16_t(w), uint16_t(h))) throw std::runtime_error("Layout allocation failed");
    layout.dial();
    for (int t = 0; t < 10000 && layout.state() != gate::GateState::Open; t += FrameMs) layout.update(FrameMs);
    if (layout.state() != gate::GateState::Open) throw std::runtime_error("Layout did not open");
    for (int t = 0; t < 500; t += FrameMs) layout.update(FrameMs);
    std::vector<uint16_t> pixels(size_t(w) * h);
    if (!layout.composeRows(0, h, pixels.data())) throw std::runtime_error("Layout composition failed");
    rectangle(pixels, w, h, zoom).save(out / name);
}

int main(int argc, char** argv) {
    try {
        const fs::path out = argc > 1 ? argv[1] : "frames";
        fs::create_directories(out);
        for (const auto& f : fs::directory_iterator(out)) if (f.path().extension() == ".ppm") fs::remove(f.path());

        gate::Stargate gate;
        if (!gate.begin(ScreenW, ScreenH)) { std::cerr << "begin failed\n"; return 1; }
        std::vector<uint16_t> screen(size_t(ScreenW) * ScreenH);

        // Script, in milliseconds:
        //   turn the knob (the symbol ring follows) -> press: dial 3 chevrons ->
        //   burst -> touches ripple the water -> long press: Atlantis -> touch
        //   -> press: shut down.
        const int dialAt = 1500, styleAt = 9400, closeAt = 11600, endAt = 13000;
        struct Touch { int t; float x, y; };
        const Touch touches[] = {{7700, 150, 100}, {8400, 92, 150}, {10300, 125, 115}};

        std::vector<uint16_t> classicOpen, atlantisOpen;
        int frame = 0, openingFrame = 0, burstStart = -1;
        bool savedDial = false, savedBurst = false, savedBurst2 = false, savedClosing = false;
        for (int t = 0; t < endAt; t += FrameMs) {
            if (t >= 250 && t < 1250 && t % 100 == 0) gate.turnRing(t < 750 ? 1.0f / 39 : -1.0f / 39);
            if (t == dialAt) gate.dial();
            for (const Touch& tc : touches) if (t == tc.t) gate.touch(tc.x, tc.y);
            if (t == styleAt) gate.nextStyle();
            if (t == closeAt) gate.shutdown();

            gate.update(FrameMs);
            if (gate.takeEvents() & gate::EvKawoosh) burstStart = t;
            gate.composeRows(0, ScreenH, screen.data());

            char name[32];
            std::snprintf(name, sizeof(name), "frame-%03d.ppm", frame++);
            round(screen, Zoom, true).save(out / name);
            if (burstStart >= 0 && t - burstStart <= int(config::BurstMs) + 450) {
                std::snprintf(name, sizeof(name), "opening-%03d.ppm", openingFrame++);
                round(screen, 2, false).save(out / name);
            }

            if (!savedDial && gate.state() == gate::GateState::Dialing && gate.lockedChevrons() == 1 && gate.phase() > 0.25f) {
                round(screen, 2, false).save(out / "dialing.ppm"); savedDial = true;
            }
            if (!savedBurst && burstStart >= 0 && t - burstStart >= 250) {
                round(screen, 2, false).save(out / "kawoosh.ppm"); savedBurst = true;
            }
            if (!savedBurst2 && burstStart >= 0 && t - burstStart >= int(config::BurstReturnMs) + 350) {
                round(screen, 2, false).save(out / "kawoosh2.ppm"); savedBurst2 = true;
            }
            if (t == 7600) { round(screen, 2, false).save(out / "open.ppm"); round(screen, 2, true).save(out / "device.ppm"); classicOpen = screen; }
            if (t == 8000) round(screen, 2, false).save(out / "ripple.ppm");
            if (t == 10200) atlantisOpen = screen;
            if (!savedClosing && gate.state() == gate::GateState::Closing && gate.phase() > 0.3f) {
                round(screen, 2, false).save(out / "closing.ppm"); savedClosing = true;
            }
        }
        if (classicOpen.empty() || atlantisOpen.empty() || !savedDial || !savedBurst || !savedBurst2 || !savedClosing)
            throw std::runtime_error("a still was not captured; check the script times");

        const Image a = round(classicOpen, 2, false), b = round(atlantisOpen, 2, false);
        Image styles(a.w * 2 + 16, a.h);
        for (size_t i = 0; i < styles.rgb.size(); i += 3) { styles.rgb[i] = 22; styles.rgb[i + 1] = 27; styles.rgb[i + 2] = 34; }
        for (int y = 0; y < a.h; ++y) for (int x = 0; x < a.w; ++x) {
            const uint8_t* p = &a.rgb[(size_t(y) * a.w + x) * 3];
            const uint8_t* q = &b.rgb[(size_t(y) * b.w + x) * 3];
            styles.set(x, y, p[0], p[1], p[2]);
            styles.set(x + a.w + 16, y, q[0], q[1], q[2]);
        }
        styles.save(out / "styles.ppm");
        saveLayout(out, "portrait.ppm", 135, 240, 2);
        saveLayout(out, "landscape.ppm", 240, 135, 2);
        saveLayout(out, "core2.ppm", 160, 120, 4); // actual Core2 render path, shown at 2x display size

        std::cout << frame << " frames written to " << out.string() << "\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 3; }
}
