#pragma once
// Japanese Canvas renderer for Seeed Studio reTerminal Sticky (800x480 e-paper)
// Uses OpenFont (ESPHome Font component based on Noto Sans JP TTF) to render
// Japanese Kanji, Hiragana, Katakana, punctuation, and optional Furigana (ruby text)
// with natural Japanese line-wrapping (kinsoku shori) and dynamic auto-scaling layout.

#include "esphome/components/display/display.h"
#include "esphome/components/font/font.h"
#include <string>
#include <vector>
#include <algorithm>
#include <cstdint>

namespace sticky_japanese {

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

// Kinsoku Shori (Japanese line-break rules) & character class helpers
inline bool is_latin_or_digit(uint32_t cp) {
  return (cp >= 'A' && cp <= 'Z') ||
         (cp >= 'a' && cp <= 'z') ||
         (cp >= '0' && cp <= '9') ||
         (cp >= 0xFF21 && cp <= 0xFF3A) || // Ａ-Ｚ
         (cp >= 0xFF41 && cp <= 0xFF5A) || // ａ-ｚ
         (cp >= 0xFF10 && cp <= 0xFF19);   // ０-９
}

inline bool is_kanji_or_ruby_base(uint32_t cp) {
  return (cp >= 0x4E00 && cp <= 0x9FFF) || // CJK Unified Ideographs
         (cp >= 0x3400 && cp <= 0x4DBF) || // CJK Extension A
         cp == 0x3005 ||                   // 々
         cp == 0x3006 ||                   // 〆
         cp == 0x3007 ||                   // 〇
         cp == 0x30F5 ||                   // ヵ
         cp == 0x30F6;                     // ヶ
}

inline bool is_kana_reading_char(uint32_t cp) {
  return (cp >= 0x3041 && cp <= 0x3096) || // Hiragana
         (cp >= 0x309D && cp <= 0x309F) || // ゝゞ
         (cp >= 0x30A1 && cp <= 0x30FA) || // Katakana
         cp == 0x30FB ||                   // ・
         cp == 0x30FC ||                   // ー
         (cp >= 0x30FD && cp <= 0x30FF) || // ヽヾ
         cp == 0x0020 || cp == 0x3000;     // spaces
}

inline bool is_valid_ruby(const std::vector<uint32_t> &r) {
  if (r.empty()) return false;
  bool has_non_space = false;
  for (uint32_t cp : r) {
    if (!is_kana_reading_char(cp)) return false;
    if (cp != 0x0020 && cp != 0x3000) has_non_space = true;
  }
  return has_non_space;
}

inline bool is_line_start_forbidden(uint32_t cp) {
  switch (cp) {
    case 0x3001: // 、
    case 0x3002: // 。
    case 0x300D: // 」
    case 0x300F: // 』
    case 0x3015: // 〕
    case 0xFF09: // ）
    case 0x0029: // )
    case 0xFF01: // ！
    case 0x0021: // !
    case 0xFF1F: // ？
    case 0x003F: // ?
    case 0x30FC: // ー
    case 0x30FB: // ・
    case 0x2026: // …
    case 0x3041: case 0x3043: case 0x3045: case 0x3047: case 0x3049: // ぁぃぅぇぉ
    case 0x3063: // っ
    case 0x3083: case 0x3085: case 0x3087: // ゃゅょ
    case 0x30A1: case 0x30A3: case 0x30A5: case 0x30A7: case 0x30A9: // ァィゥェォ
    case 0x30C3: // ッ
    case 0x30E3: case 0x30E5: case 0x30E7: // ャュョ
      return true;
    default:
      return false;
  }
}

inline bool is_line_end_forbidden(uint32_t cp) {
  switch (cp) {
    case 0x300C: // 「
    case 0x300E: // 『
    case 0x3014: // 〔
    case 0xFF08: // （
    case 0x0028: // (
      return true;
    default:
      return false;
  }
}

inline int measure_text_width(esphome::font::Font *font, const std::string &text) {
  if (font == nullptr || text.empty()) return 0;
  int w = 0, x_off = 0, baseline = 0, h = 0;
  font->measure(text.c_str(), &w, &x_off, &baseline, &h);
  return w;
}

inline int measure_text_advance(esphome::font::Font *font, const std::string &text) {
  if (font == nullptr || text.empty()) return 0;
  int w = 0, x_off = 0, baseline = 0, h = 0;
  font->measure(text.c_str(), &w, &x_off, &baseline, &h);
  int adv = w + x_off;
  return adv > 0 ? adv : w;
}

// ============================================================================
// Furigana (Ruby Text) Parser & Helpers
// Supports:
//   - Standard Anki/bracket notation:  今日[きょう]はとてもいい天気[てんき]ですね。
//   - Explicit base pipe notation:     ｜今日[きょう]  /  |今日[きょう]  /  ｜今日《きょう》
//   - Aozora Bunko notation:           今日《きょう》
//   - Curly brace notation:            {今日|きょう}
// ============================================================================
struct RubyToken {
  std::string base;
  std::string ruby;
  uint32_t first_cp{0};
  uint32_t last_cp{0};
  bool single_char{false};
};

inline std::vector<RubyToken> parse_furigana_tokens(const std::string &sentence) {
  std::vector<RubyToken> tokens;
  auto cps = utf8_to_codepoints(sentence);
  size_t n = cps.size();
  size_t i = 0;

  while (i < n) {
    uint32_t cp = cps[i];

    // Syntax A: {base|reading} or {base｜reading}
    if (cp == '{') {
      size_t bar = std::string::npos;
      size_t close = std::string::npos;
      for (size_t j = i + 1; j < n; j++) {
        if ((cps[j] == '|' || cps[j] == 0xFF5C) && bar == std::string::npos) {
          bar = j;
        } else if (cps[j] == '}') {
          close = j;
          break;
        } else if (cps[j] == '{') {
          break;
        }
      }
      if (bar != std::string::npos && close != std::string::npos && bar > i + 1 && close > bar + 1) {
        std::vector<uint32_t> base_cps(cps.begin() + i + 1, cps.begin() + bar);
        std::vector<uint32_t> ruby_cps(cps.begin() + bar + 1, cps.begin() + close);
        if (is_valid_ruby(ruby_cps)) {
          RubyToken tok;
          tok.base = codepoints_to_utf8(base_cps);
          tok.ruby = codepoints_to_utf8(ruby_cps);
          tok.first_cp = base_cps.front();
          tok.last_cp = base_cps.back();
          tok.single_char = (base_cps.size() == 1);
          tokens.push_back(tok);
          i = close + 1;
          continue;
        }
      }
    }

    // Syntax B: Explicit base marker '|' or '｜' followed by base + [reading] or 《reading》
    if (cp == '|' || cp == 0xFF5C) {
      size_t open = std::string::npos;
      uint32_t close_delim = 0;
      for (size_t j = i + 1; j < n; j++) {
        if (cps[j] == '[') {
          open = j;
          close_delim = ']';
          break;
        } else if (cps[j] == 0x300A) { // 《
          open = j;
          close_delim = 0x300B;        // 》
          break;
        } else if (cps[j] == '|' || cps[j] == 0xFF5C) {
          break;
        }
      }
      if (open != std::string::npos && open > i + 1) {
        size_t close = std::string::npos;
        for (size_t j = open + 1; j < n; j++) {
          if (cps[j] == close_delim) {
            close = j;
            break;
          }
        }
        if (close != std::string::npos && close > open + 1) {
          std::vector<uint32_t> base_cps(cps.begin() + i + 1, cps.begin() + open);
          std::vector<uint32_t> ruby_cps(cps.begin() + open + 1, cps.begin() + close);
          if (is_valid_ruby(ruby_cps)) {
            RubyToken tok;
            tok.base = codepoints_to_utf8(base_cps);
            tok.ruby = codepoints_to_utf8(ruby_cps);
            tok.first_cp = base_cps.front();
            tok.last_cp = base_cps.back();
            tok.single_char = (base_cps.size() == 1);
            tokens.push_back(tok);
            i = close + 1;
            continue;
          }
        }
      }
    }

    // Syntax C: Implicit kanji run + [reading] or 《reading》
    if (cp == '[' || cp == 0x300A) {
      uint32_t close_delim = (cp == '[') ? ']' : 0x300B;
      size_t close = std::string::npos;
      for (size_t j = i + 1; j < n; j++) {
        if (cps[j] == close_delim) {
          close = j;
          break;
        } else if (cps[j] == '[' || cps[j] == 0x300A) {
          break;
        }
      }
      if (close != std::string::npos && close > i + 1) {
        std::vector<uint32_t> ruby_cps(cps.begin() + i + 1, cps.begin() + close);
        if (is_valid_ruby(ruby_cps)) {
          // Backtrack over immediately preceding plain kanji tokens
          size_t kanji_start = tokens.size();
          while (kanji_start > 0 &&
                 tokens[kanji_start - 1].ruby.empty() &&
                 tokens[kanji_start - 1].single_char &&
                 is_kanji_or_ruby_base(tokens[kanji_start - 1].first_cp)) {
            kanji_start--;
          }
          if (kanji_start < tokens.size()) {
            std::string combined_base;
            uint32_t first_cp = tokens[kanji_start].first_cp;
            uint32_t last_cp = tokens.back().last_cp;
            size_t count = tokens.size() - kanji_start;
            for (size_t k = kanji_start; k < tokens.size(); k++) {
              combined_base += tokens[k].base;
            }
            tokens.resize(kanji_start);
            RubyToken tok;
            tok.base = combined_base;
            tok.ruby = codepoints_to_utf8(ruby_cps);
            tok.first_cp = first_cp;
            tok.last_cp = last_cp;
            tok.single_char = (count == 1);
            tokens.push_back(tok);
            i = close + 1;
            continue;
          }
        }
      }
    }

    // Plain single-character token
    RubyToken tok;
    tok.base = codepoints_to_utf8({cp});
    tok.first_cp = cp;
    tok.last_cp = cp;
    tok.single_char = true;
    tokens.push_back(tok);
    i++;
  }

  return tokens;
}

inline bool has_furigana(const std::string &sentence) {
  if (sentence.find('[') == std::string::npos &&
      sentence.find('{') == std::string::npos &&
      sentence.find("\xE3\x80\x8A") == std::string::npos) { // 《
    return false;
  }
  auto tokens = parse_furigana_tokens(sentence);
  for (const auto &tok : tokens) {
    if (!tok.ruby.empty()) return true;
  }
  return false;
}

inline std::string strip_furigana(const std::string &sentence) {
  if (sentence.find('[') == std::string::npos &&
      sentence.find('{') == std::string::npos &&
      sentence.find('|') == std::string::npos &&
      sentence.find("\xEF\xBD\x9C") == std::string::npos && // ｜
      sentence.find("\xE3\x80\x8A") == std::string::npos) { // 《
    return sentence;
  }
  auto tokens = parse_furigana_tokens(sentence);
  std::string out;
  out.reserve(sentence.size());
  for (const auto &tok : tokens) {
    out += tok.base;
  }
  return out;
}

inline std::vector<std::string> wrap_japanese_sentence(esphome::font::Font *font, const std::string &sentence, int max_width_px) {
  std::vector<std::string> lines;
  if (sentence.empty()) return lines;

  auto cps = utf8_to_codepoints(sentence);
  if (cps.empty()) return lines;

  std::vector<uint32_t> cur_cps;
  for (size_t i = 0; i < cps.size(); i++) {
    cur_cps.push_back(cps[i]);
    std::string test_str = codepoints_to_utf8(cur_cps);
    int w = measure_text_width(font, test_str);

    if (w > max_width_px && cur_cps.size() > 1) {
      cur_cps.pop_back();

      // Avoid breaking in the middle of an alphanumeric word (e.g., GPS, 1000)
      if (is_latin_or_digit(cur_cps.back()) && is_latin_or_digit(cps[i])) {
        int boundary_idx = -1;
        for (int k = (int)cur_cps.size() - 1; k >= 0; k--) {
          if (!is_latin_or_digit(cur_cps[k])) {
            boundary_idx = k;
            break;
          }
        }
        if (boundary_idx >= 0) {
          while ((int)cur_cps.size() - 1 > boundary_idx) {
            i--;
            cur_cps.pop_back();
          }
        }
      }

      // Check kinsoku shori: avoid breaking before forbidden line start or after forbidden line end
      while (cur_cps.size() > 1 &&
             (is_line_start_forbidden(cps[i]) || is_line_end_forbidden(cur_cps.back()))) {
        i--;
        cur_cps.pop_back();
      }

      lines.push_back(codepoints_to_utf8(cur_cps));
      cur_cps.clear();
      cur_cps.push_back(cps[i]);
    }
  }

  if (!cur_cps.empty()) {
    lines.push_back(codepoints_to_utf8(cur_cps));
  }
  return lines;
}

// Compute pixel slot width for a RubyToken (never narrower than its furigana reading)
inline int measure_ruby_token_width(esphome::font::Font *base_font,
                                    esphome::font::Font *ruby_font,
                                    const RubyToken &tok) {
  int base_w = measure_text_advance(base_font, tok.base);
  if (tok.ruby.empty() || ruby_font == nullptr) {
    return base_w;
  }
  int ruby_w = measure_text_width(ruby_font, tok.ruby);
  return std::max(base_w, ruby_w + 4);
}

inline int measure_ruby_line_width(esphome::font::Font *base_font,
                                   esphome::font::Font *ruby_font,
                                   const std::vector<RubyToken> &line_tokens) {
  int total_w = 0;
  std::string plain_run;
  for (const auto &tok : line_tokens) {
    if (tok.ruby.empty()) {
      plain_run += tok.base;
    } else {
      if (!plain_run.empty()) {
        total_w += measure_text_advance(base_font, plain_run);
        plain_run.clear();
      }
      total_w += measure_ruby_token_width(base_font, ruby_font, tok);
    }
  }
  if (!plain_run.empty()) {
    total_w += measure_text_advance(base_font, plain_run);
  }
  return total_w;
}

inline std::vector<std::vector<RubyToken>> wrap_japanese_ruby_tokens(esphome::font::Font *base_font,
                                                                     esphome::font::Font *ruby_font,
                                                                     const std::vector<RubyToken> &tokens,
                                                                     int max_width_px) {
  std::vector<std::vector<RubyToken>> lines;
  if (tokens.empty()) return lines;

  std::vector<RubyToken> cur_line;
  for (size_t i = 0; i < tokens.size(); i++) {
    cur_line.push_back(tokens[i]);
    int w = measure_ruby_line_width(base_font, ruby_font, cur_line);

    if (w > max_width_px && cur_line.size() > 1) {
      cur_line.pop_back();

      // Avoid breaking inside an alphanumeric word (e.g., GPS, 1000)
      if (cur_line.back().ruby.empty() && tokens[i].ruby.empty() &&
          is_latin_or_digit(cur_line.back().last_cp) && is_latin_or_digit(tokens[i].first_cp)) {
        int boundary_idx = -1;
        for (int k = static_cast<int>(cur_line.size()) - 1; k >= 0; k--) {
          if (!cur_line[k].ruby.empty() || !is_latin_or_digit(cur_line[k].last_cp)) {
            boundary_idx = k;
            break;
          }
        }
        if (boundary_idx >= 0) {
          while (static_cast<int>(cur_line.size()) - 1 > boundary_idx) {
            i--;
            cur_line.pop_back();
          }
        }
      }

      // Kinsoku shori: avoid forbidden line-start / line-end punctuation
      while (cur_line.size() > 1 &&
             (is_line_start_forbidden(tokens[i].first_cp) || is_line_end_forbidden(cur_line.back().last_cp))) {
        i--;
        cur_line.pop_back();
      }

      lines.push_back(cur_line);
      cur_line.clear();
      cur_line.push_back(tokens[i]);
    }
  }

  if (!cur_line.empty()) {
    lines.push_back(cur_line);
  }
  return lines;
}

inline int calc_ruby_lines_total_height(const std::vector<std::vector<RubyToken>> &lines,
                                        int base_h, int ruby_offset, int gap) {
  int total_h = 0;
  for (size_t idx = 0; idx < lines.size(); idx++) {
    bool line_has_ruby = false;
    for (const auto &tok : lines[idx]) {
      if (!tok.ruby.empty()) {
        line_has_ruby = true;
        break;
      }
    }
    total_h += base_h + (line_has_ruby ? ruby_offset : 0);
    if (idx + 1 < lines.size()) total_h += gap;
  }
  return total_h;
}

// Auto-scaling Japanese sentence renderer supporting short, medium, 100+ character sentences,
// and optional Furigana (ruby text centered directly above each kanji word).
inline void draw_japanese_sentence_centered(esphome::display::Display &it,
                                            esphome::font::Font *font_regular,
                                            esphome::font::Font *font_small,
                                            int center_x, int center_y,
                                            const std::string &sentence,
                                            esphome::Color color,
                                            int max_width_px = 680,
                                            bool show_furigana = false,
                                            esphome::font::Font *font_furigana = nullptr,
                                            esphome::font::Font *font_furigana_small = nullptr) {
  if (sentence.empty()) return;

  // --------------------------------------------------------------------------
  // Mode 1: Furigana ON (only when requested, sentence has ruby, and font given)
  // --------------------------------------------------------------------------
  if (show_furigana && font_furigana != nullptr && has_furigana(sentence)) {
    auto tokens = parse_furigana_tokens(sentence);
    if (tokens.empty()) return;

    esphome::font::Font *chosen_base = font_regular;
    esphome::font::Font *chosen_ruby = font_furigana;
    int gap = 8;

    int w = 0, x_off = 0, baseline = 0, h = 0;
    int reg_base_h = 48;
    int reg_ruby_h = 19;
    if (font_regular != nullptr) {
      font_regular->measure("日", &w, &x_off, &baseline, &h);
      if (h > 0) reg_base_h = h;
      font_furigana->measure("あ", &w, &x_off, &baseline, &h);
      if (h > 0) reg_ruby_h = h;
    }

    auto reg_lines = (font_regular != nullptr)
                         ? wrap_japanese_ruby_tokens(font_regular, font_furigana, tokens, max_width_px)
                         : std::vector<std::vector<RubyToken>>{};
    int reg_ruby_offset = std::max(0, reg_ruby_h - 2);
    int reg_total_h = calc_ruby_lines_total_height(reg_lines, reg_base_h, reg_ruby_offset, gap);

    if ((font_regular == nullptr || reg_total_h > 296) && font_small != nullptr) {
      chosen_base = font_small;
      chosen_ruby = (font_furigana_small != nullptr) ? font_furigana_small : font_furigana;
      gap = 5;
    }

    if (chosen_base == nullptr) return;

    int base_h = 34;
    chosen_base->measure("日", &w, &x_off, &baseline, &h);
    if (h > 0) base_h = h;

    int ruby_h = 17;
    chosen_ruby->measure("あ", &w, &x_off, &baseline, &h);
    if (h > 0) ruby_h = h;

    int ruby_offset = std::max(0, ruby_h - 2);
    auto lines = (chosen_base == font_regular)
                     ? reg_lines
                     : wrap_japanese_ruby_tokens(chosen_base, chosen_ruby, tokens, max_width_px);
    if (lines.empty()) return;

    int total_h = calc_ruby_lines_total_height(lines, base_h, ruby_offset, gap);
    int cur_y = center_y - total_h / 2;

    for (const auto &line_tokens : lines) {
      bool line_has_ruby = false;
      for (const auto &tok : line_tokens) {
        if (!tok.ruby.empty()) {
          line_has_ruby = true;
          break;
        }
      }

      int line_w = measure_ruby_line_width(chosen_base, chosen_ruby, line_tokens);
      int cur_x = center_x - line_w / 2;
      int ruby_y = cur_y;
      int base_y = cur_y + (line_has_ruby ? ruby_offset : 0);

      // Draw tokens; batch consecutive plain tokens so they retain native character spacing
      std::string plain_run;
      for (const auto &tok : line_tokens) {
        if (tok.ruby.empty()) {
          plain_run += tok.base;
        } else {
          if (!plain_run.empty()) {
            int run_adv = measure_text_advance(chosen_base, plain_run);
            it.print(cur_x + run_adv / 2, base_y, chosen_base, color,
                     esphome::display::TextAlign::TOP_CENTER, plain_run.c_str());
            cur_x += run_adv;
            plain_run.clear();
          }
          int slot_w = measure_ruby_token_width(chosen_base, chosen_ruby, tok);
          int slot_cx = cur_x + slot_w / 2;
          it.print(slot_cx, ruby_y, chosen_ruby, color,
                   esphome::display::TextAlign::TOP_CENTER, tok.ruby.c_str());
          it.print(slot_cx, base_y, chosen_base, color,
                   esphome::display::TextAlign::TOP_CENTER, tok.base.c_str());
          cur_x += slot_w;
        }
      }
      if (!plain_run.empty()) {
        int run_adv = measure_text_advance(chosen_base, plain_run);
        it.print(cur_x + run_adv / 2, base_y, chosen_base, color,
                 esphome::display::TextAlign::TOP_CENTER, plain_run.c_str());
      }

      cur_y += base_h + (line_has_ruby ? ruby_offset : 0) + gap;
    }
    return;
  }

  // --------------------------------------------------------------------------
  // Mode 2: Plain Japanese rendering (default, strips any inline furigana tags)
  // --------------------------------------------------------------------------
  std::string plain_sentence = strip_furigana(sentence);
  if (plain_sentence.empty()) return;

  auto cps = utf8_to_codepoints(plain_sentence);
  esphome::font::Font *chosen_font = font_regular;
  int gap = 14;

  if (font_small != nullptr && (cps.size() > 65 || font_regular == nullptr)) {
    chosen_font = font_small;
    gap = 10;
  } else if (font_regular != nullptr) {
    // Check if regular font fits comfortably in card height (<= 290px)
    auto test_lines = wrap_japanese_sentence(font_regular, plain_sentence, max_width_px);
    int w = 0, x_off = 0, baseline = 0, h = 0;
    font_regular->measure("日", &w, &x_off, &baseline, &h);
    int test_line_h = h > 0 ? h : 40;
    int test_total_h = static_cast<int>(test_lines.size()) * test_line_h + (static_cast<int>(test_lines.size()) - 1) * 14;
    if (test_total_h > 290 && font_small != nullptr) {
      chosen_font = font_small;
      gap = 10;
    }
  }

  if (chosen_font == nullptr) return;

  auto lines = wrap_japanese_sentence(chosen_font, plain_sentence, max_width_px);
  if (lines.empty()) return;

  int w = 0, x_off = 0, baseline = 0, h = 0;
  chosen_font->measure("日", &w, &x_off, &baseline, &h);
  int line_h = h > 0 ? h : 32;
  int total_h = static_cast<int>(lines.size()) * line_h + (static_cast<int>(lines.size()) - 1) * gap;
  int cur_y = center_y - total_h / 2;

  for (const auto &ln : lines) {
    it.print(center_x, cur_y, chosen_font, color, esphome::display::TextAlign::TOP_CENTER, ln.c_str());
    cur_y += line_h + gap;
  }
}

inline void draw_japanese_line(esphome::display::Display &it, esphome::font::Font *font,
                               int x, int y, const std::string &text, esphome::Color color,
                               bool center_x = false) {
  if (font == nullptr || text.empty()) return;
  auto align = center_x ? esphome::display::TextAlign::TOP_CENTER : esphome::display::TextAlign::TOP_LEFT;
  it.print(x, y, font, color, align, text.c_str());
}

}  // namespace sticky_japanese
