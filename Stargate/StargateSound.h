// Copyright 2026 Luis Llamas. SPDX-License-Identifier: Apache-2.0
// Sound effects through M5.Speaker: the buzzer on the StickC Plus, the
// speaker on the Core2, buzzer on the Dial. Device-only (the simulator does not include it).
#pragma once
#include <M5Unified.h>
#include "Config.h"
#include "Stargate.h"

namespace gate {

class StargateSound {
public:
    void begin() {
        enabled_ = config::SoundEnabled && M5.Speaker.isEnabled();
        if (enabled_) M5.Speaker.setVolume(config::SoundVolume);
    }

    void chime() {
        if (enabled_) M5.Speaker.tone(1320, 50, 0, true);
    }

    // Call once per frame after Stargate::update(), with that frame's events.
    void update(const Stargate& gate, uint8_t events, uint32_t dtMs) {
        if (!enabled_) return;
        const float dt = dtMs * 0.001f;

        if (events & EvEngage) M5.Speaker.tone(130, 90, 0, true);    // heavy clunk
        if (events & EvLock) M5.Speaker.tone(330, 110, 0, true);     // chevron locks
        if (events & EvRipple) M5.Speaker.tone(620, 45, 1, true);
        if (events & EvKawoosh) rush_ = 0.7f;

        switch (gate.state()) {
            case GateState::Idle:      // turned by hand with the knob
            case GateState::Dialing:
                // One click per symbol passing under the top chevron.
                ticks_ += gate.trackSpeed() * 39 * dt;
                if (ticks_ >= 1) { ticks_ -= floorf(ticks_); M5.Speaker.tone(900, 4, 1, true); }
                break;
            case GateState::Kawoosh:
                // Rushing water: random tones sliding down as the burst falls back.
                if (rush_ > 0) {
                    const float base = 400 + 1100 * rush_ / 0.7f;
                    M5.Speaker.tone(base * 0.6f + random(int(base)), 25, 0, true);
                    rush_ -= dt;
                }
                break;
            case GateState::Closing:
                if (gate.phase() < 0.6f) M5.Speaker.tone(900 - 1300 * gate.phase(), 25, 0, true);
                break;
            default:
                ticks_ = 0;
                break;
        }
    }

private:
    bool enabled_ = false;
    float ticks_ = 0;
    float rush_ = 0;     // seconds of burst noise left
};

}  // namespace gate
