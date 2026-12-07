# Stargate simulator

Compiles the sketch's real renderer (`Stargate/Stargate.cpp`) on a PC. It is plain C++ with no Arduino dependency, so no fake M5Unified layer is needed. The simulator does not emulate the ESP32, the display bus, the encoder, the touch panel or the sound: the script calls the renderer's `turnRing()`, `touch()`, `dial()` and `shutdown()` directly.

## Generate the images

From the repository root, with CMake, a C++17 compiler and ImageMagick on PATH:

```powershell
./tools/simulator/make_images.ps1
```

It builds the project, runs the script below and writes to `docs/images/`:

| File | Content |
|---|---|
| `demo.gif` | The whole script on a round knob mock-up, 20 FPS, 55 % size |
| `opening.gif` | Opening close-up at 1.5x native resolution, with the particle burst |
| `dialing.png` | One chevron locked, the ring spinning (motion blur) |
| `kawoosh.png`, `kawoosh2.png` | The burst at its peak and being pulled back |
| `open.png`, `ripple.png` | Open gate, and right after a touch |
| `closing.png` | The horizon draining towards the centre |
| `layouts.png` | Full rectangular render: StickC Plus portrait/landscape and Core2 at half resolution, upscaled |
| `styles.png` | Classic and Atlantis |
| `device.png` | Still of the mock-up |

Intermediate PPM frames stay in the ignored `tools/simulator/frames/` folder.

## Script

Time advances in fixed 50 ms steps and the random generator has a fixed seed, so the output is identical on every run.

1. 0.25–1.25 s: the knob turns the symbol ring one way, then back.
2. 1.5 s: button, dialing three symbols (about 3 s); the other chevrons light up and the water bursts out.
3. 7.7 s and 8.4 s: touches ripple the horizon at two points.
4. 9.4 s: button held, Atlantis style. 10.3 s: another touch.
5. 11.6 s: button, shutdown.

## Standalone build

```powershell
cmake -S tools/simulator -B tools/simulator/build
cmake --build tools/simulator/build --config Release
./tools/simulator/build/Release/stargate_sim.exe tools/simulator/frames
```

On Linux/macOS the executable is `tools/simulator/build/stargate_sim`; encode the frames with the same `magick` commands as in `make_images.ps1`.

The opening uses the configured particle count (1792 by default) and duration. The screenshots are taken 250 ms after the burst event and 350 ms after the configured suction start, rather than at hard-coded dialing times. Desktop rendering does not measure ESP32 performance.
