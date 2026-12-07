// Copyright 2026 Luis Llamas. SPDX-License-Identifier: Apache-2.0
// All tunable values live here. The renderer (Stargate.cpp) has no Arduino
// dependency, so the same numbers drive the desktop simulator.
#pragma once
#include <stdint.h>

namespace config {

// ---- Display --------------------------------------------------------------
constexpr uint8_t  Brightness     = 200;   // backlight, 0-255
constexpr uint8_t  Rotation       = 0;     // the Dial is round; 1 for landscape on other boards
constexpr uint16_t MaxRenderWidth = 240;   // wider screens render at 1/2 and are upscaled x2
constexpr uint8_t  StripRows      = 8;     // rows per DMA strip (two strips are double-buffered)
constexpr uint32_t MinFrameMs     = 25;    // cap at ~40 FPS
constexpr bool     PrintFps       = true;  // report frame time on the serial monitor

// ---- Scene geometry -------------------------------------------------------
// Outer radius of the ring as a fraction of half the shorter screen side.
// 0.84 fills a round 240x240 display and leaves a band of the room around it.
constexpr float GateRadius = 0.84f;

// ---- Dialing -------------------------------------------------------------
constexpr uint8_t  Chevrons    = 3;     // symbols dialed one by one (1-9); the rest light up at once
constexpr uint32_t SpinMs      = 650;   // symbol ring spin per chevron
constexpr uint32_t LockMs      = 380;   // top chevron engaging + symbol locking
constexpr uint32_t AutoCloseMs = 0;     // 0 = stay open; otherwise shut down after this long

// ---- Opening turbulence ---------------------------------------------------
constexpr uint16_t BurstParticles = 1792; // 49 KiB of particle storage
constexpr uint32_t BurstReturnMs  = 1100; // let the expanded cloud churn before suction starts
constexpr uint32_t BurstMs        = 2500; // outward rush, turbulence, then gentle suction

// ---- M5Stack Dial rotary encoder --------------------------------------------
constexpr int8_t EncoderPinA      = 40;   // -1 to disable
constexpr int8_t EncoderPinB      = 41;
constexpr uint8_t StepsPerSymbol  = 4;    // encoder steps that move the ring by one symbol

// ---- Taps (boards with an IMU and no touch screen) ------------------------
constexpr float    TapThresholdG = 0.55f;  // change of acceleration (g) between reads
constexpr uint32_t TapCooldownMs = 180;

// ---- Sound (buzzer on the Dial and StickC Plus, speaker on the Core2) -------
constexpr bool    SoundEnabled = true;
constexpr uint8_t SoundVolume  = 110;   // 0-255

}  // namespace config
