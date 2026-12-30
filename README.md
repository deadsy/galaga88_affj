# galaga88_affj

Galaga '88 (Namco, 1987) on the [Adafruit Fruit Jam](https://www.adafruit.com/product/6200) RP2350 based computer.

An emulation of the Namco System 1 arcade board running the original ROMs,
with DVI video, I2S audio and USB controllers.

See `docs/spec.md` for the goals and `CLAUDE.md` for the layout.

## Screenshots
| Title | Gameplay |
|---|---|
| ![Title screen](docs/images/title.png) | ![Gameplay](docs/images/gameplay.png) |

*The Fruit Jam's DVI output, captured over HDMI on the lab rig (640x480).*

## How to Build
 * "make" -> builds affj firmware (build/galaga88.uf2, needs pico sdk and tools)
 * "make host" -> build Linux harness (build/host/ns1host)

## Dependencies
 * pico sdk and tools - see https://github.com/deadsy/picox

## Controls
 * XInput pad (Logitech F310 in X mode) — d-pad/stick, A/X fire, Start, Back = coin
 * USB keyboard — arrows, Ctrl/Space/Z fire, 5 coin, 1 start
 * board buttons — btn1 coin, btn2 start, btn3 fire
