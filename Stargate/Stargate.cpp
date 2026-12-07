// Copyright 2026 Luis Llamas. SPDX-License-Identifier: Apache-2.0
#include "Stargate.h"
#include <math.h>
#include <string.h>
#include <new>

namespace gate {
namespace {

constexpr float Tau = 6.28318530718f;
constexpr int Symbols = 39;              // cells on the symbol ring
// Radii, in outer-radius units.
constexpr float HorizonR = 0.70f;
constexpr float TrackIn = 0.745f, TrackOut = 0.885f;
constexpr float ChevIn = 0.80f, ChevOut = 1.07f, LensIn = 0.875f, LensOut = 1.02f;
constexpr float KawooshSeconds = 2.3f, BlobSeconds = 1.5f, CloseSeconds = 1.1f;

// Chevron positions, clockwise from the top; the top one (0) locks last.
const uint8_t LockOrder[8] = {1, 2, 3, 6, 7, 8, 4, 5};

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
// Event horizon light ramps: deep blue water, bright white caustics.
const Stop ClassicWater[] = {{0, 0, 2, 14}, {50, 8, 24, 86}, {110, 34, 78, 184},
                             {170, 112, 164, 240}, {225, 208, 228, 255}, {255, 255, 255, 255}};
const Stop AtlantisWater[] = {{0, 0, 12, 36}, {50, 10, 62, 156}, {110, 40, 134, 232},
                              {170, 130, 200, 255}, {225, 216, 240, 255}, {255, 255, 255, 255}};

struct Look {
    uint8_t wall[3], floor[3], plate[3], stone[3], lip[3], chevron[3];
    uint8_t lightOn[3], lightOff[3], lamp[3], track[3], glyph[3], spill[3];
    int baseLight;   // event horizon brightness
};
const Look Looks[2] = {
    // Classic: grey stone, orange chevrons, concrete room.
    {{24, 27, 34}, {34, 36, 40}, {16, 17, 20}, {120, 120, 117}, {70, 70, 72}, {156, 152, 146},
     {255, 120, 34}, {70, 22, 12}, {255, 176, 90}, {82, 83, 88}, {160, 160, 162}, {60, 110, 255}, 52},
    // Atlantis: dark slate ring, cyan lights, teal room.
    {{12, 42, 46}, {20, 38, 40}, {10, 22, 24}, {72, 82, 94}, {42, 48, 56}, {100, 112, 128},
     {80, 215, 255}, {12, 36, 52}, {130, 230, 255}, {56, 64, 76}, {120, 134, 150}, {80, 175, 255}, 78},
};

}  // namespace

Stargate::~Stargate() {
    delete[] scene_; delete[] qAngle_; delete[] qRadius_;
}

size_t Stargate::memoryBytes() const {
    return size_t(width_) * height_ * 2 + size_t(qW_) * qH_ * 4 + sizeof(*this);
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
    if (!scene || !qAngle || !qRadius) {
        delete[] scene; delete[] qAngle; delete[] qRadius;
        return false;
    }
    delete[] scene_; delete[] qAngle_; delete[] qRadius_;
    scene_ = scene; qAngle_ = qAngle; qRadius_ = qRadius;
    width_ = width; height_ = height; qW_ = qW; qH_ = qH;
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
    for (int i = 0; i < 64; ++i) glowLut_[i] = uint8_t(255 * expf(-(i / 63.0f * 0.09f) / 0.011f));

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
    engage_ = spill_ = horizon_ = blob_ = blobAlpha_ = swirl_ = flash_ = surge_ = 0;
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
// through the gate, the lip, the stone ring and the back plate. Everything
// that moves or lights up is drawn on top in composeRows().

void Stargate::buildScene() {
    const int W = width_, H = height_;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            int sum[3] = {0, 0, 0}, c[3];
            for (int s = 0; s < 4; ++s) {
                sceneSample(x + ((s & 1) ? 0.25f : -0.25f), y + ((s & 2) ? 0.25f : -0.25f), c);
                sum[0] += c[0]; sum[1] += c[1]; sum[2] += c[2];
            }
            const int grain = int(noise(x, y, 7));
            scene_[size_t(y) * W + x] = rgb(sum[0] / 4 + grain, sum[1] / 4 + grain, sum[2] / 4 + grain);
        }
    }
}

void Stargate::sceneSample(float x, float y, int out[3]) const {
    const Look& k = Looks[uint8_t(style_)];
    const float dx = x - cx_, dy = y - cy_;
    const float rr = sqrtf(dx * dx + dy * dy) / outer_;
    float a = atan2f(dy, dx) / Tau;
    if (a < 0) a += 1;
    const float up = -wave(a);                   // +1 at the top of the ring
    const float light = 0.80f + 0.30f * up;      // lit from above
    float r, g, b;

    if (rr < HorizonR + 0.01f) {
        // The room behind the gate: a back wall with panels and a lamp, and a
        // floor in perspective. Only visible while the gate is idle.
        const float u = dx / (outer_ * HorizonR), v = dy / (outer_ * HorizonR);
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
    } else {
        // Back plate behind the ring, with bolts.
        const float f = 0.6f + 0.4f * clamp01(1.2f - (rr - 1.0f) * 3) + 0.15f * up;
        r = k.plate[0] * f; g = k.plate[1] * f; b = k.plate[2] * f;
        const float ba = fract(a * 18 + 0.5f) - 0.5f;
        const float bd = (ba * ba) * 40 + (rr - 1.045f) * (rr - 1.045f) * 900;
        if (bd < 0.04f) { const float h = 1.6f + 0.6f * up; r *= h; g *= h; b *= h; }
        if (rr < 1.012f) { r *= 0.5f; g *= 0.5f; b *= 0.5f; }                     // shadow under the ring
    }
    out[0] = int(r); out[1] = int(g); out[2] = int(b);
}

// ---------------------------------------------------------------------------
// Dialing

void Stargate::dial() {
    if (state_ != GateState::Idle) return;
    state_ = GateState::Dialing;
    step_ = locked_ = 0;
    for (auto& l : lit_) l = false;
    startStep();
}

void Stargate::shutdown() {
    if (state_ == GateState::Open || state_ == GateState::Kawoosh) {
        state_ = GateState::Closing;
        phaseTime_ = 0;
        blob_ = blobAlpha_ = flash_ = 0;
        events_ |= EvShutdown;
    } else if (state_ == GateState::Dialing) {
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

void Stargate::spawnDrops(int count, float radius, float speed) {
    for (int i = 0; i < count && dropCount_ < MaxDrops; ++i) {
        Drop& d = drops_[dropCount_++];
        const float a = rnd(), sn = wave(a), cs = wave(a + 0.25f);
        const float r = radius * (0.7f + 0.35f * rnd());
        const float s = speed * (0.5f + rnd());
        d.x = r * cs; d.y = r * sn;
        d.vx = (cs - sn * 0.35f) * s;   // outwards, with a bit of the swirl
        d.vy = (sn + cs * 0.35f) * s;
        d.age = 0;
        d.life = 0.35f + 0.6f * rnd();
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
    // Spray: flies outwards, slows down, sags a little, fades.
    for (int i = 0; i < dropCount_;) {
        Drop& d = drops_[i];
        d.age += dt;
        if (d.age >= d.life) { d = drops_[--dropCount_]; continue; }
        const float drag = 1 / (1 + 2.0f * dt);
        d.vx *= drag;
        d.vy = d.vy * drag + 0.8f * dt;
        d.x += d.vx * dt;
        d.y += d.vy * dt;
        ++i;
    }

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
                    events_ |= EvKawoosh;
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
            // The unstable vortex: a white flash, a fast burst out of the ring
            // that fills the screen, a churning pause, then it is sucked back,
            // spinning faster and faster, and the water settles.
            engage_ = 1;
            horizon_ = 1;
            const float Rmax = 1.30f;
            flash_ = t < 0.10f ? 1.0f : clamp01(1.0f - (t - 0.10f) * 2.5f);
            if (t < 0.07f) { blob_ = 0; blobAlpha_ = 0; }
            else if (t < 0.40f) {
                const float u = (t - 0.07f) / 0.33f;
                blob_ = HorizonR * 0.55f + (Rmax - HorizonR * 0.55f) * (1 - (1 - u) * (1 - u) * (1 - u));
                blobAlpha_ = 1;
            } else if (t < 0.62f) { blob_ = Rmax * (1 + 0.03f * wave((t - 0.40f) * 4)); blobAlpha_ = 1; }
            else if (t < 1.30f) { const float u = (t - 0.62f) / 0.68f; blob_ = Rmax - (Rmax - HorizonR * 0.82f) * u * u; blobAlpha_ = 1; }
            else if (t < BlobSeconds) { const float u = (t - 1.30f) / (BlobSeconds - 1.30f); blob_ = HorizonR * (0.82f - 0.12f * u); blobAlpha_ = 1 - u; }
            else { blob_ = 0; blobAlpha_ = 0; }
            const float suck = clamp01((t - 0.62f) / 0.68f);
            swirl_ += dt * (0.10f + 1.3f * suck * suck);
            if (prev < 0.09f && t >= 0.09f) spawnDrops(130, HorizonR * 0.9f, 1.8f);
            if (prev < 0.38f && t >= 0.38f) spawnDrops(60, 1.0f, 1.2f);
            surge_ = t < BlobSeconds ? 1 : clamp01((KawooshSeconds - t) / (KawooshSeconds - BlobSeconds));
            spill_ = t < 0.10f ? t / 0.10f * 1.5f : 1.5f - 0.7f * clamp01((t - 0.4f) / 1.2f);
            if (t >= KawooshSeconds) { state_ = GateState::Open; phaseTime_ = 0; blob_ = blobAlpha_ = flash_ = 0; }
            break;
        }

        case GateState::Open:
            engage_ = 1;
            horizon_ = 1;
            surge_ *= 1 / (1 + dt * 1.5f);
            spill_ = 0.8f + 0.06f * wave(time_ * 0.21f);
            if (config::AutoCloseMs && t * 1000 > config::AutoCloseMs) shutdown();
            break;

        case GateState::Closing: {
            // The puddle drains towards the centre; then the chevrons release.
            horizon_ = 1 - smooth(t / 0.65f);
            spill_ = 0.8f * horizon_;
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
// Event horizon: a water surface seen from the front. Concentric ripples, the
// burst's aftershock and touch ripples form a height field; it bends crossing
// sine patterns, and the thin bright lines where they cancel out look like
// caustics. The ripple slope adds relief, a slow cloud adds depth.

uint16_t Stargate::horizonPixel(float U, float V, float rn) const {
    float h = 0.55f * wave(rn * 3.2f - time_ * 0.55f) * (0.6f + 0.4f * rn)
            + surge_ * 1.3f * wave(rn * 5.0f - time_ * 2.2f) * (1 - rn * 0.3f);
    for (int i = 0; i < rippleCount_; ++i) {
        const Ripple& p = ripples_[i];
        const float du = U - p.u, dv = V - p.v;
        const float d = sqrtf(du * du + dv * dv);
        const float front = 0.12f + p.age * 0.8f;
        if (d < front) h += 1.8f / (1 + p.age * 2.2f) * wave(d * 6.0f - p.age * 2.2f) * (1 - 0.6f * d / front);
    }
    const float s1 = wave(U * 3.3f + 0.35f * wave(V * 2.3f + time_ * 0.13f) + time_ * 0.05f + h * 0.10f);
    const float s2 = wave(V * 3.0f + 0.35f * wave(U * 2.1f - time_ * 0.11f) - time_ * 0.04f + h * 0.10f);
    const float s3 = wave((U - V) * 2.5f + time_ * 0.08f + h * 0.14f);
    const float s4 = 0.45f * wave(U * 5.7f + V * 4.3f + time_ * 0.17f + h * 0.2f);
    const float line = 1 - fabsf(s1 + s2 + s3 + s4) * 1.25f;
    const float caustic = line > 0 ? line * line : 0;
    const float slope = wave(rn * 3.2f - time_ * 0.55f + 0.25f) * (0.6f + 0.4f * rn);
    const float cloud = wave(U * 0.9f + time_ * 0.03f) * wave(V * 0.8f - time_ * 0.04f);

    const Look& k = Looks[uint8_t(style_)];
    float v = k.baseLight + 95 * (1 - rn * rn) + h * 14 + slope * 16 + cloud * 14
            + caustic * (110 + 90 * (1 - rn)) + flash_ * 220;
    if (rn > 0.90f) v *= 0.45f + 0.55f * (1 - rn) / 0.10f;   // shadow under the lip
    return palette_[clamp255(int(v))];
}

// The burst seen from the front: the horizon's own water erupting towards you.
// A dome (height z) magnifies and twists the same caustic pattern as the
// horizon, only faster and brighter; radial jets streak outwards, the rim
// catches the light, and the ragged edge is blended softly into the scene.
uint16_t Stargate::burstPixel(float rr, float a, uint16_t under) const {
    const float edge = blob_ * (1 + 0.08f * wave(a * 3 + time_ * 0.9f) + 0.05f * wave(a * 7.3f - time_ * 1.7f)
                                  + 0.035f * wave(a * 17.1f + time_ * 2.9f) + 0.02f * wave(a * 41.3f - time_ * 4.1f));
    const float soft = 0.05f;
    if (rr >= edge + soft) return under;
    const float q = rr < edge ? rr / edge : 1.0f;
    const float z = sqrtf(1 - q * q);                         // dome height
    // Bulge: the centre is closer, so its texture looks bigger; it also twists.
    const float twist = swirl_ * (1 - q) * 0.6f;
    const float rad = q * (0.55f + 0.45f * q) * 1.4f;
    const float U = rad * wave(a + twist + 0.25f), V = rad * wave(a + twist);
    const float T = time_ * 3.0f;
    const float s1 = wave(U * 3.1f + 0.4f * wave(V * 2.7f + T * 0.13f) + T * 0.05f);
    const float s2 = wave(V * 2.9f + 0.4f * wave(U * 2.3f - T * 0.11f) - T * 0.04f);
    const float s3 = wave((U - V) * 2.4f + T * 0.08f);
    const float s4 = 0.5f * wave(U * 6.1f + V * 4.7f + T * 0.19f);
    const float line = 1 - fabsf(s1 + s2 + s3 + s4) * 1.1f;
    const float caustic = line > 0 ? line * line : 0;
    // Jets: thin streaks along the radius, stronger towards the rim.
    const float jet = wave(a * 23 + 0.3f * wave(a * 5 + time_)) * wave(a * 37 - time_ * 0.7f);
    const float jets = jet > 0.25f ? (jet - 0.25f) * q * q : 0;
    const float v = 70 + 105 * z + caustic * 120 + jets * 190
                  + (q > 0.80f ? 110 * (q - 0.80f) / 0.20f : 0) + flash_ * 70;
    const uint16_t col = palette_[clamp255(int(v))];
    float alpha = blobAlpha_;
    if (rr > edge) alpha *= 1 - (rr - edge) / soft;
    if (alpha >= 0.99f) return col;
    if (alpha <= 0.01f) return under;
    int r, g, b;
    unpack(col, r, g, b);
    return mix(under, r, g, b, alpha);
}

bool Stargate::composeRows(int y0, int rows, uint16_t* out, uint8_t scale, bool swapBytes) const {
    if (!scene_ || !out || scale == 0 || y0 < 0 || rows <= 0 || y0 + rows > height_) return false;
    const Look& k = Looks[uint8_t(style_)];
    const int W = width_, outW = W * scale;
    const float px = 1.0f / outer_;                       // one pixel, in outer radii
    const float flicker = 0.93f + 0.07f * wave(time_ * 3.7f);
    const bool water = horizon_ > 0;
    const float blobMax = blob_ * 1.25f + 0.05f;
    const float Rh = outer_ * HorizonR;
    const bool blur = trackSpeed_ > 0.2f;
    const float blurStep = trackSpeed_ * 0.012f;           // turns between motion-blur samples
    uint8_t dropBuf[480];

    for (int row = 0; row < rows; ++row) {
        const int y = y0 + row;
        uint16_t* dst = out + size_t(row) * scale * outW;
        uint16_t* pxOut = dst;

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
            bool emissive = false;

            if (rr < HorizonR) {
                // ---- event horizon
                const float rn = rr / HorizonR;
                if (water && rn <= horizon_) {
                    c = horizonPixel((x - cx_) / Rh, (y - cy_) / Rh, rn);
                    emissive = true;
                    if (state_ == GateState::Closing && rn > horizon_ - 0.07f) c = palette_[235];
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
            float lensOn = 0, glowArc = 1, glowRad = 1;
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
                // The open horizon lights the inside of the ring blue.
                if (spill_ > 0 && rr >= HorizonR && rr < 1.15f) {
                    const float t = (rr - HorizonR) / 0.20f;
                    const int f = int(255 * spill_ / 1.5f / (1 + t * t * 2.5f));
                    r += (k.spill[0] * f) >> 10; g += (k.spill[1] * f) >> 10; b += (k.spill[2] * f) >> 9;
                    changed = true;
                }
                if (changed) c = rgb(r, g, b);
            }

            // ---- the burst is in front of everything
            if (blob_ > 0 && rr < blobMax) c = burstPixel(rr, a, c);

            // ---- spray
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
