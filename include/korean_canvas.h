#pragma once
// Korean Canvas renderer for Seeed Studio reTerminal Sticky (800x480 e-paper)
// Uses OpenFont (ESPHome Font component based on Noto Sans KR TTF) to render
// authentic Korean Hangul typography with word wrapping and dynamic auto-scaling layout.

#include "esphome/components/display/display.h"
#include "esphome/components/font/font.h"
#include <string>
#include <vector>
#include <algorithm>
#include <cstdint>

namespace sticky_korean_font {

// UTF-8 decoding helper
inline std::vector<uint32_t> utf8_to_codepoints(const std::string &str) {
  std::vector<uint32_t> cps;
  size_t i = 0;
  while (i < str.size()) {
    uint8_t c = static_cast<uint8_t>(str[i]);
    if (c < 0x80) {
      cps.push_back(c);
      i += 1;
    } else if ((c & 0xE0) == 0xC0 && i + 1 < str.size()) {
      cps.push_back(((c & 0x1F) << 6) | (static_cast<uint8_t>(str[i + 1]) & 0x3F));
      i += 2;
    } else if ((c & 0xF0) == 0xE0 && i + 2 < str.size()) {
      cps.push_back(((c & 0x0F) << 12) | ((static_cast<uint8_t>(str[i + 1]) & 0x3F) << 6) |
                    (static_cast<uint8_t>(str[i + 2]) & 0x3F));
      i += 3;
    } else if ((c & 0xF8) == 0xF0 && i + 3 < str.size()) {
      cps.push_back(((c & 0x07) << 18) | ((static_cast<uint8_t>(str[i + 1]) & 0x3F) << 12) |
                    ((static_cast<uint8_t>(str[i + 2]) & 0x3F) << 6) |
                    (static_cast<uint8_t>(str[i + 3]) & 0x3F));
      i += 4;
    } else {
      i += 1;
    }
  }
  return cps;
}

inline std::string codepoints_to_utf8(const std::vector<uint32_t> &cps) {
  std::string out;
  for (uint32_t cp : cps) {
    if (cp < 0x80) {
      out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
      out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }
  return out;
}

inline int measure_text_width(esphome::font::Font *font, const std::string &text) {
  if (font == nullptr || text.empty()) return 0;
  int w = 0, x_off = 0, baseline = 0, h = 0;
  font->measure(text.c_str(), &w, &x_off, &baseline, &h);
  return w;
}

// Korean word wrapping: breaks on space/word boundary when possible
inline std::vector<std::string> wrap_korean_sentence(esphome::font::Font *font,
                                                      const std::string &sentence,
                                                      int max_width_px = 680) {
  std::vector<std::string> lines;
  if (font == nullptr || sentence.empty()) return lines;

  // Split sentence into words (preserving non-space tokens)
  std::vector<std::string> words;
  size_t i = 0;
  while (i < sentence.size()) {
    while (i < sentence.size() && (sentence[i] == ' ' || sentence[i] == '\t' || sentence[i] == '\r' || sentence[i] == '\n')) {
      i++;
    }
    if (i >= sentence.size()) break;
    size_t start = i;
    while (i < sentence.size() && sentence[i] != ' ' && sentence[i] != '\t' && sentence[i] != '\r' && sentence[i] != '\n') {
      i++;
    }
    words.push_back(sentence.substr(start, i - start));
  }

  if (words.empty()) return lines;

  std::string cur_line;
  for (const auto &w : words) {
    std::string test_line = cur_line.empty() ? w : (cur_line + " " + w);
    int width = measure_text_width(font, test_line);

    if (width <= max_width_px) {
      cur_line = test_line;
    } else {
      if (!cur_line.empty()) {
        lines.push_back(cur_line);
        cur_line.clear();
      }

      // Check if word itself exceeds max_width_px, split by characters if needed
      if (measure_text_width(font, w) > max_width_px) {
        auto cps = utf8_to_codepoints(w);
        std::vector<uint32_t> sub_cps;
        for (uint32_t cp : cps) {
          sub_cps.push_back(cp);
          if (measure_text_width(font, codepoints_to_utf8(sub_cps)) > max_width_px && sub_cps.size() > 1) {
            sub_cps.pop_back();
            lines.push_back(codepoints_to_utf8(sub_cps));
            sub_cps.clear();
            sub_cps.push_back(cp);
          }
        }
        if (!sub_cps.empty()) {
          cur_line = codepoints_to_utf8(sub_cps);
        }
      } else {
        cur_line = w;
      }
    }
  }

  if (!cur_line.empty()) {
    lines.push_back(cur_line);
  }
  return lines;
}

// Auto-scaling Korean sentence renderer supporting short, medium, and 100+ character sentences
inline void draw_korean_sentence_centered(esphome::display::Display &it,
                                           esphome::font::Font *font_regular,
                                           esphome::font::Font *font_small,
                                           int center_x, int center_y,
                                           const std::string &sentence,
                                           esphome::Color color,
                                           int max_width_px = 680) {
  if (sentence.empty()) return;

  auto cps = utf8_to_codepoints(sentence);
  esphome::font::Font *chosen_font = font_regular;
  int gap = 16;

  if (font_small != nullptr && (cps.size() > 50 || font_regular == nullptr)) {
    chosen_font = font_small;
    gap = 12;
  } else if (font_regular != nullptr) {
    // Check if regular font fits comfortably in card height (<= 290px)
    auto test_lines = wrap_korean_sentence(font_regular, sentence, max_width_px);
    int w = 0, x_off = 0, baseline = 0, h = 0;
    font_regular->measure("한", &w, &x_off, &baseline, &h);
    int test_line_h = h > 0 ? h : 40;
    int test_total_h = static_cast<int>(test_lines.size()) * test_line_h + (static_cast<int>(test_lines.size()) - 1) * 16;
    if (test_total_h > 290 && font_small != nullptr) {
      chosen_font = font_small;
      gap = 12;
    }
  }

  if (chosen_font == nullptr) return;

  auto lines = wrap_korean_sentence(chosen_font, sentence, max_width_px);
  if (lines.empty()) return;

  int w = 0, x_off = 0, baseline = 0, h = 0;
  chosen_font->measure("한", &w, &x_off, &baseline, &h);
  int line_h = h > 0 ? h : 32;
  int total_h = static_cast<int>(lines.size()) * line_h + (static_cast<int>(lines.size()) - 1) * gap;
  int cur_y = center_y - total_h / 2;

  for (const auto &ln : lines) {
    it.print(center_x, cur_y, chosen_font, color, esphome::display::TextAlign::TOP_CENTER, ln.c_str());
    cur_y += line_h + gap;
  }
}

inline void draw_korean_line(esphome::display::Display &it, esphome::font::Font *font,
                             int x, int y, const std::string &text, esphome::Color color,
                             bool center_x = false) {
  if (font == nullptr || text.empty()) return;
  auto align = center_x ? esphome::display::TextAlign::TOP_CENTER : esphome::display::TextAlign::TOP_LEFT;
  it.print(x, y, font, color, align, text.c_str());
}

}  // namespace sticky_korean_font
