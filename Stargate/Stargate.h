// Copyright 2026 Luis Llamas. SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "Config.h"

namespace gate {

enum class GateState : uint8_t { Idle, Dialing, Kawoosh, Open, Closing };

// Two looks: grey stone with orange chevrons, or a dark ring with cyan lights.
enum class Style : uint8_t { Classic, Atlantis, Count };

// Events for the sound effects, read with takeEvents().
enum Event : uint8_t {
    EvSpinStart = 1,   // the symbol ring starts turning
    EvEngage = 2,      // the top chevron engages
    EvLock = 4,        // a chevron lights up
    EvKawoosh = 8,     // the wormhole bursts out
    EvShutdown = 16,   // the horizon starts collapsing
    EvRipple = 32,     // a touch rippled the horizon
};

// Procedural star gate: ring, ramp, dialing sequence, water burst and rippling
// event horizon, centred on the screen (made for a round display). Pure C++: no
// Arduino or display code, so the sketch and the PC simulator run the same code.
class Stargate {
public:
    Stargate() = default;
    ~Stargate();
    Stargate(const Stargate&) = delete;
    Stargate& operator=(const Stargate&) = delete;

    // Allocates the buffers and draws the static scene. Returns false (keeping
    // any previous state) on bad sizes or out of memory.
    bool begin(uint16_t width, uint16_t height, uint32_t seed = 0x5A7E6A7Eu);

    // Advances the animation by dtMs.
    void update(uint32_t dtMs);

    // Writes `rows` rows starting at y0 as RGB565 into out. Each pixel becomes a
    // scale x scale block (out holds width*scale * rows*scale pixels). swapBytes
    // writes big-endian pixels, ready for SPI DMA.
    bool composeRows(int y0, int rows, uint16_t* out, uint8_t scale = 1, bool swapBytes = false) const;

    void dial();       // Idle -> Dialing
    void shutdown();   // Open (or bursting) -> Closing; aborts a dial
    void toggle() { state_ == GateState::Idle ? dial() : shutdown(); }

    // Touch at a screen position (render pixels): ripples the horizon if it is
    // open and the point is on it. Returns true if it rippled.
    bool touch(float x, float y);
    void ripple();     // a ripple at a random spot (no touch screen)

    // Turns the symbol ring by hand (rotary encoder), only while idle.
    void turnRing(float turns);

    void setStyle(Style style);
    void nextStyle() { setStyle(Style((uint8_t(style_) + 1) % uint8_t(Style::Count))); }
    Style style() const { return style_; }
    static const char* styleName(Style style);

    GateState state() const { return state_; }
    uint8_t lockedChevrons() const { return locked_; }
    float trackSpeed() const { return trackSpeed_; }   // turns per second, for the clicking sound
    float phase() const { return phaseTime_; }         // seconds into the current state or step
    uint8_t takeEvents() { const uint8_t e = events_; events_ = 0; return e; }

    uint16_t width() const { return width_; }
    uint16_t height() const { return height_; }
    size_t memoryBytes() const;

private:
    struct Ripple { float u, v, age; };
    struct Drop { float x, y, vx, vy, age, life; };            // spray, in outer radii
    struct BurstParticle {
        float x, y, vx, vy;       // independent motion in a changing curl field
        uint16_t next;           // next projected particle on the same scanline
        int16_t sx, sy;
        int8_t dx, dy;           // short screen-space velocity trail
        uint8_t light, depth;
        uint8_t subX, subY;       // fractional pixel position, for smooth tiny motes
    };
    static constexpr int MaxDrops = 160;
    static constexpr uint16_t NoParticle = 0xFFFF;

    // Static scene (room, ramp, stone, back plate) in RGB565. The lowest blue
    // bit marks the ramp, which stands in front of the horizon.
    uint16_t* scene_ = nullptr;
    // Polar maps for one quadrant; the other three are mirrored. Angle in
    // 1/65535 of a quarter turn, radius in 1/8192 of the outer radius.
    uint16_t* qAngle_ = nullptr;
    uint16_t* qRadius_ = nullptr;
    int qW_ = 0, qH_ = 0;
    // Scanline buckets keep particles sharp at native resolution without a
    // full-screen particle framebuffer or scanning every particle per strip.
    BurstParticle* particles_ = nullptr;
    uint16_t particleRows_[480]{};
    float burstAge_ = -1;

    uint16_t width_ = 0, height_ = 0;
    float cx_ = 0, cy_ = 0, outer_ = 0;

    Style style_ = Style::Classic;
    uint16_t palette_[256]{};
    float sine_[1024]{};
    uint8_t glowLut_[64]{};
    uint8_t glintLut_[64]{};
    uint16_t glyphs_[39]{};
    uint32_t rng_ = 1;

    GateState state_ = GateState::Idle;
    float time_ = 0, phaseTime_ = 0;
    uint8_t step_ = 0, locked_ = 0;
    bool lit_[9]{};
    float trackRot_ = 0, trackFrom_ = 0, trackTo_ = 0, trackSpeed_ = 0, manualTurn_ = 0;
    float engage_ = 0;            // top chevron engaging, 0..1
    int highlightCell_ = -1;      // symbol under the top chevron while locking
    float spill_ = 0;             // horizon light on the stone and the ramp, 0..1.6
    float horizon_ = 0;           // visible horizon radius, fraction
    float flash_ = 0;             // white flash of the horizon as the burst starts
    float surge_ = 0;             // the water still heaving after the burst
    Ripple ripples_[4]{};
    uint8_t rippleCount_ = 0;
    Drop drops_[MaxDrops]{};
    uint8_t dropCount_ = 0;
    uint8_t events_ = 0;

    float rnd();
    float wave(float turns) const;
    void polar(int x, int y, float& rr, float& a) const;
    void buildScene();
    void sceneSample(float x, float y, int rgbOut[3], bool& front) const;
    void startStep();
    void addRipple(float u, float v);
    void spawnDrops(int count, float x, float y, float radius, float speed);
    void spawnBurst();
    void updateBurst(float dt);
    void particleRow(int y, uint16_t* light) const;
    float burstGlow(float rn) const;
};

}  // namespace gate
