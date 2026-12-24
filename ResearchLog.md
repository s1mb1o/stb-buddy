# Research log

This file records design decisions that are useful to contributors. Device
addresses, network names, private fixture paths and customer hardware details
are deliberately excluded.

## 2026-12-24 — Atom Lite board variant

- The Atom Lite uses the ESP32-PICO-D4: 4 MiB flash, 520 KiB SRAM, no
  PSRAM. The official M5Stack pin map gives the IR LED on GPIO12, the
  button on GPIO39 (input-only, no internal pull resistor), the SK6812
  RGB LED on GPIO27, and the HY2.0-4P port on GPIO26 (yellow) and GPIO32
  (white). The AtomS3R uses its native USB, so the Atom Lite's FT232
  USB-UART bridge is also how this board is flashed and monitored.
- The 4 MiB flash fits two 1.75 MiB application slots plus NVS, otadata,
  PHY and a coredump partition in `partitions_atomlite.csv`.
- Without PSRAM the budget is internal RAM only. The variant uses a
  98,304-byte history ring (Kconfig-tunable 8,192 through 163,840), a
  64 KiB download cache, a 32 KiB capture buffer and 16 KiB MCP body and
  read bounds. `RingLog::resize` reduces the ring to 32 KiB for the
  duration of a file transfer and restores it afterwards; offsets stay
  monotonic and the oldest bytes are dropped. The floor equals the
  capture buffer so one 16 KiB serial chunk (about 21.8 KiB base64)
  always fits the reduced ring.
- `RingLog::resize` must copy the retained logical range chunk by chunk,
  because the source and destination rings use different moduli; a
  linear copy lands bytes at wrong positions.
- Read requests above the board bound are clamped rather than rejected so
  the unchanged browser console (first read asks for 256 KiB) works on
  both boards.
- The Atom Lite has no display. Status is an SK6812 LED (blinking cyan
  setup AP, blinking yellow connecting, solid green online, rapid white
  while the button is held) plus `buddy.local` mDNS; the boot log on USB
  serial reports the SSID and address. AtomS3R keeps the display and no
  mDNS.
- Build host: the source tree is not shared with the build VM, so the
  tree is synchronized with rsync and the `espressif/idf:v5.5.5`
  container builds both targets there. Building inside Docker on the
  development Mac is forbidden by the user's global rules.

## 2026-10-08 — Asynchronous MCP requests

- ESP-IDF's HTTP server dispatches normal handlers on one server task. Waiting
  for UART output or completing a file transfer there would prevent the WebUI
  and REST API from responding.
- MCP requests therefore use two bounded asynchronous request workers. The
  server task hands off the request and immediately resumes HTTP dispatch.
- A third simultaneous MCP request receives HTTP 503 with `Retry-After: 1`.
  This bounds memory use and makes overload visible to clients.
- UART transaction locking still serializes operations that must not interleave.

## 2026-10-08 — UART history and presentation annotations

- The PSRAM ring stores raw UART RX bytes. Its absolute offsets never include
  browser-only status text.
- Successful public HTTP writes and MCP commands use a separate 32-record
  annotation ring. Successful IR transmissions use another 32-record ring.
- Annotation text is escaped and bounded. These records cannot satisfy a UART
  wait pattern and do not appear in log downloads or MCP reads.
- Clearing history also clears both presentation rings, so cleared content
  cannot reappear through the browser or MCP.

## 2026-10-08 — LIRC parsing and IR transmission

- The parser implements bounded SPACE_ENC and RC5 subsets rather than every
  LIRC format.
- Atomic configuration replacement keeps the previous remote database active
  if a new upload fails validation.
- Frequency is limited to 20–60 kHz, duty cycle to 1–99 percent, gap to
  1–1,000,000 microseconds, repeat count to 0–10, and generated waveforms to
  the fixed RMT capacity.
- A receiver may synthesize release events; the transmitter sends only the
  configured initial and repeat waveforms.

## 2026-10-08 — Embedded file download

- The firmware verifies a live shell, obtains source size and SHA-256, then
  transfers bounded chunks over UART or accepts a faster network callback.
- Every completed file is checked against the source hash. Failed or partial
  files are not exposed for download.
- One transfer may run at a time. At most one completed 2 MiB file is retained
  in PSRAM, and file contents are never written to NVS or application flash.
- Browser transfers run in their own task. MCP waits in an asynchronous HTTP
  worker so status polling remains available during a long operation.

## 2026-10-08 — HTTP and browser design

- Provisioning, WebUI, REST, OTA and MCP share port 80. A single origin keeps
  browser behavior simple and avoids a second server's sockets and task stack.
- Eight HTTP client sessions plus least-recently-used purging accommodate
  browser parallel connections without exhausting the configured socket pool.
- The embedded OpenAPI page is descriptive rather than interactive because
  several operations affect attached hardware or persistent settings.
- UART, IR and Help panels are anchored non-modal popovers. Escape and an
  outside click close them, and opening one closes the others.

## 2026-10-08 — Display and provisioning

- Setup mode uses an open `Buddy-<MAC>` AP and serves the configuration page at
  `http://192.168.4.1/`.
- Short button presses cycle through status and QR pages in setup mode, and
  through status and UART wiring pages in station mode.
- A two-second hold enters Wi-Fi setup without deleting retained UART history
  or the stored remote configuration.
- The normal screen restores top-left text alignment before drawing the address
  label; otherwise a preceding centered short SSID can clip that label.

## 2026-10-08 — Security boundary

- The HTTP API and setup AP are intentionally unauthenticated and intended for
  trusted networks with controlled physical access.
- Wi-Fi credentials and remote configuration are stored in NVS. Flash
  encryption and secure boot are not enabled by the project configuration.
- OTA validates ESP image structure, project identity, version and partition
  size, but does not add a project-level cryptographic signature.
- See [SECURITY.md](SECURITY.md) for deployment limits and private reporting.
