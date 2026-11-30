# onlykey-sim: OnlyKey firmware as a virtual USB device

This builds the OnlyKey firmware (`OnlyKey-Firmware/` and `libraries/`, both git submodules) as a Linux program (or a macOS one, with only the socket backend; see [macOS](#macos)). A small hardware layer replaces the Teensy 3.2 parts. The result shows up on this machine as an OnlyKey (`1d50:60fc`, "CRYPTOTRUST ONLYKEY") with three interfaces, like the real device:

| Interface | What | Used by |
|---|---|---|
| 0 | HID keyboard (+ feature reports) | typing passwords and OTPs, YubiKey-style HMAC-SHA1 challenge-response |
| 1 | FIDO HID, usage page `0xF1D0` | browsers, libfido2, FIDO2/U2F |
| 2 | OnlyKey raw HID, usage page `0xFFAB` | OnlyKey app, `onlykey-cli`, onlykey-agent |

The touch buttons are a console you type into, and LED changes are printed there.

## Build

```sh
git clone --recurse-submodules https://github.com/rustafariandev/onlykey-simulator.git
cd onlykey-simulator
make  # -> build/onlykey-sim
```

In an existing clone, run `git submodule update --init` first. The submodules track the `feat/onlykey-sim` branches of [rustafariandev/OnlyKey-Firmware](https://github.com/rustafariandev/OnlyKey-Firmware) and [rustafariandev/libraries](https://github.com/rustafariandev/libraries), which carry the small `ONLYKEY_SIM` changes listed under "How it works" below; `git submodule update --remote` moves them to the latest commit of those branches.

This needs gcc/g++, make and python3. The Teensy core isn't needed.

## Run it: choose a transport

### USB gadget (recommended)

This is a real USB device on the virtual `dummy_hcd` controller. `lsusb` lists it, and the kernel's usbhid driver binds to it with real interface numbers, so every OnlyKey tool sees it as hardware. Your existing `/etc/udev/rules.d/49-onlykey.rules` applies to it too.

```sh
sudo scripts/gadget-setup.sh  # once per boot: loads dummy_hcd, creates the gadget
build/onlykey-sim             # as your normal user
```

`gadget-setup.sh` creates the configfs gadget `onlykey-sim` with the OnlyKey's device descriptor and a FunctionFS function mounted at `/run/onlykey-sim/ffs`. Both are owned by you, so the simulator itself runs without root. The simulator writes its interface, HID and endpoint descriptors (taken from the firmware's `usb_desc.c`), binds the gadget, and answers the HID class requests: report descriptors, and the GET/SET_REPORT feature reports that YubiKey tools use.

When the firmware resets (lock, PIN timeout, factory reset), the gadget unbinds and binds again, just like unplugging and replugging. `sudo scripts/gadget-teardown.sh` removes the gadget.

### UHID

UHID creates the three HID devices directly with `/dev/uhid`, with no USB device behind them:

```sh
sudo scripts/uhid-setup.sh  # once: udev rule for /dev/uhid and the new hidraw nodes
build/onlykey-sim -b uhid
```

There is no USB interface number. Tools that find the OnlyKey by usage page work. A tool that selects the interface by number won't find it; use the gadget backend for those.

### Socket (tests and scripting, no root)

`-b socket` serves the same HID reports on a Unix socket (`$XDG_RUNTIME_DIR/onlykey-sim.sock`, or `--socket PATH`). `tools/okclient.py` is a client library and CLI for it:

```sh
build/onlykey-sim -b socket &
tools/okclient.py connect    # -> UNINITIALIZEDv3.1.0-prodc
tools/okclient.py send 0xE5  # any raw HID command; prints the replies
```

It is a stream socket; each message is a 2-byte little-endian length followed by that many bytes: kind, interface, payload (see `src/backend_socket.cpp`).

### macOS

Only the socket backend exists on macOS (gadget and UHID are Linux kernel interfaces), and it is the default there. Build with Homebrew GCC, since the firmware needs GCC's `-fpermissive`:

```sh
brew install gcc
make CC=gcc-14 CXX=g++-14
build/onlykey-sim --socket /tmp/onlykey-sim.sock
```

Short sleeps overshoot by milliseconds on macOS, which made the firmware several times slower than on Linux, so there the simulator sleeps to within 2 ms of each deadline and spins the rest, and asks for interactive-priority timers. It uses more CPU there as a result.

The flash image is mapped at `0x200000000000` there, clear of the 4 GB that macOS reserves at the bottom of every 64-bit process and of the dyld shared region above it.

The simulator logs `firmware ready` when the firmware's `setup()` returns. Until then (the startup rainbow, while it calibrates the touch pads) button presses do nothing, so scripts should wait for that line rather than for a fixed time. Likewise, after the PIN is accepted the firmware pushes `UNLOCKED`, fades the LED, answers requests for 200 ms and then drops whatever else has arrived; the simulator logs `unlocked: USB input wiped` at that point, and requests are safe after it.

## The console: buttons

The button syntax is the same as the firmware's DEBUG serial commands:

| Input | Meaning |
|---|---|
| `1` ... `6` | tap a button; `1234561` taps several in order (e.g. a PIN) |
| `1!` | hold (128 ticks), e.g. `3!` lock, `1!` backup, `6!` config mode |
| `1!!`, `1!!!` | longer holds (200, 400 ticks) |
| `1#250` | press for an exact number of ticks |
| `led` | show the LED colour |
| `quit` | stop (the state is kept) |

`--duo` emulates an OnlyKey DUO. Its buttons are `1`, `2` and `3` (`3` means 1 and 2 together), and PIN digits 4–6 are longer presses (`1#30` etc.).

When the firmware types (passwords, OTPs), the console only says `keyboard: typing`, so it never shows secrets. The keystrokes go to whichever window has focus, as with the real device.

## Device state

Everything the device stores lives in `~/.local/state/onlykey-sim/` (override with `-s DIR`):

- `flash.bin`: the 256 KB program flash. Flash-stored keys, PIN hashes and slot data are here. It is mapped at a fixed address, and writes follow NOR rules (2 KB sector erase, programming only clears bits).
- `eeprom.bin`: the 2 KB EEPROM.
- `chipid.bin`: the random per-device chip ID (the chip's unique ID, `SIM_UIDx`).

Delete the folder for a brand-new device, or use one folder per simulated device.

Other options: `-d` prints the firmware's `Serial` debug output (it matters only in `DEBUG` builds), and `-q` turns off LED and USB messages. See `--help`.

## Security

This is a development and testing tool, not a hardware security key. The device's secrets sit in the state files, protected only by the firmware's own encryption and your file permissions. Any process running as you can read them, and copying the folder clones the "device". Don't put credentials in it that you can't afford to lose to malware running as your user.

## Tests

```sh
python3 tests/smoke_test.py
```

This starts a fresh device on the socket backend. It sets the PIN with button presses, replugs, unlocks, has a slot password typed, checks CTAP2 getInfo, runs YubiKey-style HMAC-SHA1 challenge-response, and checks the reset path (button 3 hold). It needs no root and takes about a minute.

For FIDO2 end to end, python-fido2 can drive the socket backend with a small `CtapHidConnection` that wraps `okclient.SimClient` on interface 1. makeCredential and getAssertion have been checked this way: ES256, signature verified, user presence from a console press.

## How it works

| File | Replaces |
|---|---|
| `include/` | the Teensy core headers (`Arduino.h`, `core_pins.h`, `kinetis.h`, `usb_keyboard.h`, ...) and hardware libraries (`flashkinetis`, `Adafruit_NeoPixel`, `T3Mac`, EEPROM) |
| `src/hal.cpp` | flash, EEPROM, chip ID, clock, analog and touch inputs, LED, `FTFL_FSEC` |
| `src/usb_sim.cpp` | `OnlyKey-Firmware/usb_dev.c`: packet buffers, plus the HID GET/SET_REPORT logic ported from `usb_isr()`. `usb_rawhid.c`, `usb_keyboard.c`, `usb_desc.c` and `keylayouts.c` from the firmware are compiled unchanged |
| `src/backend_*.cpp` | the transports |
| `src/softtimer_idle.cpp` | sleeping between SoftTimer passes instead of busy-looping |
| `src/console.cpp`, `src/main.cpp` | buttons and LED; startup, signals, and CPU reset (re-executes the binary) |
| `sketch/OnlyKey.cpp` | compiles `OnlyKey.ino` like the Arduino IDE (prototypes from `scripts/gen-prototypes.py`) |

Firmware changes, all inert on the device:

- `libraries/onlykey/okcore.h`: with `ONLYKEY_SIM`, the flash address constants add the simulator's flash base (Linux doesn't map memory at 0x0–0x3FFFF), and `CPU_RESTART()` calls the simulator.
- `libraries/onlykey/okcore.cpp`: with `ONLYKEY_SIM`, `touch_sense_loop()` takes presses from the console (next to the DEBUG press queue).
- `libraries/onlykey/okcrypto.h`, `okcrypto.cpp`, `okcore.cpp`: `rsa_decrypt()` took an `unsigned int *olen` and passed it to mbedtls, which writes a `size_t`. That is the same size on the device, but on 64-bit hosts it overwrote the stack. `rsa_decrypt()` now takes a `size_t *olen`, and both callers (the RSA decrypt operation and the backup restore) use `size_t` variables.
- `libraries/SoftTimer/SoftTimer.cpp`: with `ONLYKEY_SIM`, `SoftTimer::run()` calls `sim_softtimer_idle()` after each pass over the task list. It sleeps until the next task is due (`src/softtimer_idle.cpp`). On the Teensy, `run()` busy-loops, which on a PC would keep a core at 100%.
- `OnlyKey-Firmware/OnlyKey/OnlyKey.ino`: the `fw_hash()` loop bound is written as `fwstartadr + 0x30000` (= 0x36060 on the device).

## Differences from the hardware

- There is no bootloader. A request for the bootloader (full-wipe factory reset) is treated as a completed firmware reload of the current build, and `OKFWUPDATE` can't flash anything.
- The fourth USB interface (Teensy serial emulation, used only by DEBUG builds) is omitted. Firmware `Serial` output goes to stderr with `-d`.
- `FTFL_FSEC` is latched at reset from the flash configuration byte, as on the chip. After first-time setup some commands behave as "not initialized" until the next replug, exactly as on hardware.
- Keyboard LED output reports (Caps Lock etc.) are ignored. On the device they land in the same buffer as feature reports.
- Touch calibration always succeeds, and presses are injected with exact durations.
- The firmware region of `flash.bin` is filled with the simulator binary on creation, so the integrity hash is per build.
