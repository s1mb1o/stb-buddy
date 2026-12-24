#include "uart_console.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "sdkconfig.h"

namespace stb_buddy {

namespace {

constexpr auto kTag = "uart";
constexpr uart_port_t kPort = UART_NUM_1;
constexpr gpio_num_t kTxPin =
    static_cast<gpio_num_t>(CONFIG_STB_BUDDY_UART_TX_GPIO);
constexpr gpio_num_t kRxPin =
    static_cast<gpio_num_t>(CONFIG_STB_BUDDY_UART_RX_GPIO);
constexpr std::size_t kDriverBufferBytes = 8192;
constexpr auto kNvsNamespace = "stb_uart";
constexpr auto kNvsKey = "format";
// Layout: baud (4 bytes, little-endian), data bits, parity, stop bits x2, 0.
constexpr std::size_t kSavedFormatBytes = 8;

class Lock final {
public:
    explicit Lock(const SemaphoreHandle_t mutex) : mutex_(mutex) {
        xSemaphoreTake(mutex_, portMAX_DELAY);
    }
    ~Lock() { xSemaphoreGive(mutex_); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

private:
    SemaphoreHandle_t mutex_;
};

bool valid_configuration(const UartRuntimeConfig& config) {
    return config.baud >= 1200 && config.baud <= 3'000'000 &&
           config.data_bits >= 5 && config.data_bits <= 8 &&
           (config.stop_bits_x2 == 2 || config.stop_bits_x2 == 3 ||
            config.stop_bits_x2 == 4);
}

uart_word_length_t word_length(const std::uint8_t bits) {
    return static_cast<uart_word_length_t>(bits - 5);
}

uart_parity_t parity_value(const UartParity parity) {
    switch (parity) {
        case UartParity::even:
            return UART_PARITY_EVEN;
        case UartParity::odd:
            return UART_PARITY_ODD;
        case UartParity::none:
        default:
            return UART_PARITY_DISABLE;
    }
}

uart_stop_bits_t stop_bits_value(const std::uint8_t value) {
    switch (value) {
        case 3:
            return UART_STOP_BITS_1_5;
        case 4:
            return UART_STOP_BITS_2;
        case 2:
        default:
            return UART_STOP_BITS_1;
    }
}

uart_config_t to_driver_config(const UartRuntimeConfig& config) {
    uart_config_t result{};
    result.baud_rate = static_cast<int>(config.baud);
    result.data_bits = word_length(config.data_bits);
    result.parity = parity_value(config.parity);
    result.stop_bits = stop_bits_value(config.stop_bits_x2);
    result.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    result.rx_flow_ctrl_thresh = 0;
    result.source_clk = UART_SCLK_DEFAULT;
    return result;
}

bool same_configuration(const UartRuntimeConfig& left,
                        const UartRuntimeConfig& right) {
    return left.baud == right.baud && left.data_bits == right.data_bits &&
           left.parity == right.parity &&
           left.stop_bits_x2 == right.stop_bits_x2;
}

// Returns true only when NVS holds a complete and valid saved format.
bool load_saved_configuration(UartRuntimeConfig* output) {
    nvs_handle_t handle = 0;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    std::array<std::uint8_t, kSavedFormatBytes> saved{};
    auto length = saved.size();
    const auto result = nvs_get_blob(handle, kNvsKey, saved.data(), &length);
    nvs_close(handle);
    if (result != ESP_OK || length != saved.size() ||
        saved[5] > static_cast<std::uint8_t>(UartParity::odd)) {
        if (result != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(kTag, "ignoring unreadable saved UART format");
        }
        return false;
    }
    const UartRuntimeConfig config{
        .baud = static_cast<std::uint32_t>(saved[0]) |
                static_cast<std::uint32_t>(saved[1]) << 8 |
                static_cast<std::uint32_t>(saved[2]) << 16 |
                static_cast<std::uint32_t>(saved[3]) << 24,
        .data_bits = saved[4],
        .parity = static_cast<UartParity>(saved[5]),
        .stop_bits_x2 = saved[6],
    };
    if (!valid_configuration(config)) {
        ESP_LOGW(kTag, "ignoring invalid saved UART format");
        return false;
    }
    *output = config;
    return true;
}

esp_err_t save_configuration(const UartRuntimeConfig& config) {
    const std::array<std::uint8_t, kSavedFormatBytes> saved{
        static_cast<std::uint8_t>(config.baud),
        static_cast<std::uint8_t>(config.baud >> 8),
        static_cast<std::uint8_t>(config.baud >> 16),
        static_cast<std::uint8_t>(config.baud >> 24),
        config.data_bits,
        static_cast<std::uint8_t>(config.parity),
        config.stop_bits_x2,
        0,
    };
    nvs_handle_t handle = 0;
    auto result = nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
    if (result != ESP_OK) {
        return result;
    }
    result = nvs_set_blob(handle, kNvsKey, saved.data(), saved.size());
    if (result == ESP_OK) {
        result = nvs_commit(handle);
    }
    nvs_close(handle);
    return result;
}

}  // namespace

const char* uart_parity_name(const UartParity parity) {
    switch (parity) {
        case UartParity::even:
            return "even";
        case UartParity::odd:
            return "odd";
        case UartParity::none:
        default:
            return "none";
    }
}

esp_err_t UartConsole::init(RingLog* history) {
    if (history == nullptr || initialized_) {
        return ESP_ERR_INVALID_ARG;
    }

    transaction_mutex_ = xSemaphoreCreateRecursiveMutex();
    note_mutex_ = xSemaphoreCreateMutex();
    if (transaction_mutex_ == nullptr || note_mutex_ == nullptr) {
        if (transaction_mutex_ != nullptr) {
            vSemaphoreDelete(transaction_mutex_);
            transaction_mutex_ = nullptr;
        }
        if (note_mutex_ != nullptr) {
            vSemaphoreDelete(note_mutex_);
            note_mutex_ = nullptr;
        }
        return ESP_ERR_NO_MEM;
    }

    configuration_ = UartRuntimeConfig{
        .baud = CONFIG_STB_BUDDY_UART_BAUD,
        .data_bits = 8,
        .parity = UartParity::none,
        .stop_bits_x2 = 2,
    };
    const bool saved = load_saved_configuration(&configuration_);
    const auto config = to_driver_config(configuration_);

    ESP_RETURN_ON_ERROR(uart_driver_install(
                            kPort, kDriverBufferBytes, kDriverBufferBytes, 0,
                            nullptr, 0),
                        kTag, "install UART driver");
    ESP_RETURN_ON_ERROR(uart_param_config(kPort, &config), kTag,
                        "configure UART");
    ESP_RETURN_ON_ERROR(
        uart_set_pin(kPort, kTxPin, kRxPin, UART_PIN_NO_CHANGE,
                     UART_PIN_NO_CHANGE),
        kTag, "set UART pins");

    history_ = history;
    initialized_ = true;
    const auto created = xTaskCreate(reader_entry, "stb_uart_rx", 4096, this,
                                     12, nullptr);
    if (created != pdPASS) {
        initialized_ = false;
        history_ = nullptr;
        uart_driver_delete(kPort);
        vSemaphoreDelete(transaction_mutex_);
        transaction_mutex_ = nullptr;
        vSemaphoreDelete(note_mutex_);
        note_mutex_ = nullptr;
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(kTag,
             "UART1 ready: RX=GPIO%u TX=GPIO%u baud=%lu data_bits=%u "
             "parity=%s stop_bits=%g (%s)",
             static_cast<unsigned>(kRxPin), static_cast<unsigned>(kTxPin),
             static_cast<unsigned long>(configuration_.baud),
             configuration_.data_bits, uart_parity_name(configuration_.parity),
             static_cast<double>(configuration_.stop_bits_x2) / 2.0,
             saved ? "saved" : "compiled default");
    return ESP_OK;
}

esp_err_t UartConsole::write(const std::uint8_t* data,
                             const std::size_t length,
                             std::size_t* written) {
    if (!initialized_ || data == nullptr || written == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTakeRecursive(transaction_mutex_, portMAX_DELAY);
    const auto result = uart_write_bytes(kPort, data, length);
    xSemaphoreGiveRecursive(transaction_mutex_);
    if (result < 0) {
        return ESP_FAIL;
    }
    *written = static_cast<std::size_t>(result);
    return ESP_OK;
}

esp_err_t UartConsole::configure(const UartRuntimeConfig& config) {
    if (!initialized_ || !valid_configuration(config)) {
        return ESP_ERR_INVALID_ARG;
    }

    begin_transaction();
    const auto driver_config = to_driver_config(config);
    auto result = uart_wait_tx_done(kPort, pdMS_TO_TICKS(1000));
    if (result == ESP_OK) {
        result = uart_param_config(kPort, &driver_config);
    }
    if (result == ESP_OK && !same_configuration(config, configuration_)) {
        result = save_configuration(config);
        if (result != ESP_OK) {
            // Keep the live and saved formats equal.
            ESP_LOGE(kTag, "save UART format failed: %s",
                     esp_err_to_name(result));
            const auto previous = to_driver_config(configuration_);
            uart_param_config(kPort, &previous);
        }
    }
    if (result == ESP_OK) {
        configuration_ = config;
        ESP_LOGI(kTag, "UART1 reconfigured: %lu %u%s%g",
                 static_cast<unsigned long>(config.baud), config.data_bits,
                 uart_parity_name(config.parity),
                 static_cast<double>(config.stop_bits_x2) / 2.0);
    }
    end_transaction();
    return result;
}

UartRuntimeConfig UartConsole::configuration() {
    begin_transaction();
    const auto result = configuration_;
    end_transaction();
    return result;
}

void UartConsole::record_note(const char* source, const std::uint8_t* data,
                              const std::size_t length,
                              const bool appended_enter) {
    if (note_mutex_ == nullptr || source == nullptr || data == nullptr ||
        (length == 0 && !appended_enter)) {
        return;
    }

    UartNote note{};
    std::snprintf(note.source.data(), note.source.size(), "%s", source);
    std::size_t output = 0;
    bool truncated = false;
    auto append = [&](const char* text, const std::size_t count) {
        if (output + count >= note.message.size()) {
            truncated = true;
            return false;
        }
        std::memcpy(note.message.data() + output, text, count);
        output += count;
        return true;
    };

    if (length == 0 && appended_enter) {
        constexpr char kEnter[] = "<Enter>";
        append(kEnter, sizeof(kEnter) - 1);
    } else {
        constexpr char kHex[] = "0123456789ABCDEF";
        for (std::size_t index = 0; index < length; ++index) {
            const auto byte = data[index];
            char representation[4]{};
            std::size_t representation_length = 1;
            if (byte < 0x20) {
                representation[0] = '^';
                representation[1] = static_cast<char>(byte + 0x40);
                representation_length = 2;
            } else if (byte == 0x7f) {
                representation[0] = '^';
                representation[1] = '?';
                representation_length = 2;
            } else if (byte >= 0x80) {
                representation[0] = '\\';
                representation[1] = 'x';
                representation[2] = kHex[(byte >> 4) & 0x0f];
                representation[3] = kHex[byte & 0x0f];
                representation_length = 4;
            } else {
                representation[0] = static_cast<char>(byte);
            }
            if (!append(representation, representation_length)) {
                break;
            }
        }
    }
    if (truncated) {
        constexpr char kEllipsis[] = "...";
        const auto maximum_prefix = note.message.size() - sizeof(kEllipsis);
        output = std::min(output, maximum_prefix);
        std::memcpy(note.message.data() + output, kEllipsis,
                    sizeof(kEllipsis) - 1);
        output += sizeof(kEllipsis) - 1;
    }
    note.message[output] = '\0';
    note.uptime_ms = esp_timer_get_time() / 1000;

    Lock lock(note_mutex_);
    note.sequence = next_note_sequence_++;
    const auto note_index = static_cast<std::size_t>(
        (note.sequence - 1) % notes_.size());
    notes_[note_index] = note;
    note_count_ = std::min(note_count_ + 1, notes_.size());
}

bool UartConsole::notes_since(const std::uint64_t since,
                              UartNoteBatch* output) {
    if (note_mutex_ == nullptr || output == nullptr) {
        return false;
    }
    Lock lock(note_mutex_);
    *output = UartNoteBatch{};
    const auto latest = next_note_sequence_ - 1;
    output->next = latest;
    if (note_count_ == 0) {
        return true;
    }
    const auto oldest = next_note_sequence_ - note_count_;
    output->oldest = oldest;
    if (since >= latest) {
        return true;
    }
    const auto first = std::max(oldest, since + 1);
    for (auto sequence = first; sequence <= latest; ++sequence) {
        const auto note_index = static_cast<std::size_t>(
            (sequence - 1) % notes_.size());
        output->events[output->count++] = notes_[note_index];
    }
    return true;
}

std::size_t UartConsole::clear_notes() {
    if (note_mutex_ == nullptr) {
        return 0;
    }
    Lock lock(note_mutex_);
    const auto cleared = note_count_;
    note_count_ = 0;
    for (auto& note : notes_) {
        note = UartNote{};
    }
    return cleared;
}

void UartConsole::begin_transaction() {
    xSemaphoreTakeRecursive(transaction_mutex_, portMAX_DELAY);
}

void UartConsole::end_transaction() {
    xSemaphoreGiveRecursive(transaction_mutex_);
}

void UartConsole::reader_entry(void* context) {
    static_cast<UartConsole*>(context)->reader_loop();
}

void UartConsole::reader_loop() {
    std::array<std::uint8_t, 1024> buffer{};
    while (true) {
        const auto count = uart_read_bytes(kPort, buffer.data(), buffer.size(),
                                           pdMS_TO_TICKS(100));
        if (count > 0) {
            history_->append(buffer.data(), static_cast<std::size_t>(count));
        }
    }
}

}  // namespace stb_buddy
