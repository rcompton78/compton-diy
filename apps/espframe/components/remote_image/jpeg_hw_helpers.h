#pragma once

// Pure helpers for the ESP32-P4 hardware JPEG path (COM-900). Nothing here
// touches ESP-IDF, so tests/espframe_helper_tests.cpp compiles it on the host.
//
// The hardware decodes baseline JPEGs only, so hw_jpeg_probe() walks the
// header and accepts just what it handles: SOF0, 8-bit, three components,
// luma sampling 1x1 (4:4:4), 2x1 (4:2:2) or 2x2 (4:2:0) and chroma 1x1.
// Everything else (progressive, greyscale, CMYK, arithmetic coding, odd
// sampling) is decoded by libjpeg as before.
//
// The decoder is asked for YUV444 and the colour conversion is done here on
// the CPU: the engine's own YUV->RGB uses the limited-range BT.601/709
// matrix, but JPEG (JFIF) is full range, so its RGB output comes out washed
// out. The YUV444 bytes come out as Cr, Cb, Y per pixel (not documented;
// checked against reference decodes).

#include <cstddef>
#include <cstdint>

namespace esphome {
namespace remote_image {

struct HwJpegInfo {
  int width = 0;
  int height = 0;
  int luma_h = 0;  // luma horizontal sampling factor (1 or 2)
  int luma_v = 0;  // luma vertical sampling factor (1 or 2)
};

enum class HwJpegProbe {
  OK,
  TRUNCATED,         // ran out of bytes before the frame header / scan
  NOT_JPEG,          // no SOI marker
  PROGRESSIVE,       // SOF2/6/10/14
  NOT_BASELINE,      // other SOFn: extended (SOF1), lossless, arithmetic
  UNSUPPORTED_LAYOUT,  // precision, component count or sampling the hardware can't do
  TOO_LARGE,           // over HW_JPEG_MAX_DIM / HW_JPEG_MAX_BYTES
  HUFFMAN_TABLES,      // scan doesn't use DC/AC table 0 for luma and 1 for both chroma
};

inline const char *hw_jpeg_probe_str(HwJpegProbe probe) {
  switch (probe) {
    case HwJpegProbe::OK:
      return "ok";
    case HwJpegProbe::TRUNCATED:
      return "truncated header";
    case HwJpegProbe::NOT_JPEG:
      return "not a JPEG";
    case HwJpegProbe::PROGRESSIVE:
      return "progressive";
    case HwJpegProbe::NOT_BASELINE:
      return "not baseline";
    case HwJpegProbe::HUFFMAN_TABLES:
      return "chroma Huffman tables the hardware can't use";
    case HwJpegProbe::UNSUPPORTED_LAYOUT:
      return "unsupported components or sampling";
    case HwJpegProbe::TOO_LARGE:
      return "too large for the hardware buffer";
  }
  return "unknown";
}

/// The decoder pads each dimension up to a whole MCU: 8 x the luma sampling
/// factor. Width 1921 at 4:4:4 is stored 1928 wide, not 1936; assuming a
/// 16-pixel stride skews the photo.
inline int hw_jpeg_padded(int size, int luma_sampling) {
  int mcu = 8 * luma_sampling;
  return ((size + mcu - 1) / mcu) * mcu;
}

// Bounds on what goes to the hardware. size_t is 32-bit on the ESP32, so an
// unchecked 65535x65535 header would wrap the output size and the conversion
// would read past the buffer. Real photos are far below these; anything
// bigger is libjpeg's job (it downscales while decoding).
static constexpr int HW_JPEG_MAX_DIM = 8192;
static constexpr uint64_t HW_JPEG_MAX_BYTES = 24ull * 1024 * 1024;

/// Walk the JPEG markers up to the first scan and decide whether the
/// hardware decoder can take this file.
inline HwJpegProbe hw_jpeg_probe(const uint8_t *data, size_t size, HwJpegInfo *info) {
  if (size < 4 || data[0] != 0xFF || data[1] != 0xD8)
    return HwJpegProbe::NOT_JPEG;
  bool have_frame = false;
  size_t pos = 2;
  while (pos + 1 < size) {
    if (data[pos] != 0xFF) {
      // Garbage between markers: libjpeg tolerates it, the hardware may not.
      return HwJpegProbe::UNSUPPORTED_LAYOUT;
    }
    uint8_t marker = data[pos + 1];
    if (marker == 0xFF) {  // fill byte
      pos++;
      continue;
    }
    pos += 2;
    // Standalone markers carry no length.
    if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7))
      continue;
    if (marker == 0xD9)  // EOI before any scan
      return HwJpegProbe::TRUNCATED;
    if (pos + 2 > size)
      return HwJpegProbe::TRUNCATED;
    size_t len = (static_cast<size_t>(data[pos]) << 8) | data[pos + 1];
    if (len < 2)
      return HwJpegProbe::UNSUPPORTED_LAYOUT;
    if (pos + len > size)
      return HwJpegProbe::TRUNCATED;
    const uint8_t *seg = data + pos + 2;
    size_t seg_len = len - 2;

    if (marker == 0xDA) {  // SOS: header done
      if (!have_frame)
        return HwJpegProbe::UNSUPPORTED_LAYOUT;
      // The engine has two DC and two AC Huffman slots and the ESP-IDF driver
      // never programs the scan's table selectors: luma always decodes with
      // table 0 and both chroma channels with table 1. A file that picks its
      // tables differently (Immich v3 previews often give Cr its own third
      // table, written as SOF1) would decode to wrong colours, not fail.
      // Also require one interleaved scan, the only kind the driver reads.
      if (seg_len < 1 + 3 * 2 || seg[0] != 3)
        return HwJpegProbe::UNSUPPORTED_LAYOUT;
      if (seg[2] != 0x00 || seg[4] != 0x11 || seg[6] != 0x11)
        return HwJpegProbe::HUFFMAN_TABLES;
      return HwJpegProbe::OK;
    }
    if (marker == 0xC0) {
      if (have_frame || seg_len < 6)
        return HwJpegProbe::UNSUPPORTED_LAYOUT;
      int precision = seg[0];
      int height = (seg[1] << 8) | seg[2];
      int width = (seg[3] << 8) | seg[4];
      int ncomp = seg[5];
      if (precision != 8 || ncomp != 3 || width <= 0 || height <= 0 || seg_len < 6u + 3u * ncomp)
        return HwJpegProbe::UNSUPPORTED_LAYOUT;
      int h[3], v[3];
      for (int c = 0; c < 3; c++) {
        h[c] = seg[6 + c * 3 + 1] >> 4;
        v[c] = seg[6 + c * 3 + 1] & 0x0F;
      }
      bool luma_ok = (h[0] == 1 && v[0] == 1) || (h[0] == 2 && v[0] == 1) || (h[0] == 2 && v[0] == 2);
      bool chroma_ok = h[1] == 1 && v[1] == 1 && h[2] == 1 && v[2] == 1;
      if (!luma_ok || !chroma_ok)
        return HwJpegProbe::UNSUPPORTED_LAYOUT;
      if (width > HW_JPEG_MAX_DIM || height > HW_JPEG_MAX_DIM)
        return HwJpegProbe::TOO_LARGE;
      uint64_t bytes = static_cast<uint64_t>(hw_jpeg_padded(width, h[0])) *
                       static_cast<uint64_t>(hw_jpeg_padded(height, v[0])) * 3u;
      if (bytes > HW_JPEG_MAX_BYTES)
        return HwJpegProbe::TOO_LARGE;
      if (info != nullptr) {
        info->width = width;
        info->height = height;
        info->luma_h = h[0];
        info->luma_v = v[0];
      }
      have_frame = true;
    } else if (marker == 0xC2 || marker == 0xC6 || marker == 0xCA || marker == 0xCE) {
      return HwJpegProbe::PROGRESSIVE;
    } else if (marker >= 0xC1 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
      // Every other SOFn: extended, lossless, arithmetic.
      return HwJpegProbe::NOT_BASELINE;
    }
    pos += len;
  }
  return HwJpegProbe::TRUNCATED;
}

/// Bytes the decoder writes for this image in YUV444 (3 bytes a pixel).
/// Only valid for an info hw_jpeg_probe() accepted (bounded, so no overflow).
inline size_t hw_jpeg_yuv444_size(const HwJpegInfo &info) {
  return static_cast<size_t>(hw_jpeg_padded(info.width, info.luma_h)) *
         static_cast<size_t>(hw_jpeg_padded(info.height, info.luma_v)) * 3u;
}

/// Full-range (JFIF) YCbCr to RGB565, using libjpeg's 16.16 fixed-point
/// coefficients so the colours match the software decoder.
inline uint16_t jfif_ycc_to_rgb565(int y, int cb, int cr) {
  cb -= 128;
  cr -= 128;
  int r = y + ((91881 * cr + 32768) >> 16);                 // 1.40200
  int g = y + ((-22554 * cb - 46802 * cr + 32768) >> 16);   // 0.34414, 0.71414
  int b = y + ((116130 * cb + 32768) >> 16);                // 1.77200
  r = r < 0 ? 0 : (r > 255 ? 255 : r);
  g = g < 0 ? 0 : (g > 255 ? 255 : g);
  b = b < 0 ? 0 : (b > 255 ? 255 : b);
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

}  // namespace remote_image
}  // namespace esphome
