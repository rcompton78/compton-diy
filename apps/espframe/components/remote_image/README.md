# remote_image component

ESPHome component that downloads images from HTTP/HTTPS URLs and decodes them for display. Supports JPEG, PNG, BMP, and WebP. Images are cached in a buffer so they can be redrawn without re-downloading. Optional placeholder image and ETag/Last-Modified handling reduce redundant transfers.

## Requirements

- **ESPHome** with:
  - **display** component
  - **http_request** component
- Supported frameworks: ESP32 (Arduino/IDF), RP2040, host. ESP8266 is not supported.
- For **JPEG**: the build uses the bundled `libjpeg-turbo-esp32` (no extra config). On the ESP32-P4, most baseline JPEGs are decoded by the chip's JPEG engine instead (see [Hardware JPEG decoding](#hardware-jpeg-decoding-esp32-p4)).
- For **PNG**: the component depends on the `pngle` library (v1.1.0).
- For **WebP**: the build uses the bundled `libwebp-esp32` (decode-only, v1.6.0).

## Files

| File | Purpose |
|------|--------|
| `__init__.py` | Component registration, config schema, actions, triggers, and format selection (BMP/JPEG/PNG/WebP). |
| `remote_image.h` | `OnlineImage` class (main entity), `ImageFormat` enum, actions and triggers. |
| `remote_image.cpp` | Download loop, HTTP handling, decoder lifecycle, buffer and pixel drawing. |
| `image_decoder.h` | `ImageDecoder` base class and `DownloadBuffer` for streaming decode. |
| `image_decoder.cpp` | Scaling/positioning, `draw`, `draw_rgb565_block`, `draw_rgb888_scaled`, `fill_row_gap`, buffer logic. |
| `jpeg_image.h` / `jpeg_image.cpp` | JPEG decoder (when `USE_REMOTE_IMAGE_JPEG_SUPPORT` is set). Tries the hardware engine first on the ESP32-P4, then libjpeg. The libjpeg path decodes once the whole file is downloaded, in chunks of at most 100 drawn rows or 50 ms per main-loop call (at least one row each), and its timing log line gives the chunk count and longest chunk. Each decoded row bumps `ImageDecoder::progress()`, which `OnlineImage` counts toward the download stall timeout. |
| `jpeg_hw_decoder.h` / `jpeg_hw_decoder.cpp` | ESP32-P4 hardware JPEG engine and its shared output buffer (`REMOTE_IMAGE_HW_JPEG`, defined only where `SOC_JPEG_DECODE_SUPPORTED`). |
| `jpeg_hw_helpers.h` | Pure helpers for the hardware path: header probe, MCU padding, full-range YCbCr to RGB565. Host-tested in `tests/espframe_helper_tests.cpp`. |
| `png_image.h` / `png_image.cpp` | PNG decoder (when `USE_REMOTE_IMAGE_PNG_SUPPORT` is set). |
| `bmp_image.h` / `bmp_image.cpp` | BMP decoder (when `USE_REMOTE_IMAGE_BMP_SUPPORT` is set). |
| `webp_image.h` / `webp_image.cpp` | WebP decoder (when `USE_REMOTE_IMAGE_WEBP_SUPPORT` is set). |

---

## YAML configuration

### Basic

```yaml
# Required: http_request component (e.g. with id: http_request_id)
http_request:

display:
  - platform: ...
    # ...

remote_image:
  - id: my_remote_image
    url: "https://example.com/image.jpg"
    format: JPEG
    http_request_id: http_request_id
```

### Full options

| Option | Type | Default | Description |
|--------|------|--------|-------------|
| `id` | required | — | ID for this `OnlineImage` (e.g. for actions or as image source). |
| `url` | required | — | URL to download (must use `http://` or `https://`). |
| `format` | optional | `AUTO` | `AUTO`, `BMP`, `JPEG`, `PNG`, or `WEBP` (alias `JPG` for JPEG). AUTO detects from image data. |
| `formats` | optional | — | Decoder whitelist used with `format: AUTO`; for example `[JPEG, WEBP]` compiles only those decoders while still detecting from headers/data. |
| `http_request_id` | required | — | ID of the `http_request` component to use. |
| `request_headers` | optional | `{}` | Extra HTTP request headers (e.g. `x-api-key: !lambda 'return id(api_key).state;'`). |
| `placeholder` | optional | — | ID of another `image` to show until the download is ready. |
| `fill` | optional | `false` | If `true`, scale image to fill the target area (crop if needed); otherwise fit (letterbox). |
| `horizontal_align` | optional | `CENTER` | For fitted images, place visible content at `START`, `CENTER`, or `END` within the resized area. |
| `buffer_size` | optional | `65536` | Download buffer size in bytes (256–524288). |
| `resize` | optional | — | `[width, height]` to fix display size; omit for auto (image native size). |
| `type` | optional | — | Image type (e.g. RGB565, RGB, BINARY, GRAYSCALE) per ESPHome image schema. |
| `transparency` | optional | — | Transparency mode per ESPHome image schema. |
| `byte_order` | optional | — | Byte order for 16-bit (e.g. LITTLE_ENDIAN). |
| `on_download_finished` | optional | — | Automation when download finishes (receives `cached`: true if 304 Not Modified). |
| `on_error` | optional | — | Automation when download or decode fails. |

Example with resize, placeholder, and triggers:

```yaml
remote_image:
  - id: photo
    url: "https://example.com/photo.jpg"
    format: JPEG
    http_request_id: http_request_id
    resize: [800, 480]
    placeholder: id(placeholder_image)
    fill: true
    on_download_finished:
      - lambda: |-
          ESP_LOGI("main", "Image ready, cached=%s", cached ? "yes" : "no");
    on_error:
      - lambda: ESP_LOGW("main", "Image download or decode error");
```

---

## Actions

### remote_image.set_url

Set the URL to download and optionally trigger an update immediately.

```yaml
- remote_image.set_url:
    id: id(my_remote_image)
    url: "https://example.com/other.jpg"
    update: true   # optional, default true — call update() after setting URL
```

Use templatable values for dynamic URLs:

```yaml
- remote_image.set_url:
    id: id(photo)
    url: !lambda 'return id(immich_base_url).state + "/api/assets/" + id(asset_id).state + "/thumbnail?size=preview";'
    update: true
```

### remote_image.release

Release the decoded image buffer. The image will need to be downloaded again to be displayed. Useful to free memory when the image is no longer needed.

```yaml
- remote_image.release:
    id: id(my_remote_image)
```

---

## Triggers

### on_download_finished

Fires when a download completes successfully. Receives one argument:

- **cached** (`bool`): `true` if the server responded with 304 Not Modified (no new data); `false` if a new image was downloaded and decoded.

```yaml
on_download_finished:
  - lambda: |-
      if (cached) {
        ESP_LOGI("main", "Image unchanged");
      } else {
        ESP_LOGI("main", "New image decoded");
      }
```

### on_error

Fires when the HTTP request fails, returns a non-2xx/304 status, or the decoder reports an error.

```yaml
on_error:
  - lambda: id(some_fallback).perform();
```

---

## C++ API (for advanced use or extensions)

### ImageFormat enum (remote_image.h)

| Value | Description |
|-------|-------------|
| `AUTO` | Detect format from image data (magic bytes). Default when format is omitted. |
| `JPEG` | JPEG format. |
| `PNG` | PNG format. |
| `BMP` | BMP format. |
| `WEBP` | WebP format. |

### OnlineImage class (remote_image.h)

Main component class: `esphome::remote_image::OnlineImage`. Inherits `PollingComponent`, `image::Image`, and `Parented<HttpRequestComponent>`.

#### Public methods

| Method | Description |
|--------|-------------|
| `set_url(const std::string &url)` | Set download URL. Validates scheme; clears ETag/Last-Modified only when the URL changes. |
| `add_request_header(name, value)` | Add an HTTP request header (templatable value). |
| `set_placeholder(image::Image *placeholder)` | Image to show until the download is ready. |
| `release()` | Free the decoded buffer; image must be re-downloaded to show again. |
| `resize_download_buffer(size_t size)` | Resize the download buffer; returns new size. |
| `add_on_finished_callback(std::function<void(bool)> &&cb)` | Called when download finishes; argument is `cached`. |
| `add_on_error_callback(std::function<void()> &&cb)` | Called on download or decode error. |
| `set_fill_mode(bool fill)` | Set fill mode (true = fill/crop, false = fit). |
| `is_fill_mode() const` | Current fill mode. |
| `is_big_endian() const` | Whether buffer is big-endian (16-bit). |
| `get_fixed_width()`, `get_fixed_height() const` | Fixed resize dimensions from config (0 if auto). |
| `image_type() const` | ESPHome image type (e.g. RGB565). |

#### Drawing

- `draw(int x, int y, display::Display *display, Color color_on, Color color_off)` — Draws the image or the placeholder if the image is not ready.

---

### ImageDecoder base class (image_decoder.h)

Abstract base for format-specific decoders. Used internally; implement a subclass if adding a new image format.

#### DecodeError enum

| Value | Meaning |
|-------|---------|
| `DECODE_ERROR_INVALID_TYPE` | -1 |
| `DECODE_ERROR_UNSUPPORTED_FORMAT` | -2 |
| `DECODE_ERROR_OUT_OF_MEMORY` | -3 |

#### Methods

| Method | Description |
|--------|-------------|
| `prepare(size_t download_size)` | Initialize decoder with expected total size. Return 0 on success, negative `DecodeError` on failure. |
| `decode(uint8_t *buffer, size_t size)` | Decode up to `size` bytes from `buffer`. Return bytes consumed (0 if need more data), or negative on error. |
| `set_size(int width, int height)` | Ask `OnlineImage` to resize buffer to (width, height); applies config resize/fill. |
| `draw(int x, int y, int w, int h, const Color &color)` | Fill a rectangle in the image buffer (scaled/positioned). |
| `draw_rgb565_block(x, y, w, h, const uint8_t *data)` | Write a block of RGB565 pixels (with optional scaling). |
| `draw_rgb888_scaled(src_y, src_w, const uint8_t *rgb888, bool big_endian)` | Convert and write one scanline of RGB888 with horizontal scaling. |
| `fill_row_gap(gap_start, gap_end, src_row_y)` | Copy row `src_row_y` into destination rows [gap_start, gap_end) (for upscaling). |
| `scaled_dst_rows(int *begin, int *end) const` | ESP32-P4 only: destination rows the scaled image covers. |
| `draw_yuv444_rows(yuv, stride, src_w, src_h, dst_y_begin, dst_y_end, big_endian)` | ESP32-P4 only: convert and scale rows of a hardware-decoded YUV444 frame into the RGB565 buffer (2x2 averaging at half size or less). |
| `is_finished() const` | True when all `download_size` bytes have been decoded. |

---

### DownloadBuffer class (image_decoder.h)

Ring-style buffer for incoming HTTP data. Used by `OnlineImage` and decoders.

| Method | Description |
|--------|-------------|
| `DownloadBuffer(size_t size)` | Allocate buffer of `size` bytes. |
| `data(size_t offset)` | Pointer to buffer at `offset`. |
| `append()` | Pointer to write position (same as `data(unread_)`). |
| `unread()` | Number of bytes not yet consumed. |
| `size()`, `free_capacity()` | Total size and free space. |
| `read(size_t len)` | Mark `len` bytes as consumed; compact buffer. Returns new unread count. |
| `write(size_t len)` | Advance write position by `len`. |
| `reset()` | Set unread to 0. |
| `resize(size_t size)` | Resize buffer (grow only in implementation). |
| `shrink(size_t max_size)` | Shrink buffer to at most `max_size`. |

---

## Hardware JPEG decoding (ESP32-P4)

The ESP32-P4 has a JPEG decoder built in, and `JpegDecoder` uses it for every JPEG it can take (COM-900). Based on Mike Henders's write-up and measurements of this path on the Guition JC8012P4A1: a 2160x1440 Immich preview went from about 9.3 s in libjpeg to about 55 ms of hardware decode plus 140-240 ms of colour conversion and scaling, and the lowest free internal heap went from 640 bytes to about 39 KB.

1. `hw_jpeg_probe()` walks the header. Only baseline (SOF0), 8-bit, 3-component files with luma sampling 1x1, 2x1 or 2x2 and chroma 1x1, a single interleaved scan using Huffman table 0 for luma and table 1 for both chroma channels, at most 8192 px a side and 24 MB of YUV444, and a width x height divisible by 8 go to the hardware (the bounds keep the 32-bit size arithmetic from wrapping), and only into an RGB565 image. Progressive, extended (SOF1), greyscale, CMYK and the rest use libjpeg; the timing line says why.
   The probe is also the only check between the downloaded bytes and the ESP-IDF 5.5.4 driver's header parser, which doesn't bound the DQT/DHT table ids or counts it reads (a crafted file could overrun its tables or call through a stray function pointer) and steps into the body of any marker it doesn't know. So the probe accepts only SOI, APPn, COM, DQT, DHT, DRI, SOF0 and SOS before the scan, with no fill bytes; DQT tables 8-bit and defined once each in order 0..3, covering every component; DHT class and id 0 or 1, at most 12 DC / 162 AC codes, and either no DHT (the driver loads the standard tables) or all four tables.
2. `jpeg_decoder_process()` decodes the whole file to full-size **YUV444**. It blocks the main loop for the decode (~55 ms) and yields the CPU while the DMA runs, so it needs no task of its own.
3. `draw_yuv444_rows()` converts only the pixels the destination uses, with the same fit/fill scale, offsets and `src_x_lut_` as the other decoders, 25 ms of rows per loop, so taps aren't held up for the whole conversion. At half size or less (a portrait in a landscape pair) it averages each 2x2 source block, as libjpeg's 1/2-scale decode does, instead of dropping rows and columns.
4. If the probe, the buffer, the decode or the output size check fails, the same photo goes to libjpeg. A failed buffer, decode or size check logs a warning each time; a failed engine creation warns once and isn't retried, except for lack of memory, which warns and retries every 30 s.

Things that look wrong but aren't:

- **Huffman tables are checked, not just the frame type.** The engine has two DC and two AC table slots, and the ESP-IDF 5.5.4 driver never programs the scan's table selectors: luma always decodes with table 0, both chroma channels with table 1. A file that picks its tables differently would come out in the wrong colours rather than fail, so the probe rejects it. Immich v3's previews (checked on Immich v3.0.2, with progressive previews off) are mostly SOF1 with a third table for Cr, so on that server only about a quarter of previews take the hardware path; the rest decode in software as before. Measured on both chip revisions of this frame (pre-v3 v1.3 and v3.2) with 1440x1920 previews: hardware decode 49-55 ms and 230-300 ms in total, or 390-450 ms with the 2x2 averaging a portrait in a pair half gets (the first after boot ~200 ms decode, ~570 ms total), against 560-740 ms in software at 1/2 scale; 1920x1440 landscapes take 1.07-1.18 s in software at 1/1 scale.

- **Colours are converted on the CPU.** The engine's own YUV->RGB uses the limited-range BT.601/709 matrix, but JPEG is full range, so its RGB output is washed out. `jfif_ycc_to_rgb565()` uses libjpeg's JFIF coefficients. The YUV444 bytes are **Cr, Cb, Y** per pixel, which isn't documented.
- **Row stride is the width rounded up to 8 x the luma horizontal sampling factor** (8 for 4:4:4), not 16. The decoder's reported `out_size` is checked against that, and a mismatch falls back.
- **One output buffer, kept for good.** ~9.5 MB of PSRAM, allocated the first time and shared by every `remote_image`; allocating it per photo failed now and then from fragmentation. It grows only for a photo that needs more (a 16:9 preview), new one first, then the old one freed; if the bigger one can't be allocated, that photo goes to libjpeg and the old buffer stays. A decoder holds it from the hardware decode to its last converted row, and another `remote_image` waits meanwhile.

On the P4 each JPEG logs its time at info level under the `remote_image.jpeg` tag (`Decoded 2160x1440 JPEG in hardware: decode 55 ms, total 230 ms`, or `... in software (1/2 scale, not baseline): 650 ms`, with the reason it didn't use the hardware). ESPHome matches per-tag log levels exactly, so espframe's `remote_image: WARN` doesn't hide it: it shows at the devices' default `log_level: INFO`. The ESP32-S3 boards have no JPEG hardware and compile no hardware path; their software timing line is at debug level, so their logs are unchanged.

## How to use in a display pipeline

1. Add `http_request:` and give it an `id`.
2. Add a `remote_image:` block with `url`, `format`, and `http_request_id`; set `id` for actions/triggers.
3. Use the `remote_image` ID wherever an image is needed (e.g. LVGL image source, or draw calls).
4. To change the image at runtime, use `remote_image.set_url` with the new URL and `update: true`.
5. Optionally use `on_download_finished` and `on_error` for loading state or fallbacks.
6. Use `remote_image.release` when the image is no longer needed to free memory.

## License

See [LICENSE](LICENSE) in this directory.
