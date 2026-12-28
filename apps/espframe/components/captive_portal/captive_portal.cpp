#include "captive_portal.h"
#ifdef USE_CAPTIVE_PORTAL

#include <cstdlib>

#include <esp_netif.h>
#include <esp_wifi.h>

#include "esphome/components/wifi/wifi_component.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::captive_portal {

static const char *const TAG = "captive_portal";

static constexpr uint32_t NETWORKS_UPDATE_INTERVAL_MS = 1000;
// The page asks for the status every second, so one request fits in the wait.
static constexpr uint32_t CONNECTED_WAIT_MS = 2000;
static constexpr uint32_t CONNECTED_FLUSH_MS = 300;
static constexpr uint32_t PAGE_OPEN_WINDOW_MS = 5000;

CaptivePortal::CaptivePortal(web_server_base::WebServerBase *base) : base_(base) { global_captive_portal = this; }

// Before WiFi, which starts the portal, and before web_server.
float CaptivePortal::get_setup_priority() const { return setup_priority::WIFI + 1.0f; }

void CaptivePortal::setup() {
  // Registered here, not in start(), so the portal always comes before
  // web_server, which would otherwise answer "/" with the settings page when
  // the hotspot starts after boot. canHandle() ignores everything while the
  // hotspot is down.
  this->base_->add_handler_without_auth(this);
  this->disable_loop();
}

void CaptivePortal::start() {
  this->base_->init();

  if (!this->events_registered_) {
    // The default event loop only exists once WiFi has been set up.
    esp_err_t err = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &event_handler_, this);
    if (err == ESP_OK) err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler_, this);
    if (err != ESP_OK) ESP_LOGW(TAG, "Can't follow connection attempts: %s", esp_err_to_name(err));
    this->events_registered_ = true;
  }
  {
    LockGuard guard(this->lock_);
    this->attempt_ = ConnectionAttempt();
  }

  this->dns_server_ = make_unique<DNSServer>();
  this->dns_server_->start(wifi::global_wifi_component->wifi_soft_ap_ip());

  this->update_networks_();
  this->active_ = true;
  this->enable_loop();
}

void CaptivePortal::loop() {
  if (this->dns_server_ != nullptr) this->dns_server_->process_next_request();
  if (millis() - this->last_networks_update_ >= NETWORKS_UPDATE_INTERVAL_MS) this->update_networks_();
}

void CaptivePortal::end() {
  this->wait_for_page_();
  this->active_ = false;
  this->disable_loop();
  this->base_->deinit();
  if (this->dns_server_ != nullptr) {
    this->dns_server_->stop();
    this->dns_server_ = nullptr;
  }
}

// WiFi turns the hotspot off as soon as end() returns, so give an open page a
// moment to hear that it worked. The web server runs in its own task.
void CaptivePortal::wait_for_page_() {
  bool connected;
  {
    LockGuard guard(this->lock_);
    connected = this->attempt_.connected();
  }
  if (!connected) {
    // WiFi can get here before event_handler_() has recorded the success.
    if (!this->chip_uses_submitted_details_()) return;
    LockGuard guard(this->lock_);
    this->attempt_.on_connected();
  }
  // Read before the clock: a request in between would make the difference wrap.
  const uint32_t last_request = this->last_status_request_;
  const uint32_t start = millis();
  if (start - last_request > PAGE_OPEN_WINDOW_MS) return;
  while (!this->connected_reported_ && millis() - start < CONNECTED_WAIT_MS) {
    App.feed_wdt();
    delay(10);
  }
  if (this->connected_reported_) delay(CONNECTED_FLUSH_MS);
  ESP_LOGI(TAG, "Setup page %s that the connection worked", this->connected_reported_ ? "was told" : "wasn't told");
}

// Built on the main loop because WiFi changes the scan results there.
void CaptivePortal::update_networks_() {
  this->last_networks_update_ = millis();
  const auto &networks = wifi::global_wifi_component->get_scan_result();
  // WiFi drops its results between scans; keep showing the last ones.
  if (networks.empty() && !this->config_json_.empty()) return;

  std::string json = "{\"hotspot\":";
  append_json_string(json, wifi::global_wifi_component->get_ap().get_ssid().c_str());
  json += ",\"networks\":[";
  bool first = true;
  for (const auto &network : networks) {
    if (network.get_is_hidden()) continue;
    if (!first) json += ',';
    first = false;
    json += "{\"ssid\":";
    append_json_string(json, network.get_ssid().c_str());
    char rest[32];
    snprintf(rest, sizeof(rest), ",\"rssi\":%d,\"lock\":%d}", network.get_rssi(), network.get_with_auth() ? 1 : 0);
    json += rest;
  }
  json += "]}";

  LockGuard guard(this->lock_);
  this->config_json_ = std::move(json);
}

// Whether the chip is using what the page sent, not older saved details.
bool CaptivePortal::chip_uses_submitted_details_() {
  {
    LockGuard guard(this->lock_);
    if (!this->attempt_.active()) return false;
  }
  wifi_config_t config{};
  if (esp_wifi_get_config(WIFI_IF_STA, &config) != ESP_OK) return false;
  LockGuard guard(this->lock_);
  return this->attempt_.matches(config.sta.ssid, config.sta.password);
}

void CaptivePortal::event_handler_(void *arg, esp_event_base_t base, int32_t id, void *data) {
  auto *self = static_cast<CaptivePortal *>(arg);
  if (!self->active_ || !self->chip_uses_submitted_details_()) return;
  LockGuard guard(self->lock_);
  if (base == IP_EVENT) {
    self->attempt_.on_connected();
  } else {
    self->attempt_.on_failure(static_cast<wifi_event_sta_disconnected_t *>(data)->reason);
  }
}

bool CaptivePortal::canHandle(AsyncWebServerRequest *request) const {
  if (!this->active_) return false;
  // Every GET, so phones' "is there internet?" checks open the page by themselves.
  if (request->method() == HTTP_GET) return true;
  char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
  return request->method() == HTTP_POST && request->url_to(url_buf) == "/wifisave";
}

void CaptivePortal::handleRequest(AsyncWebServerRequest *req) {
  char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = req->url_to(url_buf);
  if (req->method() == HTTP_POST) {
    this->handle_save_(req);
    return;
  }
  if (url == "/config.json") {
    this->handle_config_(req);
    return;
  }
  if (url == "/wifistatus") {
    this->handle_status_(req);
    return;
  }
  auto *response = req->beginResponse(200, "text/html; charset=utf-8", this->page_, this->page_size_);
  response->addHeader("Content-Encoding", "gzip");
  // The settings page has the same address once the frame is on Wi-Fi.
  response->addHeader("Cache-Control", "no-store");
  req->send(response);
}

void CaptivePortal::send_json_(AsyncWebServerRequest *request, const char *json) {
  auto *stream = request->beginResponseStream("application/json");
  stream->addHeader("Cache-Control", "no-store");
  stream->print(json);
  request->send(stream);
}

void CaptivePortal::handle_config_(AsyncWebServerRequest *request) {
  std::string json;
  {
    LockGuard guard(this->lock_);
    json = this->config_json_;
  }
  this->send_json_(request, json.c_str());
}

void CaptivePortal::handle_save_(AsyncWebServerRequest *request) {
  const std::string ssid = request->arg("ssid");
  const std::string password = request->arg("psk");
  if (const char *error = credentials_error(ssid, password)) {
    std::string json = "{\"error\":";
    append_json_string(json, error);
    json += '}';
    this->send_json_(request, json.c_str());
    return;
  }
  const uint32_t id = strtoul(request->arg("id").c_str(), nullptr, 10);
  // Never log the password: release builds log at INFO, and LOG_SECRET only
  // hides text on a terminal.
  ESP_LOGI(TAG, "New Wi-Fi details saved from the setup page");
  {
    LockGuard guard(this->lock_);
    this->attempt_.begin(ssid, password, id);
  }
  this->last_status_request_ = millis();
  this->connected_reported_ = false;
  // Saving writes to flash, so do it on the main loop.
  this->defer([ssid, password]() { wifi::global_wifi_component->save_wifi_sta(ssid, password); });
  this->send_json_(request, "{\"ok\":true}");
}

void CaptivePortal::handle_status_(AsyncWebServerRequest *request) {
  std::string json;
  bool connected;
  {
    LockGuard guard(this->lock_);
    json = this->attempt_.status_json();
    connected = this->attempt_.connected();
  }
  this->last_status_request_ = millis();
  this->send_json_(request, json.c_str());
  if (connected) this->connected_reported_ = true;
}

void CaptivePortal::dump_config() { ESP_LOGCONFIG(TAG, "Captive Portal: Wi-Fi setup page, %zu bytes", this->page_size_); }

CaptivePortal *global_captive_portal = nullptr;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

}  // namespace esphome::captive_portal

#endif
