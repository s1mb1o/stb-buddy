# stb-buddy: agent rules

`stb-buddy` is a standalone M5Stack Atom appliance. It owns one STB UART,
serves that UART to MCP clients over Wi-Fi, and drives the Atom IR LED. It
must not require a Linux companion process at runtime. It builds for the
AtomS3R (default) and the Atom Lite; see "Board variants" in
[docs/spec.md](docs/spec.md).

## Source of truth

- Product behavior is defined in [docs/spec.md](docs/spec.md).
- Update the specification before implementing a new externally visible tool
  or behavior.
- Record user-visible changes in [CHANGELOG.md](CHANGELOG.md).

## Implementation rules

- Target ESP32-S3 (AtomS3R) or ESP32 (Atom Lite) with ESP-IDF v5.5.5 and
  C++. One Kconfig board choice selects the target profile.
- Prefer bounded allocation. Runtime data structures must have documented
  limits and must not grow with UART traffic or client count.
- Keep UART RX independent from HTTP/MCP clients. A slow or disconnected
  client must never block the UART reader.
- Preserve UART bytes exactly. Text decoding belongs at the API boundary.
- Store Wi-Fi credentials and future API credentials in NVS, never in the
  repository.
- Do not write continuous UART history to internal flash; use PSRAM to avoid
  flash wear.
- Do not send bytes to a real STB or transmit IR during automated tests.
- Flashing hardware and destructive bootloader/flash commands require an
  explicit user request.

## Build

The reproducible build uses the official container:

```sh
docker run --rm -v "$PWD:/project" -w /project \
  espressif/idf:v5.5.5 idf.py set-target esp32s3 build
```

The Atom Lite variant:

```sh
docker run --rm -v "$PWD:/project" -w /project \
  espressif/idf:v5.5.5 idf.py -B build-atomlite \
  -DSDKCONFIG=sdkconfig.atomlite set-target esp32 build
```

Do not run that container on the development Mac; its Docker VM overloads
the machine. Synchronize the tree to a remote Docker host such as
`ubuntu-dev` (192.168.86.18) and build there.

