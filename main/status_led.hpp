#pragma once

#include <cstdint>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"
#include "sdkconfig.h"
#include "wifi_service.hpp"

namespace stb_buddy {

// SK6812 status LED and setup button for the Atom Lite board. Mirrors the
// AtomS3R DisplayService role: the two-second button hold enters Wi-Fi
// setup without deleting the saved credentials.
class StatusLedService final {
public:
    StatusLedService() = default;
    StatusLedService(const StatusLedService&) = delete;
    StatusLedService& operator=(const StatusLedService&) = delete;

    esp_err_t start(WifiService* wifi);

private:
    static void task_entry(void* context);
    void task_loop();
    void render(std::uint64_t now_ms, std::uint32_t held_ms);
    void show(std::uint8_t red, std::uint8_t green, std::uint8_t blue);
    void off();

    WifiService* wifi_{nullptr};
    led_strip_handle_t strip_{nullptr};
};

}  // namespace stb_buddy
