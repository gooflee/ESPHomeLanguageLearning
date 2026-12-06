#pragma once
// MicroSD card sentence manager, BQ27220 battery display, GT911 touch handler,
// and 800x480 e-ink UI renderer for Seeed Studio reTerminal Sticky.
// Supports alternating between Korean (pure-vector Hangul) and Japanese (OpenFont Noto Sans JP)
// with auto-scaling for short, medium, and long (100+ character) sentences.

#include "esphome.h"
#include "esphome/components/i2c/i2c.h"
#include "esphome/components/font/font.h"
#include "hangul_canvas.h"
#include "korean_canvas.h"
#include "japanese_canvas.h"
#include "default_sentences.h"
#include "default_japanese_sentences.h"

#include "esp_vfs_fat.h"
#include "driver/sdspi_host.h"
#include "driver/gpio.h"
#include "sdmmc_cmd.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_sleep.h"
#include <esp_random.h>
#include <dirent.h>
#include <cctype>
#include <cmath>
#include <fstream>
#include <string>
#include <vector>
#include <algorithm>
#include <cstdio>

namespace sticky_korean {

enum class Language {
  KOREAN,
  JAPANESE
};

struct HistoryEntry {
  Language lang;
  std::string sentence;
  int index;
};

struct StickyRtcState {
  uint32_t magic;
  uint8_t last_lang;          // 1 = KOREAN, 2 = JAPANESE
  bool review_mode;
  uint32_t wake_count;
  char curr_sentence[768];    // Currently displayed sentence on e-paper
  uint8_t curr_lang;          // 1 = KOREAN, 2 = JAPANESE
  int curr_index;
  bool curr_show_furigana;    // Whether furigana was shown before sleep
  char prev_sentence[768];    // Previous sentence for UP button history
  uint8_t prev_lang;
  int prev_index;
};

static const uint32_t STICKY_RTC_MAGIC = 0x53544B32;  // "STK2"
static RTC_DATA_ATTR StickyRtcState s_rtc_state = {0, 0, false, 0, {0}, 0, 0, false, {0}, 0, 0};

static const size_t MAX_HISTORY = 40;
static const char *const TAG = "sticky_reader";
static uint32_t last_sentence_change_ms = 0;

class StickySentenceApp {
 public:
  bool review_mode{false};
  int battery_pct{-1};
  int battery_mv{0};
  int battery_ma{0};
  bool battery_charging{false};

  // Korean decks
  std::vector<std::string> korean_main_sentences;
  std::vector<std::string> korean_review_sentences;
  bool korean_using_sd{false};
  int korean_index{0};

  // Japanese decks
  std::vector<std::string> japanese_main_sentences;
  std::vector<std::string> japanese_review_sentences;
  bool japanese_using_sd{false};
  int japanese_index{0};

  // Current active display state
  Language current_lang{Language::KOREAN};
  Language last_chosen_lang{Language::JAPANESE};  // Alternates: next pick will be Korean
  std::string current_sentence;
  bool show_furigana{false};  // Tap card on Japanese sentences to toggle; defaults OFF on each new sentence
  std::vector<HistoryEntry> history;

  static std::string trim_line(const std::string &s) {
    size_t start = 0;
    // Skip UTF-8 BOM if present at start of line
    if (s.size() >= 3 &&
        static_cast<uint8_t>(s[0]) == 0xEF &&
        static_cast<uint8_t>(s[1]) == 0xBB &&
        static_cast<uint8_t>(s[2]) == 0xBF) {
      start = 3;
    }
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
      start++;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
      end--;
    }
    return s.substr(start, end - start);
  }

  static std::string to_lower_ascii(const std::string &s) {
    std::string out = s;
    for (char &c : out) {
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
  }

  // Read BQ27220 fuel gauge (I2C @ 0x55 on i2c_sensor) directly so battery level
  // is available immediately on the very first boot screen as well as periodic updates.
  void update_battery_from_i2c(esphome::i2c::I2CBus *bus) {
    if (bus == nullptr) return;
    uint8_t reg_soc = 0x2C;
    uint8_t raw[2] = {0, 0};
    if (bus->write_readv(0x55, &reg_soc, 1, raw, 2) == esphome::i2c::ERROR_OK) {
      uint16_t soc = static_cast<uint16_t>(raw[0]) | (static_cast<uint16_t>(raw[1]) << 8);
      if (soc <= 100) {
        battery_pct = static_cast<int>(soc);
      }
    }

    uint8_t reg_volt = 0x08;
    if (bus->write_readv(0x55, &reg_volt, 1, raw, 2) == esphome::i2c::ERROR_OK) {
      battery_mv = static_cast<int>(static_cast<uint16_t>(raw[0]) | (static_cast<uint16_t>(raw[1]) << 8));
    }

    uint8_t reg_curr = 0x0C;
    if (bus->write_readv(0x55, &reg_curr, 1, raw, 2) == esphome::i2c::ERROR_OK) {
      int16_t cur = static_cast<int16_t>(static_cast<uint16_t>(raw[0]) | (static_cast<uint16_t>(raw[1]) << 8));
      battery_ma = static_cast<int>(cur);
      battery_charging = (cur > 20);
    }
  }

  bool mount_sd(sdmmc_card_t **out_card) {
    int det_level = gpio_get_level(GPIO_NUM_11);
    ESP_LOGI(TAG, "SD Card Detect (GPIO11): %s (level=%d)",
             det_level == 0 ? "INSERTED" : "NOT DETECTED", det_level);

    // Ensure ePaper Display CS (GPIO15) is deselected (HIGH) and SD power (GPIO10) is ON (HIGH)
    gpio_set_level(GPIO_NUM_15, 1);
    gpio_set_level(GPIO_NUM_10, 1);

    // Enable internal pull-ups on SPI MISO (GPIO12), MOSI (GPIO14), and SD CS (GPIO8)
    gpio_set_pull_mode(GPIO_NUM_12, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(GPIO_NUM_14, GPIO_PULLUP_ONLY);
    gpio_set_pull_mode(GPIO_NUM_8, GPIO_PULLUP_ONLY);

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;     // Shared SPI2 bus initialized by ESPHome spi: component
    host.max_freq_khz = 4000;  // 4 MHz clock for reliable full-duplex MISO over ESP32-S3 GPIO Matrix

    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = GPIO_NUM_8;  // Seeed reTerminal Sticky MicroSD CS pin
    slot_config.host_id = SPI2_HOST;

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 4,
        .allocation_unit_size = 16 * 1024,
    };

    esp_err_t ret = esp_vfs_fat_sdspi_mount("/sdcard", &host, &slot_config, &mount_config, out_card);
    if (ret != ESP_OK) {
      ESP_LOGW(TAG, "esp_vfs_fat_sdspi_mount failed: %s (0x%x)", esp_err_to_name(ret), static_cast<unsigned>(ret));
      return false;
    }
    return (*out_card != nullptr);
  }

  void unmount_sd(sdmmc_card_t *card) {
    if (card != nullptr) {
      esp_vfs_fat_sdcard_unmount("/sdcard", card);
      gpio_set_direction(GPIO_NUM_8, GPIO_MODE_OUTPUT);
      gpio_set_level(GPIO_NUM_8, 1);
    }
  }

  void load_decks_from_sd_or_fallback() {
    korean_main_sentences.clear();
    japanese_main_sentences.clear();

    sdmmc_card_t *card = nullptr;
    if (mount_sd(&card)) {
      std::string kr_main_path = "/sdcard/Korean_sentences.txt";
      std::string kr_rev_path = "/sdcard/Korean_review_sentences.txt";
      std::string jp_main_path = "/sdcard/Japanese_sentences.txt";
      std::string jp_rev_path = "/sdcard/Japanese_review_sentences.txt";

      DIR *dir = opendir("/sdcard");
      if (dir != nullptr) {
        struct dirent *ent;
        while ((ent = readdir(dir)) != nullptr) {
          std::string fname = ent->d_name;
          std::string lower = to_lower_ascii(fname);
          ESP_LOGI(TAG, "MicroSD file: %s", fname.c_str());
          if (lower == "korean_sentences.txt" || lower == "korean_sentences.txt.txt" || lower == "korean~1.txt") {
            kr_main_path = "/sdcard/" + fname;
          } else if (lower == "korean_review_sentences.txt" || lower == "korean_review_sentences.txt.txt") {
            kr_rev_path = "/sdcard/" + fname;
          } else if (lower == "japanese_sentences.txt" || lower == "japanese_sentences.txt.txt" || lower == "japane~1.txt") {
            jp_main_path = "/sdcard/" + fname;
          } else if (lower == "japanese_review_sentences.txt" || lower == "japanese_review_sentences.txt.txt") {
            jp_rev_path = "/sdcard/" + fname;
          }
        }
        closedir(dir);
      }

      // 1. Read Korean main deck
      std::ifstream f_kr_main(kr_main_path.c_str());
      if (f_kr_main.is_open()) {
        std::string line;
        while (std::getline(f_kr_main, line)) {
          std::string cleaned = trim_line(line);
          if (!cleaned.empty()) korean_main_sentences.push_back(cleaned);
        }
        f_kr_main.close();
        ESP_LOGI(TAG, "Read %u Korean sentences from %s",
                 static_cast<unsigned>(korean_main_sentences.size()), kr_main_path.c_str());
      }

      // 2. Read Korean review deck
      std::ifstream f_kr_rev(kr_rev_path.c_str());
      if (f_kr_rev.is_open()) {
        korean_review_sentences.clear();
        std::string line;
        while (std::getline(f_kr_rev, line)) {
          std::string cleaned = trim_line(line);
          if (!cleaned.empty() &&
              std::find(korean_review_sentences.begin(), korean_review_sentences.end(), cleaned) == korean_review_sentences.end()) {
            korean_review_sentences.push_back(cleaned);
          }
        }
        f_kr_rev.close();
        ESP_LOGI(TAG, "Read %u Korean review sentences", static_cast<unsigned>(korean_review_sentences.size()));
      }

      // 3. Read Japanese main deck
      std::ifstream f_jp_main(jp_main_path.c_str());
      if (f_jp_main.is_open()) {
        std::string line;
        while (std::getline(f_jp_main, line)) {
          std::string cleaned = trim_line(line);
          if (!cleaned.empty()) japanese_main_sentences.push_back(cleaned);
        }
        f_jp_main.close();
        ESP_LOGI(TAG, "Read %u Japanese sentences from %s",
                 static_cast<unsigned>(japanese_main_sentences.size()), jp_main_path.c_str());
      }

      // 4. Read Japanese review deck
      std::ifstream f_jp_rev(jp_rev_path.c_str());
      if (f_jp_rev.is_open()) {
        japanese_review_sentences.clear();
        std::string line;
        while (std::getline(f_jp_rev, line)) {
          std::string cleaned = trim_line(line);
          if (!cleaned.empty() &&
              std::find(japanese_review_sentences.begin(), japanese_review_sentences.end(), cleaned) == japanese_review_sentences.end()) {
            japanese_review_sentences.push_back(cleaned);
          }
        }
        f_jp_rev.close();
        ESP_LOGI(TAG, "Read %u Japanese review sentences", static_cast<unsigned>(japanese_review_sentences.size()));
      }

      unmount_sd(card);
    }

    // Set Korean source & fallback
    if (!korean_main_sentences.empty()) {
      korean_using_sd = true;
      ESP_LOGI(TAG, "Korean source: MicroSD [외장] (%u sentences)", static_cast<unsigned>(korean_main_sentences.size()));
    } else {
      korean_using_sd = false;
      korean_main_sentences.reserve(DEFAULT_KOREAN_SENTENCES_COUNT);
      for (size_t i = 0; i < DEFAULT_KOREAN_SENTENCES_COUNT; i++) {
        korean_main_sentences.emplace_back(DEFAULT_KOREAN_SENTENCES[i]);
      }
      ESP_LOGI(TAG, "Korean source: Built-in [내장] (%u sentences)", static_cast<unsigned>(korean_main_sentences.size()));
    }

    // Set Japanese source & fallback
    if (!japanese_main_sentences.empty()) {
      japanese_using_sd = true;
      ESP_LOGI(TAG, "Japanese source: MicroSD [外部] (%u sentences)", static_cast<unsigned>(japanese_main_sentences.size()));
    } else {
      japanese_using_sd = false;
      japanese_main_sentences.reserve(sticky_japanese::DEFAULT_JAPANESE_SENTENCES_COUNT);
      for (size_t i = 0; i < sticky_japanese::DEFAULT_JAPANESE_SENTENCES_COUNT; i++) {
        japanese_main_sentences.emplace_back(sticky_japanese::DEFAULT_JAPANESE_SENTENCES[i]);
      }
      ESP_LOGI(TAG, "Japanese source: Built-in [内部] (%u sentences)", static_cast<unsigned>(japanese_main_sentences.size()));
    }
  }

  void save_review_deck_to_sd(Language lang) {
    sdmmc_card_t *card = nullptr;
    if (!mount_sd(&card)) return;

    if (lang == Language::KOREAN) {
      std::ofstream f_rev("/sdcard/Korean_review_sentences.txt", std::ios::out | std::ios::trunc);
      if (f_rev.is_open()) {
        for (const auto &s : korean_review_sentences) f_rev << s << "\n";
        f_rev.close();
        ESP_LOGI(TAG, "Saved %u Korean review sentences to /sdcard/Korean_review_sentences.txt",
                 static_cast<unsigned>(korean_review_sentences.size()));
      }
    } else {
      std::ofstream f_rev("/sdcard/Japanese_review_sentences.txt", std::ios::out | std::ios::trunc);
      if (f_rev.is_open()) {
        for (const auto &s : japanese_review_sentences) f_rev << s << "\n";
        f_rev.close();
        ESP_LOGI(TAG, "Saved %u Japanese review sentences to /sdcard/Japanese_review_sentences.txt",
                 static_cast<unsigned>(japanese_review_sentences.size()));
      }
    }
    unmount_sd(card);
  }

  const std::vector<std::string> &active_deck(Language lang) const {
    if (lang == Language::KOREAN) {
      return review_mode ? korean_review_sentences : korean_main_sentences;
    } else {
      return review_mode ? japanese_review_sentences : japanese_main_sentences;
    }
  }

  int get_current_index(Language lang) const {
    return (lang == Language::KOREAN) ? korean_index : japanese_index;
  }

  void set_current_index(Language lang, int idx) {
    if (lang == Language::KOREAN) korean_index = idx;
    else japanese_index = idx;
  }

  int pick_random_index(const std::vector<std::string> &deck, const std::string &avoid) const {
    if (deck.size() <= 1) return 0;
    for (int attempt = 0; attempt < 8; attempt++) {
      int idx = static_cast<int>(esp_random() % deck.size());
      if (deck[idx] != avoid) {
        return idx;
      }
    }
    return static_cast<int>(esp_random() % deck.size());
  }

  void sync_rtc_state() const {
    s_rtc_state.magic = STICKY_RTC_MAGIC;
    s_rtc_state.last_lang = (last_chosen_lang == Language::KOREAN) ? 1 : 2;
    s_rtc_state.review_mode = review_mode;

    std::strncpy(s_rtc_state.curr_sentence, current_sentence.c_str(), sizeof(s_rtc_state.curr_sentence) - 1);
    s_rtc_state.curr_sentence[sizeof(s_rtc_state.curr_sentence) - 1] = '\0';
    s_rtc_state.curr_lang = (current_lang == Language::KOREAN) ? 1 : 2;
    s_rtc_state.curr_index = get_current_index(current_lang);
    s_rtc_state.curr_show_furigana = show_furigana;

    if (!history.empty()) {
      const auto &prev = history.back();
      std::strncpy(s_rtc_state.prev_sentence, prev.sentence.c_str(), sizeof(s_rtc_state.prev_sentence) - 1);
      s_rtc_state.prev_sentence[sizeof(s_rtc_state.prev_sentence) - 1] = '\0';
      s_rtc_state.prev_lang = (prev.lang == Language::KOREAN) ? 1 : 2;
      s_rtc_state.prev_index = prev.index;
    } else {
      s_rtc_state.prev_sentence[0] = '\0';
      s_rtc_state.prev_lang = 0;
      s_rtc_state.prev_index = 0;
    }
  }

  void init_on_boot(esphome::i2c::I2CBus *sensor_bus = nullptr) {
    if (sensor_bus != nullptr) {
      update_battery_from_i2c(sensor_bus);
    }

    esp_reset_reason_t reason = esp_reset_reason();
    esp_sleep_wakeup_cause_t wakeup_cause = esp_sleep_get_wakeup_cause();
    show_furigana = false;

    if (reason == ESP_RST_DEEPSLEEP && s_rtc_state.magic == STICKY_RTC_MAGIC) {
      review_mode = s_rtc_state.review_mode;
      last_chosen_lang = (s_rtc_state.last_lang == 2) ? Language::JAPANESE : Language::KOREAN;
      s_rtc_state.wake_count++;

      // Restore previous sentence into history stack if available
      if (s_rtc_state.prev_sentence[0] != '\0') {
        history.push_back({
          (s_rtc_state.prev_lang == 2) ? Language::JAPANESE : Language::KOREAN,
          std::string(s_rtc_state.prev_sentence),
          s_rtc_state.prev_index
        });
      }

      // Restore currently displayed sentence from before deep sleep
      if (s_rtc_state.curr_sentence[0] != '\0') {
        current_lang = (s_rtc_state.curr_lang == 2) ? Language::JAPANESE : Language::KOREAN;
        current_sentence = std::string(s_rtc_state.curr_sentence);
        set_current_index(current_lang, s_rtc_state.curr_index);
      }

      load_decks_from_sd_or_fallback();

      if (wakeup_cause == ESP_SLEEP_WAKEUP_EXT1) {
        uint64_t wake_mask = esp_sleep_get_ext1_wakeup_status();
        ESP_LOGI(TAG, "Deep sleep EXT1 wake #%u (mask=0x%llx, lang=%s, review=%d)",
                 static_cast<unsigned>(s_rtc_state.wake_count),
                 static_cast<unsigned long long>(wake_mask),
                 (current_lang == Language::KOREAN ? "Korean" : "Japanese"),
                 review_mode ? 1 : 0);

        // AI Button (GPIO4): Stay on the SAME sentence and reveal/toggle furigana!
        if ((wake_mask & (1ULL << GPIO_NUM_4)) != 0 && !current_sentence.empty()) {
          if (current_lang == Language::JAPANESE && sticky_japanese::has_furigana(current_sentence)) {
            show_furigana = !s_rtc_state.curr_show_furigana;
          } else {
            show_furigana = false;
          }
          sync_rtc_state();
          ESP_LOGI(TAG, "AI wake: kept current sentence, furigana -> %s", show_furigana ? "ON" : "OFF");
          return;
        }

        // UP Button (GPIO5): Step back to the previous sentence (furigana OFF)
        if ((wake_mask & (1ULL << GPIO_NUM_5)) != 0) {
          prev_sentence();
          return;
        }

        // DOWN Button (GPIO6) or fallback: Advance to next alternating sentence (furigana OFF)
        next_random();
        return;
      }

      ESP_LOGI(TAG, "Deep sleep timer wake #%u (cause=%d, last_lang=%s, review=%d)",
               static_cast<unsigned>(s_rtc_state.wake_count),
               static_cast<int>(wakeup_cause),
               (last_chosen_lang == Language::KOREAN ? "Korean" : "Japanese"),
               review_mode ? 1 : 0);
      next_random();
      return;
    }

    // Cold boot or hardware reset
    s_rtc_state.magic = STICKY_RTC_MAGIC;
    s_rtc_state.last_lang = 2; // Set last to Japanese so first sentence picked on cold boot is Korean
    s_rtc_state.review_mode = false;
    s_rtc_state.wake_count = 0;
    s_rtc_state.curr_sentence[0] = '\0';
    s_rtc_state.curr_lang = 0;
    s_rtc_state.curr_index = 0;
    s_rtc_state.curr_show_furigana = false;
    s_rtc_state.prev_sentence[0] = '\0';
    s_rtc_state.prev_lang = 0;
    s_rtc_state.prev_index = 0;
    last_chosen_lang = Language::JAPANESE;
    review_mode = false;
    ESP_LOGI(TAG, "Cold boot / reset (reason=%d). RTC state initialized.", static_cast<int>(reason));

    load_decks_from_sd_or_fallback();
    next_random();
  }

  // Alternates between Korean and Japanese sentences
  void next_random() {
    uint32_t now_ms = esphome::millis();
    if (last_sentence_change_ms != 0 && (now_ms - last_sentence_change_ms < 500)) {
      return;
    }
    last_sentence_change_ms = now_ms;

    if (!korean_using_sd || !japanese_using_sd) {
      load_decks_from_sd_or_fallback();
    }

    // Determine target language: alternate Korean <-> Japanese
    Language target_lang = (last_chosen_lang == Language::KOREAN) ? Language::JAPANESE : Language::KOREAN;

    const auto &target_deck = active_deck(target_lang);
    Language other_lang = (target_lang == Language::KOREAN) ? Language::JAPANESE : Language::KOREAN;
    const auto &other_deck = active_deck(other_lang);

    // If target language deck is empty (e.g. empty review deck), check other language
    if (target_deck.empty() && !other_deck.empty()) {
      target_lang = other_lang;
    }

    const auto &deck = active_deck(target_lang);
    if (deck.empty()) {
      current_lang = target_lang;
      current_sentence.clear();
      show_furigana = false;
      set_current_index(target_lang, 0);
      sync_rtc_state();
      return;
    }

    // Save previous to history
    if (!current_sentence.empty() && (history.empty() || history.back().sentence != current_sentence)) {
      history.push_back({current_lang, current_sentence, get_current_index(current_lang)});
      if (history.size() > MAX_HISTORY) {
        history.erase(history.begin());
      }
    }

    int idx = pick_random_index(deck, (current_lang == target_lang) ? current_sentence : "");
    current_lang = target_lang;
    last_chosen_lang = target_lang;
    set_current_index(target_lang, idx);
    current_sentence = deck[idx];
    show_furigana = false;
    sync_rtc_state();

    ESP_LOGI(TAG, "Next [%s] sentence [%d/%u]: %s",
             (current_lang == Language::KOREAN ? "Korean" : "Japanese"),
             idx + 1, static_cast<unsigned>(deck.size()), current_sentence.c_str());
  }

  void prev_sentence() {
    if (!history.empty()) {
      HistoryEntry popped = history.back();
      history.pop_back();
      if (!popped.sentence.empty()) {
        current_lang = popped.lang;
        last_chosen_lang = popped.lang;
        current_sentence = popped.sentence;
        show_furigana = false;
        set_current_index(popped.lang, popped.index);
        sync_rtc_state();
        ESP_LOGI(TAG, "Prev [%s] sentence [%d]: %s",
                 (current_lang == Language::KOREAN ? "Korean" : "Japanese"),
                 popped.index + 1, current_sentence.c_str());
        return;
      }
    }

    const auto &deck = active_deck(current_lang);
    if (!deck.empty()) {
      int cur_idx = get_current_index(current_lang);
      int new_idx = (cur_idx - 1 + static_cast<int>(deck.size())) % static_cast<int>(deck.size());
      set_current_index(current_lang, new_idx);
      current_sentence = deck[new_idx];
      show_furigana = false;
      sync_rtc_state();
      ESP_LOGI(TAG, "Prev [%s] sentence [%d/%u]: %s",
               (current_lang == Language::KOREAN ? "Korean" : "Japanese"),
               new_idx + 1, static_cast<unsigned>(deck.size()), current_sentence.c_str());
    }
  }

  void toggle_mode() {
    review_mode = !review_mode;
    s_rtc_state.review_mode = review_mode;
    next_random();
    ESP_LOGI(TAG, "Toggled mode -> %s", review_mode ? "REVIEW" : "ALL");
  }

  void toggle_mark_review() {
    auto &rev_deck = (current_lang == Language::KOREAN) ? korean_review_sentences : japanese_review_sentences;
    const auto &main_deck = (current_lang == Language::KOREAN) ? korean_main_sentences : japanese_main_sentences;

    if (current_sentence.empty() && !main_deck.empty()) {
      int idx = std::max(0, std::min(static_cast<int>(main_deck.size()) - 1, get_current_index(current_lang)));
      current_sentence = main_deck[idx];
    }
    if (current_sentence.empty()) return;

    auto it = std::find(rev_deck.begin(), rev_deck.end(), current_sentence);
    if (it != rev_deck.end()) {
      rev_deck.erase(it);
      ESP_LOGI(TAG, "Unmarked %s review sentence (total=%u)",
               (current_lang == Language::KOREAN ? "Korean" : "Japanese"),
               static_cast<unsigned>(rev_deck.size()));
    } else {
      rev_deck.push_back(current_sentence);
      ESP_LOGI(TAG, "Marked %s review sentence (total=%u)",
               (current_lang == Language::KOREAN ? "Korean" : "Japanese"),
               static_cast<unsigned>(rev_deck.size()));
    }
    save_review_deck_to_sd(current_lang);

    if (review_mode) {
      if (rev_deck.empty()) {
        current_sentence.clear();
        set_current_index(current_lang, 0);
      } else {
        auto cur_it = std::find(rev_deck.begin(), rev_deck.end(), current_sentence);
        if (cur_it != rev_deck.end()) {
          set_current_index(current_lang, static_cast<int>(std::distance(rev_deck.begin(), cur_it)));
        } else {
          int idx = pick_random_index(rev_deck, "");
          set_current_index(current_lang, idx);
          current_sentence = rev_deck[idx];
          show_furigana = false;
        }
      }
    }
    sync_rtc_state();
  }

  void handle_touch(int x, int y) {
    ESP_LOGI(TAG, "Touch input at x=%d, y=%d", x, y);

    // 1. Top Header Bar (y < 76): Tap mode badge / left header to toggle Normal <-> Review mode
    if (y < 76) {
      if (x >= 140 && x <= 480) {
        toggle_mode();
        return;
      }
      next_random();
      return;
    }

    // 2. Bottom Button Bar (y > 410):
    //    - Left ("◀ 이전 / 前へ", x < 260)        -> Previous sentence
    //    - Center ("☆ 복습/復習 保存", 260..540)  -> Toggle mark for review
    //    - Right ("다음 / 次へ ▶", x > 540)       -> Next random sentence
    if (y > 410) {
      if (x < 260) {
        prev_sentence();
      } else if (x <= 540) {
        toggle_mark_review();
      } else {
        next_random();
      }
      return;
    }

    // 3. Main Center Reading Panel (76 <= y <= 410):
    //    - On Japanese sentences with furigana annotations: tap card to toggle furigana ON/OFF
    //    - Otherwise (Korean or plain Japanese): left edge -> prev, center/right -> next
    if (current_lang == Language::JAPANESE && sticky_japanese::has_furigana(current_sentence)) {
      show_furigana = !show_furigana;
      sync_rtc_state();
      ESP_LOGI(TAG, "Toggled Japanese furigana -> %s", show_furigana ? "ON" : "OFF");
      return;
    }
    if (x < 200) {
      prev_sentence();
    } else {
      next_random();
    }
  }

  bool is_current_marked() const {
    if (current_sentence.empty()) return false;
    const auto &rev_deck = (current_lang == Language::KOREAN) ? korean_review_sentences : japanese_review_sentences;
    return std::find(rev_deck.begin(), rev_deck.end(), current_sentence) != rev_deck.end();
  }

  // Draw battery icon + percentage badge in top-right header, returning the left-most X of the badge
  int draw_battery_badge(esphome::display::Display &it, esphome::font::Font *font_ui, int right_edge_x, int top_y) const {
    auto BLACK = esphome::Color::BLACK;
    char pct_buf[24];
    if (battery_pct >= 0 && battery_pct <= 100) {
      if (battery_charging) {
        std::snprintf(pct_buf, sizeof(pct_buf), "+%d%%", battery_pct);
      } else {
        std::snprintf(pct_buf, sizeof(pct_buf), "%d%%", battery_pct);
      }
    } else {
      std::snprintf(pct_buf, sizeof(pct_buf), "--%%");
    }

    int text_w = (font_ui != nullptr) ? sticky_japanese::measure_text_width(font_ui, pct_buf) : 40;
    int icon_w = 34;  // 30px body + 4px positive terminal nub
    int icon_h = 18;
    int gap = 6;
    int total_w = icon_w + gap + text_w + 16;
    int box_x = right_edge_x - total_w;

    // Outer pill border
    it.rectangle(box_x, top_y, total_w, 34, BLACK);
    it.rectangle(box_x + 1, top_y + 1, total_w - 2, 32, BLACK);

    // Battery body outline (30x18) + terminal cap (4x8)
    int bx = box_x + 8;
    int by = top_y + 8;
    it.rectangle(bx, by, 30, icon_h, BLACK);
    it.rectangle(bx + 1, by + 1, 28, icon_h - 2, BLACK);
    it.filled_rectangle(bx + 30, by + 5, 4, 8, BLACK);

    // Battery fill bar proportional to 0..100%
    if (battery_pct > 0) {
      int max_fill_w = 22;
      int fill_w = std::max(2, (std::min(100, battery_pct) * max_fill_w) / 100);
      it.filled_rectangle(bx + 4, by + 4, fill_w, icon_h - 8, BLACK);
    }

    // Percentage text next to battery icon
    if (font_ui != nullptr) {
      it.print(bx + icon_w + gap, top_y + 7, font_ui, BLACK, esphome::display::TextAlign::TOP_LEFT, pct_buf);
    }
    return box_x;
  }

  void render(esphome::display::Display &it,
              esphome::font::Font *font_kr_card = nullptr,
              esphome::font::Font *font_kr_card_small = nullptr,
              esphome::font::Font *font_kr_ui = nullptr,
              esphome::font::Font *font_jp_card = nullptr,
              esphome::font::Font *font_jp_card_small = nullptr,
              esphome::font::Font *font_jp_ui = nullptr,
              esphome::font::Font *font_jp_furi = nullptr,
              esphome::font::Font *font_jp_furi_small = nullptr) const {
    const auto &deck = active_deck(current_lang);
    bool is_marked = is_current_marked();
    const int W = it.get_width();   // 800
    const int H = it.get_height();  // 480

    auto WHITE = esphome::Color::WHITE;
    auto BLACK = esphome::Color::BLACK;
    it.fill(WHITE);

    // Active UI font based on current language
    esphome::font::Font *active_ui_font = (current_lang == Language::KOREAN) ? font_kr_ui : font_jp_ui;

    // ---------------------------------------------------------
    // 1. Top Header Bar (y = 18..58, bottom border at y = 64)
    // ---------------------------------------------------------
    int badge1_w;
    int badge2_x;
    int badge2_w;
    char mode_buf[64];
    int badge3_x;
    int badge3_w;

    if (current_lang == Language::KOREAN) {
      // Badge 1: Korean Title ("한국어 문장")
      int text_w = (font_kr_ui != nullptr) ? sticky_korean_font::measure_text_width(font_kr_ui, "한국어 문장") : 110;
      badge1_w = text_w + 24;
      it.filled_rectangle(24, 18, badge1_w, 34, BLACK);
      if (font_kr_ui != nullptr) {
        it.print(24 + 12, 23, font_kr_ui, WHITE, esphome::display::TextAlign::TOP_LEFT, "한국어 문장");
      }

      // Badge 2: Mode ("전체 모드" or "★ 복습 (N)")
      if (review_mode) {
        std::snprintf(mode_buf, sizeof(mode_buf), "★ 복습 (%u)", static_cast<unsigned>(korean_review_sentences.size()));
      } else {
        std::snprintf(mode_buf, sizeof(mode_buf), "전체 모드");
      }
      badge2_x = 24 + badge1_w + 10;
      int mode_text_w = (font_kr_ui != nullptr) ? sticky_korean_font::measure_text_width(font_kr_ui, mode_buf) : 80;
      badge2_w = mode_text_w + 22;
      if (review_mode) {
        it.filled_rectangle(badge2_x, 18, badge2_w, 34, BLACK);
        if (font_kr_ui != nullptr) {
          it.print(badge2_x + 11, 23, font_kr_ui, WHITE, esphome::display::TextAlign::TOP_LEFT, mode_buf);
        }
      } else {
        it.rectangle(badge2_x, 18, badge2_w, 34, BLACK);
        it.rectangle(badge2_x + 1, 19, badge2_w - 2, 32, BLACK);
        if (font_kr_ui != nullptr) {
          it.print(badge2_x + 11, 23, font_kr_ui, BLACK, esphome::display::TextAlign::TOP_LEFT, mode_buf);
        }
      }

      // Badge 3: Source ("[외장]" or "[내장]")
      const char *src_label = korean_using_sd ? "[외장]" : "[내장]";
      badge3_x = badge2_x + badge2_w + 10;
      int src_text_w = (font_kr_ui != nullptr) ? sticky_korean_font::measure_text_width(font_kr_ui, src_label) : 50;
      badge3_w = src_text_w + 16;
      it.rectangle(badge3_x, 20, badge3_w, 30, BLACK);
      if (font_kr_ui != nullptr) {
        it.print(badge3_x + 8, 24, font_kr_ui, BLACK, esphome::display::TextAlign::TOP_LEFT, src_label);
      }

    } else {
      // Badge 1: Japanese Title ("日本語の文")
      int text_w = (font_jp_ui != nullptr) ? sticky_japanese::measure_text_width(font_jp_ui, "日本語の文") : 110;
      badge1_w = text_w + 24;
      it.filled_rectangle(24, 18, badge1_w, 34, BLACK);
      if (font_jp_ui != nullptr) {
        it.print(24 + 12, 23, font_jp_ui, WHITE, esphome::display::TextAlign::TOP_LEFT, "日本語の文");
      }

      // Badge 2: Mode ("全モード" or "★ 復習 (N)")
      if (review_mode) {
        std::snprintf(mode_buf, sizeof(mode_buf), "★ 復習 (%u)", static_cast<unsigned>(japanese_review_sentences.size()));
      } else {
        std::snprintf(mode_buf, sizeof(mode_buf), "全モード");
      }
      badge2_x = 24 + badge1_w + 10;
      int mode_text_w = (font_jp_ui != nullptr) ? sticky_japanese::measure_text_width(font_jp_ui, mode_buf) : 80;
      badge2_w = mode_text_w + 22;
      if (review_mode) {
        it.filled_rectangle(badge2_x, 18, badge2_w, 34, BLACK);
        if (font_jp_ui != nullptr) {
          it.print(badge2_x + 11, 23, font_jp_ui, WHITE, esphome::display::TextAlign::TOP_LEFT, mode_buf);
        }
      } else {
        it.rectangle(badge2_x, 18, badge2_w, 34, BLACK);
        it.rectangle(badge2_x + 1, 19, badge2_w - 2, 32, BLACK);
        if (font_jp_ui != nullptr) {
          it.print(badge2_x + 11, 23, font_jp_ui, BLACK, esphome::display::TextAlign::TOP_LEFT, mode_buf);
        }
      }

      // Badge 3: Source ("[外部]" or "[内部]")
      const char *src_label = japanese_using_sd ? "[外部]" : "[内部]";
      badge3_x = badge2_x + badge2_w + 10;
      int src_text_w = (font_jp_ui != nullptr) ? sticky_japanese::measure_text_width(font_jp_ui, src_label) : 50;
      badge3_w = src_text_w + 16;
      it.rectangle(badge3_x, 20, badge3_w, 30, BLACK);
      if (font_jp_ui != nullptr) {
        it.print(badge3_x + 8, 24, font_jp_ui, BLACK, esphome::display::TextAlign::TOP_LEFT, src_label);
      }
    }

    // Right side of Top Header:
    // (a) Battery Badge on far right (x = W - 24)
    int batt_left_x = draw_battery_badge(it, active_ui_font, W - 24, 18);

    // (b) Counter ("12 / 250") to the left of battery badge
    char counter_buf[48];
    int disp_num = deck.empty() ? 0 : (get_current_index(current_lang) + 1);
    std::snprintf(counter_buf, sizeof(counter_buf), "%d / %u", disp_num, static_cast<unsigned>(deck.size()));
    int counter_w = (active_ui_font != nullptr) ? sticky_japanese::measure_text_width(active_ui_font, counter_buf) : 60;
    int counter_x = batt_left_x - 14 - counter_w;
    if (active_ui_font != nullptr) {
      it.print(counter_x, 24, active_ui_font, BLACK, esphome::display::TextAlign::TOP_LEFT, counter_buf);
    }

    // (c) Optional Star indicator pill to the left of counter
    if (is_marked) {
      if (current_lang == Language::KOREAN) {
        int mark_text_w = (font_kr_ui != nullptr) ? sticky_korean_font::measure_text_width(font_kr_ui, "★ 복습") : 60;
        int mark_w = mark_text_w + 18;
        int mark_x = counter_x - 10 - mark_w;
        if (mark_x > badge3_x + badge3_w + 6) {
          it.filled_rectangle(mark_x, 20, mark_w, 30, BLACK);
          if (font_kr_ui != nullptr) {
            it.print(mark_x + 9, 24, font_kr_ui, WHITE, esphome::display::TextAlign::TOP_LEFT, "★ 복습");
          }
        }
      } else {
        int mark_text_w = (font_jp_ui != nullptr) ? sticky_japanese::measure_text_width(font_jp_ui, "★ 復習") : 60;
        int mark_w = mark_text_w + 18;
        int mark_x = counter_x - 10 - mark_w;
        if (mark_x > badge3_x + badge3_w + 6) {
          it.filled_rectangle(mark_x, 20, mark_w, 30, BLACK);
          if (font_jp_ui != nullptr) {
            it.print(mark_x + 9, 24, font_jp_ui, WHITE, esphome::display::TextAlign::TOP_LEFT, "★ 復習");
          }
        }
      }
    }

    // Header divider line (3px thick)
    it.filled_rectangle(24, 64, W - 48, 3, BLACK);

    // ---------------------------------------------------------
    // 2. Main Center Sentence Reading Panel
    // ---------------------------------------------------------
    const int card_x = 24;
    const int card_y = 82;
    const int card_w = W - 48;
    const int card_h = H - 82 - 74;  // 324px tall

    // 3px bold card border
    it.rectangle(card_x, card_y, card_w, card_h, BLACK);
    it.rectangle(card_x + 1, card_y + 1, card_w - 2, card_h - 2, BLACK);
    it.rectangle(card_x + 2, card_y + 2, card_w - 4, card_h - 4, BLACK);

    int center_x = W / 2;
    int center_y = card_y + card_h / 2;

    if (current_lang == Language::KOREAN) {
      if (deck.empty()) {
        if (font_kr_ui != nullptr) {
          it.print(center_x, center_y - 30, font_kr_ui, BLACK, esphome::display::TextAlign::CENTER, "저장된 복습 문장이 없습니다.");
          it.print(center_x, center_y + 20, font_kr_ui, BLACK, esphome::display::TextAlign::CENTER, "문장에서 (●) 버튼을 눌러 추가하세요.");
        }
      } else {
        sticky_korean_font::draw_korean_sentence_centered(it, font_kr_card, font_kr_card_small, center_x, center_y, current_sentence, BLACK, card_w - 80);
      }
    } else {
      if (deck.empty()) {
        if (font_jp_ui != nullptr) {
          it.print(center_x, center_y - 30, font_jp_ui, BLACK, esphome::display::TextAlign::CENTER, "保存された復習文はありません。");
          it.print(center_x, center_y + 20, font_jp_ui, BLACK, esphome::display::TextAlign::CENTER, "文で (●) ボタンを押して追加してください。");
        }
      } else {
        sticky_japanese::draw_japanese_sentence_centered(
            it, font_jp_card, font_jp_card_small, center_x, center_y, current_sentence, BLACK,
            card_w - 80, show_furigana, font_jp_furi, font_jp_furi_small);

        // Subtle tab on the top-right card border indicating tappable furigana availability/state
        if (font_jp_furi != nullptr && sticky_japanese::has_furigana(current_sentence)) {
          const char *furi_label = "ふりがな";
          int tab_text_w = sticky_japanese::measure_text_width(font_jp_furi, furi_label);
          int tab_w = tab_text_w + 18;
          int tab_h = 24;
          int tab_x = card_x + card_w - tab_w - 14;
          int tab_y = card_y - 11;
          if (show_furigana) {
            it.filled_rectangle(tab_x, tab_y, tab_w, tab_h, BLACK);
            it.print(tab_x + tab_w / 2, tab_y + 3, font_jp_furi, WHITE,
                     esphome::display::TextAlign::TOP_CENTER, furi_label);
          } else {
            it.filled_rectangle(tab_x, tab_y, tab_w, tab_h, WHITE);
            it.rectangle(tab_x, tab_y, tab_w, tab_h, BLACK);
            it.rectangle(tab_x + 1, tab_y + 1, tab_w - 2, tab_h - 2, BLACK);
            it.print(tab_x + tab_w / 2, tab_y + 3, font_jp_furi, BLACK,
                     esphome::display::TextAlign::TOP_CENTER, furi_label);
          }
        }
      }
    }

    // ---------------------------------------------------------
    // 3. Bottom Sticky Physical & Touch Button Bar
    // ---------------------------------------------------------
    it.filled_rectangle(24, H - 58, W - 48, 2, BLACK);

    const int btn_y = H - 48;
    const int btn_h = 34;

    if (current_lang == Language::KOREAN) {
      // Left Button: "◀ 이전 (▲)"
      int prev_text_w = (font_kr_ui != nullptr) ? sticky_korean_font::measure_text_width(font_kr_ui, "◀ 이전 (▲)") : 90;
      int prev_w = prev_text_w + 28;
      it.rectangle(24, btn_y, prev_w, btn_h, BLACK);
      it.rectangle(25, btn_y + 1, prev_w - 2, btn_h - 2, BLACK);
      if (font_kr_ui != nullptr) {
        it.print(24 + 14, btn_y + 6, font_kr_ui, BLACK, esphome::display::TextAlign::TOP_LEFT, "◀ 이전 (▲)");
      }

      // Center Button: "★ 복습 완료 (●)" or "☆ 복습 저장 (●)"
      const char *mark_btn_text = is_marked ? "★ 복습 완료 (●)" : "☆ 복습 저장 (●)";
      int mark_btn_text_w = (font_kr_ui != nullptr) ? sticky_korean_font::measure_text_width(font_kr_ui, mark_btn_text) : 120;
      int mark_btn_w = mark_btn_text_w + 36;
      int mark_btn_x = (W - mark_btn_w) / 2;
      if (is_marked) {
        it.rectangle(mark_btn_x, btn_y, mark_btn_w, btn_h, BLACK);
        it.rectangle(mark_btn_x + 1, btn_y + 1, mark_btn_w - 2, btn_h - 2, BLACK);
        it.rectangle(mark_btn_x + 2, btn_y + 2, mark_btn_w - 4, btn_h - 4, BLACK);
        if (font_kr_ui != nullptr) {
          it.print(mark_btn_x + 18, btn_y + 6, font_kr_ui, BLACK, esphome::display::TextAlign::TOP_LEFT, mark_btn_text);
        }
      } else {
        it.filled_rectangle(mark_btn_x, btn_y, mark_btn_w, btn_h, BLACK);
        if (font_kr_ui != nullptr) {
          it.print(mark_btn_x + 18, btn_y + 6, font_kr_ui, WHITE, esphome::display::TextAlign::TOP_LEFT, mark_btn_text);
        }
      }

      // Right Button: "다음 (▼) ▶"
      int next_text_w = (font_kr_ui != nullptr) ? sticky_korean_font::measure_text_width(font_kr_ui, "다음 (▼) ▶") : 90;
      int next_w = next_text_w + 28;
      int next_x = W - 24 - next_w;
      it.rectangle(next_x, btn_y, next_w, btn_h, BLACK);
      it.rectangle(next_x + 1, btn_y + 1, next_w - 2, btn_h - 2, BLACK);
      if (font_kr_ui != nullptr) {
        it.print(next_x + 14, btn_y + 6, font_kr_ui, BLACK, esphome::display::TextAlign::TOP_LEFT, "다음 (▼) ▶");
      }

    } else {
      // Left Button: "◀ 前へ (▲)"
      int prev_text_w = (font_jp_ui != nullptr) ? sticky_japanese::measure_text_width(font_jp_ui, "◀ 前へ (▲)") : 90;
      int prev_w = prev_text_w + 28;
      it.rectangle(24, btn_y, prev_w, btn_h, BLACK);
      it.rectangle(25, btn_y + 1, prev_w - 2, btn_h - 2, BLACK);
      if (font_jp_ui != nullptr) {
        it.print(24 + 14, btn_y + 6, font_jp_ui, BLACK, esphome::display::TextAlign::TOP_LEFT, "◀ 前へ (▲)");
      }

      // Center Button: "★ 復習 完了 (●)" or "☆ 復習 保存 (●)"
      const char *mark_btn_text = is_marked ? "★ 復習 完了 (●)" : "☆ 復習 保存 (●)";
      int mark_btn_text_w = (font_jp_ui != nullptr) ? sticky_japanese::measure_text_width(font_jp_ui, mark_btn_text) : 120;
      int mark_btn_w = mark_btn_text_w + 36;
      int mark_btn_x = (W - mark_btn_w) / 2;
      if (is_marked) {
        it.rectangle(mark_btn_x, btn_y, mark_btn_w, btn_h, BLACK);
        it.rectangle(mark_btn_x + 1, btn_y + 1, mark_btn_w - 2, btn_h - 2, BLACK);
        it.rectangle(mark_btn_x + 2, btn_y + 2, mark_btn_w - 4, btn_h - 4, BLACK);
        if (font_jp_ui != nullptr) {
          it.print(mark_btn_x + 18, btn_y + 6, font_jp_ui, BLACK, esphome::display::TextAlign::TOP_LEFT, mark_btn_text);
        }
      } else {
        it.filled_rectangle(mark_btn_x, btn_y, mark_btn_w, btn_h, BLACK);
        if (font_jp_ui != nullptr) {
          it.print(mark_btn_x + 18, btn_y + 6, font_jp_ui, WHITE, esphome::display::TextAlign::TOP_LEFT, mark_btn_text);
        }
      }

      // Right Button: "次へ (▼) ▶"
      int next_text_w = (font_jp_ui != nullptr) ? sticky_japanese::measure_text_width(font_jp_ui, "次へ (▼) ▶") : 90;
      int next_w = next_text_w + 28;
      int next_x = W - 24 - next_w;
      it.rectangle(next_x, btn_y, next_w, btn_h, BLACK);
      it.rectangle(next_x + 1, btn_y + 1, next_w - 2, btn_h - 2, BLACK);
      if (font_jp_ui != nullptr) {
        it.print(next_x + 14, btn_y + 6, font_jp_ui, BLACK, esphome::display::TextAlign::TOP_LEFT, "次へ (▼) ▶");
      }
    }
  }
};

// Global singleton instance used by ESPHome lambdas
inline StickySentenceApp &app() {
  static StickySentenceApp instance;
  return instance;
}

}  // namespace sticky_korean
