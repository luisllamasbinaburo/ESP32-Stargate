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
| `dialing.png` | Three chevrons locked, the ring spinning (motion blur) |
| `kawoosh.png`, `kawoosh2.png` | The burst at its peak and being pulled back |
| `open.png`, `ripple.png` | Open gate, and right after a touch |
| `closing.png` | The horizon draining towards the centre |
| `styles.png` | Classic and Atlantis |
| `device.png` | Still of the mock-up |

Intermediate PPM frames stay in the ignored `tools/simulator/frames/` folder.

## Script

Time advances in fixed 50 ms steps and the random generator has a fixed seed, so the output is identical on every run.

1. 0.25–1.25 s: the knob turns the symbol ring one way, then back.
2. 1.5 s: button, dialing seven chevrons (about 9 s), then the burst.
3. 14 s and 14.7 s: touches ripple the horizon at two points.
4. 15.6 s: button held, Atlantis style. 16.6 s: another touch.
5. 17.8 s: button, shutdown.

## Standalone build

```powershell
cmake -S tools/simulator -B tools/simulator/build
cmake --build tools/simulator/build --config Release
./tools/simulator/build/Release/stargate_sim.exe tools/simulator/frames
```

On Linux/macOS the executable is `tools/simulator/build/stargate_sim`; encode the frames with the same `magick` commands as in `make_images.ps1`.
