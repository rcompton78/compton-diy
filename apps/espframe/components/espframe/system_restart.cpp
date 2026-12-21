#include "esphome/core/defines.h"

#ifdef USE_ESP32_VARIANT_ESP32P4

#include "esp_attr.h"
#include "esp_rom_uart.h"
#include "esp_rom_sys.h"
#include "riscv/rv_utils.h"

// Every software restart on the P4 becomes a full system reset (COM-880).
//
// ESP-IDF 5.5.4's esp_restart() only resets the CPUs and some peripherals. If
// the SDIO link to the ESP32-C6 Wi-Fi chip is mid-transfer into PSRAM, its DMA
// comes back stuck: Wi-Fi never starts, esp_hosted restarts the frame, and it
// loops with a black screen until it's power-cycled. A system reset clears it.
// See https://github.com/espressif/esp-hosted-mcu/issues/240.
//
// esp_restart() and the panic handler both end in esp_restart_noos();
// __init__.py passes the linker --wrap flag that routes it here. It must stay in
// internal RAM, since a panic can arrive with the caches off.
extern "C" void IRAM_ATTR __attribute__((noreturn)) __wrap_esp_restart_noos(void) {
  rv_utils_intr_global_disable();
  esp_rom_output_tx_wait_idle(0);
  esp_rom_software_reset_system();
  while (true) {
  }
}

#endif  // USE_ESP32_VARIANT_ESP32P4
