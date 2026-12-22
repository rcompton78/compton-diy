#pragma once

// ESP32-P4 hardware JPEG decoder access for remote_image (COM-900).
//
// Only chips with a JPEG decoder (SOC_JPEG_DECODE_SUPPORTED, i.e. the P4)
// define REMOTE_IMAGE_HW_JPEG; on the ESP32-S3 boards none of this compiles
// and JpegDecoder stays libjpeg-only.
//
// One engine and one output buffer are shared by every remote_image. The
// buffer is ~9.5 MB of PSRAM, allocated on first use and kept: allocating it
// per photo failed now and then with ~20 MB free, from fragmentation. It only
// ever grows (allocating the larger one before freeing the old). A decoder
// holds the buffer from its hardware decode until its last row is converted;
// another remote_image that wants it meanwhile waits.

#include "esphome/core/defines.h"
#ifdef USE_REMOTE_IMAGE_JPEG_SUPPORT
#ifdef USE_ESP32
#include "soc/soc_caps.h"
#if SOC_JPEG_DECODE_SUPPORTED
#define REMOTE_IMAGE_HW_JPEG 1
#endif
#endif
#endif

#ifdef REMOTE_IMAGE_HW_JPEG

#include <cstddef>
#include <cstdint>

#include "jpeg_hw_helpers.h"

namespace esphome {
namespace remote_image {

enum class HwJpegResult {
  OK,
  BUSY,      // another remote_image holds the output buffer; try again next loop
  FALLBACK,  // can't (or failed to) decode in hardware: use libjpeg
};

class HwJpeg {
 public:
  /// Decode `data` into the shared YUV444 buffer, claiming it for `owner`.
  /// On OK, *out points at the frame (stride = hw_jpeg_padded(width, luma_h))
  /// and the caller must release() once done reading it.
  static HwJpegResult decode(const void *owner, const uint8_t *data, size_t size, const HwJpegInfo &info,
                             const uint8_t **out);
  /// Give the buffer back. Safe to call when `owner` doesn't hold it.
  static void release(const void *owner);

 protected:
  static bool ensure_engine_();
  static bool ensure_buffer_(size_t needed);
};

}  // namespace remote_image
}  // namespace esphome

#endif  // REMOTE_IMAGE_HW_JPEG
