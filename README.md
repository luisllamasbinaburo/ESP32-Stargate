# ESP32-Stargate

A star gate that dials, bursts open and ripples, made for the round screen of the M5Stack Dial. Press the dial, watch the chevrons lock, and touch the water.

<p align="center"><img src="docs/images/demo.gif" width="360" alt="A round display: a stone ring with a ramp in front turns its symbols, the chevrons light up, a burst of particles erupts from the centre, swirls and is absorbed, touches ripple the event horizon, the style changes to teal and the gate shuts down"></p>

![ESP32-S3](https://img.shields.io/badge/platform-ESP32--S3-blue)
![M5Stack Dial](https://img.shields.io/badge/device-M5Stack%20Dial-orange)
![Arduino](https://img.shields.io/badge/framework-Arduino-00979D)
![License](https://img.shields.io/badge/license-Apache--2.0-blue)

The ring fills most of the round screen, with a band of the room around it and the ramp in front. Dialing spins the ring of symbols back and forth three times; each time it stops, the top chevron moves down onto the symbol and locks. Then the other chevrons light up, the water bursts out towards you like an explosion, is pulled back into the gate and settles into a calm, glinting surface that lights the stone and the ramp blue. Touch it and it ripples where your finger lands. Turn the knob and the symbol ring follows. Everything is computed on the ESP32 each frame: no video, no image arrays.

## Features

- **Short dialing sequence**: the ring alternates direction (motion-blurred while it spins), the top chevron moves down and engages, the symbol under it lights up. After three symbols the remaining chevrons light up at once.
- **Explosive opening**: 1792 particles erupt from a bright core in ragged jets, bulge out over the stone, break into local eddies and are pulled back into the water, which fills from the rim towards the centre. Fast particles are white-hot with longer trails; slow ones glow blue.
- **Water-like event horizon**: a surface of travelling waves shaded from its slope, with white glints where it mirrors the light and a brighter centre. It heaves after the burst and calms down.
- **Touch to ripple**: a wave spreads from the point you touch, with a small splash.
- **The room**: wall, lamps, red clamps, a hazard stripe and the ramp with its railings in front of the gate.
- **Turn the knob**: spin the symbol ring by hand while the gate is idle, with clicks.
- **Light**: lit chevrons glow on the stone; the open horizon lights the ring and the ramp blue.
- **Two styles**: classic (grey stone, orange chevrons) and Atlantis (dark ring, cyan lights, teal room).
- Clicks, clunks and a rushing burst on the buzzer (can be turned off).
- Same renderer runs on a PC simulator, which generates every image in this README.

## How it works

<p align="center"><img src="docs/images/open.png" width="420" alt="The open gate: deep blue water with white glints and a bright centre, orange chevrons lit, the ramp lit blue in front"></p>

**Polar maps.** Everything here is round, so each pixel needs its radius and angle. They are computed once for one quadrant of the screen (the other three are mirrored), which saves three quarters of the memory. Each frame then draws the ring, the symbols and the chevrons directly in polar coordinates.

**The static scene is drawn once**, with 2×2 supersampling for smooth edges: the room seen through the gate, the carved stone with its grooves and bevels lit from above, the back plate with its bolts and clamps, the wall around it and the ramp in front. Each frame only redraws what moves or lights up. One spare bit in each pixel marks the ramp, so the horizon and the ring are not drawn over it.

**The symbol ring.** Angle minus the ring's rotation picks one of 39 cells, and each cell shows a made-up symbol (a few strokes on a 3×4 grid, generated from a seed). Dialing picks a random symbol and eases the ring until it is under the top chevron, alternating direction each time. While it spins fast, each pixel averages three samples along the motion: motion blur.

**The chevrons** are drawn analytically (a V-shaped housing with a light inside) with one-pixel anti-aliasing. The top one is drawn a little closer to the centre while it engages, so it visibly moves. Lit chevrons add a soft glow to the stone around them, from a small lookup table.

**The event horizon** is a water surface seen from the front. Six waves travel across it in different directions and at different sizes; slow rings from the centre, the heave after the burst and up to four touch ripples are added on top. Only the slope of the surface matters: it shades the water a little lighter or darker, and where it is tilted just right to mirror the light into your eye there is a white glint. That is what makes it read as water rather than noise. The wave phases are computed once per row and per pixel from a sine table, so it is cheap. A 256-entry palette turns the result into deep blue, light blue and white.

**The burst** uses 1792 independently moving particles, drawn at native resolution, in three acts. *Eruption*: the particles turn from birth as they leave a small core in staggered jets (a few uneven lobes make them ragged) while a disc of light races out with them; the deeper ones are projected larger, so the burst bulges towards you and spills over the stone. *Turbulence*: the cloud stays expanded until suction starts at 1.1 seconds. Radial braking holds each particle at its expanded radius while a changing curl field keeps tangential motion alive: three travelling sine potentials at different spatial scales make local eddies, with a small depth offset between layers. A continuous turn runs through expansion, hold and return, at a slightly different rate in each depth layer. Radial braking blends in and out gradually. *Suction*: a spring pulls them back into the centre, where they fade. The water starts forming alongside the eruption: a thin rim advances inwards and reaches the centre in 650 ms. Brightness and trail length follow each particle's speed, so the jets are white-hot streaks and the eddies are fine blue motes.

Particles are grouped by screen row after each simulation step. Composing a display strip only visits nearby row buckets and adds their light into one temporary scanline. There is no full-screen particle buffer, half-resolution height map or per-particle allocation. At the default count the particle array uses **49 KiB**; reduce `BurstParticles` if measured device frame time is too high.

<p align="center"><img src="docs/images/opening.gif" width="360" alt="Close-up of the opening: a bright core erupts in white jets that bulge over the ring, break into eddies and are pulled back into the water"></p>

| Dialing | Burst | Pulled back | Touch ripple | Shutting down |
|---|---|---|---|---|
| ![Dialing](docs/images/dialing.png) | ![Burst](docs/images/kawoosh.png) | ![Pulled back](docs/images/kawoosh2.png) | ![Ripple](docs/images/ripple.png) | ![Closing](docs/images/closing.png) |

**Getting it to the screen.** The frame is composed in strips of 8 rows, and each strip is sent with DMA while the next one is being composed (two strip buffers, 7.5 KB). There is no full-screen colour framebuffer.

## Styles

![Classic and Atlantis styles](docs/images/styles.png)

## Hardware

| Device | Status |
|---|---|
| M5Stack Dial | 🟡 compiles with ESP32 4.0.0 and M5Unified/M5GFX 0.3.1; not tested on hardware |
| M5StickC Plus | 🟡 supported in code (gate fits the shorter screen side), not compiled or tested |
| M5Stack Core2 | 🟡 supported in code (renders at 160×120, upscaled ×2), not compiled or tested |

The circular crop and knob in the main demo belong to the simulator presentation. The renderer fills the whole rectangular framebuffer, keeping the gate circular and fitting its diameter to the shorter screen side. Portrait screens show more of the wall and ramp; landscape screens show more of the room on either side. Use `Rotation = 1` for landscape on the StickC Plus.

![Rectangular layouts: StickC Plus portrait and landscape, and Core2](docs/images/layouts.png)

The sketch uses [M5Unified](https://github.com/m5stack/M5Unified). The Dial's knob is read directly from its encoder pins (GPIO 40/41), as M5Unified does not cover it.

At 240x240 the renderer uses about 228 KiB of RAM (the static scene, quadrant maps, particle array and fixed state), plus 7.5 KiB for the two DMA strips. The exact figure and the free heap are printed at boot, and the frame time every 60 frames (115200 baud). Particle performance has not been measured on the device.

## Controls

| Input | Action |
|---|---|
| Press the dial (button) | Dial / shut down (also aborts a dial in progress) |
| Hold the button | Classic ↔ Atlantis style |
| Turn the knob (gate idle) | Spin the symbol ring by hand |
| Touch the water (gate open) | Ripple from that point |

On boards without a touch screen, button B changes the style and tapping the device (IMU) ripples the water at a random point.

## Getting started

1. Install the [Arduino IDE](https://www.arduino.cc/en/software).
2. In **File → Preferences → Additional boards manager URLs**, add:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
3. In **Tools → Board → Boards Manager**, install **esp32 by Espressif Systems** (written for **4.0.0**).
4. In **Tools → Manage Libraries**, install **M5Unified** (0.3.1 or later). It installs **M5GFX** (0.3.1 or later) as a dependency.
5. Open [`Stargate/Stargate.ino`](Stargate/Stargate.ino).
6. Select **Tools → Board → esp32 → M5Dial** (or **M5StickCPlus**, **M5Core2**) and your port, then **Upload**.

From the command line:

```
arduino-cli compile -b esp32:esp32:m5stack_dial Stargate
```

## Configuration

Everything is in [`Stargate/Config.h`](Stargate/Config.h):

| Constant | Default | Purpose |
|---|---:|---|
| `Brightness` | 200 | Backlight, 0–255 |
| `Rotation` | 0 | Screen rotation (1 for landscape boards) |
| `GateRadius` | 0.84 | Outer radius of the ring, fraction of half the screen |
| `Chevrons` | 3 | Symbols dialed one by one (1–9); the other chevrons then light up at once |
| `SpinMs`, `LockMs` | 650, 380 | Time per dialed symbol: ring spin, then chevron lock |
| `BurstParticles`, `BurstMs` | 1792, 2500 | Particle count and opening duration; tune the count using measured device frame time |
| `BurstReturnMs` | 1100 | Time after eruption before suction starts; the expanded cloud keeps churning until then |
| `AutoCloseMs` | 0 | Shut down after this long open (0 = never) |
| `EncoderPinA`, `EncoderPinB` | 40, 41 | Dial encoder pins (-1 to disable) |
| `StepsPerSymbol` | 4 | Encoder steps per symbol when turning by hand |
| `TapThresholdG`, `TapCooldownMs` | 0.55, 180 | Tap sensitivity (IMU boards) |
| `SoundEnabled`, `SoundVolume` | true, 110 | Buzzer / speaker effects |
| `MinFrameMs` | 25 | Frame time floor (~40 FPS cap) |

## Simulator

`tools/simulator` compiles the real renderer (`Stargate.cpp`) on a PC, plays a scripted demo (knob, dial, burst, touches, style change, shutdown) and writes the images in `docs/images`. It needs CMake, a C++17 compiler (Visual Studio 2022 on Windows) and [ImageMagick](https://imagemagick.org).

```powershell
./tools/simulator/make_images.ps1
```

The same CMake project builds renderer checks (buffer bounds, knob, dialing, burst, touches, styles, shutdown, determinism, other screen sizes):

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

See [the simulator notes](tools/simulator/README.md).

## Project structure

```text
Stargate/
├── Stargate.ino      setup/loop: display strips (DMA), button, knob, touch
├── Config.h          all tunable values
├── Stargate.h / .cpp renderer and dialing sequence (pure C++)
└── StargateSound.h   buzzer / speaker effects
tools/simulator/      PC simulator and image script
tests/                renderer checks (ctest)
docs/images/          generated GIF and PNGs
```

## License

[Apache License 2.0](LICENSE). Made by [Luis Llamas](https://www.luisllamas.es).

A fan project inspired by the Stargate films and series. Everything is drawn procedurally: it contains no frames, artwork, symbols or sounds from them.
