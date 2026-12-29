# galaga88_affj

Galaga '88 (Namco, 1987) on the Adafruit Fruit Jam (RP2350B): an emulation of the
Namco System 1 arcade board running the original ROMs, with DVI video, I2S audio and
USB controllers. See `docs/spec.md` for the goals and `CLAUDE.md` for the layout.

| Title | Gameplay |
|---|---|
| ![Title screen](docs/images/title.png) | ![Gameplay](docs/images/gameplay.png) |

*The Fruit Jam's DVI output, captured over HDMI on the lab rig (640x480).*

    make            # firmware: build/galaga88.uf2 (needs ~/personal/picox)
    make host       # Linux harness: build/host/ns1host

Controls: XInput pad (Logitech F310 in X mode) — d-pad/stick, A/X fire, Start, Back = coin;
USB keyboard — arrows, Ctrl/Space/Z fire, 5 coin, 1 start; board buttons — btn1 coin,
btn2 start, btn3 fire.
