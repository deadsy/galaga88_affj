# Console

uart1 (GPIO8 TX / GPIO9 RX), 115200 8N1, wired to carnot tm6's serial service.
One event per line, `event [words] key=value ...` (goomy_bare's docs/logging.md format).
`tests/acceptance.py` depends on these lines: change this file first.

## Lines

| Line | When |
|---|---|
| `boot program=galaga88 version=<git describe> clk_mhz=360 romset=<set> audio_hz=27965` | first line after reset |
| `ready` | running; commands accepted |
| `stats fps_x10= emu_us= emu_us_max= render_us= render_us_max= render_late= snap_dropped= dvi_late= expand_us_max= audio_q= underruns= tile_misses=` | every 5 s (averages and maxima since the last one; `underruns`, `render_late`, `tile_misses` are totals) |
| `usb mount\|unmount kind=xinput\|keyboard\|hid vid= pid= addr=` | a controller or keyboard came or went |
| `err <subsystem> reason=<word>` | `rom bad_blob`, `usb init`, `audio codec`, `dvi init` |
| `cmd ok "<command>"` / `cmd err "<command>" reason=syntax\|range\|unknown` | after each command |

`stats` fields: `fps_x10` emulated frames per 10 s / 10 (600 = full speed); `emu_us`
core 0 time per emulated frame; `render_us` core 1 drawing time per frame (waits for the
scan excluded); `render_late` frames whose drawing fell behind the scan; `snap_dropped`
frames not drawn; `dvi_late` output lines sent before they were expanded; `audio_q`
samples queued for the codec; `underruns` times the codec ran dry.

## Commands

| Command | Does |
|---|---|
| `press <input> [frames]` | hold an input for 1-600 frames (default 6): `up down left right fire b2 start start2 coin coin2 service test` |
| `stats` | print a stats line now |
| `reset` | reset the arcade machine |
| `bench` | time 60 frames of emulation alone, without and with audio: `bench audio=0\|1 frame_us=` |
| `render off` / `render on` | stop / resume drawing (for timing) |
| `xip` | flash read timing: `xip seq64k_us= stride64k_us= hot64k_us= timing= rfmt=` |
