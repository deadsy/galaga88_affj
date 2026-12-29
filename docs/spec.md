# Port/Emulation of Galaga88 on the Adafruit Fruit Jam (AFFJ)

The task is to have the classic arcade game Galaga88 running on the AFFJ.
This should be the exact game rather than a work-alike, so this suggests
an emulation of the original game hardware.

# Build

 * ./src for all source code.
 * Top level makefile invokes cmake and ninja.
 * Build artifacts are created in a "build" directory.

# Resources

The pico sdk and associated build tools can be found locally under ~/personal/picox.
Other than references to sdk code, the code should be self contained (this repo + pico sdk only)

 * ~/personal/goomy_bare contains AFFJ code references
 * ~/personal/picomite contains AFFJ code references

# ROMs

See ./roms in this repo

# Features

 * DVI output support uses the HSTX driver
 * USB supports the AFFJ USB hub
 * HID device support (Logitech Gamepad F310 with XInput)
 * Sound output is supported

# Development

 * Autonomous development using the carnot (~/work/carnot) affj target (tm6)
