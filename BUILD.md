# Build status

Last verified: 2026-12-24

## Environment

- Targets: `esp32s3` (AtomS3R, default) and `esp32` (Atom Lite)
- ESP-IDF: v5.5.5
- Project version: 0.13.0
- Flash layout: AtomS3R 8 MiB with two 3 MiB OTA application slots;
  Atom Lite 4 MiB with two 1.75 MiB OTA application slots
- Bootloader application rollback: enabled
- ESP-IDF reproducible-build mode: enabled

## Reproducible build

Run from the repository root:

```sh
docker run --rm \
  -v "$PWD:/project" \
  -w /project \
  espressif/idf:v5.5.5 \
  idf.py set-target esp32s3 build
```

For the Atom Lite variant:

```sh
docker run --rm \
  -v "$PWD:/project" \
  -w /project \
  espressif/idf:v5.5.5 \
  idf.py -B build-atomlite -DSDKCONFIG=sdkconfig.atomlite \
  set-target esp32 build
```

For a local ESP-IDF installation:

```sh
. /path/to/esp-idf/export.sh
idf.py set-target esp32s3
idf.py build
idf.py size
```

```sh
. /path/to/esp-idf/export.sh
idf.py -B build-atomlite -DSDKCONFIG=sdkconfig.atomlite \
  set-target esp32 build
idf.py -B build-atomlite size
```

The application images are `build/stb_buddy.bin` (AtomS3R) and
`build-atomlite/stb_buddy.bin` (Atom Lite). Flashing and OTA instructions
are in [README.md](README.md).

## Host tests

The default test suite is self-contained:

```sh
tests/run_lircd_host_tests.sh
```

It parses the bundled SPACE_ENC and RC5 fixtures, creates every named waveform,
and checks the accepted frequency, duty-cycle and gap boundaries. An additional
fixture directory can be supplied as the first argument.

## Verification result

The 0.13.0 release was built with a local ESP-IDF v5.5.5 installation for
both targets. The exact image sizes, free OTA space and SHA-256 values are
recorded below.

AtomS3R (`esp32s3`, `build/stb_buddy.bin`):

- Application image: 1,769,936 bytes (`0x1aefd0`)
- Free space in each 3 MiB OTA slot: 1,380,848 bytes (`0x151030`, 44 percent)
- Reproducible-build mode: enabled

Atom Lite (`esp32`, `build-atomlite/stb_buddy.bin`):

- Application image: 1,624,592 bytes (`0x18ca10`)
- Free space in each 1.75 MiB OTA slot: 210,160 bytes (`0x335f0`, 11 percent)
- Application SHA-256:
  `8965e5807beee8ca72a009751793b1aa04d8e7b92cdd7fad257576560be1ee31`

The bundled host tests and an additional private compatibility fixture suite
passed on 2026-10-08. Private fixture names and paths are intentionally not
part of this public repository. The bundled host tests passed again on
2026-12-24 after the Atom Lite variant changes.

## Hardware verification

Earlier firmware revisions were exercised on an AtomS3R with 8 MiB flash and
8 MiB PSRAM. The checks covered:

- setup AP, DHCP, port-80 provisioning and station operation;
- display pages, QR codes and button navigation;
- browser UART console, retained history and runtime UART settings;
- REST and Streamable HTTP MCP clients;
- LIRC upload, named-key IR transmission and receiver-visible key events;
- verified serial/network file download;
- OTA image validation, upload, restart and rollback state;
- browser IR, UART-write and MCP annotations.

Version 0.13.0 adds the Atom Lite board variant. Before publishing a device
release, repeat the applicable steps in [SMOKE_TESTS.md](SMOKE_TESTS.md),
including the Atom Lite variant checks.
