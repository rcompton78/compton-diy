#pragma once
#include "esphome/core/defines.h"
#ifdef USE_CAPTIVE_PORTAL
#include <atomic>
#include <memory>
#include <string>

#include <esp_event.h>

#include "dns_server_esp32_idf.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "portal_helpers.h"

namespace esphome::captive_portal {

class CaptivePortal : public AsyncWebHandler, public Component {
 public:
  CaptivePortal(web_server_base::WebServerBase *base);
  void set_page(const uint8_t *page, size_t size) {
    this->page_ = page;
    this->page_size_ = size;
  }
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override;
  void start();
  bool is_active() const { return this->active_; }
  void end();

  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleRequest(AsyncWebServerRequest *req) override;

 protected:
  static void event_handler_(void *arg, esp_event_base_t base, int32_t id, void *data);
  void handle_config_(AsyncWebServerRequest *request);
  void handle_save_(AsyncWebServerRequest *request);
  void handle_status_(AsyncWebServerRequest *request);
  void send_json_(AsyncWebServerRequest *request, const char *json);
  void update_networks_();
  void wait_for_page_();

  web_server_base::WebServerBase *base_;
  const uint8_t *page_{nullptr};
  size_t page_size_{0};
  // Written by the main loop, read by the web server's task.
  std::atomic<bool> active_{false};
  bool events_registered_{false};
  uint32_t last_networks_update_{0};
  std::unique_ptr<DNSServer> dns_server_{nullptr};

  // Shared by the main loop, the web server's task and the event task.
  Mutex lock_;
  std::string config_json_;
  ConnectionAttempt attempt_;
  std::atomic<uint32_t> last_status_request_{0};
  std::atomic<bool> connected_reported_{false};
};

extern CaptivePortal *global_captive_portal;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

}  // namespace esphome::captive_portal

#endif
