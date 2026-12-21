#include "esphome/core/defines.h"

#ifdef USE_ESP32_VARIANT_ESP32P4

#include "esp_attr.h"
#include "esp_rom_sys.h"
#include "esp_rom_uart.h"
#include "esp32p4/rom/cache.h"
#include "hal/cpu_utility_ll.h"
#include "hal/wdt_hal.h"
#include "riscv/rv_utils.h"
#include "esp_private/rtc_clk.h"
#include "soc/cache_reg.h"
#include "soc/rtc.h"

// Every software restart on the P4 becomes a full system reset (COM-880).
//
// ESP-IDF 5.5.4's esp_restart() only resets the CPUs and some peripherals. If
// the SDIO link to the ESP32-C6 Wi-Fi chip is mid-transfer into PSRAM, its DMA
// comes back stuck: Wi-Fi never starts, esp_hosted restarts the frame, and it
// loops with a black screen until it's power-cycled. A system reset clears it.
// See https://github.com/espressif/esp-hosted-mcu/issues/240.
//
// esp_restart() and the panic handler both end in esp_restart_noos();
// __init__.py passes the linker --wrap flag that routes it here. Everything it
// calls is in ROM, inline or in internal RAM, since a panic can arrive with the
// caches off.
extern "C" void IRAM_ATTR __attribute__((noreturn)) __wrap_esp_restart_noos(void) {
  rv_utils_intr_global_disable();

  // As in ESP-IDF's version: if the reset below doesn't take, the RTC watchdog
  // resets the chip a second later.
  wdt_hal_context_t rwdt;
  wdt_hal_init(&rwdt, WDT_RWDT, 0, false);
  const uint32_t one_second = rtc_clk_slow_freq_get_hz();
  wdt_hal_write_protect_disable(&rwdt);
  wdt_hal_config_stage(&rwdt, WDT_STAGE0, one_second, WDT_STAGE_ACTION_RESET_SYSTEM);
  wdt_hal_config_stage(&rwdt, WDT_STAGE1, one_second, WDT_STAGE_ACTION_RESET_RTC);
  wdt_hal_set_flashboot_en(&rwdt, true);
  wdt_hal_write_protect_enable(&rwdt);

  // ESPHome's crash report sits in .noinit RAM, behind the L1 cache; write it
  // back or the next boot can't log it. The cache sync engine is shared, so stop
  // the other core and let any running sync finish first.
  const uint32_t other_core = rv_utils_get_core_id() == 0 ? 1 : 0;
  cpu_utility_ll_stall_cpu(other_core);
  while (REG_READ(CACHE_SYNC_CTRL_REG) &
         (CACHE_INVALIDATE_ENA | CACHE_CLEAN_ENA | CACHE_WRITEBACK_ENA | CACHE_WRITEBACK_INVALIDATE_ENA)) {
  }
  Cache_WriteBack_All(CACHE_MAP_L1_DCACHE);
  esp_rom_output_tx_wait_idle(0);

  // The stall (the panic handler also sets one) lives in the low-power domain,
  // which this reset leaves alone, and a stalled core 0 can't boot.
  cpu_utility_ll_unstall_cpu(other_core);
  esp_rom_software_reset_system();
  while (true) {
  }
}

#endif  // USE_ESP32_VARIANT_ESP32P4
