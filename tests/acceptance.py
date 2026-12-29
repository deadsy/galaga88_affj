#!/usr/bin/env python3
"""Acceptance checks for the Galaga '88 firmware on the carnot lab's AFFJ (tm6).

    tests/acceptance.py --alloc-id <id> [--uf2 build/galaga88.uf2] [--no-flash]

Allocate first: lab_client.py request affj serial display button audio_in usb_client
(and keep it alive). Checks, in order:
  1. flash and boot: 'boot program=galaga88 ...' then 'ready' (tools/flash_uf2.py)
  2. speed: a stats line with fps_x10 >= 595 and no new audio underruns
  3. video: the capture is not black in the image area (attract mode)
  4. input + audio: a coin from the USB keyboard (profile 'desktop', key 5) plays the
     coin sound (line out above -50 dBFS within 2 s) and the console 'press start'
     starts a game
Exit codes: 0 passed, 1 a check failed, 2 setup error, 3 timed out.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
C = Path(os.environ.get("CARNOT_HOME", "~/work/carnot")).expanduser()


def run(*args, timeout=120, check=True):
    p = subprocess.run([str(a) for a in args], capture_output=True, text=True, timeout=timeout)
    if check and p.returncode != 0:
        raise RuntimeError(f"{' '.join(map(str, args))}: exit {p.returncode}: {p.stderr.strip()[-400:]}")
    return p.stdout


def fail(msg):
    print(f"FAIL {msg}")
    sys.exit(1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--alloc-id", required=True)
    ap.add_argument("--uf2", default=str(ROOT / "build/galaga88.uf2"))
    ap.add_argument("--no-flash", action="store_true")
    a = ap.parse_args()
    alloc = a.alloc_id
    grant = json.loads(run(sys.executable, C / "lab_manager/src/lab_client.py", "grant", alloc))
    tm = grant["tm_addr"]
    serial = [sys.executable, C / "target_manager/src/serial_client.py", "--host", tm]
    sid = run(*serial, "attach").strip().splitlines()[-1]

    def expect(pattern, timeout=15, send=None):
        args = [*serial, "--session", sid, "expect", "--timeout", str(timeout)]
        if send:
            args += ["--send", send]
        p = subprocess.run([str(x) for x in args + [pattern]], capture_output=True, text=True, timeout=timeout + 30)
        if p.returncode != 0:
            return None
        return json.loads(p.stdout).get("match", "")

    # 1. flash and boot
    if not a.no_flash:
        p = subprocess.run([sys.executable, ROOT / "tools/flash_uf2.py", "--alloc-id", alloc, a.uf2,
                            "--expect", "ready", "--expect-timeout", "20"], text=True)
        if p.returncode != 0:
            fail(f"flash/boot (exit {p.returncode})")
    else:
        run(sys.executable, C / "target_manager/src/power_client.py", "--alloc-id", alloc, "cycle")
        if not expect(r"ready\n", 20):
            sys.exit(3)
    print("pass boot")

    # 2. speed (skip the first stats line: start-up)
    expect(r"stats[^\n]*\n", 12)
    line = expect(r"stats[^\n]*\n", 12)
    if not line:
        sys.exit(3)
    st = dict(kv.split("=") for kv in line.split()[1:])
    u0 = int(st["underruns"])
    line = expect(r"stats[^\n]*\n", 12)
    st = dict(kv.split("=") for kv in line.split()[1:])
    if int(st["fps_x10"]) < 595 or int(st["underruns"]) != u0:
        fail(f"speed: {line.strip()}")
    print(f"pass speed fps_x10={st['fps_x10']} emu_us={st['emu_us']} render_us={st['render_us']}")

    # 3. video
    disp = [sys.executable, C / "target_manager/src/display_client.py", "--alloc-id", alloc]
    png = "/tmp/g88_acceptance.png"
    run(*disp, "now", "--png", png)
    from PIL import Image
    im = Image.open(png).convert("RGB").crop((140, 0, 500, 480))
    lit = sum(1 for px in im.getdata() if max(px) > 40)
    if lit < 2000:
        fail(f"video: only {lit} lit pixels in the image area")
    print(f"pass video lit_pixels={lit}")

    # 4. input and audio
    usb = [sys.executable, C / "target_manager/src/usb_client_cli.py", "--alloc-id", alloc]
    run(*usb, "profile", "desktop", "--wait", "5")
    if not expect(r"usb mount kind=keyboard[^\n]*\n", 10):
        fail("usb: no keyboard mount line")
    aud = [sys.executable, C / "target_manager/src/audio_in_client.py", "--alloc-id", alloc]
    t0 = float(run(*aud, "mark").strip())
    run(*usb, "key", "5")
    time.sleep(2.5)
    res = json.loads(run(*aud, "capture", "--from-wall", str(t0), "--duration", "2"))
    peak = res["levels"]["peak_dbfs"]
    if peak < -50:
        fail(f"audio: coin sound peak {peak} dBFS")
    print(f"pass audio coin_peak_dbfs={peak}")
    if not expect(r"cmd ok[^\n]*\n", 5, send="press start 6"):
        fail("console: press start")
    time.sleep(2)
    run(*disp, "now", "--png", png)
    print("pass input (capture after start: %s)" % png)
    print("PASS")


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, subprocess.TimeoutExpired) as e:
        print(f"setup error: {e}")
        sys.exit(2)
