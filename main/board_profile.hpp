#pragma once

#include <cstddef>
#include <cstdint>

#include "esp_heap_caps.h"
#include "sdkconfig.h"

namespace stb_buddy {
namespace board {

// Per-board limits. AtomS3R has 8 MiB of PSRAM, so its bounds stay large.
// Atom Lite has 520 KiB of internal SRAM and no PSRAM, so every bound
// fits the documented internal-RAM budget together with Wi-Fi, lwIP and
// the HTTP stack. See docs/spec.md, "Board variants".
#if CONFIG_STB_BUDDY_BOARD_ATOM_LITE

// Bound for GET /api/read max_bytes. Larger values are clamped.
constexpr std::size_t kMaximumLogReadBytes = 32 * 1024;
// Bound for one MCP request body.
constexpr std::size_t kMaximumMcpBodyBytes = 16 * 1024;
// Bound for the MCP read capture and the wait_for scan window.
constexpr std::size_t kMaximumMcpReadBytes = 16 * 1024;
// Capture buffer for one file download.
constexpr std::size_t kDownloadCaptureBytes = 32 * 1024;
// Largest file cached from the STB.
constexpr std::size_t kMaximumDownloadedFileBytes = 64 * 1024;
// History floor while a file download runs. Equals the capture buffer so
// one serial chunk always fits the reduced ring.
constexpr std::size_t kDownloadHistoryFloorBytes = 32 * 1024;
constexpr bool kShrinkHistoryDuringDownload = true;
constexpr std::uint32_t kAllocCaps = MALLOC_CAP_8BIT;

#else

constexpr std::size_t kMaximumLogReadBytes = 256 * 1024;
constexpr std::size_t kMaximumMcpBodyBytes = 24 * 1024;
constexpr std::size_t kMaximumMcpReadBytes = 64 * 1024;
constexpr std::size_t kDownloadCaptureBytes = 64 * 1024;
constexpr std::size_t kMaximumDownloadedFileBytes = 2 * 1024 * 1024;
constexpr std::size_t kDownloadHistoryFloorBytes = 0;
constexpr bool kShrinkHistoryDuringDownload = false;
constexpr std::uint32_t kAllocCaps =
    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

#endif

}  // namespace board
}  // namespace stb_buddy
