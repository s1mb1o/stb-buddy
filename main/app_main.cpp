#include "file_download.hpp"
#include "http_service.hpp"
#include "ir_blaster.hpp"
#include "mcp_service.hpp"
#include "remote_store.hpp"
#include "ring_log.hpp"
#include "uart_console.hpp"
#include "wifi_service.hpp"

#if CONFIG_STB_BUDDY_BOARD_ATOM_LITE
#include "mdns.h"
#include "status_led.hpp"
#else
#include "display_service.hpp"
#endif

#include <cstdlib>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#if CONFIG_STB_BUDDY_BOARD_ATOMS3R
#include "esp_psram.h"
#endif
#include "nvs_flash.h"
#include "sdkconfig.h"

namespace {

constexpr auto kTag = "stb-buddy";

stb_buddy::RingLog history;
#if CONFIG_STB_BUDDY_BOARD_ATOM_LITE
stb_buddy::StatusLedService status;
#else
stb_buddy::DisplayService display;
#endif
stb_buddy::FileDownloadService downloads;
stb_buddy::UartConsole uart;
stb_buddy::IrBlaster ir;
stb_buddy::WifiService wifi;
stb_buddy::RemoteStore remotes;
stb_buddy::McpService mcp;
stb_buddy::HttpService http;

esp_err_t initialize_nvs() {
    auto result = nvs_flash_init();
    if (result == ESP_ERR_NVS_NO_FREE_PAGES ||
        result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), kTag, "erase incompatible NVS");
        result = nvs_flash_init();
    }
    return result;
}

esp_err_t confirm_running_image() {
    const auto* running = esp_ota_get_running_partition();
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    const auto result = esp_ota_get_state_partition(running, &state);
    if (result == ESP_ERR_NOT_SUPPORTED || result == ESP_ERR_NOT_FOUND) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(result, kTag, "read running OTA image state");
    if (state == ESP_OTA_IMG_PENDING_VERIFY) {
        ESP_LOGI(kTag, "all services started; confirming OTA image");
        return esp_ota_mark_app_valid_cancel_rollback();
    }
    return ESP_OK;
}

#if CONFIG_STB_BUDDY_BOARD_ATOM_LITE
// Headless board: advertise buddy.local so clients can find the device
// without a display. Failure is logged but not fatal.
void start_mdns() {
    if (mdns_init() != ESP_OK) {
        ESP_LOGW(kTag, "mDNS initialization failed");
        return;
    }
    if (mdns_hostname_set("buddy") != ESP_OK) {
        ESP_LOGW(kTag, "mDNS hostname failed");
        return;
    }
    if (mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0) !=
        ESP_OK) {
        ESP_LOGW(kTag, "mDNS service registration failed");
        return;
    }
    ESP_LOGI(kTag, "mDNS ready: buddy.local");
}
#endif

}  // namespace

extern "C" void app_main() {
    ESP_LOGI(kTag, "starting standalone Atom UART/MCP/IR appliance");
    ESP_ERROR_CHECK(initialize_nvs());

#if CONFIG_STB_BUDDY_BOARD_ATOMS3R
    if (!esp_psram_is_initialized()) {
        ESP_LOGE(kTag, "PSRAM is not initialized");
        std::abort();
    }
    ESP_LOGI(kTag, "PSRAM size: %u bytes",
             static_cast<unsigned>(esp_psram_get_size()));
#endif

    ESP_ERROR_CHECK(history.init(CONFIG_STB_BUDDY_LOG_BYTES));
    ESP_ERROR_CHECK(remotes.init());
    ESP_ERROR_CHECK(uart.init(&history));
    ESP_ERROR_CHECK(ir.init());
    ESP_ERROR_CHECK(wifi.start());
    ESP_ERROR_CHECK(downloads.init(&history, &uart, &wifi));
#if CONFIG_STB_BUDDY_BOARD_ATOM_LITE
    // The status LED is a convenience surface; its failure does not stop
    // the UART, MCP or HTTP functions.
    const auto status_result = status.start(&wifi);
    if (status_result != ESP_OK) {
        ESP_LOGE(kTag, "status LED start failed: %s",
                 esp_err_to_name(status_result));
    }
#else
    ESP_ERROR_CHECK(display.start(&wifi));
#endif
    ESP_ERROR_CHECK(
        mcp.init(&history, &uart, &ir, &wifi, &remotes, &downloads));
    ESP_ERROR_CHECK(http.start(&history, &uart, &ir, &wifi, &remotes, &mcp,
                               &downloads));
#if CONFIG_STB_BUDDY_BOARD_ATOM_LITE
    start_mdns();
#endif
    ESP_ERROR_CHECK(confirm_running_image());

    const auto network = wifi.snapshot();
    ESP_LOGI(kTag, "ready; Wi-Fi %s on %s; HTTP port 80",
             network.ssid.data(),
             network.ip[0] == '\0' ? "waiting for an IP address"
                                    : network.ip.data());
}
