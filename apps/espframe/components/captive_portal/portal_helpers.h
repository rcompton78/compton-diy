#pragma once

// The Wi-Fi setup page's logic, with no ESPHome or ESP-IDF types so
// tests/espframe_helper_tests.cpp can run it on a PC.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace esphome::captive_portal {

static constexpr size_t MAX_SSID_BYTES = 32;
static constexpr size_t MAX_PASSWORD_BYTES = 64;

/// Appends `value` to `out` as a quoted JSON string.
inline void append_json_string(std::string &out, const char *value) {
  out += '"';
  for (const char *p = value; *p != '\0'; p++) {
    const auto c = static_cast<unsigned char>(*p);
    if (c == '"' || c == '\\') {
      out += '\\';
      out += *p;
    } else if (c < 0x20) {
      char escaped[7];
      snprintf(escaped, sizeof(escaped), "\\u%04x", c);
      out += escaped;
    } else {
      out += *p;
    }
  }
  out += '"';
}

/// Why the submitted details can't be saved, or nullptr when they can.
inline const char *credentials_error(const std::string &ssid, const std::string &password) {
  if (ssid.empty()) return "name_missing";
  if (ssid.size() > MAX_SSID_BYTES) return "name_too_long";
  // 64 characters are only valid as a hex key.
  if (password.size() > MAX_PASSWORD_BYTES ||
      (password.size() == MAX_PASSWORD_BYTES &&
       password.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos))
    return "password_too_long";
  return nullptr;
}

/// Follows what happens to the details the page submitted, from the Wi-Fi
/// chip's own events. ESPHome keeps retrying for ever, so this only decides
/// what to tell the page; a later success always wins.
class ConnectionAttempt {
 public:
  // ESP-IDF's wifi_err_reason_t values.
  static constexpr int REASON_AUTH_EXPIRE = 2;
  static constexpr int REASON_ASSOC_LEAVE = 8;
  static constexpr int REASON_MIC_FAILURE = 14;
  static constexpr int REASON_4WAY_HANDSHAKE_TIMEOUT = 15;
  static constexpr int REASON_NO_AP_FOUND = 201;
  static constexpr int REASON_AUTH_FAIL = 202;
  static constexpr int REASON_HANDSHAKE_TIMEOUT = 204;

  /// `id` is the page's own number for this attempt, so it can tell whether the
  /// details it sent ever arrived.
  void begin(const std::string &ssid, const std::string &password, uint32_t id) {
    *this = ConnectionAttempt();
    this->active_ = true;
    this->id_ = id;
    memcpy(this->ssid_, ssid.data(), ssid.size() < sizeof(this->ssid_) ? ssid.size() : sizeof(this->ssid_));
    memcpy(this->password_, password.data(),
           password.size() < sizeof(this->password_) ? password.size() : sizeof(this->password_));
  }

  bool active() const { return this->active_; }
  bool connected() const { return this->connected_; }

  /// Whether the chip's current settings (zero-padded, as in wifi_sta_config_t)
  /// are the submitted ones. An attempt with the old password can still be
  /// running when new details are saved, and its failure must not count.
  bool matches(const uint8_t *ssid, const uint8_t *password) const {
    return this->active_ && memcmp(this->ssid_, ssid, sizeof(this->ssid_)) == 0 &&
           memcmp(this->password_, password, sizeof(this->password_)) == 0;
  }

  /// The page's status reply. Never includes the password.
  std::string status_json() const {
    char ssid[MAX_SSID_BYTES + 1]{};
    memcpy(ssid, this->ssid_, MAX_SSID_BYTES);
    std::string json = "{\"state\":\"";
    json += this->state();
    json += "\",\"id\":" + std::to_string(this->id_) + ",\"ssid\":";
    append_json_string(json, ssid);
    json += this->password_[0] != 0 ? ",\"lock\":1}" : ",\"lock\":0}";
    return json;
  }

  void on_connected() { this->connected_ = this->active_; }

  void on_failure(int reason) {
    // ESPHome disconnects before each new attempt, which isn't a failure.
    if (!this->active_ || reason == REASON_ASSOC_LEAVE) return;
    switch (reason) {
      case REASON_AUTH_EXPIRE:
      case REASON_MIC_FAILURE:
      case REASON_4WAY_HANDSHAKE_TIMEOUT:
      case REASON_AUTH_FAIL:
      case REASON_HANDSHAKE_TIMEOUT:
        this->count_(this->password_failures_);
        break;
      case REASON_NO_AP_FOUND:
        this->count_(this->not_found_failures_);
        break;
      default:
        break;
    }
    this->count_(this->failures_);
  }

  /// A weak signal can look like a wrong password for one attempt, so nothing
  /// is blamed until it has happened twice.
  const char *state() const {
    if (!this->active_) return "idle";
    if (this->connected_) return "connected";
    if (this->password_failures_ >= 2) return "wrong_password";
    if (this->not_found_failures_ >= 2) return "not_found";
    if (this->failures_ >= 4) return "failed";
    return "connecting";
  }

 protected:
  static void count_(uint8_t &counter) {
    if (counter < 255) counter++;
  }

  uint8_t ssid_[MAX_SSID_BYTES]{};
  uint8_t password_[MAX_PASSWORD_BYTES]{};
  uint32_t id_{0};
  uint8_t password_failures_{0};
  uint8_t not_found_failures_{0};
  uint8_t failures_{0};
  bool active_{false};
  bool connected_{false};
};

}  // namespace esphome::captive_portal
