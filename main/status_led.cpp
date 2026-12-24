#include "status_led.hpp"

#include <algorithm>
#include <cstdint>

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

namespace stb_buddy {

namespace {

constexpr auto kTag = "status-led";
constexpr gpio_num_t kButtonPin =
    static_cast<gpio_num_t>(CONFIG_STB_BUDDY_BUTTON_GPIO);
constexpr gpio_num_t kLedPin = GPIO_NUM_27;
constexpr std::uint32_t kLongPressMs = 2000;
constexpr std::uint32_t kDebounceMs = 30;
constexpr std::uint32_t kFrameMs = 100;
// Dim values; the SK6812 is bright at full current.
constexpr std::uint8_t kBrightness = 40;

std::uint64_t milliseconds() {
    return static_cast<std::uint64_t>(esp_timer_get_time()) / 1000;
}

}  // namespace

esp_err_t StatusLedService::start(WifiService* wifi) {
    if (wifi == nullptr || wifi_ != nullptr) {
        return ESP_ERR_INVALID_ARG;
    }

    led_strip_config_t strip_config{};
    strip_config.strip_gpio_num = kLedPin;
    strip_config.max_leds = 1;
    strip_config.led_model = LED_MODEL_SK6812;
    led_strip_rmt_config_t rmt_config{};
    rmt_config.clk_src = RMT_CLK_SRC_DEFAULT;
    rmt_config.resolution_hz = 10'000'000;
    ESP_RETURN_ON_ERROR(
        led_strip_new_rmt_device(&strip_config, &rmt_config, &strip_), kTag,
        "create status LED strip");

    gpio_config_t button{};
    button.pin_bit_mask = 1ULL << kButtonPin;
    button.mode = GPIO_MODE_INPUT;
    // GPIO39 is input-only on ESP32 and has no internal pull resistor; the
    // Atom Lite board provides the button circuit.
    button.pull_up_en = GPIO_PULLUP_DISABLE;
    button.pull_down_en = GPIO_PULLDOWN_DISABLE;
    button.intr_type = GPIO_INTR_DISABLE;
    ESP_RETURN_ON_ERROR(gpio_config(&button), kTag, "configure button");

    wifi_ = wifi;
    if (xTaskCreate(task_entry, "buddy_status_led", 3072, this, 5,
                    nullptr) != pdPASS) {
        wifi_ = nullptr;
        led_strip_del(strip_);
        strip_ = nullptr;
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(kTag, "SK6812 status LED and GPIO%u setup button ready",
             static_cast<unsigned>(kButtonPin));
    return ESP_OK;
}

void StatusLedService::task_entry(void* context) {
    static_cast<StatusLedService*>(context)->task_loop();
}

void StatusLedService::task_loop() {
    bool raw_pressed = false;
    bool stable_pressed = false;
    bool action_sent = false;
    auto raw_changed_ms = milliseconds();
    std::uint64_t pressed_ms = 0;

    while (true) {
        const auto now = milliseconds();
        const bool pressed = gpio_get_level(kButtonPin) == 0;
        if (pressed != raw_pressed) {
            raw_pressed = pressed;
            raw_changed_ms = now;
        }
        if (pressed != stable_pressed && now - raw_changed_ms >= kDebounceMs) {
            stable_pressed = pressed;
            if (stable_pressed) {
                pressed_ms = now;
                action_sent = false;
            } else {
                pressed_ms = 0;
                action_sent = false;
            }
        }

        std::uint32_t held_ms = 0;
        if (stable_pressed) {
            held_ms = static_cast<std::uint32_t>(
                std::min<std::uint64_t>(now - pressed_ms, kLongPressMs));
            if (!action_sent && held_ms >= kLongPressMs) {
                action_sent = true;
                const auto result = wifi_->enter_setup_mode();
                if (result != ESP_OK) {
                    ESP_LOGE(kTag, "enter Wi-Fi setup failed: %s",
                             esp_err_to_name(result));
                }
            }
        }
        render(now, held_ms);
        vTaskDelay(pdMS_TO_TICKS(kFrameMs));
    }
}

void StatusLedService::show(const std::uint8_t red, const std::uint8_t green,
                            const std::uint8_t blue) {
    led_strip_set_pixel(strip_, 0, red, green, blue);
    led_strip_refresh(strip_);
}

void StatusLedService::off() { led_strip_clear(strip_); }

void StatusLedService::render(const std::uint64_t now_ms,
                              const std::uint32_t held_ms) {
    if (held_ms > 0) {
        // Rapid white blinking while the button is held.
        if ((now_ms / 100) % 2 == 0) {
            show(kBrightness, kBrightness, kBrightness);
        } else {
            off();
        }
        return;
    }
    const auto wifi = wifi_->snapshot();
    const bool blink_on = (now_ms / 400) % 2 == 0;
    if (wifi.setup_mode) {
        // Blinking cyan: the setup access point is active.
        if (blink_on) {
            show(0, kBrightness, kBrightness);
        } else {
            off();
        }
    } else if (wifi.connected) {
        // Solid green: online with an IPv4 address.
        show(0, kBrightness, 0);
    } else if (blink_on) {
        // Blinking yellow: connecting.
        show(kBrightness, kBrightness / 2, 0);
    } else {
        off();
    }
}

}  // namespace stb_buddy
