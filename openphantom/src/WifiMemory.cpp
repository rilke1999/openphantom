// SPDX-License-Identifier: MIT
// Fewer WiFi buffers than the Arduino library asks for. Its limits of 32 packets each
// way allow peaks of about 100 KB, more than we have; our page is 8 KB. The linker
// (platformio.ini: --wrap) sends the library's call through here.
#include <esp_wifi.h>

extern "C" esp_err_t __real_esp_wifi_init(const wifi_init_config_t*);
extern "C" esp_err_t __wrap_esp_wifi_init(const wifi_init_config_t* c) {
    wifi_init_config_t k = *c;
    k.dynamic_rx_buf_num = 12;       // upper limits, taken from the heap when needed
    k.dynamic_tx_buf_num = 12;
    k.rx_ba_win = 4;                 // packets confirmed together
    k.csi_enable = 0;
    return __real_esp_wifi_init(&k);
}
