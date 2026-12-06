#pragma once
// Built-in pure-vector Hangul & symbol canvas renderer for ESPHome e-ink displays.
// Decomposes Korean Hangul syllables (U+AC00..U+D7A3), standalone Jamo (U+3131..U+3163),
// numbers, and symbols into crisp strokes directly on esphome::display::Display
// so zero external CJK TTF font files are required and all 11,172 Hangul syllables work offline.

#include "esphome/components/display/display.h"
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include <algorithm>

namespace sticky_hangul {

struct Pt {
  float x;
  float y;
};

class CanvasTransform {
 public:
  esphome::display::Display *disp;
  int origin_x;
  int origin_y;
  float scale;
  int radius;
  esphome::Color color;

  CanvasTransform(esphome::display::Display *d, int ox, int oy, float cell_size, float stroke_width, esphome::Color c)
      : disp(d), origin_x(ox), origin_y(oy), color(c) {
    scale = cell_size / 100.0f;
    float px_sw = std::max(1.5f, stroke_width * scale);
    radius = std::max(0, static_cast<int>(std::floor((px_sw - 0.5f) * 0.5f)));
  }

  inline int tx(float vx) const { return origin_x + static_cast<int>(std::lround(vx * scale)); }
  inline int ty(float vy) const { return origin_y + static_cast<int>(std::lround(vy * scale)); }

  void draw_brush(int px, int py) const {
    if (radius <= 0) {
      disp->draw_pixel_at(px, py, color);
      return;
    }
    if (radius == 1) {
      disp->filled_rectangle(px - 1, py - 1, 3, 3, color);
      return;
    }
    disp->filled_circle(px, py, radius, color);
  }

  void draw_segmentPx(int x0, int y0, int x1, int y1) const {
    int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (true) {
      draw_brush(x0, y0);
      if (x0 == x1 && y0 == y1) break;
      int e2 = 2 * err;
      if (e2 >= dy) {
        err += dy;
        x0 += sx;
      }
      if (e2 <= dx) {
        err += dx;
        y0 += sy;
      }
    }
  }

  void line(float x1, float y1, float x2, float y2) const {
    draw_segmentPx(tx(x1), ty(y1), tx(x2), ty(y2));
  }

  void poly(const std::vector<Pt> &pts, bool close_path = false) const {
    if (pts.empty()) return;
    for (size_t i = 0; i + 1 < pts.size(); i++) {
      line(pts[i].x, pts[i].y, pts[i + 1].x, pts[i + 1].y);
    }
    if (close_path && pts.size() > 2) {
      line(pts.back().x, pts.back().y, pts.front().x, pts.front().y);
    }
  }

  void fill_poly(const std::vector<Pt> &pts) const {
    if (pts.size() < 3) return;
    std::vector<Pt> px_pts;
    px_pts.reserve(pts.size());
    int min_y = 100000, max_y = -100000;
    for (const auto &p : pts) {
      int px = tx(p.x);
      int py = ty(p.y);
      px_pts.push_back({static_cast<float>(px), static_cast<float>(py)});
      if (py < min_y) min_y = py;
      if (py > max_y) max_y = py;
    }
    for (int y = min_y; y <= max_y; y++) {
      std::vector<int> nodes;
      size_t j = px_pts.size() - 1;
      for (size_t i = 0; i < px_pts.size(); i++) {
        if ((px_pts[i].y < y && px_pts[j].y >= y) || (px_pts[j].y < y && px_pts[i].y >= y)) {
          nodes.push_back(static_cast<int>(px_pts[i].x + (y - px_pts[i].y) / (px_pts[j].y - px_pts[i].y) * (px_pts[j].x - px_pts[i].x)));
        }
        j = i;
      }
      std::sort(nodes.begin(), nodes.end());
      for (size_t i = 0; i + 1 < nodes.size(); i += 2) {
        for (int x = nodes[i]; x <= nodes[i + 1]; x++) {
          disp->draw_pixel_at(x, y, color);
        }
      }
    }
  }

  void circle(float cx, float cy, float r) const {
    int px_cx = tx(cx);
    int px_cy = ty(cy);
    int px_r = static_cast<int>(std::lround(r * scale));
    if (px_r < 1) px_r = 1;
    int px_sw = std::max(1, static_cast<int>(std::floor(radius * 2 + 1)));

    for (int t = 0; t < px_sw; t++) {
      int cur_r = px_r - px_sw / 2 + t;
      if (cur_r > 0) {
        disp->circle(px_cx, px_cy, cur_r, color);
      }
    }
  }
};

// -------------------------------------------------------------
// Hangul Decomposition & Primitive Stroke Renderers
// -------------------------------------------------------------
inline void draw_base_consonant(const CanvasTransform &ct, int c_idx, float x, float y, float w, float h) {
  float r = x + w;
  float b = y + h;
  float mx = x + w * 0.5f;
  float my = y + h * 0.5f;

  switch (c_idx) {
    case 0:  // ㄱ
      ct.line(x, y, r, y);
      ct.line(r, y, r, b);
      break;
    case 1:  // ㄲ
      ct.line(x, y, mx - 2, y);
      ct.line(mx - 2, y, mx - 2, b);
      ct.line(mx + 2, y, r, y);
      ct.line(r, y, r, b);
      break;
    case 2:  // ㄴ
      ct.line(x, y, x, b);
      ct.line(x, b, r, b);
      break;
    case 3:  // ㄷ
      ct.line(r, y, x, y);
      ct.line(x, y, x, b);
      ct.line(x, b, r, b);
      break;
    case 4:  // ㄸ
      ct.line(mx - 2, y, x, y);
      ct.line(x, y, x, b);
      ct.line(x, b, mx - 2, b);
      ct.line(r, y, mx + 2, y);
      ct.line(mx + 2, y, mx + 2, b);
      ct.line(mx + 2, b, r, b);
      break;
    case 5:  // ㄹ
      ct.line(x, y, r, y);
      ct.line(r, y, r, my);
      ct.line(r, my, x, my);
      ct.line(x, my, x, b);
      ct.line(x, b, r, b);
      break;
    case 6:  // ㅁ
      ct.line(x, y, r, y);
      ct.line(r, y, r, b);
      ct.line(r, b, x, b);
      ct.line(x, b, x, y);
      break;
    case 7:  // ㅂ
      ct.line(x, y, x, b);
      ct.line(r, y, r, b);
      ct.line(x, my, r, my);
      ct.line(x, b, r, b);
      break;
    case 8:  // ㅃ
      ct.line(x, y, x, b);
      ct.line(mx - 2, y, mx - 2, b);
      ct.line(x, my, mx - 2, my);
      ct.line(x, b, mx - 2, b);
      ct.line(mx + 2, y, mx + 2, b);
      ct.line(r, y, r, b);
      ct.line(mx + 2, my, r, my);
      ct.line(mx + 2, b, r, b);
      break;
    case 9:  // ㅅ
      ct.line(mx, y, x, b);
      ct.line(mx, y, r, b);
      break;
    case 10: // ㅆ
      ct.line((x + mx) * 0.5f, y, x, b);
      ct.line((x + mx) * 0.5f, y, mx - 2, b);
      ct.line((mx + r) * 0.5f, y, mx + 2, b);
      ct.line((mx + r) * 0.5f, y, r, b);
      break;
    case 11: // ㅇ
      ct.circle(mx, my, std::min(w, h) * 0.46f);
      break;
    case 12: // ㅈ
      ct.line(x, y, r, y);
      ct.line(mx, y, x, b);
      ct.line(mx, y, r, b);
      break;
    case 13: // ㅉ
      ct.line(x, y, mx - 2, y);
      ct.line((x + mx - 2) * 0.5f, y, x, b);
      ct.line((x + mx - 2) * 0.5f, y, mx - 2, b);
      ct.line(mx + 2, y, r, y);
      ct.line((mx + 2 + r) * 0.5f, y, mx + 2, b);
      ct.line((mx + 2 + r) * 0.5f, y, r, b);
      break;
    case 14: // ㅊ
      ct.line(mx - w * 0.2f, y, mx + w * 0.2f, y);
      ct.line(x, y + h * 0.25f, r, y + h * 0.25f);
      ct.line(mx, y + h * 0.25f, x, b);
      ct.line(mx, y + h * 0.25f, r, b);
      break;
    case 15: // ㅋ
      ct.line(x, y, r, y);
      ct.line(r, y, r, b);
      ct.line(x, my, r, my);
      break;
    case 16: // ㅌ
      ct.line(r, y, x, y);
      ct.line(x, y, x, b);
      ct.line(x, my, r, my);
      ct.line(x, b, r, b);
      break;
    case 17: // ㅍ
      ct.line(x, y, r, y);
      ct.line(x + w * 0.28f, y, x + w * 0.28f, b);
      ct.line(r - w * 0.28f, y, r - w * 0.28f, b);
      ct.line(x, b, r, b);
      break;
    case 18: // ㅎ
      ct.line(mx - w * 0.2f, y, mx + w * 0.2f, y);
      ct.line(x, y + h * 0.28f, r, y + h * 0.28f);
      ct.circle(mx, y + h * 0.68f, std::min(w * 0.45f, h * 0.32f));
      break;
  }
}

inline void draw_vowel(const CanvasTransform &ct, int v_idx, float x, float y, float w, float h) {
  float r = x + w;
  float b = y + h;
  float mx = x + w * 0.5f;
  float my = y + h * 0.5f;

  switch (v_idx) {
    case 0:  // ㅏ
      ct.line(mx, y, mx, b);
      ct.line(mx, my, r, my);
      break;
    case 1:  // ㅐ
      ct.line(x + w * 0.35f, y, x + w * 0.35f, b);
      ct.line(x + w * 0.35f, my, r, my);
      ct.line(r, y, r, b);
      break;
    case 2:  // ㅑ
      ct.line(mx, y, mx, b);
      ct.line(mx, y + h * 0.35f, r, y + h * 0.35f);
      ct.line(mx, y + h * 0.65f, r, y + h * 0.65f);
      break;
    case 3:  // ㅒ
      ct.line(x + w * 0.35f, y, x + w * 0.35f, b);
      ct.line(x + w * 0.35f, y + h * 0.35f, r, y + h * 0.35f);
      ct.line(x + w * 0.35f, y + h * 0.65f, r, y + h * 0.65f);
      ct.line(r, y, r, b);
      break;
    case 4:  // ㅓ
      ct.line(mx, y, mx, b);
      ct.line(x, my, mx, my);
      break;
    case 5:  // ㅔ
      ct.line(x + w * 0.25f, my, mx, my);
      ct.line(mx, y, mx, b);
      ct.line(r, y, r, b);
      break;
    case 6:  // ㅕ
      ct.line(mx, y, mx, b);
      ct.line(x, y + h * 0.35f, mx, y + h * 0.35f);
      ct.line(x, y + h * 0.65f, mx, y + h * 0.65f);
      break;
    case 7:  // ㅖ
      ct.line(x + w * 0.25f, y + h * 0.35f, mx, y + h * 0.35f);
      ct.line(x + w * 0.25f, y + h * 0.65f, mx, y + h * 0.65f);
      ct.line(mx, y, mx, b);
      ct.line(r, y, r, b);
      break;
    case 8:  // ㅗ
      ct.line(x, b, r, b);
      ct.line(mx, y, mx, b);
      break;
    case 9:  // ㅘ
      ct.line(x, b - h * 0.15f, mx + w * 0.2f, b - h * 0.15f);
      ct.line((x + mx) * 0.5f, my, (x + mx) * 0.5f, b - h * 0.15f);
      ct.line(r, y, r, b);
      ct.line(r, my, r + w * 0.35f, my);
      break;
    case 10: // ㅙ
      ct.line(x, b - h * 0.15f, mx + w * 0.1f, b - h * 0.15f);
      ct.line((x + mx) * 0.5f, my, (x + mx) * 0.5f, b - h * 0.15f);
      ct.line(mx + w * 0.2f, y, mx + w * 0.2f, b);
      ct.line(mx + w * 0.2f, my, r, my);
      ct.line(r, y, r, b);
      break;
    case 11: // ㅚ
      ct.line(x, b, mx + w * 0.2f, b);
      ct.line((x + mx) * 0.5f, my, (x + mx) * 0.5f, b);
      ct.line(r, y, r, b);
      break;
    case 12: // ㅛ
      ct.line(x, b, r, b);
      ct.line(x + w * 0.35f, y, x + w * 0.35f, b);
      ct.line(r - w * 0.35f, y, r - w * 0.35f, b);
      break;
    case 13: // ㅜ
      ct.line(x, y, r, y);
      ct.line(mx, y, mx, b);
      break;
    case 14: // ㅝ
      ct.line(x, y + h * 0.15f, mx + w * 0.2f, y + h * 0.15f);
      ct.line((x + mx) * 0.5f, y + h * 0.15f, (x + mx) * 0.5f, b);
      ct.line(r, y, r, b);
      ct.line(mx + w * 0.2f, my, r, my);
      break;
    case 15: // ㅞ
      ct.line(x, y + h * 0.15f, mx + w * 0.1f, y + h * 0.15f);
      ct.line((x + mx) * 0.5f, y + h * 0.15f, (x + mx) * 0.5f, b);
      ct.line(mx + w * 0.2f, my, r, my);
      ct.line(mx + w * 0.2f, y, mx + w * 0.2f, b);
      ct.line(r, y, r, b);
      break;
    case 16: // ㅟ
      ct.line(x, y + h * 0.15f, mx + w * 0.2f, y + h * 0.15f);
      ct.line((x + mx) * 0.5f, y + h * 0.15f, (x + mx) * 0.5f, b);
      ct.line(r, y, r, b);
      break;
    case 17: // ㅠ
      ct.line(x, y, r, y);
      ct.line(x + w * 0.35f, y, x + w * 0.35f, b);
      ct.line(r - w * 0.35f, y, r - w * 0.35f, b);
      break;
    case 18: // ㅡ
      ct.line(x, my, r, my);
      break;
    case 19: // ㅢ
      ct.line(x, b - h * 0.2f, mx + w * 0.2f, b - h * 0.2f);
      ct.line(r, y, r, b);
      break;
    case 20: // ㅣ
      ct.line(mx, y, mx, b);
      break;
  }
}

// -------------------------------------------------------------
// Syllable Decomposition Layout
// -------------------------------------------------------------
inline bool is_vertical_vowel(int v) {
  return (v == 0 || v == 1 || v == 2 || v == 3 || v == 4 || v == 5 || v == 6 || v == 7 || v == 20);
}
inline bool is_horizontal_vowel(int v) {
  return (v == 8 || v == 12 || v == 13 || v == 17 || v == 18);
}

inline void draw_jongseong(const CanvasTransform &ct, int jong, float x, float y, float w, float h) {
  if (jong <= 0) return;
  switch (jong) {
    case 1: draw_base_consonant(ct, 0, x, y, w, h); break;  // ㄱ
    case 2: draw_base_consonant(ct, 1, x, y, w, h); break;  // ㄲ
    case 3: // ㄳ
      draw_base_consonant(ct, 0, x, y, w * 0.48f, h);
      draw_base_consonant(ct, 9, x + w * 0.52f, y, w * 0.48f, h);
      break;
    case 4: draw_base_consonant(ct, 2, x, y, w, h); break;  // ㄴ
    case 5: // ㄵ
      draw_base_consonant(ct, 2, x, y, w * 0.48f, h);
      draw_base_consonant(ct, 12, x + w * 0.52f, y, w * 0.48f, h);
      break;
    case 6: // ㄶ
      draw_base_consonant(ct, 2, x, y, w * 0.48f, h);
      draw_base_consonant(ct, 18, x + w * 0.52f, y, w * 0.48f, h);
      break;
    case 7: draw_base_consonant(ct, 3, x, y, w, h); break;  // ㄷ
    case 8: draw_base_consonant(ct, 5, x, y, w, h); break;  // ㄹ
    case 9: // ㄺ
      draw_base_consonant(ct, 5, x, y, w * 0.48f, h);
      draw_base_consonant(ct, 0, x + w * 0.52f, y, w * 0.48f, h);
      break;
    case 10: // ㄻ
      draw_base_consonant(ct, 5, x, y, w * 0.48f, h);
      draw_base_consonant(ct, 6, x + w * 0.52f, y, w * 0.48f, h);
      break;
    case 11: // ㄼ
      draw_base_consonant(ct, 5, x, y, w * 0.48f, h);
      draw_base_consonant(ct, 7, x + w * 0.52f, y, w * 0.48f, h);
      break;
    case 12: // ㄽ
      draw_base_consonant(ct, 5, x, y, w * 0.48f, h);
      draw_base_consonant(ct, 9, x + w * 0.52f, y, w * 0.48f, h);
      break;
    case 13: // ㄾ
      draw_base_consonant(ct, 5, x, y, w * 0.48f, h);
      draw_base_consonant(ct, 16, x + w * 0.52f, y, w * 0.48f, h);
      break;
    case 14: // ㄿ
      draw_base_consonant(ct, 5, x, y, w * 0.48f, h);
      draw_base_consonant(ct, 17, x + w * 0.52f, y, w * 0.48f, h);
      break;
    case 15: // ㅀ
      draw_base_consonant(ct, 5, x, y, w * 0.48f, h);
      draw_base_consonant(ct, 18, x + w * 0.52f, y, w * 0.48f, h);
      break;
    case 16: draw_base_consonant(ct, 6, x, y, w, h); break;  // ㅁ
    case 17: draw_base_consonant(ct, 7, x, y, w, h); break;  // ㅂ
    case 18: // ㅄ
      draw_base_consonant(ct, 7, x, y, w * 0.48f, h);
      draw_base_consonant(ct, 9, x + w * 0.52f, y, w * 0.48f, h);
      break;
    case 19: draw_base_consonant(ct, 9, x, y, w, h); break;  // ㅅ
    case 20: draw_base_consonant(ct, 10, x, y, w, h); break; // ㅆ
    case 21: draw_base_consonant(ct, 11, x, y, w, h); break; // ㅇ
    case 22: draw_base_consonant(ct, 12, x, y, w, h); break; // ㅈ
    case 23: draw_base_consonant(ct, 14, x, y, w, h); break; // ㅊ
    case 24: draw_base_consonant(ct, 15, x, y, w, h); break; // ㅋ
    case 25: draw_base_consonant(ct, 16, x, y, w, h); break; // ㅌ
    case 26: draw_base_consonant(ct, 17, x, y, w, h); break; // ㅍ
    case 27: draw_base_consonant(ct, 18, x, y, w, h); break; // ㅎ
  }
}

inline void draw_hangul_syllable(const CanvasTransform &ct, uint32_t unicode_val, float ox, float oy) {
  if (unicode_val < 0xAC00 || unicode_val > 0xD7A3) return;
  uint32_t s_index = unicode_val - 0xAC00;
  int l_idx = s_index / 588;
  int v_idx = (s_index % 588) / 28;
  int t_idx = s_index % 28;

  bool has_t = (t_idx > 0);

  if (is_vertical_vowel(v_idx)) {
    if (!has_t) {
      draw_base_consonant(ct, l_idx, ox + 8.0f, oy + 12.0f, 44.0f, 76.0f);
      draw_vowel(ct, v_idx, ox + 56.0f, oy + 6.0f, 36.0f, 88.0f);
    } else {
      draw_base_consonant(ct, l_idx, ox + 8.0f, oy + 8.0f, 44.0f, 48.0f);
      draw_vowel(ct, v_idx, ox + 56.0f, oy + 6.0f, 36.0f, 54.0f);
      draw_jongseong(ct, t_idx, ox + 14.0f, oy + 62.0f, 72.0f, 32.0f);
    }
  } else if (is_horizontal_vowel(v_idx)) {
    if (!has_t) {
      draw_base_consonant(ct, l_idx, ox + 18.0f, oy + 8.0f, 64.0f, 42.0f);
      draw_vowel(ct, v_idx, ox + 12.0f, oy + 54.0f, 76.0f, 38.0f);
    } else {
      draw_base_consonant(ct, l_idx, ox + 18.0f, oy + 6.0f, 64.0f, 34.0f);
      draw_vowel(ct, v_idx, ox + 12.0f, oy + 42.0f, 76.0f, 26.0f);
      draw_jongseong(ct, t_idx, ox + 16.0f, oy + 70.0f, 68.0f, 26.0f);
    }
  } else {
    // Compound vowel (ㅘ, ㅙ, ㅚ, ㅝ, ㅞ, ㅟ, ㅢ)
    if (!has_t) {
      draw_base_consonant(ct, l_idx, ox + 10.0f, oy + 8.0f, 42.0f, 42.0f);
      draw_vowel(ct, v_idx, ox + 8.0f, oy + 48.0f, 84.0f, 46.0f);
    } else {
      draw_base_consonant(ct, l_idx, ox + 10.0f, oy + 6.0f, 42.0f, 36.0f);
      draw_vowel(ct, v_idx, ox + 8.0f, oy + 42.0f, 84.0f, 34.0f);
      draw_jongseong(ct, t_idx, ox + 16.0f, oy + 74.0f, 68.0f, 24.0f);
    }
  }
}

// -------------------------------------------------------------
// Digits & Basic Punctuation
// -------------------------------------------------------------
inline void draw_digit_or_symbol(const CanvasTransform &ct, uint32_t cp, float ox, float oy) {
  float l = ox + 18.0f, r = ox + 68.0f, t = oy + 12.0f, b = oy + 88.0f;
  float mx = ox + 43.0f, my = oy + 50.0f;

  switch (cp) {
    case '0':
      ct.poly({{l + 8, t}, {r - 8, t}, {r, t + 12}, {r, b - 12}, {r - 8, b}, {l + 8, b}, {l, b - 12}, {l, t + 12}}, true);
      break;
    case '1':
      ct.line(mx - 8, t + 12, mx, t);
      ct.line(mx, t, mx, b);
      ct.line(mx - 14, b, mx + 14, b);
      break;
    case '2':
      ct.poly({{l, t + 12}, {l + 8, t}, {r - 8, t}, {r, t + 12}, {l, b}, {r, b}});
      break;
    case '3':
      ct.poly({{l, t}, {r, t}, {mx + 4, my}, {r, my + 8}, {r, b - 8}, {r - 8, b}, {l, b}});
      break;
    case '4':
      ct.line(r - 10, t, l, my + 10);
      ct.line(l, my + 10, r, my + 10);
      ct.line(r - 10, t, r - 10, b);
      break;
    case '5':
      ct.poly({{r, t}, {l, t}, {l, my}, {r - 8, my}, {r, my + 8}, {r, b - 8}, {r - 8, b}, {l, b}});
      break;
    case '6':
      ct.poly({{r - 8, t}, {l + 8, t + 20}, {l, my}, {l, b - 12}, {l + 8, b}, {r - 8, b}, {r, b - 12}, {r, my + 8}, {r - 8, my}, {l, my}});
      break;
    case '7':
      ct.poly({{l, t}, {r, t}, {mx - 4, b}});
      break;
    case '8':
      ct.poly({{mx, t}, {r - 4, t + 6}, {r - 4, my - 6}, {mx, my}, {r, my + 8}, {r, b - 8}, {mx, b}, {l, b - 8}, {l, my + 8}, {mx, my}, {l + 4, my - 6}, {l + 4, t + 6}}, true);
      break;
    case '9':
      ct.poly({{r, my}, {r - 8, my}, {l, my - 8}, {l, t + 12}, {l + 8, t}, {r - 8, t}, {r, t + 12}, {r, b - 12}, {r - 8, b}, {l + 8, b - 8}});
      break;
    case '.':
      ct.fill_poly({{mx - 4, b - 8}, {mx + 4, b - 8}, {mx + 4, b}, {mx - 4, b}});
      break;
    case ',':
      ct.poly({{mx + 2, b - 8}, {mx + 2, b}, {mx - 4, b + 6}});
      break;
    case ':':
      ct.fill_poly({{mx - 4, my - 16}, {mx + 4, my - 16}, {mx + 4, my - 8}, {mx - 4, my - 8}});
      ct.fill_poly({{mx - 4, my + 12}, {mx + 4, my + 12}, {mx + 4, my + 20}, {mx - 4, my + 20}});
      break;
    case '?':
      ct.poly({{l + 6, t + 10}, {l + 12, t}, {r - 12, t}, {r, t + 12}, {mx + 6, my}, {mx, my + 14}, {mx, my + 22}});
      ct.fill_poly({{mx - 4, b - 8}, {mx + 4, b - 8}, {mx + 4, b}, {mx - 4, b}});
      break;
    case '!':
      ct.line(mx, t, mx, b - 16);
      ct.fill_poly({{mx - 4, b - 8}, {mx + 4, b - 8}, {mx + 4, b}, {mx - 4, b}});
      break;
    case '/':
      ct.line(l + 4, b, r - 4, t);
      break;
    case '-':
      ct.line(l + 4, my, r - 4, my);
      break;
    case '+':
      ct.line(l + 6, my, r - 6, my);
      ct.line(mx, my - (r - l) * 0.4f, mx, my + (r - l) * 0.4f);
      break;
    case '%':
      ct.line(r - 6, t + 4, l + 6, b - 4);
      ct.circle(l + 14, t + 16, 7.0f);
      ct.circle(r - 14, b - 16, 7.0f);
      break;
    case '(':
      ct.poly({{r - 12, t}, {l + 8, my}, {r - 12, b}});
      break;
    case ')':
      ct.poly({{l + 12, t}, {r - 8, my}, {l + 12, b}});
      break;
    case '[':
      ct.poly({{r - 10, t}, {l + 8, t}, {l + 8, b}, {r - 10, b}});
      break;
    case ']':
      ct.poly({{l + 10, t}, {r - 8, t}, {r - 8, b}, {l + 10, b}});
      break;
    case 0x2605: // ★
    case 0x25C6: {
      std::vector<Pt> star;
      for (int i = 0; i < 10; i++) {
        float angle = -1.570796f + i * 0.6283185f;
        float dist = (i % 2 == 0) ? 28.0f : 12.0f;
        star.push_back({mx + std::cos(angle) * dist, my + std::sin(angle) * dist});
      }
      ct.fill_poly(star);
      break;
    }
    case 0x2606: { // ☆
      std::vector<Pt> star;
      for (int i = 0; i < 10; i++) {
        float angle = -1.570796f + i * 0.6283185f;
        float dist = (i % 2 == 0) ? 28.0f : 12.0f;
        star.push_back({mx + std::cos(angle) * dist, my + std::sin(angle) * dist});
      }
      ct.poly(star, true);
      break;
    }
    case 0x25C0: // ◀
      ct.fill_poly({{r - 6, t + 6}, {l + 6, my}, {r - 6, b - 6}});
      break;
    case 0x25B6: // ▶
      ct.fill_poly({{l + 6, t + 6}, {r - 6, my}, {l + 6, b - 6}});
      break;
    case 0x25B2: // ▲
      ct.fill_poly({{mx, t + 6}, {r - 6, b - 6}, {l + 6, b - 6}});
      break;
    case 0x25BC: // ▼
      ct.fill_poly({{l + 6, t + 6}, {r - 6, t + 6}, {mx, b - 6}});
      break;
    case 0x25CF: // ●
      ct.circle(mx, my, 22.0f);
      for (int rad = 1; rad <= 21; rad++) {
        ct.circle(mx, my, static_cast<float>(rad));
      }
      break;
  }
}

// -------------------------------------------------------------
// Standalone Jamo Support (U+3131..U+3163)
// -------------------------------------------------------------
inline int compat_consonant_to_base(uint32_t cp) {
  switch (cp) {
    case 0x3131: return 0;  // ㄱ
    case 0x3132: return 1;  // ㄲ
    case 0x3134: return 2;  // ㄴ
    case 0x3137: return 3;  // ㄷ
    case 0x3138: return 4;  // ㄸ
    case 0x3139: return 5;  // ㄹ
    case 0x3141: return 6;  // ㅁ
    case 0x3142: return 7;  // ㅂ
    case 0x3143: return 8;  // ㅃ
    case 0x3145: return 9;  // ㅅ
    case 0x3146: return 10; // ㅆ
    case 0x3147: return 11; // ㅇ
    case 0x3148: return 12; // ㅈ
    case 0x3149: return 13; // ㅉ
    case 0x314A: return 14; // ㅊ
    case 0x314B: return 15; // ㅋ
    case 0x314C: return 16; // ㅌ
    case 0x314D: return 17; // ㅍ
    case 0x314E: return 18; // ㅎ
    default: return -1;
  }
}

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

inline int codepoint_advance(uint32_t code) {
  if (code == ' ') return 42;
  if (code == '.' || code == ',' || code == ':') return 52;
  if (code == '(' || code == ')' || code == '[' || code == ']') return 68;
  if (code >= '0' && code <= '9') return 76;
  if (code == '/' || code == '-' || code == '+' || code == '?' || code == '!') return 82;
  if (code == '%') return 92;
  if (code >= 0xAC00 && code <= 0xD7A3) return 104;
  return 96;
}

inline int measure_hangul_line_px(const std::string &text, float cell_size) {
  auto cps = utf8_to_codepoints(text);
  int cursor_x = 8;
  for (uint32_t cp : cps) {
    cursor_x += codepoint_advance(cp);
  }
  int vb_width = std::max(40, cursor_x + 8);
  return std::max(8, static_cast<int>(std::lround((vb_width / 100.0f) * cell_size)));
}

inline void draw_hangul_line(esphome::display::Display &it, int x, int y, const std::string &text,
                             float cell_size, float stroke_width, esphome::Color color,
                             bool center_x = false) {
  int px_width = measure_hangul_line_px(text, cell_size);
  int start_x = center_x ? (x - px_width / 2) : x;
  CanvasTransform ct(&it, start_x, y, cell_size, stroke_width, color);

  auto cps = utf8_to_codepoints(text);
  float cursor_x = 8.0f;
  for (uint32_t cp : cps) {
    int adv = codepoint_advance(cp);
    if (cp != ' ') {
      if (cp >= 0xAC00 && cp <= 0xD7A3) {
        draw_hangul_syllable(ct, cp, cursor_x, 0.0f);
      } else {
        int base_c = compat_consonant_to_base(cp);
        if (base_c >= 0) {
          draw_base_consonant(ct, base_c, cursor_x + 18.0f, 18.0f, 64.0f, 64.0f);
        } else {
          draw_digit_or_symbol(ct, cp, cursor_x, 0.0f);
        }
      }
    }
    cursor_x += adv;
  }
}

inline std::vector<std::string> wrap_korean_sentence(const std::string &sentence, size_t max_chars_per_line) {
  std::vector<std::string> lines;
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

  std::string current;
  size_t current_cp_len = 0;
  for (const auto &word : words) {
    size_t word_cp_len = utf8_to_codepoints(word).size();
    if (current.empty()) {
      current = word;
      current_cp_len = word_cp_len;
    } else if (current_cp_len + 1 + word_cp_len <= max_chars_per_line) {
      current += " " + word;
      current_cp_len += 1 + word_cp_len;
    } else {
      lines.push_back(current);
      current = word;
      current_cp_len = word_cp_len;
    }
  }
  if (!current.empty()) {
    lines.push_back(current);
  }
  return lines;
}

// Auto-scaling Korean Sentence Renderer (supports short, medium, and 100+ char sentences)
inline void draw_hangul_sentence_centered(esphome::display::Display &it, int center_x, int center_y,
                                          const std::string &sentence, esphome::Color color) {
  size_t len = utf8_to_codepoints(sentence).size();
  size_t max_chars = 11;
  float cell_size = 54.0f;
  float stroke_width = 9.0f;
  int gap = 18;

  if (len <= 12) {
    max_chars = 10;
    cell_size = 58.0f;
    stroke_width = 9.2f;
    gap = 20;
  } else if (len <= 25) {
    max_chars = 12;
    cell_size = 48.0f;
    stroke_width = 8.8f;
    gap = 18;
  } else if (len <= 45) {
    max_chars = 15;
    cell_size = 40.0f;
    stroke_width = 8.0f;
    gap = 14;
  } else if (len <= 75) {
    max_chars = 19;
    cell_size = 32.0f;
    stroke_width = 7.0f;
    gap = 12;
  } else {
    max_chars = 24;
    cell_size = 26.0f;
    stroke_width = 6.0f;
    gap = 9;
  }

  auto lines = wrap_korean_sentence(sentence, max_chars);
  if (lines.empty()) return;

  int line_height = static_cast<int>(std::lround(cell_size));
  int total_h = static_cast<int>(lines.size()) * line_height + (static_cast<int>(lines.size()) - 1) * gap;
  int cur_y = center_y - total_h / 2;

  for (const auto &ln : lines) {
    draw_hangul_line(it, center_x, cur_y, ln, cell_size, stroke_width, color, true);
    cur_y += line_height + gap;
  }
}

}  // namespace sticky_hangul
