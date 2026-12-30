# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Goal

Run the original Galaga '88 on the Adafruit Fruit Jam (AFFJ, RP2350B) by **emulating the Namco System 1 hardware** and executing the real ROMs (`docs/spec.md`). MAME's `namcos1` driver is the hardware reference (a read-only copy of the relevant MAME and ymfm sources was kept in `~/personal/mame_ref`; re-fetch from github.com/mamedev/mame if it's gone). Only the Pico SDK/toolchain from `~/personal/picox` is external; everything else lives here.

## Commands

```
make                    # firmware -> build/galaga88.uf2 (cmake + ninja; ROMSET=galaga88|galaga88j|galaga88o)
make host               # host harness -> build/host/ns1host + build/host/<set>.rom
build/host/ns1host build/host/galaga88.rom -n 1800 -s 1200 -o /tmp/out -w /tmp/out/a.wav \
    -i "600:coin,606:-coin,700:start,706:-start" -t      # headless run: PPM frames, WAV, timing
tests/acceptance.py --alloc-id <id>                       # lab acceptance (flash, speed, video, audio, input)
tools/flash_uf2.py --alloc-id <id> build/galaga88.uf2 --expect ready
```

There are no unit tests; the host harness (frames as PPM, `convert` to view) is the fast check for any core change, and the acceptance script for anything touching firmware. Profiling: build the core with `-DNS1_PROFILE` and set `cpu[i].prof` / `mcu.prof` to a 65536-entry array for cycles per PC.

## Layout and architecture

- `tools/mkroms.py`: checks CRCs and packs `roms/*.zip` into one blob (`src/core/romblob.h` layout). The default set `galaga88` takes p6 from `galag88b.zip` (MAME's current World version); the `galaga88.zip` p6 (CRC 7e3471d3) is the older `galaga88o`. Flags carry the screen rotation (World: flipped hardware + ROT270; Japan: ROT90).
- `src/core/` (portable C, also built for the host):
  - `m6809.c`, `hd63701.c`: CPU interpreters on 256-byte page tables (`rd[]`/`wr[]` pointers, NULL = I/O callback). The 6809 skips recognised idle spin loops (short backward BNE/BEQ over RAM reads; `idle_loop`), counting their iterations: main/sub/sound spend most of their time there.
  - `ns1.c`: the machine — C117 MMU (8 KB banks of a 23-bit virtual space, rebuilt into page tables on each bank write), CUS153 key chip, memory maps of all 4 CPUs, IRQ/reset lines, a 48-cycle round-robin scheduler, and sound mixed by catching up to the current cycle on every sound-affecting write. `ns1_frame_start` (vblank: sprite buffering + video snapshot) and `ns1_frame_run` (264 lines).
  - `ns1_video.c`: renders a snapshot in **strips of native columns** into a display-oriented 224x288 frame buffer of 13-bit palette indices; layers in tile bands, 512-tile SRAM cache (flash misses cost ~0.5 us), flip per MAME's tilemap math.
  - `ym2151.c` (port of ymfm's OPM, BSD notice kept), `cus30.c` (Namco wavetable). Audio runs at 27965 Hz (YM clock/128, two native YM samples per output sample).
- `src/fw/` (RP2350): `main.c` (clocks, pacing, console, core 1 renderer), `dvi.c` (HSTX 640x480, line expansion at 5/3 scale in the DMA IRQ on core 1), `audio.c` + `i2s.pio` (TLV320DAC3100 over I2C0, I2S DIN 24/BCLK 26/WS 27, endless DMA ring), `input.c` (TinyUSB host on PIO-USB behind the hub, own XInput class driver, HID keyboard, board buttons).
- `src/host/main.c`: the headless harness.

### Timing / frame protocol (firmware)

clk_sys 360 MHz at 1.40 V (multiple of 12 MHz for PIO-USB); clk_hstx 126 MHz from PLL_USB; clk_peri = clk_sys/4 (the SDK otherwise leaves it on PLL_USB); flash SCK clk_sys/3 with picomite's pad/timing settings. Core 0 runs one emulated frame per display frame (game runs at 60 Hz instead of 60.6). At each display vblank it waits for core 1 to finish the previous frame and for that frame's palette swap (taken late in the blank), then snapshots video + converts the palette, signals core 1, and emulates. Core 1 draws strips only after the scan has passed them (`dvi_scan`), so one frame buffer suffices without tearing. SRAM is nearly full (~430 KB used): the frame buffer, two RGB palette tables, the snapshot and the machine RAM dominate.

## Lab

The AFFJ is carnot target `affj` on tm6 (`~/work/carnot/docs/agent_guide.md`: allocate, keepalive, release). Console format and commands: `docs/console.md` (`press coin`, `stats`, `bench`, ...). The usb_client service can stand in for a HID keyboard (profile `desktop`) or an F310 in XInput mode (profile `f310`: `usb_client_cli.py xinput tap back`, `xinput state --lx -32768`, `xinput received` for the LED message).

## Known gaps

- XInput driver checked against carnot's emulated F310 (2026-12-29: mount, LED 1, coin from Back / LB, Start, stick, A), not yet against a real F310 (the emulated pad lacks the real one's vendor 0x21 descriptor, which this driver ignores).
- MCU EEPROM (settings/high scores) is not saved to flash.
- Rendering is per frame from a vblank snapshot (like MAME), not per scanline.
