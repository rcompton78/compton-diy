#include <cassert>
#include <cstdint>
#include <iostream>
#include <string>

#include "components/captive_portal/portal_helpers.h"
#include "components/espframe/chip_revision.h"
#include "components/espframe/date_utils.h"
#include "components/espframe/configuration_contract_generated.h"
#include "components/espframe/duration_helpers.h"
#include "components/espframe/immich_helpers.h"
#include "components/espframe/touch_gestures.h"
#include "components/remote_image/jpeg_hw_helpers.h"
#include <vector>

struct PhotoMeta {
  std::string asset_id, image_url, date, location, person;
  int year = 0, month = 0, day = 0;
  uint16_t zoom = ZOOM_IDENTITY;
  bool is_portrait = false;
  std::string datetime, source_id;
  bool from_memories = false;
  CompanionMeta companion;
  bool no_companion = false;
};

struct SlotMeta : PhotoMeta {
  std::string pending_asset_id;
  bool ready = false;
};

struct DisplayMeta : PhotoMeta {
  bool valid = false;
};

struct SlotFlags {
  bool fetch_in_flight[3] = {false, false, false};
  uint32_t fetch_started_ms[3] = {0, 0, 0};
  bool noncritical_update[3] = {false, false, false};
};

struct PortraitState {
  bool left_ready = false, right_ready = false;
  bool no_companion_active = false, left_requested = false, right_requested = false;
  bool companion_found = false, is_pair = false;
  bool using_preload = false, workflow_busy = false;
};

inline void clear_noncritical(int s, SlotFlags &f, int &nc_count) {
  if (f.noncritical_update[s]) {
    f.noncritical_update[s] = false;
    if (nc_count > 0) nc_count--;
  }
}

inline void clear_slot_fetch_in_flight(int s, SlotFlags &f) {
  f.fetch_in_flight[s] = false;
  f.fetch_started_ms[s] = 0;
}

inline bool handle_slot_download_complete(int slot, SlotMeta &meta,
                                          SlotFlags &flags, int &nc_count,
                                          int &retries) {
  if (meta.asset_id != meta.pending_asset_id) {
    clear_slot_fetch_in_flight(slot, flags);
    clear_noncritical(slot, flags, nc_count);
    return false;
  }
  meta.ready = true;
  clear_slot_fetch_in_flight(slot, flags);
  clear_noncritical(slot, flags, nc_count);
  retries = 0;
  return true;
}

inline void mark_slot_fetch_in_flight(int s, SlotFlags &f, uint32_t now_ms) {
  f.fetch_in_flight[s] = true;
  f.fetch_started_ms[s] = now_ms;
}

inline uint32_t slot_fetch_age_ms(int s, const SlotFlags &f, uint32_t now_ms) {
  if (!f.fetch_in_flight[s] || f.fetch_started_ms[s] == 0) return 0;
  return now_ms - f.fetch_started_ms[s];
}

inline bool any_slot_fetch_in_flight(const SlotFlags &f) {
  return f.fetch_in_flight[0] || f.fetch_in_flight[1] || f.fetch_in_flight[2];
}

inline bool prepare_deferred_slot_update(int slot, int active_slot, SlotFlags &flags,
                                         bool workflow_busy, int &nc_count) {
  bool noncritical = slot != active_slot;
  if (noncritical && (workflow_busy || nc_count > 0)) {
    clear_noncritical(slot, flags, nc_count);
    clear_slot_fetch_in_flight(slot, flags);
    return false;
  }
  if (noncritical && !flags.noncritical_update[slot]) {
    flags.noncritical_update[slot] = true;
    nc_count++;
  } else if (!noncritical && flags.noncritical_update[slot]) {
    flags.noncritical_update[slot] = false;
    if (nc_count > 0) nc_count--;
  }
  mark_slot_fetch_in_flight(slot, flags, 1000);
  return true;
}

inline void copy_slot_to_display(const SlotMeta &slot, DisplayMeta &disp) {
  static_cast<PhotoMeta &>(disp) = static_cast<const PhotoMeta &>(slot);
}

inline void copy_display_to_slot(const DisplayMeta &disp, SlotMeta &slot) {
  static_cast<PhotoMeta &>(slot) = static_cast<const PhotoMeta &>(disp);
}

#include "components/espframe/slideshow_controller.h"
#include "components/espframe/slideshow_component.h"

static void test_date_and_url_helpers() {
  assert(normalize_immich_base_url(" immich.local:2283/") == "http://immich.local:2283");
  assert(normalize_immich_base_url("photos.example.com") == "https://photos.example.com");
  assert(normalize_immich_base_url("photos.example.com:443/") == "https://photos.example.com:443");
  assert(normalize_immich_base_url("//photos.example.com/") == "https://photos.example.com");
  assert(normalize_immich_base_url("HTTPS://photos.example.com///") == "https://photos.example.com");
  assert(is_valid_http_url("https://photos.example.com"));
  assert(is_valid_http_url("http://immich.local:2283"));
  assert(!is_valid_http_url("ftp://photos.example.com"));
  assert(!is_valid_http_url("https://photos.example.com:abc"));
  assert(!is_valid_http_url("https://photos.example.com:0"));
  assert(!is_valid_http_url("https://photos.example.com:65536"));
  assert(!is_valid_http_url("https://"));
  assert(format_photo_age(2026, 4, 21, 2026, 4, 21) == "today");
  assert(format_photo_age(2026, 4, 1, 2026, 4, 21) == "20 days ago");
  assert(format_photo_date_full(2026, 4, 21) == "21 April, 2026");
  assert(format_photo_date_full(2026, 1, 1) == "1 January, 2026");
  assert(format_photo_date_month_day_year(2026, 1, 1) == "January 1, 2026");
  int shifted_year = 0;
  int shifted_month = 0;
  int shifted_day = 0;
  civil_from_days(days_from_civil(2026, 3, 1) - 2, shifted_year, shifted_month, shifted_day);
  assert(shifted_year == 2026);
  assert(shifted_month == 2);
  assert(shifted_day == 27);
}

static void test_duration_helpers() {
  assert(parse_duration_option_seconds("10 seconds", 15, 10, 600) == 10);
  assert(parse_duration_option_seconds("15 seconds", 15, 10, 600) == 15);
  assert(parse_duration_option_seconds("1 minute", 15, 10, 600) == 60);
  assert(parse_duration_option_seconds("2 minutes", 15, 10, 600) == 120);
  assert(parse_duration_option_seconds("10 minutes", 15, 10, 600) == 600);
  assert(parse_duration_option_seconds("5 seconds", 15, 10, 600) == 10);
  assert(parse_duration_option_seconds("20 minutes", 15, 10, 600) == 600);
  assert(parse_duration_option_seconds("", 15, 10, 600) == 15);
}

static void test_immich_body_helpers() {
  ImmichDateRange range = resolve_immich_date_filter(
      true, "Relative Range", 1, "Months", true, 2026, 3, 31, "", "");
  assert(range.from == "2026-02-28");
  assert(range.to == "2026-03-31");
  assert(immich_format_iso_date_offset(2026, 1, 1, -2) == "2025-12-30");
  assert(immich_format_iso_date_offset(2026, 12, 31, 2) == "2027-01-02");
  std::string csv;
  append_csv_value(csv, "a");
  append_csv_value(csv, "b");
  append_csv_value(csv, "c");
  assert(csv == "a,b,c");
  assert(csv_value_at(csv, 0) == "a");
  assert(csv_value_at(csv, 2) == "c");
  assert(csv_value_at(csv, 3).empty());
  assert(!range.relative_skipped_for_invalid_time);
  assert(build_immich_date_filter_extra(range) ==
         "\"takenAfter\":\"2026-02-28T00:00:00.000Z\","
         "\"takenBefore\":\"2026-03-31T23:59:59.999Z\"");

  ImmichDateRange skipped = resolve_immich_date_filter(
      true, "Relative Range", 2, "Years", false, 0, 0, 0, "", "");
  assert(skipped.relative_skipped_for_invalid_time);
  assert(skipped.from.empty());
  assert(skipped.to.empty());

  ImmichDateRange fixed = resolve_immich_date_filter(
      true, "Fixed Range", 1, "Months", true, 2026, 4, 21,
      "2024-05-01", "2024-05-31");

  assert(build_uuid_json_array(" a, b ,, c ") == "[\"a\",\"b\",\"c\"]");
  assert(immich_source_has_required_ids("All Photos", "", "", ""));
  assert(immich_source_has_required_ids("Favorites", "", "", ""));
  assert(immich_source_has_required_ids("Memories", "", "", ""));
  assert(immich_source_has_required_ids("Album", " a ", "", ""));
  assert(!immich_source_has_required_ids("Album", " , ", "", ""));
  assert(immich_source_has_required_ids("Person", "", " p1 ", ""));
  assert(!immich_source_has_required_ids("Person", "", "", ""));
  assert(immich_source_has_required_ids("Tag", "", "", " t1,t2 "));
  assert(!immich_source_has_required_ids("Tag", "", "", " , "));
  assert(pick_one_uuid_from_csv(" a, b ,, c ") == "a");
  int album_order_index = 0;
  assert(pick_album_id_for_metadata_search(" a, b, c ", "Album list order", album_order_index) == "a");
  assert(album_order_index == 1);
  assert(pick_album_id_for_metadata_search(" a, b, c ", "Album list order", album_order_index) == "b");
  assert(album_order_index == 2);
  assert(pick_album_id_for_metadata_search(" a, b, c ", "Album list order", album_order_index) == "c");
  assert(album_order_index == 0);
  album_order_index = 9;
  assert(pick_album_id_for_metadata_search(" a, b ", "Album list order", album_order_index) == "a");
  assert(album_order_index == 1);
  assert(pick_album_id_for_metadata_search(" , , ", "Album list order", album_order_index).empty());
  assert(album_order_index == 0);
  album_order_index = 1;
  assert(pick_album_id_for_metadata_search(" a, b, c ", "Random albums", album_order_index) == "a");
  assert(album_order_index == 1);
  assert(build_immich_search_body(1, true, "Favorites", "", "", "").find("\"isFavorite\":true") !=
         std::string::npos);
  assert(build_immich_search_body(1, true, "All Photos", "", "", "").find("\"visibility\":\"timeline\"") !=
         std::string::npos);
  assert(build_immich_search_body(1, false, "Person", "", "p1,p2", "").find("\"personIds\":[\"p1\"]") !=
         std::string::npos);
  assert(build_immich_search_body(1, false, "Tag", "", "", "t1,t2").find("\"tagIds\":[\"t1\",\"t2\"]") !=
         std::string::npos);
  assert(immich_metadata_page_for_total(0) == 1);
  assert(immich_metadata_page_for_total(848) == 1);
  assert(immich_metadata_page_for_total(848, 5) <= 170);
  assert(!immich_source_uses_metadata_search("All Photos"));
  assert(!immich_source_uses_metadata_search("Favorites"));
  assert(immich_source_uses_metadata_search("Album"));
  assert(immich_source_uses_metadata_search("Person"));
  assert(immich_source_uses_metadata_search("Tag"));
  std::string album_metadata = build_immich_metadata_search_body(
      7, 5, true, "Album", "album-a", "", "", "\"takenAfter\":\"2026-01-01T00:00:00.000Z\"");
  assert(album_metadata.find("\"page\":7") != std::string::npos);
  assert(album_metadata.find("\"size\":5") != std::string::npos);
  assert(album_metadata.find("\"visibility\":\"timeline\"") != std::string::npos);
  assert(album_metadata.find("\"albumIds\":[\"album-a\"]") != std::string::npos);
  assert(album_metadata.find("\"withPeople\":true") != std::string::npos);
  assert(album_metadata.find("\"takenAfter\":\"2026-01-01T00:00:00.000Z\"") !=
         std::string::npos);
  assert(build_immich_metadata_search_body(2, 1, true, "All Photos", "", "", "")
             .find("\"page\":2") != std::string::npos);
  assert(build_immich_metadata_search_body(3, 1, true, "Favorites", "", "", "")
             .find("\"isFavorite\":true") != std::string::npos);
  assert(build_immich_metadata_search_body(1, 1, false, "Person", "", "p1", "")
             .find("\"personIds\":[\"p1\"]") != std::string::npos);
  assert(build_immich_metadata_search_body(1, 1, false, "Tag", "", "", "t1,t2")
             .find("\"tagIds\":[\"t1\",\"t2\"]") != std::string::npos);
  std::string album_statistics = build_immich_statistics_search_body(
      "Album", "album-a", "", "", "\"takenAfter\":\"2026-01-01T00:00:00.000Z\"");
  assert(album_statistics.find("\"type\":\"IMAGE\"") != std::string::npos);
  assert(album_statistics.find("\"visibility\":\"timeline\"") != std::string::npos);
  assert(album_statistics.find("\"albumIds\":[\"album-a\"]") != std::string::npos);
  assert(album_statistics.find("\"takenAfter\":\"2026-01-01T00:00:00.000Z\"") !=
         std::string::npos);
  assert(album_statistics.find("\"page\"") == std::string::npos);
  assert(album_statistics.find("\"size\"") == std::string::npos);
  assert(build_immich_statistics_search_body("Person", "", "p1", "")
             .find("\"personIds\":[\"p1\"]") != std::string::npos);
  assert(build_immich_statistics_search_body("Tag", "", "", "t1,t2")
             .find("\"tagIds\":[\"t1\",\"t2\"]") != std::string::npos);

  std::vector<ImmichTimelineBucketInfo> large_album_buckets = {
      {"2026-05-01", 848},
      {"2026-04-01", 12},
  };
  ImmichTimelineBucketChoice bucket =
      pick_immich_timeline_bucket_from_choices(large_album_buckets);
  assert(bucket.time_bucket == "2026-05-01");
  assert(bucket.count == 848);
  assert(bucket.page == 1);
  assert(immich_album_page_for_count(848) == 1);
  assert(immich_album_page_for_count(848, 16) <= 53);

  std::vector<ImmichTimelineAssetCandidate> timeline_page = {
      {"video", false, true, 1.0f},
      {"portrait", true, true, 0.75f},
      {"landscape", true, true, 1.5f},
  };
  assert(pick_immich_timeline_asset_id_from_candidates(timeline_page, "Any") == "portrait");
  assert(pick_immich_timeline_asset_id_from_candidates(timeline_page, "Portrait Only") == "portrait");
  assert(pick_immich_timeline_asset_id_from_candidates(timeline_page, "Landscape Only") == "landscape");
  assert(pick_immich_timeline_asset_id_from_candidates({}, "Any").empty());
  assert(pick_immich_timeline_asset_id_from_candidates({{"no-ratio", true, false, 0.0f}},
                                                       "Portrait Only").empty());
}

static void test_immich_request_state() {
  ImmichRequestState state;
  assert(!state.cooldown_active(100));
  assert(state.retry_delay_ms == 2000);

  state.begin_memory_search();
  assert(state.memory_window_offset == -2);
  state.add_memory_image("asset-a");
  state.add_memory_image("");
  state.add_memory_image("asset-b");
  assert(state.memory_image_count == 2);
  assert(state.select_memory_image(1));
  assert(state.memory_asset_id == "asset-b");
  assert(!state.select_memory_image(2));
  assert(state.advance_memory_window());
  assert(state.memory_window_offset == -1);

  assert(state.register_request_error() == 1);
  assert(state.prepare_retry_delay() == 2000);
  assert(state.register_request_error() == 2);
  assert(state.prepare_retry_delay() == 5000);
  assert(state.retry_available(3));
  assert(state.register_request_error() == 3);
  assert(!state.retry_available(3));
  assert(state.prepare_retry_delay() == 10000);

  state.reset();
  assert(state.register_fetch_failure(1000) == 3000);
  assert(state.cooldown_active(3999));
  assert(!state.cooldown_active(4000));
  assert(state.register_fetch_failure(5000) == 3000);
  assert(state.register_fetch_failure(9000) == 7000);
  assert(state.consecutive_failures == 3);

  state.register_success();
  assert(state.consecutive_failures == 0);
  assert(state.api_retries == 0);
  assert(!state.cooldown_active(9001));

  state.record_http_failure(503, 10000);
  assert(state.last_http_status == 503);
  assert(state.failure_window_started_ms == 10000);
  assert(state.cooldown_active(39999));
  state.reset_retries_and_pause(50000, 2500);
  assert(state.api_retries == 0);
  assert(state.cooldown_active(52499));

  state.reset();
  for (int i = 0; i < 4; i++) state.register_download_failure(60000 + i);
  assert(state.consecutive_failures == 4);
  assert(state.retry_cooldown_until_ms == 70003);
}

static SlotMeta make_slot(const std::string &asset_id, bool portrait) {
  SlotMeta meta;
  meta.asset_id = asset_id;
  meta.pending_asset_id = asset_id;
  meta.image_url = "https://example.test/" + asset_id;
  meta.datetime = "2026-04-21T12:34:56";
  meta.is_portrait = portrait;
  return meta;
}

static CompanionMeta make_companion(const std::string &asset_id) {
  CompanionMeta companion;
  companion.asset_id = asset_id;
  companion.image_url = "https://example.test/" + asset_id;
  companion.date = "date of " + asset_id;
  return companion;
}

static std::string taken_range(const std::string &from, const std::string &to) {
  return "\"takenAfter\":\"" + from + "T00:00:00.000Z\",\"takenBefore\":\"" + to +
         "T23:59:59.999Z\"";
}

static void test_companion_search_steps() {
  const std::string day = "2024-05-10T18:30:00.000Z";
  std::string extra;

  // No date filter: same day, a week either side, then any date twice.
  ImmichDateRange open;
  assert(next_immich_companion_step(0, day, open, false, extra) == 0);
  assert(extra == taken_range("2024-05-10", "2024-05-10"));
  assert(next_immich_companion_step(1, day, open, false, extra) == 1);
  assert(extra == taken_range("2024-05-03", "2024-05-17"));
  assert(next_immich_companion_step(2, day, open, false, extra) == 2);
  assert(extra.empty());
  assert(next_immich_companion_step(3, day, open, false, extra) == 3);
  assert(next_immich_companion_step(4, day, open, false, extra) == -1);

  // Every step stays inside the date filter.
  ImmichDateRange fixed;
  fixed.from = "2024-05-08";
  fixed.to = "2024-05-31";
  assert(next_immich_companion_step(0, day, fixed, false, extra) == 0);
  assert(extra == taken_range("2024-05-10", "2024-05-10"));
  assert(next_immich_companion_step(1, day, fixed, false, extra) == 1);
  assert(extra == taken_range("2024-05-08", "2024-05-17"));
  assert(next_immich_companion_step(2, day, fixed, false, extra) == 2);
  assert(extra == taken_range("2024-05-08", "2024-05-31"));

  // Steps with no dates left are skipped, as are both dated steps without a date.
  fixed.from = "2024-05-12";
  assert(next_immich_companion_step(0, day, fixed, false, extra) == 1);
  assert(extra == taken_range("2024-05-12", "2024-05-17"));
  assert(next_immich_companion_step(0, "", fixed, false, extra) == 2);
  assert(next_immich_companion_step(0, "not a date", fixed, false, extra) == 2);

  // Memories stay near the photo's own date and ignore the date filter.
  assert(next_immich_companion_step(0, day, fixed, true, extra) == 0);
  assert(extra == taken_range("2024-05-10", "2024-05-10"));
  assert(next_immich_companion_step(1, day, fixed, true, extra) == 1);
  assert(extra == taken_range("2024-05-08", "2024-05-12"));
  assert(next_immich_companion_step(2, day, fixed, true, extra) == -1);
  assert(next_immich_companion_step(0, "", fixed, true, extra) == -1);
  // They don't cross into the next or the previous year.
  assert(next_immich_companion_step(1, "2020-12-31", open, true, extra) == 1);
  assert(extra == taken_range("2020-12-29", "2020-12-31"));
  assert(next_immich_companion_step(1, "2021-01-01", open, true, extra) == 1);
  assert(extra == taken_range("2021-01-01", "2021-01-03"));

  // Other photos cross months, leap days and years.
  assert(next_immich_companion_step(1, "2024-03-01", open, false, extra) == 1);
  assert(extra == taken_range("2024-02-23", "2024-03-08"));
  assert(next_immich_companion_step(1, "2023-03-01", open, false, extra) == 1);
  assert(extra == taken_range("2023-02-22", "2023-03-08"));
  assert(next_immich_companion_step(1, "2024-12-30", open, false, extra) == 1);
  assert(extra == taken_range("2024-12-23", "2025-01-06"));
  // A filter with only one end.
  ImmichDateRange from_only;
  from_only.from = "2024-05-09";
  assert(next_immich_companion_step(1, day, from_only, false, extra) == 1);
  assert(extra == taken_range("2024-05-09", "2024-05-17"));
  assert(next_immich_companion_step(2, day, from_only, false, extra) == 2);
  assert(extra == "\"takenAfter\":\"2024-05-09T00:00:00.000Z\"");
}

static void test_companion_pick() {
  const std::vector<ImmichCompanionCandidate> photos = {
      {"primary", true}, {"landscape", false}, {"", true}, {"seen", true}, {"fresh", true}};
  bool repeat = true;
  assert(pick_immich_companion_index(photos, "primary", {}, repeat) == 3);
  assert(!repeat);
  assert(pick_immich_companion_index(photos, "primary", {"seen"}, repeat) == 4);
  assert(!repeat);
  // Only photos to avoid fit: reported as a repeat, and never the same photo twice.
  assert(pick_immich_companion_index(photos, "primary", {"seen", "fresh"}, repeat) == 3);
  assert(repeat);
  assert(pick_immich_companion_index({{"primary", true}, {"landscape", false}}, "primary", {}, repeat) == -1);
  assert(!repeat);
  assert(pick_immich_companion_index({}, "primary", {}, repeat) == -1);
}

static void test_slideshow_slot_actions() {
  SlotFlags flags;
  int noncritical_count = 0;
  int retries = 2;
  bool displayed = false;
  DisplayMeta current;
  PortraitState portrait;
  int companion_slot = -1;
  std::string search_datetime;
  std::string primary_asset_id;

  SlotMeta active = make_slot("landscape", false);
  flags.fetch_in_flight[0] = true;
  SlideshowAction action = SlideshowController::handle_slot_download_finished(
      0, active, flags, noncritical_count, retries, 0, true, displayed, current,
      portrait, companion_slot, -1, search_datetime, primary_asset_id);
  assert(action == SLIDESHOW_ACTION_DISPLAY_CURRENT);
  assert(active.ready);
  assert(displayed);
  assert(current.asset_id == "landscape");
  assert(!flags.fetch_in_flight[0]);
  assert(retries == 0);

  displayed = false;
  current = DisplayMeta{};
  SlotMeta active_portrait = make_slot("portrait-active", true);
  action = SlideshowController::handle_slot_download_finished(
      1, active_portrait, flags, noncritical_count, retries, 1, true, displayed, current,
      portrait, companion_slot, -1, search_datetime, primary_asset_id);
  assert(action == SLIDESHOW_ACTION_START_ACTIVE_PAIR);
  assert(!displayed);
  assert(current.asset_id == "portrait-active");

  SlotMeta queued_portrait = make_slot("portrait-prefetch", true);
  action = SlideshowController::handle_slot_download_finished(
      2, queued_portrait, flags, noncritical_count, retries, 0, true, displayed, current,
      portrait, companion_slot, -1, search_datetime, primary_asset_id);
  assert(action == SLIDESHOW_ACTION_FETCH_COMPANION);
  assert(companion_slot == 2);
  assert(search_datetime == queued_portrait.datetime);
  assert(primary_asset_id == queued_portrait.asset_id);

  // A new photo in the same slot is searched for again.
  SlotMeta next_portrait = make_slot("portrait-prefetch-2", true);
  action = SlideshowController::handle_slot_download_finished(
      2, next_portrait, flags, noncritical_count, retries, 0, true, displayed, current,
      portrait, companion_slot, -1, search_datetime, primary_asset_id);
  assert(action == SLIDESHOW_ACTION_FETCH_COMPANION);
  assert(primary_asset_id == next_portrait.asset_id);

  // A prefetched photo doesn't take over the active photo's running search.
  portrait.workflow_busy = true;
  companion_slot = 0;
  primary_asset_id = "active-search";
  action = SlideshowController::handle_slot_download_finished(
      2, queued_portrait, flags, noncritical_count, retries, 0, true, displayed, current,
      portrait, companion_slot, -1, search_datetime, primary_asset_id);
  assert(action == SLIDESHOW_ACTION_PREFETCH);
  assert(companion_slot == 0);
  assert(primary_asset_id == "active-search");
  portrait.workflow_busy = false;

  // A photo already known to have no companion is shown alone at once.
  SlotMeta alone = make_slot("alone", true);
  alone.no_companion = true;
  displayed = false;
  action = SlideshowController::handle_slot_download_finished(
      0, alone, flags, noncritical_count, retries, 0, true, displayed, current,
      portrait, companion_slot, -1, search_datetime, primary_asset_id);
  assert(action == SLIDESHOW_ACTION_DISPLAY_CURRENT);
  assert(displayed);

  SlotMeta stale = make_slot("new", false);
  stale.pending_asset_id = "old";
  flags.fetch_in_flight[0] = true;
  action = SlideshowController::handle_slot_download_finished(
      0, stale, flags, noncritical_count, retries, 0, true, displayed, current,
      portrait, companion_slot, -1, search_datetime, primary_asset_id);
  assert(action == SLIDESHOW_ACTION_NONE);
  assert(!stale.ready);
  assert(!flags.fetch_in_flight[0]);
}

static void test_fetch_queue_and_error_handling() {
  SlotMeta slot0 = make_slot("active", false);
  SlotMeta slot1 = make_slot("next", false);
  SlotMeta slot2 = make_slot("next-next", false);
  slot0.ready = true;
  slot1.ready = false;
  slot2.ready = false;

  SlotFlags flags;
  flags.fetch_in_flight[2] = true;
  FetchQueue queue;
  assert(SlideshowController::enqueue_prefetch_slots(queue, 0, slot0, slot1, slot2, flags, 1234));
  FetchJob job;
  assert(queue.pop(job));
  assert(job.kind == FETCH_JOB_SLOT);
  assert(job.slot == 1);
  assert(job.priority == 20);
  assert(job.queued_ms == 1234);
  assert(queue.empty());

  int noncritical_count = 1;
  std::string reason;
  int last_downloaded = -1;
  flags.fetch_in_flight[1] = true;
  flags.fetch_started_ms[1] = 4321;
  flags.noncritical_update[1] = true;
  SlideshowController::handle_slot_download_error(
      1, flags, noncritical_count, reason, last_downloaded, "slot1 image error");
  assert(!flags.fetch_in_flight[1]);
  assert(flags.fetch_started_ms[1] == 0);
  assert(!flags.noncritical_update[1]);
  assert(noncritical_count == 0);
  assert(reason == "slot1 image error");
  assert(last_downloaded == 1);
}

static void test_slideshow_component_commands() {
  EspFrameSlideshow slideshow;
  assert(!slideshow.has_command());
  slideshow.state().slot0 = make_slot("state-owned", false);
  slideshow.state().active_slot = 2;
  slideshow.state().portrait.workflow_busy = true;
  assert(slideshow.emit_command(SLIDESHOW_COMMAND_DISPLAY_CURRENT, 2));
  slideshow.reset_state();
  assert(slideshow.state().slot0.asset_id.empty());
  assert(slideshow.state().active_slot == 0);
  assert(!slideshow.state().portrait.workflow_busy);
  assert(!slideshow.has_command());

  assert(slideshow.emit_command(SLIDESHOW_COMMAND_DISPLAY_CURRENT, 1));
  assert(slideshow.emit_action(SLIDESHOW_ACTION_PREFETCH, 2));
  assert(slideshow.command_count() == 2);

  SlideshowCommand cmd;
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_DISPLAY_CURRENT);
  assert(cmd.slot == 1);
  assert(cmd.delay_ms == 0);

  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_PREFETCH_AFTER_DELAY);
  assert(cmd.slot == 2);
  assert(cmd.delay_ms == 500);
  assert(!slideshow.has_command());

  SlotFlags flags;
  int noncritical_count = 0;
  int retries = 1;
  bool displayed = false;
  DisplayMeta current;
  PortraitState portrait;
  int companion_slot = -1;
  std::string search_datetime;
  std::string primary_asset_id;
  SlotMeta active = make_slot("active-landscape", false);
  flags.fetch_in_flight[0] = true;

  SlideshowAction action = slideshow.on_slot_download_finished(
      0, active, flags, noncritical_count, retries, 0, true, displayed, current,
      portrait, companion_slot, -1, search_datetime, primary_asset_id);
  assert(action == SLIDESHOW_ACTION_DISPLAY_CURRENT);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_DISPLAY_CURRENT);
  assert(cmd.slot == 0);

  std::string reason;
  int last_downloaded = -1;
  flags.fetch_in_flight[2] = true;
  slideshow.on_slot_download_error(2, flags, noncritical_count, reason, last_downloaded,
                                   "slot2 image error");
  assert(reason == "slot2 image error");
  assert(last_downloaded == 2);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_LOG_DIAG);
  assert(cmd.slot == 2);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_HANDLE_SLOT_DOWNLOAD_ERROR);
  assert(cmd.slot == 2);
  assert(!slideshow.has_command());
}

static void test_slideshow_component_prefetch_and_deferred_updates() {
  EspFrameSlideshow slideshow;
  SlotMeta slot0 = make_slot("active", false);
  SlotMeta slot1 = make_slot("next", false);
  SlotMeta slot2 = make_slot("next-next", false);
  slot0.ready = true;
  slot1.ready = false;
  slot2.ready = false;
  SlotFlags flags;
  FetchQueue queue;
  PortraitState portrait;
  uint32_t last_prefetch = 0;
  int target_slot = 0;
  int preload_slot = -1;
  bool preload_left = false;
  bool preload_right = false;

  bool queued = slideshow.request_prefetch(
      false, false, 1000, last_prefetch, 0, target_slot, slot0, slot1, slot2,
      flags, queue, portrait, true, 0, preload_slot, preload_left, preload_right, true);
  assert(queued);
  assert(target_slot == 1);
  assert(last_prefetch == 1000);
  SlideshowCommand cmd;
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_FETCH_INTO_SLOT);
  assert(cmd.slot == 1);

  queued = slideshow.request_prefetch(
      false, false, 1200, last_prefetch, 0, target_slot, slot0, slot1, slot2,
      flags, queue, portrait, true, 0, preload_slot, preload_left, preload_right, true);
  assert(!queued);
  assert(!slideshow.has_command());

  queued = slideshow.request_prefetch(
      false, false, 2000, last_prefetch, 0, target_slot, slot0, slot1, slot2,
      flags, queue, portrait, false, 0, preload_slot, preload_left, preload_right, true);
  assert(!queued);
  assert(!slideshow.has_command());

  flags.fetch_in_flight[2] = true;
  queued = slideshow.request_prefetch(
      false, false, 2600, last_prefetch, 0, target_slot, slot0, slot1, slot2,
      flags, queue, portrait, true, 0, preload_slot, preload_left, preload_right, true);
  assert(!queued);
  assert(!slideshow.has_command());
  flags.fetch_in_flight[2] = false;

  // A portrait photo shown alone, or from the preload images, doesn't hold up
  // prefetching; a pair download or a queued wider search does.
  slot0.is_portrait = true;
  portrait.right_requested = true;
  assert(!slideshow.request_prefetch(
      false, false, 3600, last_prefetch, 0, target_slot, slot0, slot1, slot2,
      flags, queue, portrait, true, 0, preload_slot, preload_left, preload_right, true));
  portrait.right_requested = false;
  slideshow.widen_companion_search();
  assert(!slideshow.request_prefetch(
      false, false, 3600, last_prefetch, 0, target_slot, slot0, slot1, slot2,
      flags, queue, portrait, true, 0, preload_slot, preload_left, preload_right, true));
  slideshow.state().companion_search_pending = false;
  portrait.no_companion_active = true;
  assert(slideshow.request_prefetch(
      false, false, 3600, last_prefetch, 0, target_slot, slot0, slot1, slot2,
      flags, queue, portrait, true, 0, preload_slot, preload_left, preload_right, true));
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_FETCH_INTO_SLOT);

  // The next photo's companion is known but its pair isn't loaded: load it
  // before fetching another photo, but not over a pair that's on screen.
  SlotMeta next_pair = make_slot("next-pair", true);
  next_pair.ready = true;
  next_pair.companion = make_companion("next-companion");
  portrait.using_preload = true;
  assert(slideshow.request_prefetch(
      false, false, 4600, last_prefetch, 0, target_slot, slot0, next_pair, slot2,
      flags, queue, portrait, true, 0, preload_slot, preload_left, preload_right, true));
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_FETCH_INTO_SLOT);
  assert(preload_slot == -1);
  portrait.using_preload = false;
  assert(slideshow.request_prefetch(
      false, false, 5600, last_prefetch, 0, target_slot, slot0, next_pair, slot2,
      flags, queue, portrait, true, 0, preload_slot, preload_left, preload_right, false));
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_FETCH_INTO_SLOT);
  preload_left = preload_right = true;
  assert(slideshow.request_prefetch(
      false, false, 6600, last_prefetch, 0, target_slot, slot0, next_pair, slot2,
      flags, queue, portrait, true, 0, preload_slot, preload_left, preload_right, true));
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_START_PRELOAD_LEFT);
  assert(cmd.slot == 1);
  assert(preload_slot == 1);
  assert(!preload_left && !preload_right);
  // Once that pair is loaded, prefetching goes on to the photo after it.
  preload_left = preload_right = true;
  assert(slideshow.request_prefetch(
      false, false, 7600, last_prefetch, 0, target_slot, slot0, next_pair, slot2,
      flags, queue, portrait, true, 0, preload_slot, preload_left, preload_right, true));
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_FETCH_INTO_SLOT);
  assert(cmd.slot == 2);

  int noncritical_count = 0;
  bool update = slideshow.request_deferred_slot_update(1, 0, flags, false, noncritical_count);
  assert(update);
  assert(noncritical_count == 1);
  assert(flags.noncritical_update[1]);
  assert(flags.fetch_in_flight[1]);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_UPDATE_SLOT_IMAGE);
  assert(cmd.slot == 1);

  clear_slot_fetch_in_flight(1, flags);
  clear_noncritical(1, flags, noncritical_count);
  update = slideshow.request_deferred_slot_update(2, 0, flags, true, noncritical_count);
  assert(!update);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_PREFETCH_AFTER_DELAY);

  bool preload_in_flight = false;
  update = slideshow.request_preload_left_update(false, preload_in_flight, noncritical_count);
  assert(update);
  assert(preload_in_flight);
  assert(noncritical_count == 1);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_UPDATE_PRELOAD_LEFT);

  update = slideshow.request_preload_right_update(true, preload_in_flight, noncritical_count);
  assert(!update);
  assert(!preload_in_flight);
  assert(noncritical_count == 0);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_PREFETCH_AFTER_DELAY);
}

static void test_slideshow_component_portrait_flow() {
  EspFrameSlideshow slideshow;
  SlotMeta slot0 = make_slot("portrait-active", true);
  slot0.companion = make_companion("companion");
  SlotMeta slot1 = make_slot("slot1", false);
  SlotMeta slot2 = make_slot("slot2", false);
  PortraitState portrait;
  bool displayed = false;
  std::string primary_id;
  std::string companion_url;
  std::string search_datetime;
  int companion_slot = -1;

  bool started = slideshow.start_active_portrait(
      0, slot0, slot1, slot2, portrait, displayed, primary_id, companion_url,
      search_datetime, companion_slot);
  assert(started);
  assert(portrait.workflow_busy);
  assert(portrait.companion_found);
  assert(portrait.left_requested);
  assert(primary_id == "portrait-active");
  assert(companion_url == slot0.companion.image_url);

  SlideshowCommand cmd;
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_START_PORTRAIT_LEFT);
  assert(cmd.slot == 0);

  slideshow.on_portrait_left_finished(portrait);
  assert(portrait.left_ready);
  assert(!portrait.left_requested);
  assert(portrait.right_requested);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_START_PORTRAIT_RIGHT);

  slideshow.on_portrait_right_finished(portrait);
  assert(portrait.right_ready);
  assert(!portrait.right_requested);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_DISPLAY_PORTRAIT_PAIR);

  PortraitState searching;
  SlotMeta no_companion = make_slot("portrait-search", true);
  bool search_started = slideshow.start_active_portrait(
      0, no_companion, slot1, slot2, searching, displayed, primary_id, companion_url,
      search_datetime, companion_slot);
  assert(search_started);
  assert(searching.workflow_busy);
  assert(!searching.companion_found);
  assert(companion_url.empty());
  assert(search_datetime == no_companion.datetime);
  assert(companion_slot == 0);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_DEFER_COMPANION_SEARCH);

  std::string reason;
  slideshow.on_portrait_left_error(searching, reason, displayed);
  assert(reason == "portrait left error");
  assert(displayed);
  assert(!searching.workflow_busy);
  assert(searching.no_companion_active);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_LOG_DIAG);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_DISPLAY_CURRENT);
  slideshow.after_display_current(0, no_companion, slot1, slot2, searching, true, displayed,
                                  companion_slot, false, false);
  assert(!slideshow.has_command());

  PortraitState right_error;
  right_error.workflow_busy = true;
  right_error.companion_found = true;
  right_error.left_ready = true;
  displayed = false;
  slideshow.on_portrait_right_error(right_error, reason, displayed);
  assert(reason == "portrait right error");
  assert(displayed);
  assert(!right_error.workflow_busy);
  assert(right_error.no_companion_active);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_LOG_DIAG);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_DISPLAY_CURRENT);
  slideshow.after_display_current(0, no_companion, slot1, slot2, right_error, true, displayed,
                                  companion_slot, false, false);
  assert(!slideshow.has_command());
}

static void test_slideshow_component_preload_flow() {
  EspFrameSlideshow slideshow;
  SlotMeta slot0 = make_slot("active", false);
  SlotMeta slot1 = make_slot("portrait-preload", true);
  slot1.companion = make_companion("preload-companion");
  SlotMeta slot2 = make_slot("slot2", false);
  bool left_ready = false;
  bool right_ready = false;
  bool preload_in_flight = true;
  int noncritical_count = 1;

  slideshow.on_preload_left_finished(1, slot0, slot1, slot2, left_ready, right_ready,
                                     preload_in_flight, noncritical_count);
  assert(left_ready);
  assert(preload_in_flight);
  assert(noncritical_count == 1);
  SlideshowCommand cmd;
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_START_PRELOAD_RIGHT);
  assert(cmd.slot == 1);

  slideshow.on_preload_right_finished(right_ready, preload_in_flight, noncritical_count);
  assert(right_ready);
  assert(!preload_in_flight);
  assert(noncritical_count == 0);

  std::string reason;
  preload_in_flight = true;
  noncritical_count = 1;
  slideshow.on_preload_left_error(reason, left_ready, preload_in_flight, noncritical_count);
  assert(reason == "portrait preload left error");
  assert(!left_ready);
  assert(!preload_in_flight);
  assert(noncritical_count == 0);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_LOG_DIAG);
}

static void test_slideshow_component_navigation_flow() {
  EspFrameSlideshow slideshow;
  SlotMeta slot0 = make_slot("slot0", false);
  SlotMeta slot1 = make_slot("slot1", false);
  SlotMeta slot2 = make_slot("slot2", true);
  slot0.ready = true;
  slot1.ready = true;
  slot2.ready = true;
  DisplayMeta current;
  copy_slot_to_display(slot0, current);
  DisplayMeta previous;
  PortraitState portrait;
  SlotFlags flags;
  int active_slot = 0;
  int target_slot = 0;
  bool displayed = true;
  uint32_t last_advance = 0;
  int noncritical_count = 0;
  std::string reason;

  slideshow.advance_forward(2000, false, active_slot, target_slot, displayed, last_advance,
                             slot0, slot1, slot2, current, previous, portrait, flags,
                             noncritical_count, true, -1, false, false, reason);
  assert(active_slot == 1);
  assert(displayed);
  assert(previous.valid);
  assert(previous.asset_id == "slot0");
  SlideshowCommand cmd;
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_DISPLAY_CURRENT);
  assert(cmd.slot == 1);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_PREFETCH_AFTER_DELAY);

  slideshow.advance_forward(3000, false, active_slot, target_slot, displayed, last_advance,
                             slot0, slot1, slot2, current, previous, portrait, flags,
                             noncritical_count, true, -1, false, false, reason);
  assert(active_slot == 2);
  assert(!displayed);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_START_ACTIVE_PAIR);
  assert(cmd.slot == 2);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_PREFETCH_AFTER_DELAY);

  slot2.ready = false;
  flags.fetch_in_flight[2] = true;
  flags.fetch_started_ms[2] = 1000;
  slideshow.advance_forward(20000, false, active_slot, target_slot, displayed, last_advance,
                             slot0, slot1, slot2, current, previous, portrait, flags,
                             noncritical_count, true, -1, false, false, reason);
  assert(reason == "h3 stuck slot");
  assert(!flags.fetch_in_flight[2]);
  assert(target_slot == 2);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_ABORT_SLOT_DOWNLOAD);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_LOG_DIAG);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_DEFER_FETCH_INTO_SLOT);
}

static void test_slideshow_component_previous_flow() {
  EspFrameSlideshow slideshow;
  SlotMeta slot0 = make_slot("current", false);
  SlotMeta slot1 = make_slot("slot1", false);
  SlotMeta slot2 = make_slot("slot2", false);
  DisplayMeta current;
  copy_slot_to_display(slot0, current);
  DisplayMeta previous;
  previous.asset_id = "previous";
  previous.image_url = "https://example.test/previous";
  previous.valid = true;
  previous.is_portrait = true;
  previous.datetime = "2025-01-02T03:04:05";
  previous.companion = make_companion("previous-companion");
  PortraitState portrait;
  SlotFlags flags;
  int active_slot = 0;
  bool displayed = true;
  uint32_t last_advance = 100;

  bool shown = slideshow.show_previous(1234, active_slot, displayed, last_advance, slot0, slot1, slot2,
                                       current, previous, portrait, flags);
  assert(shown);
  assert(last_advance == 1234);
  assert(active_slot == 2);
  assert(!displayed);
  assert(current.asset_id == "previous");
  assert(slot2.pending_asset_id == "previous");
  // Going back shows the same pair, not a new companion.
  assert(slot2.is_portrait);
  assert(slot2.datetime == "2025-01-02T03:04:05");
  assert(slot2.companion.asset_id == "previous-companion");
  assert(flags.fetch_in_flight[2]);
  SlideshowCommand cmd;
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_LOAD_PREVIOUS_SLOT);
  assert(cmd.slot == 2);

  DisplayMeta empty_previous;
  slideshow.show_previous(2000, active_slot, displayed, last_advance, slot0, slot1, slot2,
                           current, empty_previous, portrait, flags);
  assert(last_advance == 1234);
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_LOG_NO_PREVIOUS);
}

static void test_slideshow_component_companion_result_flow() {
  EspFrameSlideshow slideshow;
  SlotMeta slot0 = make_slot("active-portrait", true);
  SlotMeta slot1 = make_slot("prefetch-portrait", true);
  SlotMeta slot2 = make_slot("slot2", false);
  PortraitState portrait;
  std::string companion_url;
  int preload_slot = -1;
  bool preload_left_ready = true;
  bool preload_right_ready = true;
  DisplayMeta current;

  bool handled = slideshow.on_companion_found(
      make_companion("companion"), portrait, companion_url, 0, 0,
      slot0, slot1, slot2, preload_slot, preload_left_ready, preload_right_ready, true, current);
  assert(handled);
  assert(portrait.companion_found);
  assert(portrait.left_requested);
  assert(companion_url == "https://example.test/companion");
  assert(slot0.companion.image_url == companion_url);
  assert(current.companion.date == "date of companion");
  SlideshowCommand cmd;
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_START_PORTRAIT_LEFT);
  assert(cmd.slot == 0);

  portrait = PortraitState{};
  companion_url = "";
  handled = slideshow.on_companion_found(
      make_companion("preload-companion"), portrait, companion_url, 1, 0,
      slot0, slot1, slot2, preload_slot, preload_left_ready, preload_right_ready, true, current);
  assert(handled);
  assert(preload_slot == 1);
  assert(!preload_left_ready);
  assert(!preload_right_ready);
  assert(slot1.companion.asset_id == "preload-companion");
  assert(current.companion.asset_id == "companion");
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_START_PRELOAD_LEFT);
  assert(cmd.slot == 1);

  // A companion for the photo after next must not replace the next photo's pair.
  assert(slideshow.on_companion_found(
      make_companion("later"), portrait, companion_url, 2, 0, slot0, slot1, slot2,
      preload_slot, preload_left_ready, preload_right_ready, true, current));
  assert(slot2.companion.asset_id == "later");
  assert(preload_slot == 1);
  assert(!slideshow.has_command());

  // The preload images are on screen, so the next pair must not load into them.
  portrait.using_preload = true;
  preload_slot = -1;
  assert(slideshow.on_companion_found(
      make_companion("later"), portrait, companion_url, 1, 0, slot0, slot1, slot2,
      preload_slot, preload_left_ready, preload_right_ready, true, current));
  assert(slot1.companion.asset_id == "later");
  assert(preload_slot == -1);
  assert(!slideshow.has_command());
  portrait.using_preload = false;
  // Nor while the next photo is still loading over them.
  assert(slideshow.on_companion_found(
      make_companion("later"), portrait, companion_url, 1, 0, slot0, slot1, slot2,
      preload_slot, preload_left_ready, preload_right_ready, false, current));
  assert(!slideshow.has_command());

  bool displayed = false;
  portrait.workflow_busy = true;
  slideshow.handle_companion_not_found(
      portrait, companion_url, 0, 0, slot0, slot1, slot2, displayed, current, false);
  assert(!slot0.no_companion);
  assert(!portrait.companion_found);
  assert(portrait.no_companion_active);
  assert(!portrait.workflow_busy);
  assert(displayed);
  assert(slot0.companion.empty());
  assert(current.companion.empty());
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_DISPLAY_CURRENT);

  slideshow.handle_companion_not_found(
      portrait, companion_url, 1, 0, slot0, slot1, slot2, displayed, current, true);
  assert(slot1.no_companion);
  assert(!slot_wants_pair(slot1, true));
  assert(!slideshow.has_command());
}

static void test_companion_search_state() {
  EspFrameSlideshow slideshow;
  auto &state = slideshow.state();
  state.slot1 = make_slot("portrait", true);
  state.slot1.ready = true;
  state.companion_target_slot = 1;
  state.portrait_primary_asset_id = "portrait";
  assert(!slideshow.companion_search_stale());
  slideshow.widen_companion_search(make_companion("repeat"));
  slideshow.widen_companion_search(make_companion("later-repeat"));
  slideshow.widen_companion_search();
  assert(state.companion_search_step == 3);
  assert(state.companion_search_pending);

  // The first repeat is kept as a last resort and handed over once.
  assert(slideshow.take_companion_repeat().asset_id == "repeat");
  assert(slideshow.take_companion_repeat().empty());

  // The photo was passed, or its slot got another one: the search is dropped.
  state.slot1.ready = false;
  assert(slideshow.companion_search_stale());
  state.slot1 = make_slot("replacement", true);
  state.slot1.ready = true;
  assert(slideshow.companion_search_stale());

  // Activating a photo restarts the search at the same day.
  slideshow.widen_companion_search(make_companion("other-photo's-repeat"));
  state.active_slot = 1;
  assert(slideshow.start_active_portrait(
      1, state.slot0, state.slot1, state.slot2, state.portrait, false,
      state.portrait_primary_asset_id, state.portrait_companion_url,
      state.portrait_search_datetime, state.companion_target_slot));
  assert(state.companion_search_step == 0);
  assert(slideshow.take_companion_repeat().empty());
  assert(!state.companion_search_pending);
  assert(!slideshow.companion_search_stale());

  // Shown photos are remembered once each, the oldest dropped first.
  slideshow.reset_state();
  copy_slot_to_display(make_slot("first", true), state.current_display);
  state.current_display.companion = make_companion("second");
  slideshow.remember_shown();
  assert(slideshow.companion_avoid_ids() == std::vector<std::string>{"first"});
  state.portrait.is_pair = true;
  slideshow.remember_shown();
  assert((slideshow.companion_avoid_ids() == std::vector<std::string>{"first", "second"}));
  state.portrait.is_pair = false;
  // Shown again, so it's the most recent now.
  slideshow.remember_shown();
  for (int i = 0; i < 15; i++) {
    state.current_display.asset_id = "photo" + std::to_string(i);
    slideshow.remember_shown();
  }
  std::vector<std::string> avoid = slideshow.companion_avoid_ids();
  assert(avoid.size() == 16);
  assert(avoid[0] == "first");
  assert(avoid[1] == "photo0");
  assert(avoid[15] == "photo14");
}

// Drives the runtime state the way the YAML does, across several events.
struct FlowState {
  EspFrameSlideshow slideshow;
  SlideshowRuntimeState &s = slideshow.state();
  std::string reason;

  FlowState() {
    s.slot0 = make_slot("a", true);
    s.slot1 = make_slot("b", true);
    s.slot2 = make_slot("c", false);
    s.slot0.ready = s.slot1.ready = s.slot2.ready = true;
    copy_slot_to_display(s.slot0, s.current_display);
  }
  void start_pair() {
    slideshow.start_active_portrait(s.active_slot, s.slot0, s.slot1, s.slot2, s.portrait,
                                    s.active_slot_displayed, s.portrait_primary_asset_id,
                                    s.portrait_companion_url, s.portrait_search_datetime,
                                    s.companion_target_slot);
  }
  void advance() {
    slideshow.advance_forward(5000, false, s.active_slot, s.target_slot, s.active_slot_displayed,
                              s.last_advance_ms, s.slot0, s.slot1, s.slot2, s.current_display,
                              s.previous_display, s.portrait, s.slot_flags,
                              s.noncritical_remote_updates_in_flight, true, s.portrait_preload_slot,
                              s.portrait_preload_left_ready, s.portrait_preload_right_ready, reason);
  }
  bool prefetch(uint32_t now_ms) {
    return slideshow.request_prefetch(
        false, false, now_ms, s.last_prefetch_start_ms, s.active_slot, s.target_slot, s.slot0,
        s.slot1, s.slot2, s.slot_flags, s.fetch_queue, s.portrait, s.active_slot_displayed,
        s.noncritical_remote_updates_in_flight, s.portrait_preload_slot,
        s.portrait_preload_left_ready, s.portrait_preload_right_ready, true);
  }
  // Empties the queue; true if `kind` was in it.
  bool drain(SlideshowCommandKind kind) {
    bool found = false;
    SlideshowCommand cmd;
    while (slideshow.pop_command(cmd)) found |= cmd.kind == kind;
    return found;
  }
};

static void test_leaving_a_loading_pair_aborts_it() {
  FlowState f;
  f.s.slot0.companion = make_companion("a2");
  f.s.slot1.companion = make_companion("b2");
  f.start_pair();
  f.slideshow.on_portrait_left_finished(f.s.portrait);
  assert(f.s.portrait.right_requested);
  f.drain(SLIDESHOW_COMMAND_NONE);

  // First tap: the photo alone, its pair started over. Second tap: the next one.
  f.advance();
  assert(f.s.active_slot == 0 && f.s.active_slot_displayed);
  assert(f.s.last_advance_ms == 5000);
  SlideshowCommand cmd;
  // Aborted here too: if the preloaded pair is shown instead, nothing else would.
  assert(f.slideshow.pop_command(cmd) && cmd.kind == SLIDESHOW_COMMAND_ABORT_PAIR_DOWNLOADS);
  assert(f.slideshow.pop_command(cmd) && cmd.kind == SLIDESHOW_COMMAND_DISPLAY_CURRENT);
  f.start_pair();
  f.drain(SLIDESHOW_COMMAND_NONE);
  f.advance();
  assert(f.s.active_slot == 1);
  // The old pair's images must not count as this photo's.
  assert(f.drain(SLIDESHOW_COMMAND_ABORT_PAIR_DOWNLOADS));

  // Going back mid-pair does the same.
  f.start_pair();
  f.drain(SLIDESHOW_COMMAND_NONE);
  assert(f.slideshow.show_previous(6000, f.s.active_slot, f.s.active_slot_displayed,
                                   f.s.last_advance_ms, f.s.slot0, f.s.slot1, f.s.slot2,
                                   f.s.current_display, f.s.previous_display, f.s.portrait,
                                   f.s.slot_flags));
  assert(f.drain(SLIDESHOW_COMMAND_ABORT_PAIR_DOWNLOADS));
}

static void test_slideshow_never_stays_busy() {
  // An image error while the photo is already up alone must not block advancing.
  for (bool left : {true, false}) {
    FlowState f;
    f.s.active_slot_displayed = true;
    f.s.portrait.workflow_busy = true;
    if (left) f.slideshow.on_portrait_left_error(f.s.portrait, f.reason, f.s.active_slot_displayed);
    else f.slideshow.on_portrait_right_error(f.s.portrait, f.reason, f.s.active_slot_displayed);
    assert(!f.s.portrait.workflow_busy);
    assert(!f.drain(SLIDESHOW_COMMAND_DISPLAY_CURRENT));
  }

  // A pair interrupted by a rotation: the loaded photo is shown, not waited on.
  FlowState f;
  f.start_pair();
  f.slideshow.interrupt_portrait();
  assert(!f.s.portrait.workflow_busy && !f.s.companion_search_pending);
  f.drain(SLIDESHOW_COMMAND_NONE);
  f.advance();
  assert(f.s.active_slot == 0 && f.s.active_slot_displayed);
  assert(f.drain(SLIDESHOW_COMMAND_DISPLAY_CURRENT));
}

static void test_failed_or_skipped_preload_keeps_prefetching() {
  FlowState f;
  f.s.active_slot_displayed = true;
  f.s.slot1.companion = make_companion("b2");
  f.s.slot2.ready = false;
  assert(f.prefetch(1000));
  assert(f.drain(SLIDESHOW_COMMAND_START_PRELOAD_LEFT));
  assert(!f.prefetch(2000));
  f.slideshow.on_preload_left_error(f.reason, f.s.portrait_preload_left_ready,
                                    f.s.preload_noncritical_in_flight,
                                    f.s.noncritical_remote_updates_in_flight);
  assert(f.drain(SLIDESHOW_COMMAND_PREFETCH_AFTER_DELAY));
  // Goes on to the empty slot instead of waiting or trying again.
  assert(f.prefetch(3000));
  assert(f.drain(SLIDESHOW_COMMAND_FETCH_INTO_SLOT));

  // Skipped because the active pair was loading: tried again afterwards.
  FlowState g;
  g.s.active_slot_displayed = true;
  g.s.slot1.companion = make_companion("b2");
  assert(g.prefetch(1000));
  assert(!g.slideshow.request_preload_left_update(true, g.s.preload_noncritical_in_flight,
                                                  g.s.noncritical_remote_updates_in_flight));
  g.drain(SLIDESHOW_COMMAND_NONE);
  assert(g.prefetch(2000));
  assert(g.drain(SLIDESHOW_COMMAND_START_PRELOAD_LEFT));
}

static void test_source_change_drops_old_pair() {
  FlowState f;
  f.s.slot0.companion = make_companion("a2");
  f.s.previous_display.source_id = "old-album";
  f.s.slot1.source_id = "old-album";
  f.start_pair();
  f.drain(SLIDESHOW_COMMAND_NONE);
  f.slideshow.widen_companion_search(make_companion("repeat"));
  f.slideshow.on_source_changed();
  assert(f.drain(SLIDESHOW_COMMAND_ABORT_PAIR_DOWNLOADS));
  assert(!f.s.portrait.workflow_busy);
  assert(f.slideshow.take_companion_repeat().empty());
  // Never sent as, say, a person ID.
  assert(f.s.previous_display.source_id.empty());
  assert(f.s.slot1.source_id.empty());
}

static void test_preloaded_pair_reaches_display() {
  EspFrameSlideshow slideshow;
  auto &state = slideshow.state();
  state.slot1 = make_slot("portrait", true);
  state.slot1.companion = make_companion("companion");
  state.active_slot = 1;
  state.portrait_preload_slot = 1;
  state.portrait_preload_left_ready = true;
  assert(!slideshow.preloaded_pair_ready(1, true));
  state.portrait_preload_right_ready = true;
  assert(slideshow.preloaded_pair_ready(1, true));
  assert(!slideshow.preloaded_pair_ready(1, false));
  assert(!slideshow.preloaded_pair_ready(2, true));

  slideshow.after_display_current(1, state.slot0, state.slot1, state.slot2, state.portrait, true,
                                  state.active_slot_displayed, state.portrait_preload_slot,
                                  state.portrait_preload_left_ready,
                                  state.portrait_preload_right_ready);
  // What the YAML command handler checks before putting the pair on screen.
  assert(state.portrait.using_preload);
  assert(state.portrait.is_pair);
  assert(state.active_slot_displayed);
  SlideshowCommand cmd;
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_DISPLAY_PRELOADED_PAIR);
}

static void test_slideshow_component_display_current_flow() {
  EspFrameSlideshow slideshow;
  SlotMeta slot0 = make_slot("landscape", false);
  SlotMeta slot1 = make_slot("portrait", true);
  SlotMeta slot2 = make_slot("slot2", false);
  PortraitState portrait;
  bool displayed = false;

  bool pair = slideshow.begin_display_current(0, slot0, slot1, slot2, portrait, true, displayed);
  assert(!pair);
  assert(displayed);
  assert(!portrait.workflow_busy);

  displayed = false;
  portrait = PortraitState{};
  portrait.workflow_busy = true;
  int preload_slot = 1;
  pair = slideshow.begin_display_current(1, slot0, slot1, slot2, portrait, true, displayed);
  assert(pair);
  assert(!displayed);
  slideshow.after_display_current(1, slot0, slot1, slot2, portrait, true, displayed,
                                  preload_slot, true, true);
  assert(displayed);
  assert(portrait.is_pair);
  assert(portrait.using_preload);
  assert(preload_slot == -1);
  SlideshowCommand cmd;
  assert(slideshow.pop_command(cmd));
  assert(cmd.kind == SLIDESHOW_COMMAND_DISPLAY_PRELOADED_PAIR);

  bool preload_left = true;
  bool preload_right = true;
  bool preload_in_flight = true;
  int noncritical_count = 1;
  bool cleared = slideshow.clear_preload_for_slot(
      1, preload_slot, preload_left, preload_right, preload_in_flight, noncritical_count);
  assert(!cleared);
  preload_slot = 1;
  cleared = slideshow.clear_preload_for_slot(
      1, preload_slot, preload_left, preload_right, preload_in_flight, noncritical_count);
  assert(cleared);
  assert(preload_slot == -1);
  assert(!preload_left);
  assert(!preload_right);
  assert(!preload_in_flight);
  assert(noncritical_count == 0);
}

static void test_configuration_contract_capabilities() {
  using namespace esphome::espframe::contract;
  static_assert(CONTRACT_VERSION == 2);
  static_assert(API_VERSION == 1);
  static_assert(SETTING_COUNT == 33);
  static_assert(CONFIGURATION_FIELD_COUNT == 49);
  assert(std::string(CAPABILITIES_PATH) == "/espframe/api/v1/capabilities");
  assert(std::string(CONFIGURATION_PATH) == "/espframe/api/v1/configuration");
  const std::string capabilities(CAPABILITIES_JSON);
  assert(capabilities.find("\"contract_version\":2") != std::string::npos);
  assert(capabilities.find("\"backup_versions\":[1]") != std::string::npos);
  assert(capabilities.find("\"legacy_entity_api\":true") != std::string::npos);
  assert(capabilities.find("\"configuration_read\":true") != std::string::npos);
  assert(capabilities.find("\"configuration_write\":true") != std::string::npos);
  assert(capabilities.find("\"configuration_parameter\":\"configuration\"") != std::string::npos);
}

static void test_double_tap_navigation() {
  assert(tap_side_for_x(0, 800) == TAP_SIDE_LEFT);
  assert(tap_side_for_x(399, 800) == TAP_SIDE_LEFT);
  assert(tap_side_for_x(400, 800) == TAP_SIDE_RIGHT);
  assert(tap_side_for_x(799, 800) == TAP_SIDE_RIGHT);

  uint32_t last_ms = 0;
  int last_side = TAP_SIDE_LEFT;

  // Right double tap -> next; the pair is consumed.
  assert(register_short_tap(1000, TAP_SIDE_RIGHT, last_ms, last_side) == TAP_ACTION_NONE);
  assert(register_short_tap(1300, TAP_SIDE_RIGHT, last_ms, last_side) == TAP_ACTION_NEXT);
  assert(last_ms == 0);
  assert(register_short_tap(1500, TAP_SIDE_RIGHT, last_ms, last_side) == TAP_ACTION_NONE);

  // Left double tap -> previous.
  last_ms = 0;
  assert(register_short_tap(5000, TAP_SIDE_LEFT, last_ms, last_side) == TAP_ACTION_NONE);
  assert(register_short_tap(5399, TAP_SIDE_LEFT, last_ms, last_side) == TAP_ACTION_PREVIOUS);

  // Taps on different halves are two single taps; the second starts a new window.
  last_ms = 0;
  assert(register_short_tap(8000, TAP_SIDE_LEFT, last_ms, last_side) == TAP_ACTION_NONE);
  assert(register_short_tap(8200, TAP_SIDE_RIGHT, last_ms, last_side) == TAP_ACTION_NONE);
  assert(register_short_tap(8400, TAP_SIDE_RIGHT, last_ms, last_side) == TAP_ACTION_NEXT);

  // Too slow -> the second tap only starts a new window.
  last_ms = 0;
  assert(register_short_tap(10000, TAP_SIDE_RIGHT, last_ms, last_side) == TAP_ACTION_NONE);
  assert(register_short_tap(10400, TAP_SIDE_RIGHT, last_ms, last_side) == TAP_ACTION_NONE);
  assert(last_ms == 10400);

  // A first tap at millis() == 0 (boot, or the 32-bit wrap) still pairs.
  last_ms = 0;
  assert(register_short_tap(0, TAP_SIDE_RIGHT, last_ms, last_side) == TAP_ACTION_NONE);
  assert(last_ms != 0);
  assert(register_short_tap(200, TAP_SIDE_RIGHT, last_ms, last_side) == TAP_ACTION_NEXT);

  // Across the wrap: first tap just before it, second just after.
  last_ms = 0;
  assert(register_short_tap(0xFFFFFF00u, TAP_SIDE_LEFT, last_ms, last_side) == TAP_ACTION_NONE);
  assert(register_short_tap(0x00000050u, TAP_SIDE_LEFT, last_ms, last_side) == TAP_ACTION_PREVIOUS);
}

static void test_esp32p4_revision_label() {
  assert(std::string(esp32p4_revision_label(0)) == "pre-v3");
  assert(std::string(esp32p4_revision_label(100)) == "pre-v3");
  assert(std::string(esp32p4_revision_label(199)) == "pre-v3");
  assert(std::string(esp32p4_revision_label(300)) == "v3");
  assert(std::string(esp32p4_revision_label(302)) == "v3");
}

// One DQT segment holding 8-bit tables with these ids, in this order.
static std::vector<uint8_t> jpeg_dqt(std::vector<uint8_t> ids) {
  uint16_t len = static_cast<uint16_t>(2 + 65 * ids.size());
  std::vector<uint8_t> d = {0xFF, 0xDB, static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(len & 0xFF)};
  for (uint8_t id : ids) {
    d.push_back(id);
    d.insert(d.end(), 64, 1);
  }
  return d;
}

// One DHT segment with one table: class tc, id th, `codes` codes of length 1..
static std::vector<uint8_t> jpeg_dht(int tc, int th, int codes) {
  std::vector<uint8_t> body = {static_cast<uint8_t>(tc << 4 | th)};
  std::vector<uint8_t> counts(16, 0);
  for (int left = codes, i = 0; left > 0; i = (i + 1) % 16) {
    int n = left > 255 - counts[i] ? 255 - counts[i] : left;
    if (n == 0)
      continue;
    counts[i] = static_cast<uint8_t>(counts[i] + n);
    left -= n;
  }
  body.insert(body.end(), counts.begin(), counts.end());
  body.insert(body.end(), codes, 0);
  uint16_t len = static_cast<uint16_t>(2 + body.size());
  std::vector<uint8_t> d = {0xFF, 0xC4, static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(len & 0xFF)};
  d.insert(d.end(), body.begin(), body.end());
  return d;
}

// Minimal JPEG header: SOI, APP0, `tables` (default: DQT 0 and 1), SOFn, SOS.
// Luma uses quantisation table 0 and both chroma channels table 1.
static std::vector<uint8_t> jpeg_header(uint8_t sof, int w, int h, int ncomp, uint8_t luma_sampling,
                                        uint8_t chroma_sampling = 0x11, int precision = 8,
                                        std::vector<uint8_t> scan_tables = {0x00, 0x11, 0x11},
                                        std::vector<uint8_t> tables = jpeg_dqt({0, 1})) {
  std::vector<uint8_t> d = {0xFF, 0xD8};
  // APP0 (JFIF) segment the probe has to skip.
  d.insert(d.end(), {0xFF, 0xE0, 0x00, 0x07, 'J', 'F', 'I', 'F', 0x00});
  d.insert(d.end(), tables.begin(), tables.end());
  uint16_t len = static_cast<uint16_t>(8 + 3 * ncomp);
  d.insert(d.end(), {0xFF, sof, static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(len & 0xFF),
                     static_cast<uint8_t>(precision), static_cast<uint8_t>(h >> 8), static_cast<uint8_t>(h & 0xFF),
                     static_cast<uint8_t>(w >> 8), static_cast<uint8_t>(w & 0xFF), static_cast<uint8_t>(ncomp)});
  for (int c = 0; c < ncomp; c++) {
    d.insert(d.end(), {static_cast<uint8_t>(c + 1), c == 0 ? luma_sampling : chroma_sampling,
                       static_cast<uint8_t>(c == 0 ? 0 : 1)});
  }
  // SOS: one interleaved scan over every component, with its Huffman tables.
  uint16_t sos_len = static_cast<uint16_t>(6 + 2 * ncomp);
  d.insert(d.end(), {0xFF, 0xDA, static_cast<uint8_t>(sos_len >> 8), static_cast<uint8_t>(sos_len & 0xFF),
                     static_cast<uint8_t>(ncomp)});
  for (int c = 0; c < ncomp; c++) {
    d.insert(d.end(), {static_cast<uint8_t>(c + 1), static_cast<uint8_t>(c < static_cast<int>(scan_tables.size()) ? scan_tables[c] : 0x11)});
  }
  d.insert(d.end(), {0x00, 0x3F, 0x00});
  return d;
}

static std::vector<uint8_t> cat(std::initializer_list<std::vector<uint8_t>> parts) {
  std::vector<uint8_t> d;
  for (const auto &p : parts)
    d.insert(d.end(), p.begin(), p.end());
  return d;
}

static void test_hw_jpeg_helpers() {
  using namespace esphome::remote_image;
  HwJpegInfo info;

  auto baseline444 = jpeg_header(0xC0, 2160, 1440, 3, 0x11);
  assert(hw_jpeg_probe(baseline444.data(), baseline444.size(), &info) == HwJpegProbe::OK);
  assert(info.width == 2160 && info.height == 1440 && info.luma_h == 1 && info.luma_v == 1);

  auto baseline420 = jpeg_header(0xC0, 1921, 1080, 3, 0x22);
  assert(hw_jpeg_probe(baseline420.data(), baseline420.size(), &info) == HwJpegProbe::OK);
  assert(info.luma_h == 2 && info.luma_v == 2);
  auto baseline422 = jpeg_header(0xC0, 100, 100, 3, 0x21);
  assert(hw_jpeg_probe(baseline422.data(), baseline422.size(), &info) == HwJpegProbe::OK);

  // Progressive, extended and arithmetic files go to libjpeg.
  auto progressive = jpeg_header(0xC2, 2160, 1440, 3, 0x11);
  assert(hw_jpeg_probe(progressive.data(), progressive.size(), &info) == HwJpegProbe::PROGRESSIVE);
  auto extended = jpeg_header(0xC1, 2160, 1440, 3, 0x11);
  assert(hw_jpeg_probe(extended.data(), extended.size(), &info) == HwJpegProbe::NOT_BASELINE);
  auto arithmetic = jpeg_header(0xC9, 2160, 1440, 3, 0x11);
  assert(hw_jpeg_probe(arithmetic.data(), arithmetic.size(), &info) == HwJpegProbe::NOT_BASELINE);

  // The hardware decodes luma with Huffman table 0 and both chroma channels
  // with table 1, whatever the scan says. Immich v3 previews give Cr its own
  // table (written as SOF1, caught above); a baseline file with other
  // selectors must fall back too, or it decodes to wrong colours.
  auto cr_own_table = jpeg_header(0xC0, 1440, 1920, 3, 0x11, 0x11, 8, {0x00, 0x11, 0x10});
  assert(hw_jpeg_probe(cr_own_table.data(), cr_own_table.size(), &info) == HwJpegProbe::HUFFMAN_TABLES);
  auto swapped = jpeg_header(0xC0, 1440, 1920, 3, 0x11, 0x11, 8, {0x11, 0x00, 0x00});
  assert(hw_jpeg_probe(swapped.data(), swapped.size(), &info) == HwJpegProbe::HUFFMAN_TABLES);
  auto shared = jpeg_header(0xC0, 1440, 1920, 3, 0x11, 0x11, 8, {0x00, 0x00, 0x00});
  assert(hw_jpeg_probe(shared.data(), shared.size(), &info) == HwJpegProbe::HUFFMAN_TABLES);

  // Greyscale, CMYK, 12-bit and odd sampling too.
  auto grey = jpeg_header(0xC0, 640, 480, 1, 0x11);
  assert(hw_jpeg_probe(grey.data(), grey.size(), &info) == HwJpegProbe::UNSUPPORTED_LAYOUT);
  auto cmyk = jpeg_header(0xC0, 640, 480, 4, 0x11);
  assert(hw_jpeg_probe(cmyk.data(), cmyk.size(), &info) == HwJpegProbe::UNSUPPORTED_LAYOUT);
  auto twelve_bit = jpeg_header(0xC0, 640, 480, 3, 0x11, 0x11, 12);
  assert(hw_jpeg_probe(twelve_bit.data(), twelve_bit.size(), &info) == HwJpegProbe::UNSUPPORTED_LAYOUT);
  auto luma12 = jpeg_header(0xC0, 640, 480, 3, 0x12);
  assert(hw_jpeg_probe(luma12.data(), luma12.size(), &info) == HwJpegProbe::UNSUPPORTED_LAYOUT);
  auto chroma21 = jpeg_header(0xC0, 640, 480, 3, 0x22, 0x21);
  assert(hw_jpeg_probe(chroma21.data(), chroma21.size(), &info) == HwJpegProbe::UNSUPPORTED_LAYOUT);

  // Oversized headers never reach the hardware (32-bit size_t overflow).
  auto huge = jpeg_header(0xC0, 65535, 65535, 3, 0x11);
  assert(hw_jpeg_probe(huge.data(), huge.size(), &info) == HwJpegProbe::TOO_LARGE);
  auto wide = jpeg_header(0xC0, 8200, 100, 3, 0x11);
  assert(hw_jpeg_probe(wide.data(), wide.size(), &info) == HwJpegProbe::TOO_LARGE);
  auto big_area = jpeg_header(0xC0, 8000, 8000, 3, 0x11);
  assert(hw_jpeg_probe(big_area.data(), big_area.size(), &info) == HwJpegProbe::TOO_LARGE);
  auto photo_4k = jpeg_header(0xC0, 3840, 2160, 3, 0x22);
  assert(hw_jpeg_probe(photo_4k.data(), photo_4k.size(), &info) == HwJpegProbe::OK);

  // The driver rejects a width x height that isn't a multiple of 8.
  auto odd_area = jpeg_header(0xC0, 1921, 1081, 3, 0x22);
  assert(hw_jpeg_probe(odd_area.data(), odd_area.size(), &info) == HwJpegProbe::UNSUPPORTED_LAYOUT);

  // Tables: the probe is the only guard in front of the driver's parser,
  // which indexes fixed arrays with the table ids and counts it reads.
  auto all_dht = cat({jpeg_dqt({0, 1}), jpeg_dht(0, 0, 12), jpeg_dht(0, 1, 12), jpeg_dht(1, 0, 162),
                      jpeg_dht(1, 1, 162)});
  auto with_dht = jpeg_header(0xC0, 1440, 1920, 3, 0x11, 0x11, 8, {0x00, 0x11, 0x11}, all_dht);
  assert(hw_jpeg_probe(with_dht.data(), with_dht.size(), &info) == HwJpegProbe::OK);
  auto split_dqt = jpeg_header(0xC0, 1440, 1920, 3, 0x11, 0x11, 8, {0x00, 0x11, 0x11},
                               cat({jpeg_dqt({0}), jpeg_dqt({1})}));
  assert(hw_jpeg_probe(split_dqt.data(), split_dqt.size(), &info) == HwJpegProbe::OK);
  const std::vector<std::vector<uint8_t>> bad_tables = {
      jpeg_dqt({0}),                                        // chroma's table 1 never defined
      jpeg_dqt({0, 2}),                                     // driver loads by position, so 2 is never loaded
      jpeg_dqt({1, 0}),                                     // out of order
      jpeg_dqt({0, 1, 0}),                                  // redefinition counts as a 3rd table
      jpeg_dqt({0, 1, 2, 3, 4}),                            // driver has 4 slots
      jpeg_dqt({0x10, 0x11}),                               // 16-bit tables
      jpeg_dqt({0x0F, 0x01}),                               // id 15
      {},                                                   // no DQT at all
      cat({jpeg_dqt({0, 1}), jpeg_dht(2, 0, 10)}),         // class 2
      cat({jpeg_dqt({0, 1}), jpeg_dht(0, 2, 10)}),         // id 2
      cat({jpeg_dqt({0, 1}), jpeg_dht(0, 0, 13)}),         // too many DC codes
      cat({jpeg_dqt({0, 1}), jpeg_dht(1, 0, 163)}),        // too many AC codes
      cat({jpeg_dqt({0, 1}), jpeg_dht(0, 0, 12), jpeg_dht(1, 0, 162)}),  // slots 1 left stale
  };
  for (const auto &tables : bad_tables) {
    auto f = jpeg_header(0xC0, 1440, 1920, 3, 0x11, 0x11, 8, {0x00, 0x11, 0x11}, tables);
    assert(hw_jpeg_probe(f.data(), f.size(), &info) == HwJpegProbe::BAD_TABLES);
  }
  // A DHT whose counts run past its own segment.
  auto short_dht = jpeg_dht(1, 0, 100);
  short_dht[3] = static_cast<uint8_t>(short_dht[3] - 50);  // segment length says 50 bytes fewer
  short_dht.resize(short_dht.size() - 50);
  auto f_short = jpeg_header(0xC0, 1440, 1920, 3, 0x11, 0x11, 8, {0x00, 0x11, 0x11},
                             cat({jpeg_dqt({0, 1}), short_dht}));
  assert(hw_jpeg_probe(f_short.data(), f_short.size(), &info) == HwJpegProbe::BAD_TABLES);

  // Markers the driver's parser doesn't know (it would read their bodies as
  // markers), fill bytes and standalone markers in the header.
  const std::vector<std::vector<uint8_t>> bad_markers = {
      {0xFF, 0xF0, 0x00, 0x04, 0xFF, 0xC0},  // JPG0 hiding a SOF0 marker
      {0xFF, 0xCC, 0x00, 0x04, 0x00, 0x00},  // DAC
      {0xFF, 0xDC, 0x00, 0x04, 0x00, 0x00},  // DNL
      {0xFF, 0xFF},                          // fill byte
      {0xFF, 0xD0},                          // RST0
      {0xFF, 0x01},                          // TEM
      {0x00},                                // garbage between markers
      {0xFF, 0xDD, 0x00, 0x05, 0, 0, 0},     // DRI with the wrong length
  };
  for (const auto &m : bad_markers) {
    auto f = jpeg_header(0xC0, 1440, 1920, 3, 0x11, 0x11, 8, {0x00, 0x11, 0x11}, cat({jpeg_dqt({0, 1}), m}));
    assert(hw_jpeg_probe(f.data(), f.size(), &info) == HwJpegProbe::UNSUPPORTED_MARKER);
  }
  auto dri = jpeg_header(0xC0, 1440, 1920, 3, 0x11, 0x11, 8, {0x00, 0x11, 0x11},
                         cat({jpeg_dqt({0, 1}), {0xFF, 0xDD, 0x00, 0x04, 0x00, 0x10}, {0xFF, 0xFE, 0x00, 0x03, 'x'}}));
  assert(hw_jpeg_probe(dri.data(), dri.size(), &info) == HwJpegProbe::OK);

  // Header order: a second SOF0, or a scan before any frame.
  auto two_sof = jpeg_header(0xC0, 1440, 1920, 3, 0x11);
  std::vector<uint8_t> sof_seg;
  for (size_t i = 0; i + 1 < two_sof.size(); i++) {
    if (two_sof[i] == 0xFF && two_sof[i + 1] == 0xC0) {
      sof_seg.assign(two_sof.begin() + i, two_sof.begin() + i + 2 + 17);
      two_sof.insert(two_sof.begin() + i, sof_seg.begin(), sof_seg.end());
      break;
    }
  }
  assert(sof_seg.size() == 19);
  assert(hw_jpeg_probe(two_sof.data(), two_sof.size(), &info) == HwJpegProbe::UNSUPPORTED_LAYOUT);
  std::vector<uint8_t> scan_first = {0xFF, 0xD8, 0xFF, 0xDA, 0x00, 0x0C, 3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 0x3F, 0};
  assert(hw_jpeg_probe(scan_first.data(), scan_first.size(), &info) == HwJpegProbe::UNSUPPORTED_MARKER);
  std::vector<uint8_t> eoi_first = {0xFF, 0xD8, 0xFF, 0xD9, 0x00, 0x00};
  assert(hw_jpeg_probe(eoi_first.data(), eoi_first.size(), &info) == HwJpegProbe::TRUNCATED);

  // Not a JPEG, or cut off before the scan.
  const uint8_t png[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A};
  assert(hw_jpeg_probe(png, sizeof(png), &info) == HwJpegProbe::NOT_JPEG);
  auto cut = jpeg_header(0xC0, 2160, 1440, 3, 0x11);
  cut.resize(cut.size() - 4);
  assert(hw_jpeg_probe(cut.data(), cut.size(), &info) == HwJpegProbe::TRUNCATED);
  assert(hw_jpeg_probe(cut.data(), 20, &info) == HwJpegProbe::TRUNCATED);

  // Padding is to 8 x the luma sampling factor, not a fixed 16.
  assert(hw_jpeg_padded(1921, 1) == 1928);
  assert(hw_jpeg_padded(2161, 1) == 2168);
  assert(hw_jpeg_padded(2162, 1) == 2168);
  assert(hw_jpeg_padded(2160, 1) == 2160);
  assert(hw_jpeg_padded(1921, 2) == 1936);
  HwJpegInfo i420{1921, 1081, 2, 2};
  assert(hw_jpeg_yuv444_size(i420) == 1936u * 1088u * 3u);
  HwJpegInfo i444{2160, 1440, 1, 1};
  assert(hw_jpeg_yuv444_size(i444) == 2160u * 1440u * 3u);

  // Full-range (JFIF) conversion: black and white stay pure, not 16..235.
  assert(jfif_ycc_to_rgb565(0, 128, 128) == 0x0000);
  assert(jfif_ycc_to_rgb565(255, 128, 128) == 0xFFFF);
  // Pure red, green and blue round-trip (JFIF RGB->YCbCr of 255,0,0 etc.).
  assert(jfif_ycc_to_rgb565(76, 85, 255) == 0xF800);
  assert(jfif_ycc_to_rgb565(150, 44, 21) == 0x07E0);
  assert(jfif_ycc_to_rgb565(29, 255, 107) == 0x001F);
  // The engine's YUV444 bytes are Cr, Cb, Y.
  const uint8_t red_px[3] = {255, 85, 76};
  assert(hw_yuv444_px_to_rgb565(red_px) == 0xF800);
  const uint8_t blue_px[3] = {107, 255, 29};
  assert(hw_yuv444_px_to_rgb565(blue_px) == 0x001F);
  // 2x2 box average used when downscaling by half or more.
  const uint8_t black_px[3] = {128, 128, 0};
  const uint8_t white_px[3] = {128, 128, 255};
  assert(hw_yuv444_box2_to_rgb565(black_px, white_px, black_px, white_px) ==
         jfif_ycc_to_rgb565(128, 128, 128));
  assert(hw_yuv444_box2_to_rgb565(red_px, red_px, red_px, red_px) == 0xF800);
  // Mid grey.
  assert(jfif_ycc_to_rgb565(128, 128, 128) == ((128 & 0xF8) << 8 | (128 & 0xFC) << 3 | (128 >> 3)));
}

static void test_captive_portal_json() {
  using esphome::captive_portal::append_json_string;
  std::string out;
  append_json_string(out, " a\"b\\c<&\n\x01 \xF0\x9F\x8F\xA1 ");
  assert(out == "\" a\\\"b\\\\c<&\\u000a\\u0001 \xF0\x9F\x8F\xA1 \"");
}

static void test_captive_portal_credentials() {
  using esphome::captive_portal::credentials_error;
  assert(credentials_error("Home", "") == nullptr);
  assert(credentials_error(std::string(32, 'a'), std::string(64, 'b')) == nullptr);
  assert(credentials_error("Home", std::string(63, 'z')) == nullptr);
  assert(std::string(credentials_error("Home", std::string(64, 'z'))) == "password_too_long");
  assert(std::string(credentials_error("", "x")) == "name_missing");
  assert(std::string(credentials_error(std::string(33, 'a'), "")) == "name_too_long");
  assert(std::string(credentials_error("Home", std::string(65, 'b'))) == "password_too_long");
}

static void test_captive_portal_attempt() {
  using esphome::captive_portal::ConnectionAttempt;
  auto state = [](const ConnectionAttempt &attempt) { return std::string(attempt.state()); };
  ConnectionAttempt attempt;
  attempt.on_failure(ConnectionAttempt::REASON_AUTH_FAIL);
  attempt.on_connected();
  assert(state(attempt) == "idle");

  attempt.begin("Home", "password", 4294967295u);
  const std::string name = "\"Home\"";
  assert(attempt.status_json() == R"({"state":"connecting","id":4294967295,"ssid":)" + name + R"(,"lock":1})");
  uint8_t ssid[32] = "Home", password[64] = "password", old_password[64] = "passwor";
  assert(attempt.matches(ssid, password));
  assert(!attempt.matches(ssid, old_password));

  // One failure proves nothing, and a disconnect before a new try isn't one.
  attempt.on_failure(ConnectionAttempt::REASON_4WAY_HANDSHAKE_TIMEOUT);
  for (int i = 0; i < 5; i++) attempt.on_failure(ConnectionAttempt::REASON_ASSOC_LEAVE);
  assert(state(attempt) == "connecting");
  attempt.on_failure(ConnectionAttempt::REASON_AUTH_FAIL);
  assert(state(attempt) == "wrong_password");
  attempt.on_connected();
  assert(state(attempt) == "connected");

  attempt.begin("Home", "password", 2);
  assert(state(attempt) == "connecting");
  attempt.on_failure(ConnectionAttempt::REASON_NO_AP_FOUND);
  attempt.on_failure(ConnectionAttempt::REASON_NO_AP_FOUND);
  assert(state(attempt) == "not_found");

  attempt.begin("Home", "password", 2);
  for (int i = 0; i < 3; i++) attempt.on_failure(200);
  assert(state(attempt) == "connecting");
  attempt.on_failure(200);
  assert(state(attempt) == "failed");

  // The longest values fill the chip's fields with no terminator.
  attempt.begin(std::string(32, 'a'), std::string(64, 'b'), 3);
  assert(attempt.status_json().find('"' + std::string(32, 'a') + '"') != std::string::npos);
  uint8_t full_ssid[32], full_password[64];
  memset(full_ssid, 'a', sizeof(full_ssid));
  memset(full_password, 'b', sizeof(full_password));
  assert(attempt.matches(full_ssid, full_password));
}

int main() {
  test_captive_portal_json();
  test_captive_portal_credentials();
  test_captive_portal_attempt();
  test_date_and_url_helpers();
  test_duration_helpers();
  test_immich_body_helpers();
  test_immich_request_state();
  test_companion_search_steps();
  test_companion_pick();
  test_slideshow_slot_actions();
  test_fetch_queue_and_error_handling();
  test_slideshow_component_commands();
  test_slideshow_component_prefetch_and_deferred_updates();
  test_slideshow_component_portrait_flow();
  test_slideshow_component_preload_flow();
  test_slideshow_component_navigation_flow();
  test_slideshow_component_previous_flow();
  test_slideshow_component_companion_result_flow();
  test_companion_search_state();
  test_preloaded_pair_reaches_display();
  test_leaving_a_loading_pair_aborts_it();
  test_slideshow_never_stays_busy();
  test_failed_or_skipped_preload_keeps_prefetching();
  test_source_change_drops_old_pair();
  test_slideshow_component_display_current_flow();
  test_configuration_contract_capabilities();
  test_double_tap_navigation();
  test_esp32p4_revision_label();
  test_hw_jpeg_helpers();
  std::cout << "espframe helper tests passed\n";
  return 0;
}
