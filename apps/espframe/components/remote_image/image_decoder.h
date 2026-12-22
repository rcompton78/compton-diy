#pragma once
#include <vector>
#include "esphome/core/color.h"
#include "jpeg_hw_decoder.h"

namespace esphome {
namespace remote_image {

enum DecodeError : int {
  DECODE_ERROR_INVALID_TYPE = -1,
  DECODE_ERROR_UNSUPPORTED_FORMAT = -2,
  DECODE_ERROR_OUT_OF_MEMORY = -3,
};

class OnlineImage;

/**
 * @brief Class to abstract decoding different image formats.
 */
class ImageDecoder {
 public:
  /**
   * @brief Construct a new Image Decoder object
   *
   * @param image The image to decode the stream into.
   */
  ImageDecoder(OnlineImage *image) : image_(image) {}
  virtual ~ImageDecoder() = default;

  /**
   * @brief Initialize the decoder.
   *
   * @param download_size The total number of bytes that need to be downloaded for the image.
   * @return int          Returns 0 on success, a {@see DecodeError} value in case of an error.
   */
  virtual int prepare(size_t download_size) {
    this->download_size_ = download_size;
    return 0;
  }

  /**
   * @brief Decode a part of the image. It will try reading from the buffer.
   * There is no guarantee that the whole available buffer will be read/decoded;
   * the method will return the amount of bytes actually decoded, so that the
   * unread content can be moved to the beginning.
   *
   * @param buffer The buffer to read from.
   * @param size   The maximum amount of bytes that can be read from the buffer.
   * @return int   The amount of bytes read. It can be 0 if the buffer does not have enough content to meaningfully
   *               decode anything, or negative in case of a decoding error.
   */
  virtual int decode(uint8_t *buffer, size_t size) = 0;

  /**
   * @brief Request the image to be resized once the actual dimensions are known.
   * Called by the callback functions, to be able to access the parent Image class.
   *
   * @param width The image's width.
   * @param height The image's height.
   * @return true if the image was resized, false otherwise.
   */
  bool set_size(int width, int height);

  /**
   * @brief Fill a rectangle on the display_buffer using the defined color.
   * Will check the given coordinates for out-of-bounds, and clip the rectangle accordingly.
   * In case of binary displays, the color will be converted to binary as well.
   * Called by the callback functions, to be able to access the parent Image class.
   *
   * @param x The left-most coordinate of the rectangle.
   * @param y The top-most coordinate of the rectangle.
   * @param w The width of the rectangle.
   * @param h The height of the rectangle.
   * @param color The fill color
   */
  void draw(int x, int y, int w, int h, const Color &color);

  /**
   * @brief Write a block of pre-formatted RGB565 pixel data directly into the image buffer.
   * Uses memcpy for 1:1 scale (no per-pixel conversion overhead).
   * Falls back to per-pixel copy when scaling is required.
   *
   * @param x Block x position in source image coordinates.
   * @param y Block y position in source image coordinates.
   * @param w Block width in pixels.
   * @param h Block height in pixels.
   * @param data Pointer to packed RGB565 pixel data (2 bytes per pixel, row-major).
   */
  void draw_rgb565_block(int x, int y, int w, int h, const uint8_t *data);

  /**
   * @brief Convert RGB888 source pixels to RGB565 and write only the sampled
   * destination pixels. Combines color conversion with nearest-neighbor
   * downscaling in a single pass, avoiding work on source pixels that would
   * be discarded.
   *
   * @param src_y Source scanline index.
   * @param src_w Source scanline width in pixels.
   * @param rgb888 Pointer to RGB888 pixel data (3 bytes per pixel).
   * @param big_endian Whether to store RGB565 in big-endian byte order.
   */
  void draw_rgb888_scaled(int src_y, int src_w, const uint8_t *rgb888, bool big_endian);

#ifdef REMOTE_IMAGE_HW_JPEG
  /**
   * @brief Destination rows [begin, end) that the scaled source image covers,
   * clipped to the image buffer. Rows outside stay as set_size() left them.
   */
  void scaled_dst_rows(int *begin, int *end) const;

  /**
   * @brief Convert a full-size YUV444 frame from the hardware JPEG decoder
   * (Cr, Cb, Y per pixel) to RGB565 for destination rows [dst_y_begin,
   * dst_y_end), sampling only the source pixels those rows use. Uses the
   * fit/fill scale and offsets from set_size() and src_x_lut_, so it can be
   * called in chunks of rows. At half size or less it averages each 2x2
   * source block, as libjpeg's reduced-scale decode would.
   *
   * @param yuv The decoder's output buffer.
   * @param stride Source row stride in pixels (the MCU-padded width).
   * @param src_w Source image width in pixels (unpadded).
   * @param src_h Source image height in pixels (unpadded).
   */
  void draw_yuv444_rows(const uint8_t *yuv, int stride, int src_w, int src_h, int dst_y_begin, int dst_y_end,
                        bool big_endian);
#endif

  bool is_finished() const { return this->decoded_bytes_ == this->download_size_; }

  /**
   * @brief A counter that goes up whenever the decoder does work without
   * consuming buffered bytes, e.g. a chunked decoder producing rows while
   * decode() returns 0. OnlineImage counts a change as progress, so a long
   * decode of a fully downloaded file doesn't trip the stall timeout.
   */
  uint32_t progress() const { return this->progress_; }

  /**
   * @brief Fill skipped destination rows that occur when y_scale_ > 1.0
   * (upscaling). Copies the row at src_row_y to all rows in [gap_start, gap_end).
   */
  void fill_row_gap(int gap_start, int gap_end, int src_row_y);

 protected:
  OnlineImage *image_;
  // Initializing to 1, to ensure it is distinguishable from initial "decoded_bytes_".
  // Will be overwritten anyway once the download size is known.
  size_t download_size_ = 1;
  size_t decoded_bytes_ = 0;
  uint32_t progress_ = 0;
  double x_scale_ = 1.0;
  double y_scale_ = 1.0;
  int x_offset_ = 0;
  int y_offset_ = 0;
  int scaled_width_ = 0;
  int scaled_height_ = 0;
  std::vector<int> src_x_lut_;
};

class DownloadBuffer {
 public:
  DownloadBuffer(size_t size);

  virtual ~DownloadBuffer() { this->allocator_.deallocate(this->buffer_, this->size_); }

  uint8_t *data(size_t offset = 0);

  uint8_t *append();

  size_t unread() const { return this->unread_; }
  size_t size() const { return this->size_; }
  size_t free_capacity();

  size_t read(size_t len);
  size_t write(size_t len);

  void reset() {
    this->start_ = 0;
    this->unread_ = 0;
  }

  size_t resize(size_t size);
  void shrink(size_t max_size);

 protected:
  void compact_();

  RAMAllocator<uint8_t> allocator_{};
  uint8_t *buffer_;
  size_t size_;
  /** Offset of the first unread byte inside buffer_. */
  size_t start_{0};
  /** Total number of downloaded bytes not yet read. */
  size_t unread_;
};

inline void rgb888_row_to_rgb565(const uint8_t *rgb888, uint8_t *out, int width, bool big_endian) {
  for (int x = 0; x < width; x++) {
    uint8_t r = rgb888[x * 3 + 0];
    uint8_t g = rgb888[x * 3 + 1];
    uint8_t b = rgb888[x * 3 + 2];
    uint16_t rgb565 = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
    if (big_endian) {
      out[0] = rgb565 >> 8;
      out[1] = rgb565 & 0xFF;
    } else {
      out[0] = rgb565 & 0xFF;
      out[1] = rgb565 >> 8;
    }
    out += 2;
  }
}

}  // namespace remote_image
}  // namespace esphome
