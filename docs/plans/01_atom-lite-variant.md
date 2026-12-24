# Atom Lite board variant plan

Date: 2026-12-24

Status: approved approach. Single codebase with a Kconfig board choice.
The specification section "Board variants" in [docs/spec.md](../spec.md)
defines the behavior. This plan records the implementation steps.

## Goal

Build stb-buddy for the M5Stack Atom Lite (ESP32-PICO-D4) from the same
repository. Keep the AtomS3R build unchanged except for the version bump.

## Hardware mapping

Source: M5Stack Atom Lite product documentation pin map.

| Function | AtomS3R | Atom Lite |
|---|---|---|
| UART RX (to STB TX) | GPIO1, white HY2.0 wire | GPIO32, white HY2.0 wire |
| UART TX (to STB RX) | GPIO2, yellow HY2.0 wire | GPIO26, yellow HY2.0 wire |
| IR LED | GPIO47 | GPIO12 |
| Setup button | GPIO41 | GPIO39 (input-only pin) |
| Status | 128x128 LCD | SK6812 RGB LED on GPIO27 |
| Flash | 8 MiB | 4 MiB |
| RAM | 8 MiB PSRAM | none |

Wiring notes: the HY2.0 red wire carries 5 V. The user MUST leave it
disconnected from the STB. The board MUST share ground with the STB.
GPIO12 is a strapping pin on ESP32. The stock Atom Lite drives its IR LED
there, so normal boot is safe. Verify after first flash.

## Design decisions

1. Kconfig `choice STB_BUDDY_BOARD` selects the board. `ATOM_LITE` depends
   on `IDF_TARGET="esp32"`; `ATOMS3R` depends on `IDF_TARGET="esp32s3"`.
2. `main/board_profile.hpp` holds per-board constants: read, scan, body,
   download and capture bounds. One allocation helper picks PSRAM on
   AtomS3R and internal RAM on Atom Lite.
3. Read requests above the board bound are clamped. Request bodies above
   the board bound are rejected. The browser JavaScript stays unchanged.
4. `display_service` compiles only for AtomS3R. A new `status_led` service
   compiles only for Atom Lite. Both own the setup button and the
   two-second hold.
5. Partition table `partitions_atomlite.csv`: two 0x1C0000-byte
   application slots, NVS 0x5000, otadata 0x2000, PHY 0x1000, coredump
   0x10000.
6. `sdkconfig.defaults` keeps common settings. Target-specific settings
   move to `sdkconfig.defaults.esp32s3`: target, 8 MiB flash, SPIRAM block
   and `partitions.csv`. A new `sdkconfig.defaults.esp32` selects the
   target, 4 MiB flash and `partitions_atomlite.csv`. The Atom Lite build
   uses the out-of-tree `sdkconfig.atomlite`.
7. mDNS `buddy.local` initializes only on Atom Lite. ESP-IDF v5.5 has no
   built-in mdns component; the `espressif/mdns` managed component
   (registry version 1.16.x) provides the `mdns.h` API.
8. The `led_strip` managed component drives the SK6812. `m5stack/m5gfx`
   stays in `idf_component.yml`. On ESP32 the display service is absent,
   so the linker drops the unused M5GFX code.
9. The Atom Lite default history is 98,304 bytes, Kconfig-tunable from
   8,192 through 163,840. A file download reduces the ring to 32,768
   bytes before the transfer and restores the configured size afterwards.
   `RingLog::resize` preserves offsets and discards the oldest bytes. The
   floor equals the download capture buffer so one serial chunk always
   fits the reduced ring. AtomS3R never resizes; PSRAM has no pressure.

## Implementation steps

1. `main/Kconfig.projbuild`: add the board choice; add UART, IR and button
   GPIO settings with per-board defaults; make `STB_BUDDY_LOG_BYTES`
   per-board in prompt, range and default (65536 on Atom Lite).
2. Add `main/board_profile.hpp`.
3. `main/ring_log.cpp` gains `resize()`. `main/http_service.cpp`,
   `main/mcp_service.cpp`, `main/file_download.cpp` and
   `main/remote_store.cpp`: replace `MALLOC_CAP_SPIRAM` allocations with
   the helper; replace per-board bounds with `board` constants; clamp
   oversized read requests. The file-download service shrinks and restores
   the history ring around each transfer.
4. `main/uart_console.cpp`: take pins from Kconfig.
5. `main/ir_blaster.cpp`: take the IR pin from Kconfig.
6. Add `main/status_led.cpp` and `main/status_led.hpp`.
7. `main/CMakeLists.txt`: conditional sources and requirements.
8. `main/idf_component.yml`: add `espressif/led_strip` and `espressif/mdns`.
9. `main/app_main.cpp`: select display or status LED; keep the PSRAM check
   only for AtomS3R; start mDNS on Atom Lite.
10. Add `partitions_atomlite.csv`; split `sdkconfig.defaults`.
11. Update the static text in `kToolsJson` and `web/openapi.json` for the
    per-board download bound.
12. Bump `PROJECT_VER` to 0.13.0. Update `CHANGELOG.md`, `README.md`,
    `SMOKE_TESTS.md`, `AGENTS.md` and `ResearchLog.md`.

## Build

Do not run Docker on the Mac. Build on `ubuntu-dev` (192.168.86.18) over
SSH. Docker 29 is installed there and the user is in the docker group.

```sh
rsync -a --delete --exclude build --exclude build-atomlite \
  --exclude sdkconfig.atomlite \
  /Users/ashmelev/SmartLabs/code/stb-buddy/ \
  ashmelev@192.168.86.18:builds/stb-buddy/
ssh ashmelev@192.168.86.18 'cd builds/stb-buddy && \
  docker run --rm -v "$PWD:/project" -w /project espressif/idf:v5.5.5 \
  idf.py -B build-atomlite -DSDKCONFIG=sdkconfig.atomlite \
  set-target esp32 build'
rsync -a ashmelev@192.168.86.18:builds/stb-buddy/build-atomlite/ \
  /Users/ashmelev/SmartLabs/code/stb-buddy/build-atomlite/
```

Build the AtomS3R image the same way with `set-target esp32s3` and the
default `sdkconfig` to prove that the variant did not break it.

## Flash and bring-up

1. Back up the actuator firmware before overwriting it:
   `esptool.py --port /dev/cu.usbserial-7152DD0793 read_flash 0 0x400000
   ~/SmartLabs/downloads/atom-lite-actuator-backup.bin`.
2. Disconnect the actuator and fan wiring from the Grove port and the
   bottom pins.
3. Flash the new image: bootloader at 0x1000, partition table at 0x8000,
   application at 0x20000.
4. Bring-up checks, recorded in `SMOKE_TESTS.md`:
   - the boot log reports the board;
   - the button on GPIO39 reads active low;
   - the LED shows setup, connecting and online states;
   - `buddy.local` resolves;
   - Wi-Fi provisioning works through the setup AP;
   - the MCP `status` tool reports free internal heap above 25 KiB with
     the history ring allocated and no download running; above 15 KiB
     during a file download;
   - the IR LED on GPIO12 lights a phone camera during `ir_send_nec`;
   - a UART loopback between GPIO26 and GPIO32 echoes through `/api/read`.

## Risks and contingencies

- The application may exceed the 1.75 MiB slot. First response: embed the
  web assets gzipped and serve them with `Content-Encoding: gzip`. Second
  response: reduce the coredump partition.
- Free internal heap may be below the model. First response: lower the
  default history in Kconfig. Second response: lower the download bound to
  32 KiB.
- The ESP32 RMT driver may reject the current channel configuration.
  Reduce `mem_block_symbols`.
- The GPIO39 button polarity may differ from the documentation. Adjust the
  active level and record it.

## Verification

- Host tests: `tests/run_lircd_host_tests.sh` must pass.
- Both targets must build in the container.
- The AtomS3R devices at 192.168.86.59 and 192.168.86.150 must still pass
  a basic smoke check after the version bump.
