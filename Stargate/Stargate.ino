// Copyright 2026 Luis Llamas. SPDX-License-Identifier: Apache-2.0
//
// ESP32-Stargate: a star gate that dials, bursts open and ripples, made for
// the round screen of the M5Stack Dial.
//   Button (press the face): dial / shut down   Hold the button: change style
//   Turn the knob while idle: spin the symbol ring by hand
//   Touch the water while it is open: ripple where you touch
// Other M5Unified boards work too: button B changes style, and boards with an
// IMU ripple the water when you tap them.
//
// The scene is rendered by Stargate (pure C++, shared with the PC simulator)
// and sent to the screen in small strips with DMA, so the next strip is
// composed while the previous one is still being transferred.

#include <M5Unified.h>
#include <esp_heap_caps.h>
#include "Config.h"
#include "Stargate.h"
#include "StargateSound.h"

gate::Stargate stargate;
gate::StargateSound sound;

uint16_t* strips[2] = {nullptr, nullptr};
uint8_t renderScale = 1;
int16_t offsetX = 0, offsetY = 0;
bool ready = false;

uint32_t lastFrameMs = 0, lastTapMs = 0;
float lastAx = 0, lastAy = 0, lastAz = 0;
uint32_t fpsFrames = 0, fpsStartMs = 0, fpsWorkUs = 0;

// ---- Rotary encoder (M5Stack Dial): quadrature decoded in an interrupt ----
volatile int32_t encoderCount = 0;
volatile uint8_t encoderState = 0;
int32_t encoderUsed = 0;
bool encoderEnabled = false;

void IRAM_ATTR onEncoder() {
    static const int8_t steps[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
    const uint8_t pins = uint8_t(digitalRead(config::EncoderPinA) << 1 | digitalRead(config::EncoderPinB));
    encoderState = uint8_t(((encoderState << 2) | pins) & 0x0F);
    encoderCount += steps[encoderState];
}

void beginEncoder() {
    if (M5.getBoard() != m5::board_t::board_M5Dial || config::EncoderPinA < 0) return;
    pinMode(config::EncoderPinA, INPUT_PULLUP);
    pinMode(config::EncoderPinB, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(config::EncoderPinA), onEncoder, CHANGE);
    attachInterrupt(digitalPinToInterrupt(config::EncoderPinB), onEncoder, CHANGE);
    encoderEnabled = true;
}

// Encoder steps since the last call.
int32_t encoderSteps() {
    if (!encoderEnabled) return 0;
    noInterrupts();
    const int32_t count = encoderCount;
    interrupts();
    const int32_t delta = count - encoderUsed;
    encoderUsed = count;
    return delta;
}

// ---------------------------------------------------------------------------

void showError(const char* message) {
    M5.Display.fillScreen(TFT_BLACK);
    M5.Display.setTextColor(TFT_ORANGE);
    M5.Display.setTextDatum(middle_center);
    M5.Display.drawString(message, M5.Display.width() / 2, M5.Display.height() / 2);
    Serial.println(message);
}

void setup() {
    auto cfg = M5.config();
    M5.begin(cfg);
    Serial.begin(115200);
    M5.Display.setRotation(config::Rotation);
    M5.Display.setBrightness(config::Brightness);
    M5.Display.fillScreen(TFT_BLACK);

    // Wide screens (Core2: 320x240) render at half size and are upscaled x2.
    const int w = M5.Display.width(), h = M5.Display.height();
    renderScale = w > config::MaxRenderWidth ? 2 : 1;
    const int renderW = w / renderScale, renderH = h / renderScale;
    offsetX = (w - renderW * renderScale) / 2;
    offsetY = (h - renderH * renderScale) / 2;

    if (!stargate.begin(renderW, renderH, esp_random())) { showError("Stargate: not enough RAM"); return; }

    // Strip buffers must be in internal, DMA-capable RAM.
    const size_t stripBytes = size_t(renderW) * renderScale * config::StripRows * renderScale * sizeof(uint16_t);
    for (auto& s : strips) {
        s = static_cast<uint16_t*>(heap_caps_malloc(stripBytes, MALLOC_CAP_DMA | MALLOC_CAP_8BIT));
        if (!s) { showError("Strips: not enough RAM"); return; }
    }

    beginEncoder();
    sound.begin();
    Serial.printf("Stargate %dx%d (x%d), renderer %u bytes, free heap %u\n", renderW, renderH, renderScale,
                  unsigned(stargate.memoryBytes()), unsigned(ESP.getFreeHeap()));
    ready = true;
    lastFrameMs = fpsStartMs = millis();
}

void pushFrame() {
    const int rows = stargate.height();
    const int outW = stargate.width() * renderScale;
    M5.Display.startWrite();
    int buffer = 0;
    for (int y = 0; y < rows; y += config::StripRows) {
        const int n = rows - y < config::StripRows ? rows - y : config::StripRows;
        uint16_t* strip = strips[buffer];
        buffer ^= 1;
        // Byte-swapped pixels go to the panel as they are: no conversion on the way.
        stargate.composeRows(y, n, strip, renderScale, true);
        M5.Display.pushImageDMA(offsetX, offsetY + y * renderScale, outW, n * renderScale,
                                reinterpret_cast<const lgfx::swap565_t*>(strip));
    }
    M5.Display.waitDMA();
    M5.Display.endWrite();
}

// Boards with an IMU and no touch screen: a tap is a sudden change of acceleration.
bool tapped(uint32_t now) {
    if (!M5.Imu.isEnabled() || M5.Touch.isEnabled()) return false;
    float ax, ay, az;
    if (!M5.Imu.getAccel(&ax, &ay, &az)) return false;
    const float jerk = fabsf(ax - lastAx) + fabsf(ay - lastAy) + fabsf(az - lastAz);
    lastAx = ax; lastAy = ay; lastAz = az;
    if (jerk < config::TapThresholdG || now - lastTapMs < config::TapCooldownMs) return false;
    lastTapMs = now;
    return true;
}

void handleInput(uint32_t now) {
    // Button A: click dials or shuts down, hold changes the style.
    if (M5.BtnA.wasClicked()) stargate.toggle();
    if (M5.BtnA.wasHold() || M5.BtnB.wasClicked()) { stargate.nextStyle(); sound.chime(); }

    // Knob: one symbol per StepsPerSymbol encoder steps.
    const int32_t steps = encoderSteps();
    if (steps) stargate.turnRing(float(steps) / (config::StepsPerSymbol * 39.0f));

    // Touch: a ripple where the finger lands on the water.
    if (M5.Touch.isEnabled()) {
        const auto t = M5.Touch.getDetail();
        if (t.wasPressed()) stargate.touch(float(t.x - offsetX) / renderScale, float(t.y - offsetY) / renderScale);
    }

    // Tap on boards with an IMU; ignore the shake of pressing a button.
    const bool pressing = M5.BtnA.isPressed() || M5.BtnB.isPressed() || M5.BtnA.wasReleased() || M5.BtnB.wasReleased();
    if (tapped(now) && !pressing) stargate.ripple();
}

void loop() {
    M5.update();
    if (!ready) { delay(100); return; }

    const uint32_t now = millis();
    const uint32_t dt = now - lastFrameMs;
    lastFrameMs = now;

    handleInput(now);

    const uint32_t workStart = micros();
    stargate.update(dt);
    pushFrame();
    fpsWorkUs += micros() - workStart;
    sound.update(stargate, stargate.takeEvents(), dt);

    if (config::PrintFps && ++fpsFrames == 60) {
        const uint32_t elapsed = millis() - fpsStartMs;
        Serial.printf("%.1f FPS, %.1f ms render+push per frame\n", 60000.0f / elapsed, fpsWorkUs / 60000.0f);
        fpsFrames = 0; fpsWorkUs = 0; fpsStartMs = millis();
    }

    const uint32_t spent = millis() - now;
    if (spent < config::MinFrameMs) delay(config::MinFrameMs - spent);
}
