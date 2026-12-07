// Copyright 2026 Luis Llamas. SPDX-License-Identifier: Apache-2.0
#include "Stargate.h"
#include <math.h>
#include <string.h>
#include <initializer_list>
#include <new>

namespace gate {
namespace {

constexpr float Tau = 6.28318530718f;
constexpr int Symbols = 39;              // cells on the symbol ring
// Radii, in outer-radius units.
constexpr float HorizonR = 0.70f;
constexpr float TrackIn = 0.745f, TrackOut = 0.885f;
constexpr float ChevIn = 0.80f, ChevOut = 1.07f, LensIn = 0.875f, LensOut = 1.02f;
// Timing, seconds.
constexpr float CascadeStep = 0.05f;     // the undialed chevrons light up one after another
constexpr float BurstSeconds = config::BurstMs * 0.001f;    // the water bursts out and is pulled back
constexpr float CloseSeconds = 1.1f;

// Chevron positions, clockwise from the top (0). Dialed ones lock in this
// order, the top one always last; the rest light up in the same order.
const uint8_t LockOrder[9] = {1, 8, 2, 7, 3, 6, 4, 5, 0};

// Ramp in front of the gate, in outer radii from the centre (y down).
constexpr float RampTop = 0.60f;
inline float rampHalf(float y) { return 0.16f + 0.50f * (y - RampTop); }   // deck half width
inline float railX(float y) { return 0.185f + 0.56f * (y - 0.50f); }      // top rail

// The open horizon: a water surface made of six travelling waves. Each one
// adds slope * cos(phase) * direction to the surface slope. Phase in turns:
// freq * (direction . position) - speed * time.
struct Wave { float dx, dy, freq, speed, slope; };
const Wave Waves[6] = {
    {0.80f, 0.60f, 2.3f, 0.23f, 0.10f},  {-0.50f, 0.87f, 3.1f, 0.29f, 0.10f},
    {0.96f, -0.28f, 4.7f, 0.41f, 0.11f}, {-0.85f, -0.53f, 6.3f, 0.50f, 0.10f},
    {0.20f, 0.98f, 8.9f, 0.61f, 0.08f},  {0.64f, -0.77f, 11.7f, 0.77f, 0.07f},
};
// Slope that mirrors the light (up and to the left) into the viewer: glints.
constexpr float GlintX = 0.16f, GlintY = 0.21f, GlintSize = 0.020f;

inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
inline float smooth(float t) { t = clamp01(t); return t * t * (3 - 2 * t); }
inline float fract(float v) { return v - floorf(v); }
inline int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
inline uint16_t rgb(int r, int g, int b) {
    return uint16_t((clamp255(r) >> 3) << 11 | (clamp255(g) >> 2) << 5 | (clamp255(b) >> 3));
}
inline void unpack(uint16_t c, int& r, int& g, int& b) { r = (c >> 11) << 3; g = ((c >> 5) & 63) << 2; b = (c & 31) << 3; }
inline uint16_t mix(uint16_t under, int r, int g, int b, float alpha) {
    if (alpha >= 1) return rgb(r, g, b);
    int ur, ug, ub;
    unpack(under, ur, ug, ub);
    return rgb(int(ur + (r - ur) * alpha), int(ug + (g - ug) * alpha), int(ub + (b - ub) * alpha));
}
inline uint32_t hash(uint32_t x, uint32_t y) {
    uint32_t h = x * 374761393u + y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
inline float noise(int x, int y, float amount) { return (float(hash(uint32_t(x), uint32_t(y)) & 255) / 255 - 0.5f) * amount; }

struct Stop { uint8_t at, r, g, b; };
// Water light ramps: deep indigo-blue, light blue, white.
const Stop ClassicWater[] = {{0, 2, 3, 18}, {55, 18, 24, 98}, {110, 42, 58, 178},
                             {165, 104, 128, 234}, {215, 198, 212, 255}, {255, 255, 255, 255}};
const Stop AtlantisWater[] = {{0, 0, 10, 30}, {55, 8, 56, 138}, {110, 30, 118, 218},
                              {165, 110, 190, 255}, {215, 206, 238, 255}, {255, 255, 255, 255}};

struct Look {
    uint8_t wall[3], floor[3], plate[3], stone[3], lip[3], chevron[3];
    uint8_t lightOn[3], lightOff[3], lamp[3], track[3], glyph[3], spill[3], ramp[3], rail[3];
    int baseLight;   // event horizon brightness
};
const Look Looks[2] = {
    // Classic: grey stone, orange chevrons, concrete room.
    {{30, 33, 40}, {34, 36, 40}, {16, 17, 20}, {120, 120, 117}, {70, 70, 72}, {156, 152, 146},
     {255, 120, 34}, {70, 22, 12}, {255, 176, 90}, {82, 83, 88}, {160, 160, 162}, {60, 110, 255},
     {52, 56, 64}, {150, 154, 162}, 56},
    // Atlantis: dark slate ring, cyan lights, teal room.
    {{14, 46, 50}, {20, 38, 40}, {10, 22, 24}, {72, 82, 94}, {42, 48, 56}, {100, 112, 128},
     {80, 215, 255}, {12, 36, 52}, {130, 230, 255}, {56, 64, 76}, {120, 134, 150}, {80, 175, 255},
     {40, 54, 60}, {118, 140, 150}, 70},
};

}  // namespace

Stargate::~Stargate() {
    delete[] scene_; delete[] qAngle_; delete[] qRadius_; delete[] particles_;
}

size_t Stargate::memoryBytes() const {
    return size_t(width_) * height_ * 2 + size_t(qW_) * qH_ * 4 + size_t(config::BurstParticles) * sizeof(BurstParticle) + sizeof(*this);
}

const char* Stargate::styleName(Style style) {
    return style == Style::Atlantis ? "Atlantis" : "Classic";
}

bool Stargate::begin(uint16_t width, uint16_t height, uint32_t seed) {
    if (width < 64 || height < 48 || width > 480 || height > 480) return false;
    const int qW = width / 2 + 1, qH = height / 2 + 1;
    uint16_t* scene = new (std::nothrow) uint16_t[size_t(width) * height];
    uint16_t* qAngle = new (std::nothrow) uint16_t[size_t(qW) * qH];
    uint16_t* qRadius = new (std::nothrow) uint16_t[size_t(qW) * qH];
    static_assert(config::BurstParticles > 0 && config::BurstParticles < NoParticle, "Invalid burst particle count");
    BurstParticle* particles = new (std::nothrow) BurstParticle[config::BurstParticles];
    if (!scene || !qAngle || !qRadius || !particles) {
        delete[] scene; delete[] qAngle; delete[] qRadius; delete[] particles;
        return false;
    }
    delete[] scene_; delete[] qAngle_; delete[] qRadius_; delete[] particles_;
    scene_ = scene; qAngle_ = qAngle; qRadius_ = qRadius; particles_ = particles;
    width_ = width; height_ = height; qW_ = qW; qH_ = qH;
    burstAge_ = -1;
    memset(particleRows_, 0xFF, sizeof(particleRows_));
    cx_ = (width - 1) * 0.5f;
    cy_ = (height - 1) * 0.5f;
    outer_ = (width < height ? width : height) * 0.5f * config::GateRadius;

    // One quadrant of polar coordinates; polar() mirrors it. Pixel centres sit
    // half a pixel off the axes on even sizes.
    const float offX = (width % 2) ? 0.0f : 0.5f, offY = (height % 2) ? 0.0f : 0.5f;
    for (int j = 0; j < qH; ++j) {
        for (int i = 0; i < qW; ++i) {
            const float dx = i + offX, dy = j + offY;
            const float r = sqrtf(dx * dx + dy * dy) / outer_ * 8192.0f;
            qRadius_[j * qW + i] = uint16_t(r > 65535 ? 65535 : r);
            qAngle_[j * qW + i] = uint16_t(atan2f(dy, dx) / (Tau / 4) * 65535.0f);
        }
    }
    for (int i = 0; i < 1024; ++i) sine_[i] = sinf(Tau * i / 1024.0f);
    for (int i = 0; i < 64; ++i) {
        const float q = i / 63.0f;
        glowLut_[i] = uint8_t(255 * expf(-(q * 0.09f) / 0.011f));
        glintLut_[i] = uint8_t(255 * expf(-q * 3.5f) * (1 - q));
    }

    rng_ = seed ? seed : 1;
    // Made-up symbols: a few strokes on a 3x4 grid, never too sparse.
    for (auto& g : glyphs_) {
        int bits = 0;
        uint16_t m = 0;
        while (bits < 5) {
            m = uint16_t(rnd() * 4096) & 0xFFF;
            bits = 0;
            for (uint16_t v = m; v; v &= uint16_t(v - 1)) ++bits;
        }
        g = m;
    }

    state_ = GateState::Idle;
    time_ = phaseTime_ = 0;
    step_ = locked_ = 0;
    for (auto& l : lit_) l = false;
    trackRot_ = trackFrom_ = trackTo_ = trackSpeed_ = manualTurn_ = 0;
    engage_ = spill_ = horizon_ = flash_ = surge_ = 0;
    highlightCell_ = -1;
    rippleCount_ = dropCount_ = 0;
    events_ = 0;
    setStyle(style_);
    return true;
}

void Stargate::setStyle(Style style) {
    if (uint8_t(style) >= uint8_t(Style::Count)) style = Style::Classic;
    style_ = style;
    const Stop* ramp = style == Style::Atlantis ? AtlantisWater : ClassicWater;
    int s = 0;
    for (int i = 0; i < 256; ++i) {
        while (ramp[s + 1].at < i) ++s;
        const Stop& a = ramp[s];
        const Stop& b = ramp[s + 1];
        const float t = float(i - a.at) / float(b.at - a.at);
        palette_[i] = rgb(int(a.r + (b.r - a.r) * t), int(a.g + (b.g - a.g) * t), int(a.b + (b.b - a.b) * t));
    }
    if (scene_) buildScene();
}

float Stargate::rnd() {
    rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
    return float(rng_ & 0xFFFFFFu) / 16777216.0f;
}

float Stargate::wave(float turns) const {
    const float p = fract(turns) * 1024.0f;
    const int i = int(p) & 1023;
    return sine_[i] + (sine_[(i + 1) & 1023] - sine_[i]) * (p - int(p));
}

// Radius (outer radii) and angle (turns, 0 = right, 0.75 = top) of a pixel.
inline void Stargate::polar(int x, int y, float& rr, float& a) const {
    const int kx = 2 * x - (width_ - 1), ky = 2 * y - (height_ - 1);
    const int idx = ((ky < 0 ? -ky : ky) >> 1) * qW_ + ((kx < 0 ? -kx : kx) >> 1);
    rr = qRadius_[idx] * (1.0f / 8192.0f);
    const float q = qAngle_[idx] * (0.25f / 65535.0f);
    a = kx >= 0 ? (ky >= 0 ? q : 1 - q) : (ky >= 0 ? 0.5f - q : 0.5f + q);
}

// ---------------------------------------------------------------------------
// Static scene, drawn once per style with 2x2 supersampling: the room seen
// through the gate, the stone ring, its clamps, the wall and floor around it
// and the ramp in front. Everything that moves or lights up is drawn on top
// in composeRows().

void Stargate::buildScene() {
    const int W = width_, H = height_;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            int sum[3] = {0, 0, 0}, c[3], fronts = 0;
            for (int s = 0; s < 4; ++s) {
                bool front = false;
                sceneSample(x + ((s & 1) ? 0.25f : -0.25f), y + ((s & 2) ? 0.25f : -0.25f), c, front);
                sum[0] += c[0]; sum[1] += c[1]; sum[2] += c[2];
                fronts += front ? 1 : 0;
            }
            const int grain = int(noise(x, y, 7));
            const uint16_t col = rgb(sum[0] / 4 + grain, sum[1] / 4 + grain, sum[2] / 4 + grain);
            scene_[size_t(y) * W + x] = uint16_t((col & 0xFFFEu) | (fronts >= 2 ? 1u : 0u));
        }
    }
}

void Stargate::sceneSample(float x, float y, int out[3], bool& front) const {
    const Look& k = Looks[uint8_t(style_)];
    const float X = (x - cx_) / outer_, Y = (y - cy_) / outer_;
    const float rr = sqrtf(X * X + Y * Y);
    float a = atan2f(Y, X) / Tau;
    if (a < 0) a += 1;
    const float up = -wave(a);                   // +1 at the top of the ring
    const float light = 0.80f + 0.30f * up;      // lit from above
    const float ax = fabsf(X);
    float r, g, b;

    // ---- The ramp, in front of everything: a grated deck in perspective and
    // two railings with posts.
    if (Y > 0.47f) {
        const float rx = railX(Y), th = 0.009f + 0.016f * (Y - 0.50f);
        bool rail = Y > 0.50f && (fabsf(ax - rx) < th || (Y > 0.56f && fabsf(ax - railX(Y - 0.075f)) < th * 0.7f));
        for (const float py : {0.53f, 0.66f, 0.86f, 1.18f}) {
            const float postX = railX(py), deckY = RampTop + (postX - 0.16f) / 0.50f;
            if (Y > py && Y < deckY + 0.02f && fabsf(ax - postX) < 0.006f + 0.012f * (py - 0.5f)) rail = true;
        }
        if (rail) {
            const float edge = 1 - fabsf(ax - rx) / th;   // rounded tube: bright along its middle
            const float v = 0.55f + 0.45f * clamp01(edge) + 0.10f * Y;
            out[0] = int(k.rail[0] * v); out[1] = int(k.rail[1] * v); out[2] = int(k.rail[2] * v);
            front = true;
            return;
        }
        if (Y > RampTop && ax < rampHalf(Y)) {
            const float depth = 1 / (Y - 0.42f), u = X / rampHalf(Y);
            float v = 0.70f + 0.35f * (Y - RampTop) - 0.25f * u * u;
            if (fract(depth * 1.6f) < 0.16f) v *= 0.55f;                   // cross slats
            else if (fract(u * 7 + 0.5f) < 0.14f) v *= 0.70f;              // grating
            if (Y < RampTop + 0.018f) v = 1.25f;                            // the lit end of the deck
            if (ax > rampHalf(Y) - 0.012f) v *= 0.6f;                       // side edge
            out[0] = int(k.ramp[0] * v); out[1] = int(k.ramp[1] * v); out[2] = int(k.ramp[2] * v);
            front = true;
            return;
        }
    }

    if (rr < HorizonR + 0.01f) {
        // The room behind the gate: a back wall with panels and a lamp, and a
        // floor in perspective. Only visible while the gate is idle.
        const float u = X / HorizonR, v = Y / HorizonR;
        if (v > 0.18f) {
            const float s = v - 0.18f + 0.03f;
            const float depth = 0.3f / s, side = u / s * 0.3f;
            const bool line = fract(depth) < 0.06f / s * 0.1f + 0.03f || fract(side * 1.2f) < 0.05f;
            const float f = (0.45f + 1.1f * s) * (line ? 0.7f : 1.0f);
            r = k.floor[0] * f; g = k.floor[1] * f; b = k.floor[2] * f;
        } else {
            const float f = 0.55f + 0.45f * (1 - fabsf(u)) * (0.6f + 0.4f * (v + 1));
            r = k.wall[0] * f; g = k.wall[1] * f; b = k.wall[2] * f;
            if (fract(u * 3 + 0.5f) < 0.025f) { r *= 0.7f; g *= 0.7f; b *= 0.7f; }
            if (fabsf(v + 0.25f) < 0.012f) { r *= 0.75f; g *= 0.75f; b *= 0.75f; }
            const float lu = u, lv = v + 0.62f;
            const float glow = 1 / (1 + (lu * lu * 9 + lv * lv * 30) * 12);
            if (fabsf(lu) < 0.07f && fabsf(lv) < 0.025f) { r = k.lamp[0]; g = k.lamp[1]; b = k.lamp[2]; }
            else { r += k.lamp[0] * glow * 0.7f; g += k.lamp[1] * glow * 0.7f; b += k.lamp[2] * glow * 0.7f; }
        }
        // The lip casts a soft shadow on the edge of the opening.
        const float shade = clamp01((HorizonR - rr) / 0.06f);
        r *= 0.4f + 0.6f * shade; g *= 0.4f + 0.6f * shade; b *= 0.4f + 0.6f * shade;
    } else if (rr < TrackIn) {
        // Inner lip: its bevel faces the centre, so it catches light at the bottom.
        const float t = (rr - HorizonR) / (TrackIn - HorizonR);
        const float v = light * (t < 0.45f ? 0.75f - 0.35f * up : 1.05f);
        r = k.lip[0] * v; g = k.lip[1] * v; b = k.lip[2] * v;
    } else if (rr < TrackOut) {
        r = k.track[0] * light; g = k.track[1] * light; b = k.track[2] * light;   // redrawn every frame
    } else if (rr <= 1.0f) {
        float v = light;
        const float groove = fract(a * Symbols);
        if (groove < 0.04f) v *= 0.55f;                                          // segment grooves
        else if (groove < 0.075f) v *= 1.15f;                                     // their lit edge
        if (rr > 0.978f) v *= 0.80f + 0.50f * up;                                 // outer bevel faces out
        else if (rr < 0.905f) v *= 0.85f - 0.40f * up;                            // inner bevel faces in
        if (fabsf(rr - 0.94f) < 0.006f) v *= 0.75f;                               // carved line
        const float n = noise(int(a * 520), int(rr * 120), 26) + noise(int(a * 140), int(rr * 30), 18);
        r = k.stone[0] * v + n; g = k.stone[1] * v + n; b = k.stone[2] * v + n;
    } else if (rr < 1.065f) {
        // Back plate right behind the ring, with bolts.
        const float f = 0.75f + 0.15f * up;
        r = k.plate[0] * f; g = k.plate[1] * f; b = k.plate[2] * f;
        const float ba = fract(a * 18 + 0.5f) - 0.5f;
        const float bd = (ba * ba) * 40 + (rr - 1.035f) * (rr - 1.035f) * 900;
        if (bd < 0.04f) { const float h = 1.8f + 0.6f * up; r *= h; g *= h; b *= h; }
        if (rr < 1.012f) { r *= 0.5f; g *= 0.5f; b *= 0.5f; }                     // shadow under the ring
    } else if (Y > 0.93f) {
        // Floor, with a hazard stripe across it.
        const float f = 0.55f + 0.5f * (Y - 0.93f);
        r = k.floor[0] * f; g = k.floor[1] * f; b = k.floor[2] * f;
        if (Y > 1.02f && Y < 1.07f) {
            if (fract((X + Y) * 9) < 0.5f) { r = 150; g = 120; b = 28; } else { r *= 0.6f; g *= 0.6f; b *= 0.6f; }
        }
    } else {
        // The wall of the room: concrete panels, a pipe and two lamps.
        const float f = 0.55f + 0.25f * clamp01(1 - fabsf(Y)) + 0.12f * clamp01(-Y);
        r = k.wall[0] * f; g = k.wall[1] * f; b = k.wall[2] * f;
        if (fract(X * 2.4f + 0.5f) < 0.03f || fract(Y * 1.8f) < 0.02f) { r *= 0.72f; g *= 0.72f; b *= 0.72f; }
        const float n = noise(int(X * 90), int(Y * 90), 10);
        r += n; g += n; b += n;
        if (fabsf(Y + 1.02f) < 0.035f) {                                          // pipe along the top
            const float v = 1.3f - fabsf(Y + 1.03f) * 20;
            r = 70 * v; g = 72 * v; b = 76 * v;
        }
        for (const float side : {-1.0f, 1.0f}) {                                  // wall lamps
            const float lx = X - side * 1.12f, ly = Y + 0.30f;
            const float d2 = lx * lx * 1.6f + ly * ly;
            if (fabsf(lx) < 0.035f && fabsf(ly) < 0.022f) { r = k.lamp[0]; g = k.lamp[1]; b = k.lamp[2]; }
            else { const float gl = 0.9f / (1 + d2 * 300); r += k.lamp[0] * gl; g += k.lamp[1] * gl; b += k.lamp[2] * gl; }
        }
    }

    // Red clamps hold the ring at four points.
    if (rr > 0.975f && rr < 1.30f) {
        for (const float c : {0.139f, 0.361f}) {
            for (const float sgn : {-1.0f, 1.0f}) {
                const float d = (fract(a - (0.75f + sgn * c) + 0.5f) - 0.5f) * Tau * rr;   // arc length
                if (fabsf(d) < 0.075f) {
                    const float edge = 1 - fabsf(d) / 0.075f;
                    float v = (0.65f + 0.35f * up) * (edge < 0.15f ? 0.55f : 1.0f);
                    if (fract(rr * 32) < 0.3f) v *= 0.6f;                         // ribs
                    if (rr < 0.99f) v *= 0.6f;
                    r = 150 * v; g = 34 * v; b = 30 * v;
                }
            }
        }
    }
    out[0] = int(r); out[1] = int(g); out[2] = int(b);
}

// ---------------------------------------------------------------------------
// Dialing

// When the water bursts out, counted from the start of the Kawoosh state:
// right after the undialed chevrons have lit up.
static float burstAt() {
    const int dialed = config::Chevrons < 1 ? 1 : (config::Chevrons > 9 ? 9 : config::Chevrons);
    return (9 - dialed) * CascadeStep + 0.10f;
}

void Stargate::dial() {
    if (state_ != GateState::Idle) return;
    state_ = GateState::Dialing;
    step_ = locked_ = 0;
    for (auto& l : lit_) l = false;
    startStep();
}

void Stargate::shutdown() {
    if (state_ == GateState::Open || (state_ == GateState::Kawoosh && phaseTime_ >= burstAt())) {
        state_ = GateState::Closing;
        phaseTime_ = 0;
        flash_ = 0;
        burstAge_ = -1;
        memset(particleRows_, 0xFF, sizeof(particleRows_));
        events_ |= EvShutdown;
    } else if (state_ == GateState::Dialing || state_ == GateState::Kawoosh) {
        // Aborting the dial: chevrons release, nothing to close.
        state_ = GateState::Idle;
        for (auto& l : lit_) l = false;
        locked_ = 0;
        engage_ = 0;
        trackSpeed_ = 0;
        trackTo_ = trackRot_;
        highlightCell_ = -1;
    }
}

void Stargate::turnRing(float turns) {
    if (state_ == GateState::Idle) manualTurn_ += turns;
}

void Stargate::addRipple(float u, float v) {
    Ripple& r = ripples_[rippleCount_ < 4 ? rippleCount_++ : 0];
    r.u = u; r.v = v; r.age = 0;
    spawnDrops(14, u * HorizonR, v * HorizonR, 0.02f, 0.45f);   // a little splash
    events_ |= EvRipple;
}

bool Stargate::touch(float x, float y) {
    if (state_ != GateState::Open) return false;
    const float R = outer_ * HorizonR;
    const float u = (x - cx_) / R, v = (y - cy_) / R;
    if (u * u + v * v > 1) return false;
    addRipple(u, v);
    return true;
}

void Stargate::ripple() {
    if (state_ != GateState::Open) return;
    const float a = rnd(), d = 0.55f * sqrtf(rnd());
    addRipple(d * wave(a + 0.25f), d * wave(a));
}

void Stargate::startStep() {
    phaseTime_ = 0;
    const float dir = (step_ & 1) ? -1.0f : 1.0f;     // the ring alternates direction
    const int cell = int(rnd() * Symbols) % Symbols;
    // Rotation that brings `cell` under the top chevron (angle 0.75 turns).
    const float aligned = 0.75f - (cell + 0.5f) / Symbols;
    const float target = trackRot_ + dir * (0.30f + 0.35f * rnd());
    float to = aligned + floorf(target - aligned + 0.5f);
    if ((to - trackRot_) * dir < 0.2f) to += dir;
    trackFrom_ = trackRot_;
    trackTo_ = to;
    highlightCell_ = cell;
    events_ |= EvSpinStart;
}

void Stargate::spawnDrops(int count, float x, float y, float radius, float speed) {
    for (int i = 0; i < count && dropCount_ < MaxDrops; ++i) {
        Drop& d = drops_[dropCount_++];
        const float a = rnd(), sn = wave(a), cs = wave(a + 0.25f);
        const float r = radius * (0.7f + 0.35f * rnd());
        const float s = speed * (0.4f + rnd());
        d.x = x + r * cs; d.y = y + r * sn;
        d.vx = cs * s;
        d.vy = sn * s - speed * 0.3f;   // splashes jump up a little
        d.age = 0;
        d.life = 0.35f + 0.55f * rnd();
    }
}

// The opening, in three acts, with native-resolution motes:
//  1. Eruption: turning motes leave a small core in staggered jets, white-hot,
//     and the burst bulges towards the viewer (deeper motes spill over the stone).
//  2. Turbulence: radial braking holds their spread while a changing curl field
//     keeps them moving over a continuous, depth-dependent turn.
//  3. Suction: a spring pulls them back into the water, where they fade out.
// The water forms alongside the eruption, advancing from the rim inwards.
constexpr float BurstStagger = 0.24f;   // seconds over which the jets leave the core
constexpr int MaxTrail = 7;             // trail length in pixels (particleRow scans this far)

static float burstDelay(int i) {
    const float u = float(hash(uint32_t(i), 0x0B0E57u) & 1023) * (1.0f / 1023);
    return BurstStagger * u * u;        // most motes leave at once, the rest follow
}

void Stargate::spawnBurst() {
    burstAge_ = 0;
    const float lobes = rnd();          // where the jets are strongest, per opening
    for (int i = 0; i < config::BurstParticles; ++i) {
        BurstParticle& p = particles_[i];
        const float a = rnd(), r = 0.10f * sqrtf(rnd());
        const float cs = wave(a + 0.25f), sn = wave(a);
        p.depth = uint8_t(rnd() * 255);
        // A few uneven lobes turn the shell into ragged jets.
        const float jets = 0.72f + 0.18f * wave(a * 5 + lobes) + 0.10f * wave(a * 11 - lobes);
        const float kick = (1.4f + 2.0f * rnd()) * jets;
        p.x = r * cs; p.y = r * sn;
        p.vx = cs * kick + (rnd() - 0.5f) * 0.6f;
        p.vy = sn * kick + (rnd() - 0.5f) * 0.6f;
        p.next = NoParticle;
    }
    updateBurst(0);
}

void Stargate::updateBurst(float dt) {
    if (burstAge_ < 0) return;
    burstAge_ += dt;
    memset(particleRows_, 0xFF, sizeof(particleRows_));
    if (burstAge_ >= BurstSeconds) { burstAge_ = -1; return; }
    const float t = burstAge_;
    const float swirl = 0.70f + 0.30f * smooth(t / 0.35f);          // eddies are present from birth
    const float returnAt = config::BurstReturnMs * 0.001f;
    const float hold = smooth((t - 0.22f) / 0.36f) * (1 - smooth((t - returnAt) / 0.25f));
    const float pull = 14 * smooth((t - returnAt) / 0.65f);        // churn at full spread before returning
    const float bulge = 0.60f * smooth(t / 0.20f) * (1 - smooth((t - returnAt) / 0.55f));
    const float fade = smooth((BurstSeconds - t) / 0.40f);
    // Semi-implicit drag stays stable at slow device frame rates.
    const float drag = 1 / (1 + dt * (3.6f - smooth((t - 0.18f) / 0.40f)));
    for (int i = 0; i < config::BurstParticles; ++i) {
        BurstParticle& p = particles_[i];
        const float age = t - burstDelay(i);
        if (age < 0) continue;                                        // still in the core
        const float depth = p.depth * (1.0f / 255);
        // Curl of three travelling sine potentials, evaluated at the particle.
        // Nearby motes share eddies; depth offsets give several moving layers.
        const float z = depth * 0.08f;
        const float a = wave(p.x * 1.7f + p.y * 2.3f - t * 0.65f + z);
        const float b = wave(-p.x * 4.3f + p.y * 3.1f + t * 0.83f - z);
        const float c = wave(p.x * 7.7f + p.y * 0.9f - t * 1.1f + z);
        const float flowX = 0.65f * a + 0.28f * b + 0.04f * c;
        const float flowY = -0.48f * a + 0.39f * b - 0.32f * c;
        const float step = age < dt ? age : dt;                        // born mid-frame
        const float radius2 = p.x * p.x + p.y * p.y;
        p.vx = (p.vx + (flowX * 6.2f * swirl - p.x * pull) * step) * drag;
        p.vy = (p.vy + (flowY * 6.2f * swirl - p.y * pull) * step) * drag;
        // Brake only radial motion: eddies keep moving across the held cloud.
        if (hold > 0 && radius2 > 1e-6f) {
            const float radial = (p.vx * p.x + p.vy * p.y) / radius2;
            p.vx -= p.x * radial * hold;
            p.vy -= p.y * radial * hold;
        }
        p.x += p.vx * step; p.y += p.vy * step;
        if (hold > 0 && radius2 > 1e-6f) {
            // Tangential Euler steps also drift outwards; keep the held radius.
            const float moved2 = p.x * p.x + p.y * p.y;
            if (moved2 > 1e-6f) {
                const float correction = 1 + hold * (sqrtf(radius2 / moved2) - 1);
                p.x *= correction; p.y *= correction;
            }
        }
        // Carry the same turn through eruption, hold and return. Rotating both
        // position and velocity preserves the radial pause and local eddies.
        const float turnRate = 1.15f + 0.65f * depth;              // radians/second, varied by layer
        const float halfTurn = turnRate * step * 0.5f;
        const float turnNorm = 1 / (1 + halfTurn * halfTurn);
        const float sn = 2 * halfTurn * turnNorm;
        const float cs = (1 - halfTurn * halfTurn) * turnNorm;
        const float beforeX = p.x, beforeVx = p.vx;
        p.x = beforeX * cs - p.y * sn; p.y = beforeX * sn + p.y * cs;
        p.vx = beforeVx * cs - p.vy * sn; p.vy = beforeVx * sn + p.vy * cs;
        const float motionX = p.vx - p.y * turnRate;
        const float motionY = p.vy + p.x * turnRate;
        const float perspective = 1 + depth * bulge;
        const float sx = cx_ + p.x * outer_ * perspective, sy = cy_ + p.y * outer_ * perspective;
        p.sx = int16_t(floorf(sx)); p.sy = int16_t(floorf(sy));
        p.subX = uint8_t((sx - p.sx) * 255); p.subY = uint8_t((sy - p.sy) * 255);
        // Trail: the distance covered in ~1/15 s, capped to MaxTrail pixels.
        const float tx = motionX * outer_ * perspective * 0.065f;
        const float ty = motionY * outer_ * perspective * 0.065f;
        const float trailScale = float(MaxTrail) / (fabsf(tx) + fabsf(ty) + float(MaxTrail));
        p.dx = int8_t(tx * trailScale);
        p.dy = int8_t(ty * trailScale);
        // Fast motes are white-hot; slow ones glow blue. A soft twinkle per mote.
        const float speed = fabsf(motionX) + fabsf(motionY);
        const uint32_t h = hash(uint32_t(i), rng_);
        const float glint = 0.80f + 0.20f * wave(t * (1.5f + depth) + (h & 255) * (1.0f / 255));
        const float r2 = p.x * p.x + p.y * p.y;
        const float absorb = pull > 0 ? 0.25f + 0.75f * smooth(r2 / 0.03f) : 1;   // swallowed by the centre
        const float birth = smooth(age / 0.04f);
        float l = (60 + 95 * depth + ((h >> 8) & 47) + 70 * speed) * fade * glint * absorb * birth;
        p.light = uint8_t(l > 255 ? 255 : l);
        if (p.sy < 0 || p.sy >= height_ || p.sx < -MaxTrail || p.sx >= width_ + MaxTrail) continue;
        p.next = particleRows_[p.sy];
        particleRows_[p.sy] = uint16_t(i);
    }
}

// Bright core of the eruption, added to the horizon while it bursts:
// a disc of light whose edge races out with the jets, then dims.
float Stargate::burstGlow(float rn) const {
    if (burstAge_ < 0 || burstAge_ > 0.90f) return 0;
    const float front = 0.20f + 0.95f * smooth(burstAge_ / 0.28f);
    const float d = rn / front;
    if (d >= 1) return 0;
    const float e = 1 - d * d;
    return 190 * e * e * (1 - smooth((burstAge_ - 0.06f) / 0.84f));
}

// Additive subpixel trails, gathered from just the nearby scanline buckets.
// No big circles, height maps, blur passes or frame-random surface noise.
void Stargate::particleRow(int y, uint16_t* light) const {
    memset(light, 0, size_t(width_) * sizeof(uint16_t));
    const int first = y > MaxTrail + 1 ? y - MaxTrail - 1 : 0;
    const int last = y + MaxTrail < height_ ? y + MaxTrail : height_ - 1;
    for (int row = first; row <= last; ++row) {
        for (uint16_t i = particleRows_[row]; i != NoParticle; i = particles_[i].next) {
            const BurstParticle& p = particles_[i];
            // Quick reject: the trail spans rows sy - dy .. sy (+1 for subpixels).
            const int top = p.dy > 0 ? p.sy - p.dy : p.sy, bottom = (p.dy > 0 ? p.sy : p.sy - p.dy) + 1;
            if (y < top || y > bottom) continue;
            // Integer interpolation visits each pixel of the short trail once.
            const int ax = p.dx < 0 ? -p.dx : p.dx, ay = p.dy < 0 ? -p.dy : p.dy;
            const int steps = ax > ay ? ax : ay;
            for (int j = 0; j <= steps; ++j) {
                const int sy = p.sy - (steps ? p.dy * j / steps : 0);
                const int sx = p.sx - (steps ? p.dx * j / steps : 0);
                if (y != sy && y != sy + 1) continue;
                const int wy = y == sy ? 255 - p.subY : p.subY;
                const int power = p.light * (steps + 1 - j) * wy / ((steps + 1) * 255);
                for (int k = 0; k < 2; ++k) {
                    const int x = sx + k;
                    if (x < 0 || x >= width_) continue;
                    const int wx = k ? p.subX : 255 - p.subX;
                    const int v = light[x] + power * wx * 3 / (255 * 2);
                    light[x] = uint16_t(v > 1023 ? 1023 : v);
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------

void Stargate::update(uint32_t dtMs) {
    if (!scene_) return;
    const float dt = (dtMs > 100 ? 100 : dtMs) * 0.001f;
    time_ += dt;
    const float prev = phaseTime_;
    phaseTime_ += dt;
    const float t = phaseTime_;

    for (int i = 0; i < rippleCount_;) {
        ripples_[i].age += dt;
        if (ripples_[i].age > 3.0f) ripples_[i] = ripples_[--rippleCount_];
        else ++i;
    }
    // Spray: flies outwards, slows down, falls, fades.
    for (int i = 0; i < dropCount_;) {
        Drop& d = drops_[i];
        d.age += dt;
        if (d.age >= d.life) { d = drops_[--dropCount_]; continue; }
        const float drag = 1 / (1 + 1.8f * dt);
        d.vx *= drag;
        d.vy = d.vy * drag + 1.6f * dt;
        d.x += d.vx * dt;
        d.y += d.vy * dt;
        ++i;
    }
    updateBurst(dt);

    switch (state_) {
        case GateState::Idle:
            spill_ = 0; horizon_ = 0; surge_ = 0; engage_ = 0;
            // Turned by hand: the ring follows the knob, with a little inertia.
            if (manualTurn_ != 0) { trackTo_ += manualTurn_; manualTurn_ = 0; }
            if (trackTo_ != trackRot_) {
                const float before = trackRot_;
                trackRot_ += (trackTo_ - trackRot_) * clamp01(dt * 14);
                if (fabsf(trackTo_ - trackRot_) < 1e-4f) trackRot_ = trackTo_;
                trackSpeed_ = fabsf(trackRot_ - before) / (dt > 0 ? dt : 1);
            } else {
                trackSpeed_ = 0;
            }
            break;

        case GateState::Dialing: {
            const float spin = config::SpinMs * 0.001f, lock = config::LockMs * 0.001f;
            const bool last = step_ + 1 >= config::Chevrons;
            const uint8_t pos = last ? 0 : LockOrder[step_ % 8];
            if (t < spin) {
                const float before = trackRot_;
                trackRot_ = trackFrom_ + (trackTo_ - trackFrom_) * smooth(t / spin);
                trackSpeed_ = fabsf(trackRot_ - before) / (dt > 0 ? dt : 1);
                engage_ = 0;
            } else {
                trackRot_ = trackTo_;
                trackSpeed_ = 0;
                const float lp = (t - spin) / lock;
                // The top chevron moves down onto the symbol, then back up.
                engage_ = last ? smooth(lp * 2.5f) : (lp < 0.4f ? smooth(lp * 2.5f) : smooth((1 - lp) * 2.5f));
                const float engageAt = spin + lock * 0.3f, lockAt = spin + lock * 0.45f;
                if (prev < engageAt && t >= engageAt) events_ |= EvEngage;
                if (prev < lockAt && t >= lockAt) { lit_[pos] = true; ++locked_; events_ |= EvLock; }
            }
            if (t >= spin + lock) {
                if (last) {
                    state_ = GateState::Kawoosh;
                    phaseTime_ = 0;
                    highlightCell_ = -1;
                } else {
                    const float overshoot = t - (spin + lock);   // keep the rhythm exact
                    ++step_;
                    startStep();
                    phaseTime_ = overshoot;
                }
            }
            break;
        }

        case GateState::Kawoosh: {
            engage_ = 1;
            // The chevrons that were not dialed light up one after another.
            for (const uint8_t p : LockOrder) {
                if (lit_[p]) continue;
                if (t < (locked_ - config::Chevrons + 1) * CascadeStep) break;
                lit_[p] = true; ++locked_; events_ |= EvLock;
            }
            // Then the water bursts out, is pulled back, and settles.
            const float at = burstAt();
            if (prev < at && t >= at) { spawnBurst(); surge_ = 1; events_ |= EvKawoosh; }
            if (t >= at) {
                const float b = t - at;
                horizon_ = 1;
                flash_ = clamp01(1 - b / 0.09f);
                spill_ = 1.6f - 0.75f * clamp01((b - 0.25f) / 0.7f);
                if (b >= BurstSeconds) { state_ = GateState::Open; phaseTime_ = 0; flash_ = 0; }
            }
            break;
        }

        case GateState::Open:
            engage_ = 1;
            horizon_ = 1;
            surge_ *= 1 / (1 + dt * 0.9f);
            spill_ = 0.85f + 0.06f * wave(time_ * 0.21f);
            if (config::AutoCloseMs && t * 1000 > config::AutoCloseMs) shutdown();
            break;

        case GateState::Closing: {
            // The puddle drains towards the centre; then the chevrons release.
            horizon_ = 1 - smooth(t / 0.65f);
            spill_ = 0.85f * horizon_;
            if (t >= 0.8f && locked_) {
                for (auto& l : lit_) l = false;
                locked_ = 0;
            }
            engage_ = 1 - clamp01((t - 0.8f) / 0.25f);
            if (t >= CloseSeconds) { state_ = GateState::Idle; phaseTime_ = 0; horizon_ = 0; rippleCount_ = 0; trackTo_ = trackRot_; }
            break;
        }
    }
}

// ---------------------------------------------------------------------------
bool Stargate::composeRows(int y0, int rows, uint16_t* out, uint8_t scale, bool swapBytes) const {
    if (!scene_ || !out || scale == 0 || y0 < 0 || rows <= 0 || y0 + rows > height_) return false;
    const Look& k = Looks[uint8_t(style_)];
    const int W = width_, outW = W * scale;
    const float px = 1.0f / outer_;                       // one pixel, in outer radii
    const float flicker = 0.93f + 0.07f * wave(time_ * 3.7f);
    const bool water = horizon_ > 0;
    const float Rh = outer_ * HorizonR;
    const bool blur = trackSpeed_ > 0.2f;
    const float blurStep = trackSpeed_ * 0.012f;           // turns between motion-blur samples
    uint8_t dropBuf[480];
    uint16_t burstLight[480];
    const bool bursting = burstAge_ >= 0;
    // A thin rim appears with the first motes, then the water fills inwards.
    const float openingHole = bursting ? 0.96f * (1 - smooth(burstAge_ / 0.65f)) : 0;

    // Horizon waves: phase (turns) = rowPhase + x * perPixel.
    float perPixel[6], waveTime[6], slopeX[6], slopeY[6];
    for (int i = 0; i < 6; ++i) {
        perPixel[i] = Waves[i].dx * Waves[i].freq / Rh;
        waveTime[i] = fract(Waves[i].speed * time_);
        slopeX[i] = Waves[i].slope * Waves[i].dx;
        slopeY[i] = Waves[i].slope * Waves[i].dy;
    }
    const float ringTime = fract(time_ * 0.30f), surgeTime = fract(time_ * 1.4f);

    for (int row = 0; row < rows; ++row) {
        const int y = y0 + row;
        uint16_t* dst = out + size_t(row) * scale * outW;
        uint16_t* pxOut = dst;
        const float V = (y - cy_) / Rh;
        float rowPhase[6];
        for (int i = 0; i < 6; ++i) rowPhase[i] = (Waves[i].dy * V - Waves[i].dx * cx_ / Rh) * Waves[i].freq - waveTime[i];

        if (bursting) particleRow(y, burstLight);

        // Droplets crossing this row: short streaks along their velocity.
        uint8_t* dropRow = nullptr;
        for (int i = 0; i < dropCount_; ++i) {
            const Drop& d = drops_[i];
            const float fade = 1 - d.age / d.life;
            for (int j = 0; j < 4; ++j) {
                const float sx = cx_ + (d.x - d.vx * 0.010f * j) * outer_;
                const float sy = cy_ + (d.y - d.vy * 0.010f * j) * outer_;
                if (int(sy) != y || sx < 0 || sx >= W) continue;
                if (!dropRow) { dropRow = dropBuf; memset(dropBuf, 0, size_t(W)); }
                const int v = dropRow[int(sx)] + int(235 * fade * (1 - 0.22f * j));
                dropRow[int(sx)] = uint8_t(v > 255 ? 255 : v);
            }
        }

        for (int x = 0; x < W; ++x) {
            uint16_t c = scene_[size_t(y) * W + x];
            float rr, a;
            polar(x, y, rr, a);

            if (c & 1) {
                // ---- the ramp, in front of the gate, lit blue by the open horizon
                if (spill_ > 0) {
                    const float Y = (y - cy_) / outer_ - RampTop;
                    const float L = spill_ / (1 + 3.5f * (Y > 0 ? Y : 0));
                    int r, g, b;
                    unpack(c, r, g, b);
                    r += int(L * (r * k.spill[0] / 200.0f + k.spill[0] * 0.10f));
                    g += int(L * (g * k.spill[1] / 200.0f + k.spill[1] * 0.10f));
                    b += int(L * (b * k.spill[2] / 200.0f + k.spill[2] * 0.10f));
                    c = rgb(r, g, b);
                }
            } else {
                bool emissive = false;
                float lensOn = 0, glowArc = 1, glowRad = 1;
                if (rr < HorizonR) {
                    // ---- event horizon: a water surface, shaded from its slope.
                    // Six travelling waves, slow rings from the centre, the heave
                    // after the burst and touch ripples add up to a slope; where it
                    // mirrors the light into the eye there is a white glint.
                    const float rn = rr / HorizonR;
                    if (water && rn <= horizon_ && rn >= openingHole) {
                        const float U = (x - cx_) / Rh;
                        float gx = 0, gy = 0;
                        int i0 = 0, i1 = 0;
                        for (int i = 0; i < 6; ++i) {
                            const int idx = int((rowPhase[i] + x * perPixel[i]) * 1024.0f) & 1023;
                            if (i == 0) i0 = idx;
                            if (i == 1) i1 = idx;
                            const float cs = sine_[(idx + 256) & 1023];
                            gx += slopeX[i] * cs; gy += slopeY[i] * cs;
                        }
                        float radial = (0.05f + 0.08f * rn) * sine_[int((rn * 2.4f - ringTime) * 1024.0f) & 1023];
                        if (surge_ > 0.01f) radial += surge_ * 0.55f * (1 - 0.5f * rn) * wave(rn * 4.0f - surgeTime);
                        if (rn > 1e-3f) { gx += radial * U / rn; gy += radial * V / rn; }
                        for (int i = 0; i < rippleCount_; ++i) {
                            const Ripple& p = ripples_[i];
                            const float du = U - p.u, dv = V - p.v;
                            const float d = sqrtf(du * du + dv * dv);
                            const float reach = 0.10f + p.age * 0.75f;
                            if (d < reach && d > 1e-3f) {
                                const float s = 0.75f / (1 + p.age * 2.5f) * wave(d * 7.0f - p.age * 2.4f) * (1 - 0.7f * d / reach);
                                gx += s * du / d; gy += s * dv / d;
                            }
                        }
                        const float ex = gx - GlintX, ey = gy - GlintY;
                        const float e = (ex * ex + ey * ey) / GlintSize;
                        const int glint = e < 1 ? glintLut_[int(e * 63)] : 0;
                        const float diffuse = gx * 0.6f + gy * 0.8f;
                        const float cloud = sine_[i0] * sine_[i1];
                        const float centre = 1 - rn * rn;            // brighter in the middle
                        float v = k.baseLight + 45 * centre + 70 * centre * centre * centre + diffuse * 60 + cloud * 10
                                + glint * 0.85f + flash_ * 230;
                        if (rn > 0.90f) v *= 0.45f + 0.55f * (1 - rn) / 0.10f;   // shadow under the lip
                        c = palette_[clamp255(int(v))];
                        emissive = true;
                        if (state_ == GateState::Closing && rn > horizon_ - 0.07f) c = palette_[225];
                    }
                    // The eruption also lights the remaining hole in the water.
                    if (bursting) {
                        const int glow = int(burstGlow(rn) + flash_ * 230 * (1 - smooth(rn / 0.22f)));
                        if (glow > 0) {
                            int r, g, b;
                            unpack(c, r, g, b);
                            c = rgb(r + glow * 3 / 4, g + glow * 9 / 10, b + glow);
                            emissive = true;
                        }
                    }
                } else if (rr >= TrackIn && rr < TrackOut) {
                    // ---- symbol ring (motion-blurred while spinning)
                    const float v = (rr - TrackIn) / (TrackOut - TrackIn);
                    const float light = 0.80f + 0.30f * -wave(a);
                    float glyph = 0, groove = 0;
                    const int samples = blur ? 3 : 1;
                    int centreCell = 0;
                    for (int j = 0; j < samples; ++j) {
                        const float at = fract(a - trackRot_ + (j - (samples - 1) * 0.5f) * blurStep);
                        const float cf = at * Symbols;
                        const int cell = int(cf) % Symbols;
                        const float u = cf - int(cf);
                        if (j == samples / 2) centreCell = cell;
                        if (u < 0.06f) groove += 1;
                        else if (u > 0.2f && u < 0.8f && v > 0.15f && v < 0.85f) {
                            const int gx = int((u - 0.2f) / 0.6f * 3), gy = int((v - 0.15f) / 0.7f * 4);
                            if (glyphs_[cell] >> (gy * 3 + gx) & 1) glyph += 1;
                        }
                    }
                    glyph /= samples; groove /= samples;
                    float shade = light * (1 - 0.40f * groove);
                    if (v < 0.07f || v > 0.93f) shade *= 0.6f;                    // edges of the ring
                    int r = int(k.track[0] * shade), g = int(k.track[1] * shade), b = int(k.track[2] * shade);
                    if (glyph > 0) {
                        int gr = int(k.glyph[0] * light), gg = int(k.glyph[1] * light), gb = int(k.glyph[2] * light);
                        if (centreCell == highlightCell_ && engage_ > 0.05f) {
                            gr += int((k.lightOn[0] - gr) * engage_); gg += int((k.lightOn[1] - gg) * engage_); gb += int((k.lightOn[2] - gb) * engage_);
                        }
                        r += int((gr - r) * glyph); g += int((gg - g) * glyph); b += int((gb - b) * glyph);
                    }
                    c = rgb(r, g, b);
                }

                // ---- chevrons: housing and light, anti-aliased; the top one moves
                // towards the centre when it engages.
                if (rr > ChevIn - 0.03f && rr < ChevOut + 0.05f) {
                    const float pf = (a - 0.75f) * 9;
                    const float pr = floorf(pf + 0.5f);
                    const int p = ((int(pr) % 9) + 9) % 9;
                    const float arc = fabsf(pf - pr) / 9 * Tau * rr;
                    const float rs = rr + (p == 0 ? engage_ * 0.035f : 0);
                    lensOn = p == 0 ? (lit_[0] ? 1.0f : engage_) : (lit_[p] ? 1.0f : 0.0f);
                    glowArc = arc; glowRad = rs - 0.95f;
                    const float half = 0.035f + 0.10f * clamp01((rs - ChevIn) / (ChevOut - ChevIn));
                    const float cover = clamp01((half - arc) / px + 0.5f) * clamp01((ChevOut - rs) / px + 0.5f)
                                      * clamp01((rs - ChevIn) / px + 0.5f);
                    if (cover > 0) {
                        const float light = 0.80f + 0.30f * -wave(a);
                        const float e = half - arc;
                        float v = light * (e < 0.014f ? 0.5f : (e < 0.028f ? 1.3f : 1.0f - 0.15f * arc / half));
                        if (rs > ChevOut - 0.025f) v *= 0.65f;
                        int r = int(k.chevron[0] * v), g = int(k.chevron[1] * v), b = int(k.chevron[2] * v);
                        const float halfL = half * 0.5f;
                        const float lens = clamp01((halfL - arc) / px + 0.5f) * clamp01((rs - LensIn) / px + 0.5f)
                                         * clamp01((LensOut - rs) / px + 0.5f);
                        if (lens > 0) {
                            const float hot = clamp01(1 - arc / halfL);
                            const float on = lensOn * flicker;
                            int lr = int(k.lightOff[0] + (k.lightOn[0] * (0.75f + 0.25f * hot) - k.lightOff[0]) * on);
                            int lg = int(k.lightOff[1] + (k.lightOn[1] * (0.75f + 0.25f * hot) - k.lightOff[1]) * on);
                            int lb = int(k.lightOff[2] + (k.lightOn[2] * (0.75f + 0.25f * hot) - k.lightOff[2]) * on);
                            const float core = on * hot * hot * 0.6f;   // white-hot centre
                            lr += int((255 - lr) * core); lg += int((255 - lg) * core); lb += int((255 - lb) * core);
                            r += int((lr - r) * lens); g += int((lg - g) * lens); b += int((lb - b) * lens);
                            if (lens > 0.5f && on > 0) emissive = true;
                        }
                        c = mix(c, r, g, b, cover);
                    }
                }

                if (!emissive) {
                    int r, g, b;
                    unpack(c, r, g, b);
                    bool changed = false;
                    // Lit chevrons glow on the stone around them.
                    if (lensOn > 0) {
                        const float d2 = glowArc * glowArc + glowRad * glowRad;
                        if (d2 < 0.09f) {
                            const int f = int(glowLut_[int(d2 / 0.09f * 63)] * lensOn * flicker * 0.6f);
                            r += (k.lightOn[0] * f) >> 8; g += (k.lightOn[1] * f) >> 8; b += (k.lightOn[2] * f) >> 8;
                            changed = true;
                        }
                    }
                    // The open horizon lights the ring and the room blue.
                    if (spill_ > 0 && rr >= HorizonR) {
                        const float t = (rr - HorizonR) / 0.22f;
                        const float f = spill_ / (1 + t * t * 2.2f);
                        r += int(f * (k.spill[0] * 0.25f + r * 0.20f));
                        g += int(f * (k.spill[1] * 0.25f + g * 0.30f));
                        b += int(f * (k.spill[2] * 0.25f + b * 0.60f));
                        changed = true;
                    }
                    if (changed) c = rgb(r, g, b);
                }
            }

            // ---- fine turbulent particles, behind the ramp as they are absorbed
            if (bursting && burstLight[x] && (burstAge_ < 0.55f || !(scene_[size_t(y) * W + x] & 1))) {
                int r, g, b;
                unpack(c, r, g, b);
                const int f = burstLight[x];
                // Blue low lights turn icy white where paths cross.
                c = rgb(r + f * 3 / 4, g + f * 9 / 10, b + f);
            }
            if (dropRow && dropRow[x]) {
                int r, g, b;
                unpack(c, r, g, b);
                const int f = dropRow[x];
                c = rgb(r + ((210 * f) >> 8), g + ((230 * f) >> 8), b + f);
            }

            if (swapBytes) c = uint16_t(c >> 8 | c << 8);
            for (int s = 0; s < scale; ++s) *pxOut++ = c;
        }
        for (int s = 1; s < scale; ++s) memcpy(dst + size_t(s) * outW, dst, size_t(outW) * sizeof(uint16_t));
    }
    return true;
}

}  // namespace gate
