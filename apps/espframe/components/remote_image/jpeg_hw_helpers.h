#pragma once

// Pure helpers for the ESP32-P4 hardware JPEG path (COM-900). Nothing here
// touches ESP-IDF, so tests/espframe_helper_tests.cpp compiles it on the host.
//
// The hardware decodes baseline JPEGs only, so hw_jpeg_probe() walks the
// header and accepts just what it handles: SOF0, 8-bit, three components,
// luma sampling 1x1 (4:4:4), 2x1 (4:2:2) or 2x2 (4:2:0) and chroma 1x1, a
// size the driver takes, and Huffman selectors and tables it can program.
// Everything else (progressive, SOF1, greyscale, CMYK, arithmetic coding,
// odd sampling, other table layouts, very large photos) is decoded by
// libjpeg as before.
//
// The probe is also the only check between network bytes and the ESP-IDF
// 5.5.4 driver's header parser, which doesn't bound DQT/DHT table ids or
// counts and reads unknown markers two bytes at a time. So it accepts only
// the header markers that parser handles, with table contents it can't
// overrun; see hw_jpeg_probe().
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
  BAD_TABLES,          // DQT/DHT contents the driver can't load (ids, counts, layout)
  UNSUPPORTED_MARKER,  // a header marker the driver's parser can't step over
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
      return "Huffman table selectors the hardware can't use";
    case HwJpegProbe::BAD_TABLES:
      return "quantisation or Huffman tables the hardware can't load";
    case HwJpegProbe::UNSUPPORTED_MARKER:
      return "header marker the hardware can't parse";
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
///
/// Rules that keep the IDF 5.5.4 driver's parser (jpeg_parse_marker.c) safe:
/// - Only SOI, APPn, COM, DQT, DHT, DRI, SOF0 and SOS before the scan, with no
///   fill bytes or standalone markers: the driver reads markers two bytes at a
///   time and steps into the body of any marker it doesn't know.
/// - DQT: 8-bit tables, defined once each in order 0, 1, 2, 3 (the driver loads
///   the n-th table it reads into slot n and indexes a 4-entry array by both
///   the id and the count), and every frame component's table defined.
/// - DHT: class and id 0 or 1 (the driver indexes [2][2] arrays with them),
///   at most 12 DC / 162 AC codes, inside the segment. Either none (the driver
///   loads the standard tables) or all four, so no slot is left stale.
/// - width x height divisible by 8, which the driver requires.
inline HwJpegProbe hw_jpeg_probe(const uint8_t *data, size_t size, HwJpegInfo *info) {
  if (size < 4 || data[0] != 0xFF || data[1] != 0xD8)
    return HwJpegProbe::NOT_JPEG;
  bool have_frame = false;
  int qt_ids[3] = {0, 0, 0};
  int dqt_count = 0;
  unsigned dht_mask = 0;  // bit (class * 2 + id)
  size_t pos = 2;
  while (pos + 1 < size) {
    if (data[pos] != 0xFF)
      return HwJpegProbe::UNSUPPORTED_MARKER;
    uint8_t marker = data[pos + 1];
    pos += 2;
    if (marker == 0xD9)  // EOI before any scan
      return HwJpegProbe::TRUNCATED;
    // Fill bytes, standalone markers and anything the driver doesn't parse.
    bool known = marker == 0xC0 || marker == 0xC4 || marker == 0xDA || marker == 0xDB || marker == 0xDD ||
                 marker == 0xFE || (marker >= 0xE0 && marker <= 0xEF);
    if (!known) {
      if (marker == 0xC2 || marker == 0xC6 || marker == 0xCA || marker == 0xCE)
        return HwJpegProbe::PROGRESSIVE;
      if (marker >= 0xC1 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC)
        return HwJpegProbe::NOT_BASELINE;  // extended (SOF1), lossless, arithmetic
      return HwJpegProbe::UNSUPPORTED_MARKER;
    }
    if (pos + 2 > size)
      return HwJpegProbe::TRUNCATED;
    size_t len = (static_cast<size_t>(data[pos]) << 8) | data[pos + 1];
    if (len < 2)
      return HwJpegProbe::UNSUPPORTED_MARKER;
    if (pos + len > size)
      return HwJpegProbe::TRUNCATED;
    const uint8_t *seg = data + pos + 2;
    size_t seg_len = len - 2;

    if (marker == 0xDA) {  // SOS: header done
      if (!have_frame)
        return HwJpegProbe::UNSUPPORTED_MARKER;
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
      if (dht_mask != 0 && dht_mask != 0x0F)
        return HwJpegProbe::BAD_TABLES;
      for (int c = 0; c < 3; c++) {
        if (qt_ids[c] >= dqt_count)
          return HwJpegProbe::BAD_TABLES;
      }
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
        qt_ids[c] = seg[6 + c * 3 + 2];
      }
      bool luma_ok = (h[0] == 1 && v[0] == 1) || (h[0] == 2 && v[0] == 1) || (h[0] == 2 && v[0] == 2);
      bool chroma_ok = h[1] == 1 && v[1] == 1 && h[2] == 1 && v[2] == 1;
      if (!luma_ok || !chroma_ok)
        return HwJpegProbe::UNSUPPORTED_LAYOUT;
      if (width > HW_JPEG_MAX_DIM || height > HW_JPEG_MAX_DIM)
        return HwJpegProbe::TOO_LARGE;
      // The driver rejects these itself ("Picture sizes not divisible by 8").
      if ((width * height) % 8 != 0)
        return HwJpegProbe::UNSUPPORTED_LAYOUT;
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
    } else if (marker == 0xDB) {  // DQT: one or more 65-byte 8-bit tables
      if (seg_len == 0 || seg_len % 65 != 0)
        return HwJpegProbe::BAD_TABLES;
      for (size_t t = 0; t < seg_len; t += 65) {
        int pq = seg[t] >> 4;
        int tq = seg[t] & 0x0F;
        if (pq != 0 || tq != dqt_count || dqt_count >= 4)
          return HwJpegProbe::BAD_TABLES;
        dqt_count++;
      }
    } else if (marker == 0xC4) {  // DHT: one or more tables
      size_t t = 0;
      if (seg_len == 0)
        return HwJpegProbe::BAD_TABLES;
      while (t < seg_len) {
        if (seg_len - t < 17)
          return HwJpegProbe::BAD_TABLES;
        int tc = seg[t] >> 4;
        int th = seg[t] & 0x0F;
        if (tc > 1 || th > 1)
          return HwJpegProbe::BAD_TABLES;
        size_t codes = 0;
        for (int i = 1; i <= 16; i++)
          codes += seg[t + i];
        if (codes > (tc == 0 ? 12u : 162u) || codes > seg_len - t - 17)
          return HwJpegProbe::BAD_TABLES;
        dht_mask |= 1u << (tc * 2 + th);
        t += 17 + codes;
      }
    } else if (marker == 0xDD) {  // DRI
      if (seg_len != 2)
        return HwJpegProbe::UNSUPPORTED_MARKER;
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

/// One pixel of the engine's YUV444 output (bytes Cr, Cb, Y) to RGB565.
inline uint16_t hw_yuv444_px_to_rgb565(const uint8_t *px) { return jfif_ycc_to_rgb565(px[2], px[1], px[0]); }

/// The rounded average of a 2x2 block of YUV444 pixels, to RGB565. Used when
/// the photo is shown at half size or less, where libjpeg would decode at a
/// reduced IDCT scale (averaging) instead of dropping rows and columns.
inline uint16_t hw_yuv444_box2_to_rgb565(const uint8_t *a, const uint8_t *b, const uint8_t *c, const uint8_t *d) {
  int cr = (a[0] + b[0] + c[0] + d[0] + 2) >> 2;
  int cb = (a[1] + b[1] + c[1] + d[1] + 2) >> 2;
  int y = (a[2] + b[2] + c[2] + d[2] + 2) >> 2;
  return jfif_ycc_to_rgb565(y, cb, cr);
}

}  // namespace remote_image
}  // namespace esphome
