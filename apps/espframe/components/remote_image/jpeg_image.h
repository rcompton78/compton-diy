#pragma once

#include "image_decoder.h"
#include "esphome/core/defines.h"
#ifdef USE_REMOTE_IMAGE_JPEG_SUPPORT
#include <jpeglib.h>
#include <csetjmp>

namespace esphome {
namespace remote_image {

struct JpegErrorMgr {
  jpeg_error_mgr pub;
  jmp_buf setjmp_buffer;
  char message[JMSG_LENGTH_MAX];
};

class JpegDecoder : public ImageDecoder {
 public:
  JpegDecoder(OnlineImage *image) : ImageDecoder(image) {}
  ~JpegDecoder() override { cleanup_(); }

  int prepare(size_t download_size) override;
  int HOT decode(uint8_t *buffer, size_t size) override;

 private:
  enum Phase { WAITING, DECOMPRESSING, HW_CONVERTING, FINISHED };

  void cleanup_();
  int finish_(size_t size);

#ifdef REMOTE_IMAGE_HW_JPEG
  enum HwStart { HW_STARTED, HW_WAIT, HW_FALLBACK, HW_ERROR };
  /// Try the ESP32-P4's JPEG engine; on HW_FALLBACK the caller uses libjpeg.
  HwStart start_hw_(const uint8_t *buffer, size_t size);
  /// Convert and scale the next batch of rows; true once every row is done.
  bool convert_hw_rows_();

  bool hw_tried_ = false;
  const uint8_t *hw_frame_ = nullptr;
  int hw_stride_ = 0;
  int hw_src_w_ = 0;
  int hw_src_h_ = 0;
  int hw_row_ = 0;
  int hw_row_end_ = 0;
  uint32_t hw_decode_ms_ = 0;
  // Rows are converted in batches until this much time has passed, then the
  // main loop gets a turn (a full 2160x1440 photo is ~140-240 ms of work).
  static constexpr uint32_t HW_CONVERT_BUDGET_MS = 25;
#endif

  Phase phase_ = WAITING;
  jpeg_decompress_struct *cinfo_ = nullptr;
  JpegErrorMgr *jerr_ = nullptr;
  uint8_t *row_buffer_ = nullptr;
  int out_w_ = 0;
  int current_scanline_ = 0;
  int prev_dst_y_ = -1;
  int prev_gap_end_ = 0;
  bool use_rgb565_ = false;
  bool big_endian_ = false;
  bool scaling_ = false;
  uint32_t start_ms_ = 0;
  int idct_denom_ = 1;
  // Why the software decoder ran, for the timing log line.
  const char *sw_reason_ = "no JPEG hardware";
  uint32_t chunks_ = 0;
  uint32_t longest_chunk_ms_ = 0;

  // Each decode() call stops after SCANLINES_PER_CHUNK drawn rows or
  // CHUNK_TIME_LIMIT_MS, whichever comes first, and always decodes at least one
  // source row. A 2160-wide row takes ~13 ms in software, and with IDCT
  // downscaling many source rows share one drawn row, so the row cap alone let
  // one call block the main loop for ~2 s (COM-916).
  static constexpr int SCANLINES_PER_CHUNK = 100;
  static constexpr uint32_t CHUNK_TIME_LIMIT_MS = 50;
};

}  // namespace remote_image
}  // namespace esphome

#endif  // USE_REMOTE_IMAGE_JPEG_SUPPORT
