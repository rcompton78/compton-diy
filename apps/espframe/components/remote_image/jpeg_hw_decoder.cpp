#include "jpeg_hw_decoder.h"

#ifdef REMOTE_IMAGE_HW_JPEG

#include <cinttypes>

#include "driver/jpeg_decode.h"
#include "esp_heap_caps.h"
#include "esphome/core/log.h"

namespace esphome {
namespace remote_image {

static const char *const TAG = "remote_image.hwjpeg";

// Immich previews are 2160x1440 (either orientation), 3 bytes a pixel in
// YUV444, plus a little padding headroom. Starting at this size means the
// buffer normally never has to grow.
static constexpr size_t MIN_BUFFER_SIZE = 2176u * 1456u * 3u;
// A 3 MP decode takes ~55 ms; this only bounds a wedged engine.
static constexpr int DECODE_TIMEOUT_MS = 1000;

static jpeg_decoder_handle_t s_engine = nullptr;
static bool s_engine_failed = false;
static uint8_t *s_buffer = nullptr;
static size_t s_buffer_size = 0;
static const void *s_owner = nullptr;

bool HwJpeg::ensure_engine_() {
  if (s_engine != nullptr)
    return true;
  if (s_engine_failed)
    return false;
  jpeg_decode_engine_cfg_t cfg = {};
  cfg.intr_priority = 0;
  cfg.timeout_ms = DECODE_TIMEOUT_MS;
  esp_err_t err = jpeg_new_decoder_engine(&cfg, &s_engine);
  if (err != ESP_OK) {
    // Don't retry on every photo: an engine that can't be created now won't be later.
    ESP_LOGW(TAG, "Hardware JPEG engine unavailable (%s); using the software decoder", esp_err_to_name(err));
    s_engine = nullptr;
    s_engine_failed = true;
    return false;
  }
  ESP_LOGI(TAG, "Hardware JPEG engine ready");
  return true;
}

bool HwJpeg::ensure_buffer_(size_t needed) {
  if (s_buffer != nullptr && s_buffer_size >= needed)
    return true;
  size_t want = needed > MIN_BUFFER_SIZE ? needed : MIN_BUFFER_SIZE;
  jpeg_decode_memory_alloc_cfg_t mem_cfg = {};
  mem_cfg.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
  size_t allocated = 0;
  // Allocate the new buffer before freeing the old one, so a failed grow
  // still leaves the usual-size buffer for the next photo.
  auto *buf = static_cast<uint8_t *>(jpeg_alloc_decoder_mem(want, &mem_cfg, &allocated));
  if (buf == nullptr && s_buffer != nullptr) {
    heap_caps_free(s_buffer);
    s_buffer = nullptr;
    s_buffer_size = 0;
    buf = static_cast<uint8_t *>(jpeg_alloc_decoder_mem(want, &mem_cfg, &allocated));
  }
  if (buf == nullptr) {
    ESP_LOGW(TAG, "Could not allocate a %zu-byte hardware JPEG buffer (largest PSRAM block %zu)", want,
             heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    return false;
  }
  if (s_buffer != nullptr)
    heap_caps_free(s_buffer);
  s_buffer = buf;
  s_buffer_size = allocated;
  ESP_LOGI(TAG, "Hardware JPEG buffer: %zu bytes", allocated);
  return true;
}

HwJpegResult HwJpeg::decode(const void *owner, const uint8_t *data, size_t size, const HwJpegInfo &info,
                            const uint8_t **out) {
  if (s_owner != nullptr && s_owner != owner)
    return HwJpegResult::BUSY;
  if (!ensure_engine_())
    return HwJpegResult::FALLBACK;
  // hw_jpeg_probe() already bounds these; recheck so a caller that skipped it
  // can't wrap the 32-bit size and have the conversion read past the buffer.
  if (info.width <= 0 || info.height <= 0 || info.width > HW_JPEG_MAX_DIM || info.height > HW_JPEG_MAX_DIM)
    return HwJpegResult::FALLBACK;
  size_t expected = hw_jpeg_yuv444_size(info);
  if (expected == 0 || expected > HW_JPEG_MAX_BYTES)
    return HwJpegResult::FALLBACK;
  if (!ensure_buffer_(expected))
    return HwJpegResult::FALLBACK;

  s_owner = owner;
  jpeg_decode_cfg_t cfg = {};
  cfg.output_format = JPEG_DECODE_OUT_FORMAT_YUV444;
  // rgb_order/conv_std only apply to RGB output.
  cfg.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_RGB;
  cfg.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;
  uint32_t out_size = 0;
  // Blocks this task for the decode (~55 ms for 3 MP), yielding the CPU while
  // the DMA runs.
  esp_err_t err = jpeg_decoder_process(s_engine, &cfg, data, size, s_buffer, s_buffer_size, &out_size);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Hardware JPEG decode failed (%s); using the software decoder", esp_err_to_name(err));
    s_owner = nullptr;
    return HwJpegResult::FALLBACK;
  }
  if (out_size != expected) {
    // The stride we'd read with wouldn't match the one the engine wrote.
    ESP_LOGW(TAG, "Hardware JPEG output was %" PRIu32 " bytes, expected %zu for %dx%d; using the software decoder",
             out_size, expected, info.width, info.height);
    s_owner = nullptr;
    return HwJpegResult::FALLBACK;
  }
  *out = s_buffer;
  return HwJpegResult::OK;
}

void HwJpeg::release(const void *owner) {
  if (s_owner == owner)
    s_owner = nullptr;
}

}  // namespace remote_image
}  // namespace esphome

#endif  // REMOTE_IMAGE_HW_JPEG
