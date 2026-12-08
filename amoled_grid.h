#pragma once
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <string>
#include "esphome/components/display/display.h"
#include "esphome/core/log.h"
#include "led_faces.h"  // the gallery's face thumbnails
#include <vector>

// Frame skipping: the display lambda draws into a Recorder, which keeps the frame as a list of drawing calls
// instead of drawing it. flush() compares that list with the last frame's and, when they differ, draws straight
// into the panel driver's frame buffer (Surface), and only the display columns the calls that changed touch (and
// of those, only the rows they span): just those columns are sent. An unchanged face costs no drawing and no SPI
// transfer at all; a blink redraws and sends the eyes' columns, not the screen. Shapes stay whole calls.
class Recorder : public esphome::display::Display {
 public:
  // mipi_spi's buffer at rotation 270 without hardware rotation: display (x, y) is px[(W - 1 - x) * H + y], so a
  // display column is one native row, H pixels in a run. The driver can only send whole native rows (it garbles
  // narrower windows), which is why the unit of sending is a column. dirty(r0, r1) sends native rows r0..r1.
  struct Surface {
    uint16_t *px = nullptr;
    uint16_t (*color)(esphome::Color) = nullptr;
    void (*dirty)(int row0, int row1) = nullptr;
  };
  explicit Recorder(esphome::display::Display &target) : target_(target) { ops_.reserve(512); }  // no buffer: draws nothing
  Recorder(esphome::display::Display &target, Surface surf) : Recorder(target) { surf_ = surf; }
  void circle(int x, int y, int r, esphome::Color c) { this->add_(CIRCLE, x, y, r, 0, c); }
  void rect(int x, int y, int w, int h, esphome::Color c) { this->add_(RECT, x, y, w, h, c); }
  // A square around (x, y), r to each side, its corners rounded with radius cr (cr == r is the circle).
  void rsquare(int x, int y, int r, int cr, esphome::Color c) { this->add_(RSQUARE, x, y, r, std::clamp(cr, 0, r), c); }
  // Text arrives one pixel at a time: a pixel next to the last one (same colour, same row or column, either way)
  // grows it into a rect, so a glyph row is one call instead of one per pixel.
  void draw_pixel_at(int x, int y, esphome::Color c) override {
    if (!ops_.empty()) {
      Op &o = ops_.back();
      if ((o.kind == PIXEL || o.kind == RECT) && o.c == c) {
        int w = o.kind == PIXEL ? 1 : o.a, h = o.kind == PIXEL ? 1 : o.b;
        bool row = h == 1 && y == o.y && (x == o.x + w || x == o.x - 1);
        bool col = w == 1 && x == o.x && (y == o.y + h || y == o.y - 1);
        if (row || col) {
          o.kind = RECT;
          o.a = w + row; o.b = h + col;
          o.x = std::min(o.x, (int32_t) x); o.y = std::min(o.y, (int32_t) y);
          return;
        }
      }
    }
    this->add_(PIXEL, x, y, 0, 0, c);
  }
  // A fill covers everything drawn before it, so it starts the frame over.
  void fill(esphome::Color c) override {
    ops_.clear();
    bg_ = c;
  }
  // Draws and sends what changed since the last frame. Returns whether anything did.
  bool flush() {
    const int W = target_.get_width(), H = target_.get_height();
    // The calls the two frames share at the start (a) and at the end (b) draw the same either side of the ones
    // between, so only the columns those touch, in either frame, can look different.
    size_t n = ops_.size(), m = prev_.size(), a = 0, b = 0;
    while (a < n && a < m && ops_[a] == prev_[a]) a++;
    bool all = full_ || !(bg_ == prev_bg_), changed = all || n != m || a < n;
    if (changed) {
      while (b < n - a && b < m - a && ops_[n - 1 - b] == prev_[m - 1 - b]) b++;
      // What to redraw: the columns those calls touch (cols_) and the rows between their top and bottom (y0..y1).
      cols_.assign(W, all);
      int y0 = all ? 0 : H, y1 = all ? H - 1 : -1;
      auto mark = [&](const std::vector<Op> &v, size_t end) {
        for (size_t i = a; i < end; i++) {
          const Op &o = v[i];
          int r = o.kind == CIRCLE || o.kind == RSQUARE ? o.a : 0, w = o.kind == RECT ? o.a : 1, h = o.kind == RECT ? o.b : 1;
          for (int x = std::max<int>(o.x - r, 0); x < o.x + r + w && x < W; x++) cols_[x] = 1;
          y0 = std::min<int>(y0, o.y - r), y1 = std::max<int>(y1, o.y + r + h - 1);
        }
      };
      mark(ops_, n - b);
      mark(prev_, m - b);
      y0_ = std::max(y0, 0), y1_ = std::min(y1, H - 1);
      if (surf_.px && y0_ <= y1_) {
        const uint16_t bg = surf_.color(bg_);
        for (int x = 0; x < W; x++)
          if (cols_[x]) std::fill_n(surf_.px + (W - 1 - x) * H + y0_, y1_ - y0_ + 1, bg);
        for (const auto &o : ops_) this->draw_(o, W, H);
        for (int x = 0; x < W; x++) {  // each run of columns goes out as its own window
          if (!cols_[x]) continue;
          int xa = x;
          while (x + 1 < W && cols_[x + 1]) x++;
          surf_.dirty(W - 1 - x, W - 1 - xa);
        }
      }
      sent_++;
    }
    prev_.swap(ops_);
    prev_bg_ = bg_;
    full_ = false;
    ops_.clear();
    return changed;
  }
  void invalidate() { full_ = true; }  // next flush redraws and sends the whole screen
  // The frame last flushed, call by call, as its box and colour: f(x0, y0, x1, y1, c). For the LED strip (strip::).
  template<class F> void each_shape(F f) const {
    for (const auto &o : prev_) {
      int r = o.kind == CIRCLE || o.kind == RSQUARE ? o.a : 0, w = o.kind == RECT ? o.a : 1, h = o.kind == RECT ? o.b : 1;
      f(o.x - r, o.y - r, o.x + r + w - 1, o.y + r + h - 1, o.c);
    }
  }
  esphome::Color background() const { return prev_bg_; }
  int take_sent() { int n = sent_; sent_ = 0; return n; }
  size_t take_peak() { size_t n = peak_; peak_ = 0; return n; }      // most calls in one frame since the last take
  size_t take_dropped() { size_t n = dropped_; dropped_ = 0; return n; }
  void update() override {}
  esphome::display::DisplayType get_display_type() override { return esphome::display::DISPLAY_TYPE_COLOR; }

 protected:
  enum Kind : uint8_t { CIRCLE, RECT, PIXEL, RSQUARE };
  struct Op {
    Kind kind; int32_t x, y, a, b; esphome::Color c;
    bool operator==(const Op &o) const { return kind == o.kind && x == o.x && y == o.y && a == o.a && b == o.b && c.r == o.c.r && c.g == o.c.g && c.b == o.c.b; }
  };
  // ponytail: a hard cap so a heavy frame drops its last calls instead of running out of memory (it did: text,
  // pixel by pixel, on the IMU toy). Raise it if a screen comes out cut off; the log says when it hits.
  static constexpr size_t MAX_OPS = 6000;
  void add_(Kind k, int x, int y, int a, int b, esphome::Color c) {
    if (ops_.size() >= MAX_OPS) { dropped_++; return; }
    ops_.push_back({k, x, y, a, b, c});
    peak_ = std::max(peak_, ops_.size());
  }
  // One call into the buffer, clipped to the columns and rows being redrawn. Every shape is a set of column runs.
  void draw_(const Op &o, int W, int H) {
    const uint16_t c = surf_.color(o.c);
    auto run = [&](int x, int y, int h) {
      int ya = std::max(y, y0_), yb = std::min(y + h, y1_ + 1);
      if (x >= 0 && x < W && cols_[x] && ya < yb) std::fill_n(surf_.px + (W - 1 - x) * H + ya, yb - ya, c);
    };
    if (o.kind == CIRCLE || o.kind == RSQUARE) {
      // A square with corners of radius cr (the circle: cr = r). Half-height of each column: the flat part, plus
      // in the corner columns (d px into the corner) the most h with h² + d² <= cr² + cr (the midpoint circle's
      // outline).
      const int cr = o.kind == CIRCLE ? o.a : o.b, flat = o.a - cr, rr = cr * cr + cr;
      for (int dx = -o.a, h = 0; dx <= 0; dx++) {
        int d = std::max(0, -dx - flat), hy;
        while ((h + 1) * (h + 1) + d * d <= rr) h++;
        hy = flat + h;
        run(o.x + dx, o.y - hy, 2 * hy + 1);
        if (dx) run(o.x - dx, o.y - hy, 2 * hy + 1);
      }
    } else {
      int w = o.kind == RECT ? o.a : 1, h = o.kind == RECT ? o.b : 1;
      for (int x = std::max<int>(o.x, 0); x < o.x + w && x < W; x++) run(x, o.y, h);
    }
  }
  int get_width_internal() override { return target_.get_width(); }
  int get_height_internal() override { return target_.get_height(); }
  esphome::display::Display &target_;
  Surface surf_;
  std::vector<Op> ops_, prev_;
  std::vector<uint8_t> cols_;  // per display column: redrawn this flush
  int y0_ = 0, y1_ = -1;
  esphome::Color bg_, prev_bg_;
  bool full_ = true;
  int sent_ = 0;
  size_t peak_ = 0, dropped_ = 0;
};

// The 3 Extra LEDs along the top edge of the display, right to left as you face it (LED 1 right, LED 3 left). Each
// shows the brightest thing on screen near it, fainter the further away: a dot on the left lights LED 3, some of
// LED 2 and none of LED 1. In display coordinates (the panel as mounted, not turned with the face): the LEDs are
// fixed to the panel, so they stay right whichever way the face is turned.
namespace strip {
constexpr int N = 3;
constexpr float X[N] = {5 / 6.0f, 3 / 6.0f, 1 / 6.0f};  // tuning knob: each LED along the top, 0 = the display's left
constexpr float REACH = 0.5f;   // tuning knob: an LED fades out this far from its middle (fraction of the width)
constexpr float BOTTOM = 0.5f;  // tuning knob: how much the bottom edge counts (the top, next to the LEDs: 1)
constexpr float EASE = 0.4f;    // tuning knob: how far each Screen effect step goes toward the target
inline esphome::Color target[N];
inline uint32_t sampled_ms = 0;
// How much LED i sees a shape spanning x0..x1 from its top y0, on a w x h display. Past the end LEDs counts as at them.
inline float weight(int i, int x0, int y0, int x1, int w, int h) {
  float lo = X[N - 1] * w, hi = X[0] * w, cx = X[i] * w;
  float a = std::clamp((float) x0, lo, hi), b = std::clamp((float) x1, lo, hi);
  float dx = cx < a ? a - cx : cx > b ? cx - b : 0;
  float wy = 1 - (1 - BOTTOM) * std::clamp(y0 / (float) h, 0.0f, 1.0f);
  return std::max(0.0f, 1 - dx / (REACH * w)) * wy;
}
inline void clear() { for (auto &t : target) t = esphome::Color(0, 0, 0); }
inline void add(int x0, int y0, int x1, int y1, esphome::Color c, int w, int h) {
  for (int i = 0; i < N; i++) {
    float k = weight(i, x0, y0, x1, w, h);
    auto &t = target[i];
    if (k > 0) t = esphome::Color(std::max<int>(t.r, c.r * k), std::max<int>(t.g, c.g * k), std::max<int>(t.b, c.b * k));
  }
}
// From the frame just sent, times k (the panel's brightness, which never reaches the colours; 0 = dark).
inline void sample(const Recorder &rec, int w, int h, float k, uint32_t now) {
  clear();
  if (k > 0) {
    add(0, 0, w - 1, h - 1, rec.background(), w, h);
    rec.each_shape([&](int x0, int y0, int x1, int y1, esphome::Color c) { add(x0, y0, x1, y1, c, w, h); });
    for (auto &t : target) t = esphome::Color(t.r * k, t.g * k, t.b * k);
  }
  sampled_ms = now;
}
// The Screen effect (Extra LEDs): each LED eases toward its target, its white part on the W channel (RGBW). Nothing
// sampled for 200 ms (the panel asleep: the display lambda returns early): dark. The eased colour is kept here, not
// read back from the light: that comes back gamma-uncorrected, rounded up at the low end, and a fade got stuck
// a step above black (a faint white glow when idle).
inline esphome::Color shown[N];
template<class Light> inline void show(Light &it, uint32_t now) {
  auto ease = [](int a, int b) { int d = (int) ((b - a) * EASE); return a + (d ? d : (b > a) - (b < a)); };
  for (int i = 0; i < N && i < (int) it.size(); i++) {
    esphome::Color t = now - sampled_ms < 200 ? target[i] : esphome::Color(0, 0, 0), &cur = shown[i];
    int w = std::min({t.r, t.g, t.b});
    cur = esphome::Color(ease(cur.r, t.r - w), ease(cur.g, t.g - w), ease(cur.b, t.b - w), ease(cur.w, w));
    it[i] = cur;
  }
}
}  // namespace strip

// Control sheet (display mode 13). Laid out in "upright" px: the screen as the face is turned (face_rotation,
// from the IMU), 448x368 at 0/180 and 368x448 at 90/270. to_panel/to_upright are MatrixGrid::draw_dot's mapping.
namespace ui {
constexpr int PANEL_W = 448, PANEL_H = 368;  // native display px (after touchscreen transform)
constexpr int OPEN_EDGE = 50;                // a swipe starting this close to the top (drawer) / bottom (toys) edge
inline int edge_held = 0;                    // a finger is down in that band on the idle face: 1 top, 2 bottom
inline bool portrait(int rot) { return rot == 90 || rot == 270; }
inline int view_w(int rot) { return portrait(rot) ? PANEL_H : PANEL_W; }
inline int view_h(int rot) { return portrait(rot) ? PANEL_W : PANEL_H; }
// The face grid's dots in upright px (same numbers as MatrixGrid::set_rotation): 22 px cells in landscape, 18 in
// portrait, the 20x10 face centred, so the rows above it start at -3 (landscape) or -7 (portrait).
inline int cell(int rot) { return portrait(rot) ? 18 : 22; }
inline int grid_ox(int rot) { return (view_w(rot) - 20 * cell(rot)) / 2; }
inline int grid_oy(int rot) { return (view_h(rot) - 10 * cell(rot)) / 2; }
inline int top_row(int rot) { return -(grid_oy(rot) / cell(rot)); }
// Control drawer (display mode 13), in dot rows from the screen's top row: four bars of BAR_W dots (volume,
// brightness, LED max brightness, battery), a separator (where a dragged slider's value prints), three icons on ICON_ROW (Claude
// mode at ICON_X[0], the mic mute at ICON_X[1], the actions page at ICON_X[2]) and a handle; SHEET_ROWS rows in all, a tap below them closes
// it. The actions page keeps its handle on ACTIONS_HANDLE_ROW.
constexpr int BAR_X = 2, BAR_W = 16, VOL_ROW = 1, BRI_ROW = 4, LED_ROW = 7, BAT_ROW = 10, SEP_ROW = 12, ICON_ROW = 14,
              HANDLE_ROW = 16, SHEET_ROWS = 17, ACTIONS_HANDLE_ROW = 12;  // the bars 3 rows apart: each one's touch band is its row ± 1
constexpr int ICON_X[3] = {3, 9, 14};  // the icons' left columns (Clawd is 5 wide, the mic and the dots 3)
// Taller than the screen (landscape), the drawer scrolls by whole dot rows: sheet_scroll rows up, at most max_scroll.
// A touch on it is undecided (sheet_drag 0) until it moves DECIDE_PX: then across drags the bar it started on (1),
// up / down scrolls (2). sheet_scroll_from: the scroll when the finger came down.
inline int sheet_scroll = 0, sheet_scroll_from = 0, sheet_drag = 0;
constexpr int DECIDE_PX = 12;  // tuning knob
inline int max_scroll(int rot) {
  return std::max(0, SHEET_ROWS - (view_h(rot) - grid_oy(rot) - top_row(rot) * cell(rot)) / cell(rot));
}
inline int sheet_top(int rot) { return top_row(rot) - sheet_scroll; }  // the grid row the drawer's row 0 is drawn on
inline int row_at(int rot, int uy) { return (int) floorf((uy - grid_oy(rot)) / (float) cell(rot)) - sheet_top(rot); }
inline int sheet_h(int rot) { return grid_oy(rot) + (sheet_top(rot) + SHEET_ROWS) * cell(rot); }
// The finger has moved (dx, dy) upright px since it came down on the drawer.
inline void sheet_move(int rot, int dx, int dy) {
  if (!sheet_drag && std::max(abs(dx), abs(dy)) >= DECIDE_PX) sheet_drag = abs(dy) > abs(dx) ? 2 : 1;
  if (sheet_drag == 2) sheet_scroll = std::clamp(sheet_scroll_from - (int) lroundf(dy / (float) cell(rot)), 0, max_scroll(rot));
}
inline void to_panel(int rot, int ux, int uy, int &px, int &py) {
  px = ux, py = uy;
  if (rot == 90)  { px = uy;               py = PANEL_H - 1 - ux; }
  if (rot == 180) { px = PANEL_W - 1 - ux; py = PANEL_H - 1 - uy; }
  if (rot == 270) { px = PANEL_W - 1 - uy; py = ux; }
}
inline void to_upright(int rot, int px, int py, int &ux, int &uy) {
  ux = px, uy = py;
  if (rot == 90)  { ux = PANEL_H - 1 - py; uy = px; }
  if (rot == 180) { ux = PANEL_W - 1 - px; uy = PANEL_H - 1 - py; }
  if (rot == 270) { ux = py;               uy = PANEL_W - 1 - px; }
}
// Which item a touch starting at upright y belongs to: 0 none, 1 volume, 2 brightness, 3 LED max brightness,
// 4 battery (the bar's row and one either side). Page 2 (actions) uses the first three rows: 1 restart, 2 power
// off, 3 demo.
inline int slider_at(int rot, int uy) {
  const int rows[4] = {VOL_ROW, BRI_ROW, LED_ROW, BAT_ROW};
  for (int i = 0, r = row_at(rot, uy); i < 4; i++)
    if (abs(r - rows[i]) <= 1) return i + 1;
  return 0;
}
// Which icon a tap at upright (ux, uy) hit: 0 none, 1 Claude mode, 2 the actions page, 3 the mic mute (the icon's
// rows and one either side; the row in thirds, split halfway between the icons).
inline int icon_at(int rot, int ux, int uy) {
  if (abs(row_at(rot, uy) - ICON_ROW) > 2) return 0;
  int col = (ux - grid_ox(rot)) / cell(rot);
  return col < 8 ? 1 : col < 13 ? 3 : 2;
}
inline float slider_value(int rot, int ux) {
  float x0 = grid_ox(rot) + BAR_X * cell(rot);
  return std::clamp((ux - x0) / (BAR_W * cell(rot)), 0.0f, 1.0f);
}

// Draws in upright px onto the panel. Text goes through draw_pixel_at; rect/circle map to one panel call each.
class View : public esphome::display::Display {
 public:
  explicit View(Recorder &target) : target_(target) {}
  void set_rotation(int rot) { rot_ = rot; }
  void rect(int x, int y, int w, int h, esphome::Color c) {
    int ax, ay, bx, by;
    to_panel(rot_, x, y, ax, ay);
    to_panel(rot_, x + w - 1, y + h - 1, bx, by);
    target_.rect(std::min(ax, bx), std::min(ay, by), abs(bx - ax) + 1, abs(by - ay) + 1, c);
  }
  void circle(int x, int y, int r, esphome::Color c) {
    int px, py;
    to_panel(rot_, x, y, px, py);
    target_.circle(px, py, r, c);
  }
  void draw_pixel_at(int x, int y, esphome::Color c) override {
    int px, py;
    to_panel(rot_, x, y, px, py);
    target_.draw_pixel_at(px, py, c);
  }
  void update() override {}
  esphome::display::DisplayType get_display_type() override { return esphome::display::DISPLAY_TYPE_COLOR; }

 protected:
  int get_width_internal() override { return view_w(rot_); }
  int get_height_internal() override { return portrait(rot_) ? PANEL_W : PANEL_H; }
  Recorder &target_;
  int rot_ = 0;
};

}  // namespace ui

// A virtual "LED matrix" of 20x10 round dots on the 448x368 AMOLED (grid is 440x220, centred).
// Faces (led_faces.h) are drawn per dot with draw_dot(). Everything else in the Voice PE lambda
// (text, sprites, progress, equalizer) still talks 16x8, so draw_pixel_at() lands in the middle 16x8.
// set_rotation() turns the face to match how the device is held: 0/180 landscape (22 px cells),
// 90/270 portrait (the 368 px side holds 20 dots, so 18 px cells, grid 360x180).
class MatrixGrid : public esphome::display::Display {
 public:
  static constexpr int DW = 20, DH = 10, CELL = 22, DOT_R = 9;  // 18 px dots on a 22 px pitch (4 px gaps)
  static constexpr int LW = 16, LH = 8, LX = (DW - LW) / 2, LY = (DH - LH) / 2;
  explicit MatrixGrid(Recorder &target) : target_(target) { this->set_rotation(0); }
  void set_rotation(int rot) {
    if (rot == rot_) return;
    rot_ = rot;
    bool portrait = rot == 90 || rot == 270;
    int uw = portrait ? target_.get_height() : target_.get_width();
    int uh = portrait ? target_.get_width() : target_.get_height();
    cell_ = std::min(uw / DW, uh / DH);
    r_ = cell_ * DOT_R / CELL;
    ox_ = (uw - DW * cell_) / 2;
    oy_ = (uh - DH * cell_) / 2;
  }
  // Shift every dot by (dx, dy) dots, e.g. to make the face look toward a tilt. The 20x10 grid leaves
  // the 16x8 faces 2 dots of room left/right and 1 above/below.
  void set_look(int dx, int dy) { look_dx_ = dx; look_dy_ = dy; }
  // Shrink every dot toward the grid's centre (1 = as is), e.g. the face pressed down during a hold.
  void set_scale(float k) { scale_ = k; }
  // Dots as squares with rounded corners: the corner radius as a share of the dot's (1 = round, the default).
  void set_corner(float k) { corner_ = k; }
  // Shift every dot by (dx, dy) px, as the face is turned: motion finer than a dot (see clawd_motion).
  void set_shift(float dx, float dy) { shift_x_ = dx; shift_y_ = dy; }
  void draw_dot(int x, int y, esphome::Color c) {
    x += look_dx_;
    y += look_dy_;
    if (x < 0 || x >= DW || y < 0 || y >= DH) return;
    this->dot_at(x, y, c);
  }
  // A dot at face-grid position (x, y) with no bounds or look shift: negative y is the rows above the face.
  void dot_at(int x, int y, esphome::Color c) {
    if ((c.r | c.g | c.b) == 0) return;
    int ux = ox_ + x * cell_ + cell_ / 2 + (int) lroundf(shift_x_), uy = oy_ + y * cell_ + cell_ / 2 + (int) lroundf(shift_y_), r = r_;
    if (scale_ != 1) {
      int cx = ox_ + DW * cell_ / 2, cy = oy_ + DH * cell_ / 2;
      ux = cx + (ux - cx) * scale_, uy = cy + (uy - cy) * scale_, r = std::max(1, (int) (r_ * scale_));
    }
    int w = target_.get_width(), h = target_.get_height();
    int px = ux, py = uy;  // rotation 0
    if (rot_ == 90)  { px = uy;         py = h - 1 - ux; }
    if (rot_ == 180) { px = w - 1 - ux; py = h - 1 - uy; }
    if (rot_ == 270) { px = w - 1 - uy; py = ux; }
    if (corner_ < 1) target_.rsquare(px, py, r, (int) (r * corner_), c);
    else target_.circle(px, py, r, c);
  }
  // The face grid continued over the whole screen: every dot of the same pitch, size and alignment that fits
  // (20x16 landscape, 20x24 portrait; the face's 20x10 is the middle of it). f(px, py) colours each dot from
  // its centre in panel px. For full-screen effects (water).
  template<typename F> void fill_screen_dots(F f) {
    bool portrait = rot_ == 90 || rot_ == 270;
    int uw = portrait ? target_.get_height() : target_.get_width();
    int uh = portrait ? target_.get_width() : target_.get_height();
    for (int uy = oy_ % cell_ + cell_ / 2; uy + r_ < uh; uy += cell_)
      for (int ux = ox_ % cell_ + cell_ / 2; ux + r_ < uw; ux += cell_) {
        int px, py;
        ui::to_panel(rot_, ux, uy, px, py);
        esphome::Color c = f(px, py);
        if (c.r | c.g | c.b) target_.circle(px, py, r_, c);
      }
  }
  void draw_pixel_at(int x, int y, esphome::Color c) override {
    if (x < 0 || x >= LW || y < 0 || y >= LH) return;
    this->draw_dot(x + LX, y + LY, c);
  }
  // Clears the whole screen (the Recorder then redraws and sends only the columns that changed).
  void fill(esphome::Color c) override {
    target_.fill(esphome::Color::BLACK);
    for (int y = 0; y < LH; y++)
      for (int x = 0; x < LW; x++) this->draw_pixel_at(x, y, c);
  }
  void update() override {}
  esphome::display::DisplayType get_display_type() override { return esphome::display::DISPLAY_TYPE_COLOR; }

 protected:
  int get_width_internal() override { return LW; }
  int get_height_internal() override { return LH; }
  Recorder &target_;
  int rot_ = -1, cell_, r_, ox_, oy_, look_dx_ = 0, look_dy_ = 0;
  float scale_ = 1, corner_ = 1, shift_x_ = 0, shift_y_ = 0;
};

// "12:34" in 3x5 dot digits on the face grid (timer countdown, sleep clock), centred, rows 2-6. dx shifts it
// sideways (the clock moves a dot now and then, so an AMOLED doesn't burn it in).
// digit_dots / time_dots call f(x, y) for each dot of a 3x5 digit at (x, y), or of "ab" shifted by (dx, dy).
template<typename F> inline void digit_dots(int d, int x, int y, F f) {
  static const uint16_t DIGITS[10] = {  // 5 rows of 3 bits, top row first
      0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF};
  for (int row = 0; row < 5; row++)
    for (int col = 0; col < 3; col++)
      if (DIGITS[d % 10] >> (14 - row * 3 - col) & 1) f(x + col, y + row);
}
template<typename F> inline void time_dots(int a, int b, int dx, int dy, F f) {
  int x = 1 + dx, y = 2 + dy;  // 3+1+3 +1+ 1 +1+ 3+1+3 = 17 dots wide, rows 2-6
  digit_dots(a / 10, x, y, f);
  digit_dots(a, x + 4, y, f);
  f(x + 8, y + 1);
  f(x + 8, y + 3);
  digit_dots(b / 10, x + 10, y, f);
  digit_dots(b, x + 14, y, f);
}
inline void draw_time(MatrixGrid &g, int a, int b, esphome::Color c, int dx = 0) {
  time_dots(a, b, dx, 0, [&](int x, int y) { g.draw_dot(x, y, c); });
}
// The sleep clock: "a:b" wandering over the whole screen (the face's rows and the ones above and below it, as the
// face is turned) and bouncing off the edges like the DVD logo, so the AMOLED doesn't burn in. t in seconds.
inline void draw_drifting_time(MatrixGrid &g, int rot, int a, int b, esphome::Color c, float t) {
  static float x = 0, y = 0, vx = 0.7f, vy = 0.45f, last = 0;  // dots, dots/s
  float dt = std::clamp(t - last, 0.0f, 0.1f);
  last = t;
  int top = ui::top_row(rot), rows = 10 - 2 * top;  // 16 rows landscape, 24 portrait
  x += vx * dt, y += vy * dt;
  if (x < -1) x = -1, vx = fabsf(vx);
  if (x > 3) x = 3, vx = -fabsf(vx);  // the digits span 17 of the 20 columns
  if (y < top - 2) y = top - 2, vy = fabsf(vy);
  if (y > top + rows - 7) y = top + rows - 7, vy = -fabsf(vy);
  time_dots(a, b, (int) roundf(x), (int) roundf(y), [&](int px, int py) {
    if (px >= 0 && px < 20 && py >= top && py < top + rows) g.dot_at(px, py, c);
  });
}

// The battery's colour for its level: green over 50 %, yellow over 20 %, else red.
inline esphome::Color battery_color(float pct) {
  return pct > 50 ? esphome::Color(0x4c, 0xd9, 0x64) : pct > 20 ? esphome::Color(0xff, 0xc2, 0x4a)
                                                                : esphome::Color(0xff, 0x45, 0x3a);
}

// The charging face (USB power plugged in): the battery as it is, in its level's colour, 8 columns of 12.5 %
// filled to the level. From there the charge runs on to the end, one column per step, a white column in front
// and dim ones behind, then starts again from the level. f(x, y, colour) per dot.
template<typename F> inline void charging_dots(float pct, int step, F f) {
  const esphome::Color col = battery_color(pct), dim(col.r * 0.4f, col.g * 0.4f, col.b * 0.4f);
  for (int x = 4; x <= 13; x++) f(x, 2, col), f(x, 7, col);
  for (int y = 3; y <= 6; y++) f(4, y, col), f(13, y, col);
  f(14, 4, col), f(14, 5, col);  // the nub
  int lit = std::clamp((int) ceilf(pct / 12.5f), 1, 8), run = step % (8 - lit + 1);
  for (int x = 0; x < lit + run; x++) {
    esphome::Color c = x < lit ? col : x == lit + run - 1 ? esphome::Color(255, 255, 255) : dim;
    for (int y = 3; y <= 6; y++) f(5 + x, y, c);
  }
}

// Battery peek, for a few seconds after the screen wakes: a 5x3 dot battery (each column 20 %) in the rows above
// the face, top-right, with a nub dot. The columns light up one by one to the level, then it fades. Charging: the
// next column pulses. Under 15 % on battery: the lit column blinks red. t = ms since wake.
constexpr uint32_t BATTERY_PEEK_MS = 3500;
inline void draw_battery(MatrixGrid &g, uint32_t t, float pct, bool charging) {
  if (t >= BATTERY_PEEK_MS || std::isnan(pct)) return;
  float a = std::min({1.0f, t / 200.0f, (BATTERY_PEEK_MS - t) / 400.0f});  // fade in / out
  auto fade = [&](esphome::Color c, float k = 1.0f) {
    return esphome::Color(c.r * a * k, c.g * a * k, c.b * a * k);
  };
  const esphome::Color col = battery_color(charging ? 100 : pct);
  const esphome::Color off(0x2c, 0x30, 0x3a);
  const int X = 13, Y = -3;  // columns 13-17 plus the nub at 18: clear of the ~56 px screen corner
  int lit = std::clamp((int) ceilf(pct / 20.0f), 1, 5);
  int shown = std::min(lit, (int) (t / 120) + 1);  // count up one column per 120 ms
  bool blink_off = !charging && pct < 15 && (t / 300) % 2;
  float pulse = 0.5f + 0.5f * sinf(t * 0.006f);
  for (int x = 0; x < 5; x++) {
    esphome::Color c = fade(off);
    if (x < shown && !blink_off) c = fade(col);
    else if (charging && x == lit && shown == lit) c = fade(col, 0.2f + 0.6f * pulse);  // the one filling next
    for (int y = 0; y < 3; y++) g.dot_at(X + x, Y + y, c);
  }
  g.dot_at(X + 5, Y + 1, fade(off));
}

// A dark handle: a line as thick as a dot from column c0 to c1 (6 dots long by default, columns 7-12, the default
// face's mouth) with round ends, on dot row `row` of the face grid, in upright px so it turns with the face. The
// hint for the drawer and the gallery (swipe across it). Lighter while held (the gallery's handle, being dragged);
// k scales the colour (the idle face's hints fade out, see HINT_SHOW_MS).
constexpr int HINT_C0 = 15, HINT_C1 = 17;  // the short one top-right on the idle face: swipe down for the drawer
constexpr uint32_t HINT_SHOW_MS = 5000, HINT_FADE_MS = 1000;  // tuning knobs: the idle face's hints show, then fade
inline float hint_k(uint32_t idle_ms) {  // 1 while shown, down to 0 over the fade
  return idle_ms < HINT_SHOW_MS ? 1 : std::max(0.0f, 1 - (idle_ms - HINT_SHOW_MS) / (float) HINT_FADE_MS);
}
inline void draw_handle(Recorder &rec, int rot, int row, bool held = false, int c0 = 7, int c1 = 12, float k = 1) {
  static ui::View v(rec);
  v.set_rotation(rot);
  if (k <= 0) return;
  esphome::Color c = held ? esphome::Color(0x3c, 0x40, 0x4c) : esphome::Color(0x12, 0x14, 0x1a);
  c = esphome::Color(c.r * k, c.g * k, c.b * k);
  const int cell = ui::cell(rot), R = cell * MatrixGrid::DOT_R / MatrixGrid::CELL;  // the dots' radius
  int cy = ui::grid_oy(rot) + row * cell + cell / 2;
  int x0 = ui::grid_ox(rot) + c0 * cell + cell / 2, x1 = ui::grid_ox(rot) + c1 * cell + cell / 2;
  v.rect(x0, cy - R, x1 - x0, 2 * R + 1, c);
  v.circle(x0, cy, R, c);
  v.circle(x1, cy, R, c);
}

// The back handle, on the screen's top row while a toy is open (where the gallery has its handle): the handle's 6
// dots (columns 7-12) as a dot in front (column 7), a gap, and a line (9-12). A swipe from right to left starting
// in that edge band goes back to the face. Once, as the toy opens (since_ms), a glint runs along the line from
// right to left and the dot flashes as it arrives: the way to swipe. Dim, to pass for see-through (BACK_ALPHA),
// and k fades it out like the idle face's hints (hint_k); full and lighter while held.
// ponytail: "transparent" is just dim, so over a lit toy (water, the flashlight) it shows as a dark bar; blend
// with the dots under it if that bothers.
constexpr uint32_t BACK_SWEEP_MS = 600, BACK_FLASH_MS = 500;  // tuning knobs: the glint's run, the dot's flash
constexpr float BACK_ALPHA = 0.6f;                            // tuning knob: how dim it rests
inline void draw_back_handle(Recorder &rec, int rot, int row, bool held, uint32_t since_ms, float k = 1) {
  static ui::View v(rec);
  v.set_rotation(rot);
  k = held ? 1 : k * BACK_ALPHA;
  if (k <= 0) return;
  auto col = [k](int r, int g, int b) { return esphome::Color(r * k, g * k, b * k); };
  const int cell = ui::cell(rot), R = cell * MatrixGrid::DOT_R / MatrixGrid::CELL;
  const int cy = ui::grid_oy(rot) + row * cell + cell / 2, ox = ui::grid_ox(rot) + cell / 2;
  const int xd = ox + 7 * cell, x0 = ox + 9 * cell, x1 = ox + 12 * cell;
  const esphome::Color line = held ? col(0x60, 0x66, 0x74) : col(0x2c, 0x30, 0x3a);
  v.rect(x0, cy - R, x1 - x0, 2 * R + 1, line);
  v.circle(x0, cy, R, line);
  v.circle(x1, cy, R, line);
  float flash = held ? 1 : 0;
  if (!held && since_ms < BACK_SWEEP_MS + BACK_FLASH_MS) {
    int p = since_ms;
    if (p < (int) BACK_SWEEP_MS) v.circle(x1 - (x1 - x0) * p / (int) BACK_SWEEP_MS, cy, R, col(0xa0, 0xa8, 0xb8));
    else flash = 1 - (p - (int) BACK_SWEEP_MS) / (float) BACK_FLASH_MS;
  }
  v.circle(xd, cy, R, col(0x50 + 0xa0 * flash, 0x56 + 0xa0 * flash, 0x64 + 0x98 * flash));
}

// A tip: a line of text at the bottom centre of the screen (a toy's name as it opens, a face's as it is picked).
inline void draw_tip(Recorder &rec, int rot, esphome::font::Font *f, const char *text) {
  static ui::View v(rec);
  v.set_rotation(rot);
  v.print(ui::view_w(rot) / 2, ui::view_h(rot) - 22, f, esphome::Color::WHITE, esphome::display::TextAlign::CENTER, text);
}

// Offline badge: one red dot top-left on the screen (the status spot, as the face is turned), pulsing slowly like
// the muted mic, while there is no HA (no Wi-Fi, or Wi-Fi but no HA: one badge for both). Top-left, not top centre,
// so it stays off the handles (the face's, the gallery's, a toy's back handle) and the sheet's bars (from BAR_X on
// the row below). STATUS_COL: tuning knob, column 2 keeps the dot inside the panel's rounded corner (~56 px).
constexpr int STATUS_COL = 2;
inline void draw_status_dot(Recorder &rec, int rot, esphome::Color c) {
  static ui::View v(rec);
  v.set_rotation(rot);
  const int cell = ui::cell(rot), R = cell * MatrixGrid::DOT_R / MatrixGrid::CELL;
  v.circle(ui::grid_ox(rot) + STATUS_COL * cell + cell / 2, ui::grid_oy(rot) + ui::top_row(rot) * cell + cell / 2, R, c);
}
inline void draw_offline(Recorder &rec, int rot, uint32_t t) {
  float k = 0.45f + 0.55f * (0.5f + 0.5f * sinf(t * 0.003f));
  draw_status_dot(rec, rot, esphome::Color(0xff * k, 0x45 * k, 0x3a * k));
}
// The Fake HA app has the voice: a steady blue dot in the same spot (the display lambda checks the voice client).
inline void draw_app_voice(Recorder &rec, int rot) { draw_status_dot(rec, rot, esphome::Color(0x4f, 0xa3, 0xff)); }

// Control drawer (display mode 13) in dots, from the screen's top row (ui::top_row): volume (blue) as a sound
// wave the height of a dot over ui::BAR_W dot cells, each cell one half-wave (down, then up, ...), lit to the
// level on a dim track; brightness (yellow) and the LEDs' max brightness (violet, LED_COLOR) as bars of dots on the same kind of track; battery (green/yellow/red, pulsing past the fill while charging)
// as a solid bar over the same row; a separator line (left out while `readout`, the value printed there), the
// Claude mode icon (a little orange Clawd, dim while off), the mic mute's (a mic, red while muted, dim while not)
// and the actions page's (three grey dots), and the handle
// line (swipe up to close). Layout rows in ui::, scrolled by ui::sheet_scroll.
const esphome::Color LED_COLOR(0xbf, 0x7f, 0xff);
inline void draw_drawer(MatrixGrid &g, Recorder &rec, int rot, float vol, float bri, float led, float bat, bool charging,
                        bool claude, bool muted, bool readout, uint32_t t) {
  const esphome::Color track(0x2c, 0x30, 0x3a);
  ui::sheet_scroll = std::min(ui::sheet_scroll, ui::max_scroll(rot));  // turned to portrait: it may fit now
  int top = ui::sheet_top(rot);
  auto bar = [&](int row, float val, esphome::Color c, int pulse_at = -1) {
    int lit = std::clamp((int) roundf(val * ui::BAR_W), 0, ui::BAR_W);
    float p = 0.2f + 0.6f * (0.5f + 0.5f * sinf(t * 0.006f));
    for (int x = 0; x < ui::BAR_W; x++) {
      esphome::Color d = x < lit ? c : x == pulse_at ? esphome::Color(c.r * p, c.g * p, c.b * p) : track;
      g.dot_at(ui::BAR_X + x, top + row, d);
    }
  };
  {
    static ui::View wv(rec);
    wv.set_rotation(rot);
    const esphome::Color blue(0x4f, 0xa3, 0xff);
    const int cell = ui::cell(rot), R = cell * MatrixGrid::DOT_R / MatrixGrid::CELL, sr = std::max(2, R / 3);
    const int cy = ui::grid_oy(rot) + (top + ui::VOL_ROW) * cell + cell / 2, x0 = ui::grid_ox(rot) + ui::BAR_X * cell;
    const int xl = x0 + std::clamp((int) roundf(vol * ui::BAR_W), 0, ui::BAR_W) * cell;  // lit up to here
    const int end = cell / 2 - R;  // the wave spans the dots' extent: from the first dot's edge to the last's
    for (int x = end; x <= ui::BAR_W * cell - end; x += 2) {  // a stroke of small circles, sr thick
      int y = cy + (int) roundf((R - sr) * sinf(x * (float) M_PI / cell));
      wv.circle(x0 + x, y, sr, x0 + x < xl ? blue : track);
    }
  }
  bar(ui::BRI_ROW, bri, esphome::Color(0xff, 0xc2, 0x4a));
  bar(ui::LED_ROW, led, LED_COLOR);
  // Battery: a solid rounded bar over the dot row (not dots), filled to the level; while charging the next
  // dot's width past the fill pulses.
  if (!std::isnan(bat)) {
    const esphome::Color col = battery_color(charging ? 100 : bat);
    static ui::View v(rec);
    v.set_rotation(rot);
    const int cell = ui::cell(rot), R = cell * MatrixGrid::DOT_R / MatrixGrid::CELL;
    int cy = ui::grid_oy(rot) + (top + ui::BAT_ROW) * cell + cell / 2;
    int x0 = ui::grid_ox(rot) + ui::BAR_X * cell + cell / 2, x1 = x0 + (ui::BAR_W - 1) * cell;
    auto pill = [&](int xa, int xb, esphome::Color c) {
      if (xb < xa) return;
      v.rect(xa, cy - R, xb - xa, 2 * R + 1, c);
      v.circle(xa, cy, R, c);
      v.circle(xb, cy, R, c);
    };
    pill(x0, x1, track);
    int xf = x0 + (int) roundf(std::clamp(bat / 100, 0.0f, 1.0f) * (x1 - x0));
    if (charging && xf < x1) {
      float p = 0.2f + 0.6f * (0.5f + 0.5f * sinf(t * 0.006f));
      pill(xf, std::min(x1, xf + cell), esphome::Color(col.r * p, col.g * p, col.b * p));
    }
    pill(x0, xf, col);
  }
  {
    static ui::View v(rec);
    v.set_rotation(rot);
    const int cell = ui::cell(rot);
    if (!readout)
      v.rect(ui::grid_ox(rot) + ui::BAR_X * cell, ui::grid_oy(rot) + (top + ui::SEP_ROW) * cell + cell / 2, ui::BAR_W * cell, 2,
             esphome::Color(0x12, 0x14, 0x1a));
    // A little Clawd (5x3: head, two eyes, two legs) and three dots.
    // The mic: its head on a stem.
    static const uint8_t CLAWD[3] = {0b01110, 0b10101, 0b01010}, MIC[3] = {0b111, 0b111, 0b010}, DOTS[3] = {0b000, 0b111, 0b000};
    const esphome::Color orange = claude ? esphome::Color(0xff, 0x5c, 0x2b) : track, grey(0x80, 0x86, 0x92);
    const esphome::Color mic = muted ? esphome::Color(0xff, 0x45, 0x3a) : track;
    for (int y = 0; y < 3; y++) {
      for (int x = 0; x < 5; x++)
        if (CLAWD[y] >> (4 - x) & 1) g.dot_at(ui::ICON_X[0] + x, top + ui::ICON_ROW - 1 + y, orange);
      for (int x = 0; x < 3; x++) {
        if (MIC[y] >> (2 - x) & 1) g.dot_at(ui::ICON_X[1] + x, top + ui::ICON_ROW - 1 + y, mic);
        if (DOTS[y] >> (2 - x) & 1) g.dot_at(ui::ICON_X[2] + x, top + ui::ICON_ROW - 1 + y, grey);
      }
    }
  }
  draw_handle(rec, rot, top + ui::HANDLE_ROW);
}

// Drawer page 2 (a tap on the actions icon): three rows on the slider rows. Restart (orange) and Power off (red) on a
// long press, Demo (the face show for places without HA; green label, the dot at the bar's end lit while on) on a
// tap. Offline Mode is only in HA and the app: wherever it's useful one of them is at hand.
inline void draw_actions(Recorder &rec, MatrixGrid &g, esphome::font::Font *f, int rot, bool demo) {
  static ui::View v(rec);
  v.set_rotation(rot);
  int top = ui::top_row(rot), cell = ui::cell(rot);
  auto label = [&](int row, const char *text, esphome::Color c) {
    v.print(ui::grid_ox(rot) + ui::BAR_X * cell, ui::grid_oy(rot) + (top + row) * cell + cell / 2, f, c,
            esphome::display::TextAlign::CENTER_LEFT, text);
  };
  label(ui::VOL_ROW, "Restart", esphome::Color(0xff, 0x9f, 0x3a));
  label(ui::BRI_ROW, "Power off", esphome::Color(0xff, 0x45, 0x3a));
  label(ui::LED_ROW, "Demo", esphome::Color(0x3a, 0xd6, 0x7a));  // the third bar's row: ui::slider_at's 3
  g.dot_at(ui::BAR_X + ui::BAR_W - 1, top + ui::LED_ROW,
           demo ? esphome::Color(0x3a, 0xd6, 0x7a) : esphome::Color(0x2c, 0x30, 0x3a));
  draw_handle(rec, rot, top + ui::ACTIONS_HANDLE_ROW);
}

// Water (display mode 14): a container of water filling the whole screen. Particles in dot units (22 px) in the
// panel's landscape frame, so gravity from the IMU is the real one however the face is turned: tip the device and
// the water runs to the low side and sloshes, lay it on its back and it spreads into a sheet over the whole screen.
// The sim has no grid of its own: MatrixGrid::fill_screen_dots samples it at each dot.
// Stepped once per frame by the display lambda; touch and the IMU only set the inputs below.
namespace water {
constexpr float U = MatrixGrid::CELL;                    // px per sim unit
constexpr float W = ui::PANEL_W / U, H = ui::PANEL_H / U;  // container, ~20.4 x 16.7 units
constexpr int N = 100;                   // tuning knob: how much water (100 particles ≈ 5 rows when upright)
struct P { float x, y, vx, vy, foam; };  // foam: 1 when splashed, fades in ~0.4 s
inline P p[N];
inline float gx = 0, gy = 1;            // gravity in g along the panel's right / down (set by the IMU)
inline float kick = 0;                   // splash strength (units/s), from knocks and shakes
inline int touch_x = -1, touch_y = -1;  // panel px of a finger pushing the water, -1 none
inline float rnd() { return rand() / (float) RAND_MAX; }
// Particle spacing: packed (1) when upright, wide enough to cover the screen when lying flat.
inline float spacing() {
  float flat = 1 - std::min(sqrtf(gx * gx + gy * gy), 1.0f);
  return 1.0f + (sqrtf(W * H / N / 0.866f) - 1.0f) * flat;
}
inline void reset() {
  for (int i = 0; i < N; i++) p[i] = {i % 20 + 0.6f, H - 0.5f - i / 20, 0, 0, 0};  // a pool on the panel's bottom
  kick = 0;
  touch_x = touch_y = -1;
}
// Advances the water by dt seconds (the frame time) in 5 ms substeps of position-based fluid: gravity, splashes
// and the finger push velocities, particles keep a spacing from each other and bounce off the walls, and velocity
// is what the position actually did. Small substeps keep fast water from passing through itself.
inline void step(float dt) {
  // Tuning knobs, in units (22 px dots) and seconds. Real gravity on this ~4 cm screen would be ~5700 units/s²,
  // faster than 25 fps can show; 600 drops top to bottom in ~0.25 s. DRAG = share of speed lost per second.
  const float G = 600, DRAG = 0.5f, BOUNCE = 0.3f, PUSH = 800, H_STEP = 0.005f;
  float g = sqrtf(gx * gx + gy * gy), r = spacing();
  float fx = touch_x / U, fy = touch_y / U;
  int n = std::clamp((int) (dt / H_STEP + 0.5f), 1, 20);  // capped: a long stall doesn't fast-forward
  for (int sub = 0; sub < n; sub++) {
    float ox[N], oy[N];
    for (int i = 0; i < N; i++) {
      P &a = p[i];
      a.vx = (a.vx + gx * G * H_STEP) * (1 - DRAG * H_STEP);
      a.vy = (a.vy + gy * G * H_STEP) * (1 - DRAG * H_STEP);
      if (kick > 0 && rnd() < 0.4f) {
        // Splash: thrown up against gravity (any way when flat) plus some sideways scatter.
        float ux = g > 0.2f ? -gx / g : rnd() * 2 - 1, uy = g > 0.2f ? -gy / g : rnd() * 2 - 1;
        float s = kick * (0.5f + rnd());
        a.vx += ux * s + (rnd() - 0.5f) * kick;
        a.vy += uy * s + (rnd() - 0.5f) * kick;
        a.foam = 1;
      }
      a.foam = std::max(0.0f, a.foam - 2.5f * H_STEP);
      if (touch_x >= 0) {
        float dx = a.x - fx, dy = a.y - fy, d = sqrtf(dx * dx + dy * dy);
        if (d < 2.5f && d > 0.01f) { a.vx += dx / d * PUSH * H_STEP; a.vy += dy / d * PUSH * H_STEP; }
      }
      ox[i] = a.x; oy[i] = a.y;
      a.x += a.vx * H_STEP;
      a.y += a.vy * H_STEP;
    }
    kick = 0;
    // ponytail: O(N²) pairs (4950 at N=100) per substep; use a cell grid if N or the substeps grow a lot.
    for (int i = 0; i < N; i++)
      for (int j = i + 1; j < N; j++) {
        float dx = p[j].x - p[i].x, dy = p[j].y - p[i].y, d2 = dx * dx + dy * dy;
        if (d2 >= r * r) continue;
        if (d2 < 1e-6f) { dx = rnd() - 0.5f; dy = rnd() - 0.5f; d2 = dx * dx + dy * dy; }
        float d = sqrtf(d2), c = (r - d) / d * 0.5f;
        p[i].x -= dx * c; p[i].y -= dy * c;
        p[j].x += dx * c; p[j].y += dy * c;
      }
    for (int i = 0; i < N; i++) {
      P &a = p[i];
      a.x = std::clamp(a.x, 0.5f, W - 0.5f);
      a.y = std::clamp(a.y, 0.5f, H - 0.5f);
      float vx = (a.x - ox[i]) / H_STEP, vy = (a.y - oy[i]) / H_STEP;
      // Hit a wall this substep: bounce part of the speed back, and a hard hit splashes (tuning knob: 40 units/s).
      bool hx = a.x <= 0.5f || a.x >= W - 0.5f, hy = a.y <= 0.5f || a.y >= H - 0.5f;
      if ((hx && fabsf(a.vx) > 40) || (hy && fabsf(a.vy) > 40)) a.foam = std::max(a.foam, 0.7f);
      if (hx) vx = -a.vx * BOUNCE;
      if (hy) vy = -a.vy * BOUNCE;
      a.vx = vx; a.vy = vy;
    }
  }
  touch_x = -1;
}
// How much water covers panel point (px, py), 0..~1.5, and how much of it is splash foam, 0..1. Kernel as wide
// as the spacing, so a spread-out sheet still reads as one.
inline void sample(int px, int py, float &density, float &foam) {
  float R = spacing(), cx = px / U, cy = py / U, sw = 0;
  density = foam = 0;
  for (int i = 0; i < N; i++) {
    float dx = p[i].x - cx, dy = p[i].y - cy, d2 = dx * dx + dy * dy;
    if (d2 >= R * R) continue;
    float w = 1 - sqrtf(d2) / R;
    density += w;
    sw += w * p[i].foam;
  }
  if (density > 0) foam = sw / density;
}
constexpr esphome::Color EMPTY(12, 14, 22);  // an empty dot: the glass (also the other toys' background)
// The dot at panel point (px, py): thin water is dimmer, splashes foam white.
inline esphome::Color color(int px, int py) {
  float dens, foam;
  sample(px, py, dens, foam);
  if (dens < 0.15f) return EMPTY;
  float b = 0.25f + 0.75f * std::min(dens, 1.0f);
  foam = std::min(foam * 1.5f, 1.0f);
  return esphome::Color((uint8_t) ((30 + 225 * foam) * b), (uint8_t) ((110 + 145 * foam) * b), (uint8_t) (255 * b));
}
}  // namespace water

// Toys (display mode 14): swipe left/right on the face opens the last one, a swipe that starts at the left or right
// edge goes to the next / previous one. Water (above) samples its particles anywhere and follows the face's dots;
// the others are grids on the landscape dot lattice (20x16, rotation 0's dots, in panel px), so the IMU's gravity
// (water::gx/gy, panel frame) and the finger (water::touch_x/y, panel px) need no turning. The display lambda
// steps the active toy once per frame and colours every dot with color().
namespace toys {
using esphome::Color;
// Toys first, then the apps. The gallery covers the first N_SHOWN; IMU (the impact test, imu_snap.h, drawn by the
// display lambda) and Dial are hidden: toys::active = toys::IMU / toys::DIAL opens them.
enum { WATER, SAND, MARBLE, DICE, LIFE, FLASHLIGHT, POMODORO, TIMER, SNAKE, EIGHTBALL, LEVEL, SOUND, BUDDY,
       STOPWATCH, METRONOME, FIRE, BRICKS, REPEAT, BLOCKS, IMU, DIAL, N_TOYS };
constexpr int N_SHOWN = IMU;
inline const char *const NAMES[N_TOYS] = {"Water", "Sand", "Marble", "Dice", "Life", "Flashlight", "Pomodoro", "Timer",
                                          "Snake", "8 ball", "Level", "Sound", "Buddy", "Stopwatch", "Metronome",
                                          "Fire", "Bricks", "Repeat", "Blocks", "IMU", "Dial"};
inline int active = -1;  // -1: the gallery (draw_gallery), a tap on a tile opens that toy
inline const char *name() { return active < 0 ? "Gallery" : NAMES[active]; }
inline bool shake = false, tap = false;  // set by the IMU / touch, consumed by step()
// More inputs for the apps. Set by touch and consumed by step(): swipe (+1 a swipe left = "next", -1 right) and
// released (the finger came up). Set by the display lambda every frame: rot (face_rotation), now (millis()) and
// sound (the mic level, 0..1).
inline int swipe = 0, rot = 0;
inline bool released = false;
inline uint32_t now = 0;
inline float sound = 0;
// What an app hands back: event ("app:action", fired in HA as esphome.nabu_mini_app; "...:done" also rings the
// timer bell) and caption (a line of text at the bottom of the screen, set by step() every frame).
inline std::string event, caption;
// A sound for the speaker: tone (Hz) for tone_ms, a sine fading out, played by the yaml (the interval under "Toy
// sounds"), which clears it. 0: none. A newer one replaces one not played yet. sounds() says which apps make them:
// the yaml frees the speaker for those while they are open (the wake word stops meanwhile).
inline int tone = 0, tone_ms = 0;
inline void beep(int hz, int ms) { tone = hz, tone_ms = ms; }
inline bool sounds();
inline uint32_t shown_ms = 0;            // millis() of the last switch: the name shows for a moment
constexpr int C = MatrixGrid::CELL, COLS = MatrixGrid::DW;
constexpr int X0 = (ui::PANEL_W - COLS * C) / 2 % C + C / 2;              // the lattice as fill_screen_dots lays it
constexpr int Y0 = (ui::PANEL_H - MatrixGrid::DH * C) / 2 % C + C / 2;    // out at rotation 0: dot (0,0) at (15,19)
constexpr int ROWS = (ui::PANEL_H - Y0 - MatrixGrid::DOT_R - 1) / C + 1;  // 16
static_assert((ui::PANEL_W - X0 - MatrixGrid::DOT_R - 1) / C + 1 == COLS, "lattice is 20 wide");
inline float rnd() { return rand() / (float) RAND_MAX; }
inline int cell_x(int px) { return std::clamp((px - X0 + C / 2) / C, 0, COLS - 1); }
inline int cell_y(int py) { return std::clamp((py - Y0 + C / 2) / C, 0, ROWS - 1); }
inline bool touching() { return water::touch_x >= 0; }
inline Color scale(Color c, float k) { return Color(c.r * k, c.g * k, c.b * k); }
inline Color hsv(float h, float v) {  // full saturation
  h = (h - floorf(h)) * 6;
  int i = (int) h;
  float f = h - i, q = 1 - f;
  float r = i == 0 || i == 5 ? 1 : i == 1 ? q : i == 4 ? f : 0;
  float g = i == 1 || i == 2 ? 1 : i == 0 ? f : i == 3 ? q : 0;
  float b = i == 3 || i == 4 ? 1 : i == 2 ? f : i == 5 ? q : 0;
  return Color(255 * r * v, 255 * g * v, 255 * b * v);
}

// Sand: grains fall one dot at a time along gravity (rounded to one of 8 directions) and slide off each other
// diagonally, so they pile up instead of levelling out like water. Knocks toss grains, the finger pushes them.
namespace sand {
constexpr int N = 120;           // tuning knob: grains (of 320 dots)
constexpr float TICK = 1 / 40.0f;  // tuning knob: one fall step per tick
inline uint8_t g[ROWS][COLS];    // 0 empty, else the grain's shade 1..3
inline float acc = 0;
inline const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1}, DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
inline bool free_at(int x, int y) { return x >= 0 && x < COLS && y >= 0 && y < ROWS && !g[y][x]; }
inline void reset() {
  memset(g, 0, sizeof g);
  for (int i = 0; i < N; i++) g[ROWS - 1 - i / COLS][i % COLS] = 1 + rand() % 3;
}
inline void move(int x, int y, int nx, int ny) { g[ny][nx] = g[y][x]; g[y][x] = 0; }
inline void tick() {
  float gx = water::gx, gy = water::gy;
  if (gx * gx + gy * gy < 0.3f * 0.3f) return;  // lying flat: it stays where it is
  int d = ((int) lroundf(atan2f(gy, gx) / (float) (M_PI / 4)) + 8) % 8;
  static bool moved[ROWS][COLS];
  memset(moved, 0, sizeof moved);
  // Lowest first, so a column falls together.
  for (int j = 0; j < ROWS; j++)
    for (int i = 0; i < COLS; i++) {
      int y = DY[d] > 0 ? ROWS - 1 - j : j, x = DX[d] > 0 ? COLS - 1 - i : i;
      if (!g[y][x] || moved[y][x]) continue;
      int side = rand() % 2 ? 1 : 7;  // which diagonal to try first
      for (int t : {d, (d + side) % 8, (d + 8 - side) % 8}) {
        int nx = x + DX[t], ny = y + DY[t];
        if (free_at(nx, ny)) { move(x, y, nx, ny); moved[ny][nx] = true; break; }
      }
    }
}
inline void step(float dt) {
  int d = ((int) lroundf(atan2f(water::gy, water::gx) / (float) (M_PI / 4)) + 8) % 8;
  // Knock: toss grains 1-3 dots up against gravity. Tuning knob: kick 80 (a shake) tries 40 grains.
  for (int k = 0; k < (int) (water::kick / 2); k++) {
    int x = rand() % COLS, y = rand() % ROWS, h = 1 + rand() % 3;
    int nx = x - DX[d] * h + rand() % 3 - 1, ny = y - DY[d] * h + rand() % 3 - 1;
    if (g[y][x] && free_at(nx, ny)) move(x, y, nx, ny);
  }
  // Finger: grains next to it move a dot further away.
  if (touching()) {
    int fx = cell_x(water::touch_x), fy = cell_y(water::touch_y);
    for (int y = fy - 1; y <= fy + 1; y++)
      for (int x = fx - 1; x <= fx + 1; x++) {
        if (x < 0 || x >= COLS || y < 0 || y >= ROWS || !g[y][x]) continue;
        int ox = x - fx, oy = y - fy;
        if (!ox && !oy) { ox = rand() % 3 - 1; oy = rand() % 3 - 1; }
        if (free_at(x + ox, y + oy)) move(x, y, x + ox, y + oy);
      }
  }
  acc = std::min(acc + dt, 4 * TICK);
  for (; acc >= TICK; acc -= TICK) tick();
}
inline Color color(int x, int y) {
  static const Color SHADES[4] = {water::EMPTY, Color(230, 186, 105), Color(205, 160, 80), Color(248, 214, 145)};
  return SHADES[g[y][x]];
}
}  // namespace sand

// Marble: tilt to roll a ball through a maze into the hole (O); the next maze starts at S. '#' is a wall, and so is
// everything outside the screen. The ball is a dot that glides between dots: neighbours glow as it passes. Each O sits
// against a wall (or the screen edge), where a rolling ball rests, so rolling along that wall finds it.
namespace marble {
inline const char *const LEVELS[][ROWS] = {
    {"....................",
     "....................",
     "..S.................",
     "....................",
     "##############......",
     "....................",
     "....................",
     "....................",
     "......##############",
     "....................",
     "....................",
     "....................",
     "#############.......",
     "....................",
     "....................",
     "..O................."},
    {"....................",
     ".S......#...........",
     "........#...........",
     "........#.....#.....",
     "........#.....#.....",
     "..............#.....",
     "..............#.....",
     "#####.........#.....",
     "..............#####.",
     "....#...............",
     "....#...............",
     "....#.......#.......",
     "....#.......#.......",
     "....#.......#.......",
     "............#.......",
     ".................O.."},
    {"....................",
     "....................",
     "..##############....",
     "..#............#....",
     "..#.##########.#....",
     "..#.#........#.#....",
     "..#.#........#.#....",
     "..#.#..O.....#.#....",
     "..#.######.###.#....",
     "..#............#....",
     "..##########.###....",
     "....................",
     ".S..................",
     "....................",
     "....................",
     "...................."},
};
constexpr int N_LEVELS = sizeof LEVELS / sizeof LEVELS[0];
constexpr float R = 0.4f;  // ball half-size in dots: it fits a one-dot corridor
inline int level = 0;
inline float x, y, vx, vy, win_t = 0;  // win_t: seconds of the "made it" flash left
inline bool wall(int c, int r) { return c < 0 || c >= COLS || r < 0 || r >= ROWS || LEVELS[level][r][c] == '#'; }
inline bool find(char ch, int &c, int &r) {
  for (r = 0; r < ROWS; r++)
    for (c = 0; c < COLS; c++)
      if (LEVELS[level][r][c] == ch) return true;
  return false;
}
inline void reset() {
  int c, r;
  find('S', c, r);
  x = c, y = r, vx = vy = 0, win_t = 0;
}
// Moves the ball along one axis and pushes it out of any wall it now overlaps, bouncing part of the speed back.
inline void slide(float &p, float &v, float d, bool horizontal) {
  const float BOUNCE = 0.35f;
  p += d;
  for (int r = (int) floorf(y - R + 0.5f); r <= (int) floorf(y + R + 0.5f); r++)
    for (int c = (int) floorf(x - R + 0.5f); c <= (int) floorf(x + R + 0.5f); c++) {
      if (!wall(c, r) || x + R <= c - 0.5f || x - R >= c + 0.5f || y + R <= r - 0.5f || y - R >= r + 0.5f) continue;
      float edge = horizontal ? c : r;
      p = v > 0 ? edge - 0.5f - R - 1e-3f : edge + 0.5f + R + 1e-3f;  // just clear, so the other axis doesn't hit it
      v = -v * BOUNCE;
      return;
    }
}
inline void step(float dt) {
  if (win_t > 0) {
    if ((win_t -= dt) <= 0) { level = (level + 1) % N_LEVELS; reset(); }
    return;
  }
  // Tuning knobs, in dots and seconds: 45 dots/s² per g of tilt, 1.5/s rolling friction, 20 dots/s top speed.
  const float A = 45, FRICTION = 1.5f, VMAX = 20, H = 0.005f;
  int n = std::clamp((int) (dt / H + 0.5f), 1, 20);
  for (int i = 0; i < n; i++) {
    vx = std::clamp((vx + water::gx * A * H) * (1 - FRICTION * H), -VMAX, VMAX);
    vy = std::clamp((vy + water::gy * A * H) * (1 - FRICTION * H), -VMAX, VMAX);
    slide(x, vx, vx * H, true);
    slide(y, vy, vy * H, false);
  }
  int c, r;
  find('O', c, r);
  if (fabsf(x - c) < 0.45f && fabsf(y - r) < 0.45f) { x = c, y = r, vx = vy = 0, win_t = 1.0f; }
}
inline Color color(int c, int r) {
  float d = sqrtf((c - x) * (c - x) + (r - y) * (r - y)), ball = std::clamp(1.3f - d, 0.0f, 1.0f);
  Color bg = water::EMPTY;
  char ch = LEVELS[level][r][c];
  if (ch == '#') bg = win_t > 0 ? Color(40, 190, 90) : Color(80, 64, 150);
  else if (ch == 'O') bg = Color(30, 160, 80);
  if (ball <= 0) return bg;
  return Color(bg.r + (255 - bg.r) * ball, bg.g + (255 - bg.g) * ball, bg.b + (255 - bg.b) * ball);
}
}  // namespace marble

// Dice: a shake or a tap rolls it; it tumbles through faces, slowing down, and lands.
namespace dice {
constexpr float ROLL = 0.9f;  // tuning knob: seconds it tumbles
inline const uint16_t PIPS[7] = {0, 0x010, 0x101, 0x111, 0x145, 0x155, 0x16D};  // 3x3 pip spots, bit = row*3+col
inline int value = 6, jx = 0, jy = 0;
inline float roll = 0, flip = 0;
inline void reset() {}
inline void step(float dt) {
  if (shake || tap) roll = ROLL;
  if (roll <= 0) return;
  roll -= dt;
  flip -= dt;
  if (roll <= 0) { jx = jy = 0; return; }
  if (flip <= 0) {
    value = 1 + (value + rand() % 5) % 6;  // any face but this one
    jx = rand() % 3 - 1, jy = rand() % 3 - 1;
    flip = 0.05f + (ROLL - roll) * 0.15f;
  }
}
// A 12x12 die in the middle of the 20x16 lattice: pips are 2x2 dots on a dim body with its corners cut.
inline Color color(int c, int r) {
  int x = c - 4 - jx, y = r - 2 - jy;
  if (x < 0 || x > 11 || y < 0 || y > 11 || ((x == 0 || x == 11) && (y == 0 || y == 11))) return water::EMPTY;
  int px = x - 2, py = y - 2;
  bool pip = px >= 0 && py >= 0 && px % 3 < 2 && py % 3 < 2 && px < 8 && py < 8 &&
             PIPS[value] >> (py / 3 * 3 + px / 3) & 1;
  return pip ? Color(250, 250, 250) : Color(58, 62, 84);
}
}  // namespace dice

// Life: Conway's Game of Life on the 20x16 lattice, wrapping at the edges. The finger brings cells to life (a tap
// a little plus that grows), a shake reseeds, and it reseeds by itself once it has died out or stopped changing.
namespace life {
constexpr float GEN = 0.25f;     // tuning knob: seconds per generation
inline uint8_t age[ROWS][COLS];  // 0 dead, else generations alive (to 255)
inline float acc = 0;
inline int stale = 0;
inline uint32_t seen[6];  // hashes of the last generations: a repeat means it settled or oscillates
inline void reset() {
  for (auto &row : age)
    for (uint8_t &a : row) a = rnd() < 0.3f;
  stale = 0;
  memset(seen, 0, sizeof seen);
}
inline void gen() {
  static uint8_t next[ROWS][COLS];
  uint32_t h = 2166136261u;
  int alive = 0;
  for (int y = 0; y < ROWS; y++)
    for (int x = 0; x < COLS; x++) {
      int n = 0;
      for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
          if ((dx || dy) && age[(y + dy + ROWS) % ROWS][(x + dx + COLS) % COLS]) n++;
      bool live = n == 3 || (n == 2 && age[y][x]);
      next[y][x] = live ? std::min(age[y][x] + 1, 255) : 0;
      alive += live;
      h = (h ^ live) * 16777619u;
    }
  memcpy(age, next, sizeof age);
  bool repeat = std::find(seen, seen + 6, h) != seen + 6;
  std::rotate(seen, seen + 1, seen + 6);
  seen[5] = h;
  stale = repeat ? stale + 1 : 0;
  if (!alive || stale >= 20) reset();  // tuning knob: 20 repeats (5 s) of a settled pattern
}
inline void step(float dt) {
  if (shake) reset();
  if (touching()) {
    int x = cell_x(water::touch_x), y = cell_y(water::touch_y);
    age[y][x] = std::max<uint8_t>(age[y][x], 1);
    if (tap)
      for (int k = 0; k < 4; k++) age[(y + (k == 0) - (k == 1) + ROWS) % ROWS][(x + (k == 2) - (k == 3) + COLS) % COLS] = 1;
  }
  if ((acc += dt) >= GEN) { acc = 0; gen(); }
}
inline Color color(int x, int y) {
  if (!age[y][x]) return water::EMPTY;
  float k = std::min((age[y][x] - 1) / 10.0f, 1.0f);  // newborn mint, old cells blue
  return Color(120 - 30 * k, 255 - 145 * k, 200 + 55 * k);
}
}  // namespace life

// Flashlight: a cone of warm white down to the LED below the bottom edge of the panel (rotation 0), light flowing
// down it; the display lambda turns the LED itself on full white while this is open (led_refresh).
namespace flashlight {
inline float t = 0;
// Brightness 0.1..OVERDRIVE (beam and LED); a drag up/down on the beam sets it. Past 1 the LED is at full and the
// Extra LEDs along the top join in (overdrive), full at OVERDRIVE.
constexpr float OVERDRIVE = 2;  // tuning knob: how far past full a drag goes (DRAG_PX per 1)
inline float level = 1, drag_from = 1;
inline float led_level() { return std::min(level, 1.0f); }
inline float boost() { return std::clamp((level - 1) / (OVERDRIVE - 1), 0.0f, 1.0f); }
// Colours (beam and LED): a swipe left/right steps through them.
inline const Color COLORS[] = {Color(255, 240, 200), Color(255, 255, 255), Color(255, 40, 20), Color(255, 140, 0),
                               Color(40, 220, 90), Color(60, 140, 255), Color(190, 80, 255)};
constexpr int N_COLORS = sizeof(COLORS) / sizeof(COLORS[0]);
inline int hue = 0;
inline void next_color(int step) { hue = ((hue + step) % N_COLORS + N_COLORS) % N_COLORS; }
constexpr float DRAG_PX = 200;          // tuning knob: px of drag for the full range
inline void drag(int dy_up) { level = std::clamp(drag_from + dy_up / DRAG_PX, 0.1f, OVERDRIVE); }
inline void step(float dt) { t += dt; }
inline Color color(int c, int r) {
  r = ROWS - 1 - r;  // 0 at the bottom row, next to the LED
  float x = c - (COLS - 1) / 2.0f, half = 1.2f + r * 0.45f;  // tuning knob: cone half-width per row away
  float k = std::clamp(1.3f - fabsf(x) / half, 0.0f, 1.0f);  // the middle saturates
  if (k <= 0) return Color(0, 0, 0);  // only the beam, no glass dots round it
  float flow = 0.75f + 0.25f * sinf(t * 6 - r * 0.8f);  // waves travelling down to the LED
  float v = k * (1 - r / (ROWS + 4.0f)) * flow * led_level();
  // Overdrive: three more beams pour down from the Extra LEDs on the top edge, flickering hotter.
  if (float b = boost(); b > 0) {
    int d = ROWS - 1 - r;  // rows down from the top
    for (float lx : strip::X) {
      float kx = std::clamp(1.2f - fabsf(c - lx * (COLS - 1)) / (0.8f + d * 0.3f), 0.0f, 1.0f);
      float surge = 0.8f + 0.2f * sinf(t * 9 - d * 1.1f + lx * 5);
      v = std::max(v, kx * (1 - d / (ROWS * 0.75f)) * surge * b);
    }
  }
  return scale(COLORS[hue], std::min(v, 1.0f));
}
}  // namespace flashlight

// ---- Apps. Two kinds: the ones made of text and digits turn with the face (upright(): draw(g) puts dots on the
// face grid, 20 wide, rows top_row.. as the device is held); the rest are lattice toys like the ones above. HA
// feeds them through set_data() (the app_data service) and hears from them through `event`. ----

// Gravity toward the face's right, in g, however the device is held (as look_x in the IMU lambda).
inline float tilt_right() { return rot == 0 ? water::gx : rot == 180 ? -water::gx : rot == 90 ? -water::gy : water::gy; }
constexpr Color TRACK(0x2c, 0x30, 0x3a);  // an unlit dot of a bar, as on the control sheet

// A countdown, for Pomodoro and Timer: "mm:ss" on face rows 2-6 (dim while paused) over a bar of 20 dots draining.
struct Countdown {
  float total, left;
  bool running = false;
  void set(float s) { total = left = s; running = false; }
  // A drag up / down while paused adds / takes minutes: one per MIN_PX of travel past the first DEAD_PX (a
  // finger's wobble), from the minutes it had as the finger came down (grab()), 1-99. A touch that dragged is not
  // a tap, however short it was (moved; on_release calls under 40 px a tap).
  static constexpr int MIN_PX = 12, DEAD_PX = 8;  // tuning knobs: px per minute (a full drag is about 28)
  int from_min = 0;
  bool moved = false;
  void grab() { from_min = (int) ceilf(left / 60); moved = false; }
  void drag(int dy_up) {
    if (running || abs(dy_up) < DEAD_PX) return;
    moved = true;
    int m = std::clamp(from_min + (dy_up - (dy_up > 0 ? DEAD_PX : -DEAD_PX)) / MIN_PX, 1, 99);
    if (m != (int) ceilf(left / 60) || left != total) set(m * 60.0f);
  }
  bool tick(float dt) {  // true once, when it runs out (and it is set back to the start)
    if (!running || (left -= dt) > 0) return false;
    set(total);
    return true;
  }
  void draw(MatrixGrid &g, Color c) const {
    int s = (int) ceilf(left), lit = (int) ceilf(20 * left / total);
    time_dots(s / 60, s % 60, 0, 0, [&](int x, int y) { g.dot_at(x, y, running ? c : scale(c, 0.45f)); });
    for (int x = 0; x < 20; x++) g.dot_at(x, 8, x < lit ? c : TRACK);
  }
};

// Pomodoro: 25 minutes. Tap starts / pauses, a drag up / down while paused sets the minutes (Countdown::drag), a
// shake starts over at 25.
namespace pomodoro {
constexpr float LENGTH = 25 * 60;  // tuning knob
inline Countdown c{LENGTH, LENGTH};
inline void step(float dt) {
  if (tap && !c.moved) c.running = !c.running;
  if (shake) c.set(LENGTH);
  if (c.tick(dt)) event = "pomodoro:done";
}
inline void draw(MatrixGrid &g) { c.draw(g, Color(255, 69, 58)); }
}  // namespace pomodoro

// Timer without voice: tilt right / left adds / takes minutes (faster the further it tilts), as does a drag up /
// down (Countdown::drag); tap starts / pauses, a shake goes back to 5 minutes.
namespace timer {
constexpr float RATE = 8;  // tuning knob: minutes per second per g of tilt
inline Countdown c{300, 300};
inline float acc = 0;
inline void step(float dt) {
  if (tap && !c.moved) c.running = !c.running;
  if (shake) c.set(300);
  float t = tilt_right();
  if (!c.running && fabsf(t) > 0.25f) {
    acc += t * RATE * std::min(dt, 0.1f);
    int n = (int) acc;  // whole minutes to add (or take)
    acc -= n;
    if (n) c.set(std::clamp((int) ceilf(c.left / 60) + n, 1, 99) * 60.0f);
  }
  if (c.tick(dt)) event = "timer:done";
}
inline void draw(MatrixGrid &g) { c.draw(g, Color(255, 136, 0)); }
}  // namespace timer

// Dial: drag up / down to set a level (the whole screen fills from the bottom); lifting the finger fires
// "dial:<0-100>". HA can set where it starts ("dial").
namespace dial {
constexpr float DRAG_PX = 200;  // tuning knob: px of drag for the full range
inline float level = 0.5f, from = 0.5f;
inline bool moved = false;
inline void drag(int dy_up) { level = std::clamp(from + dy_up / DRAG_PX, 0.0f, 1.0f); moved = true; }
inline void step(float) {
  char buf[8];
  snprintf(buf, sizeof buf, "%d %%", (int) roundf(level * 100));
  caption = buf;
  if (released && moved) { event = "dial:" + std::to_string((int) roundf(level * 100)); moved = false; }
}
inline void draw(MatrixGrid &g) {
  int top = ui::top_row(rot), rows = 10 - 2 * top, lit = (int) roundf(level * rows);
  for (int y = 0; y < rows; y++)
    for (int x = 2; x < 18; x++) g.dot_at(x, top + rows - 1 - y, y < lit ? Color(255, 194, 74) : TRACK);
}
}  // namespace dial

// Snake: tilt to steer. It dies on the walls and on itself, and starts again.
namespace snake {
constexpr float TICK = 0.16f;  // tuning knob: seconds per step
inline uint8_t bx[ROWS * COLS], by[ROWS * COLS];  // the body, head first
inline int len = 0, dx = 1, dy = 0, fx = 0, fy = 0;
inline float acc = 0;
inline bool on_body(int x, int y) {
  for (int i = 0; i < len; i++)
    if (bx[i] == x && by[i] == y) return true;
  return false;
}
inline void food() { do { fx = rand() % COLS; fy = rand() % ROWS; } while (on_body(fx, fy)); }
inline void reset() {
  len = 3, dx = 1, dy = 0, acc = 0;
  for (int i = 0; i < len; i++) bx[i] = COLS / 2 - i, by[i] = ROWS / 2;
  food();
}
inline void step(float dt) {
  if (!len) reset();
  float gx = water::gx, gy = water::gy;
  if (std::max(fabsf(gx), fabsf(gy)) > 0.2f) {  // the steeper axis steers; never straight back into itself
    int nx = fabsf(gx) > fabsf(gy) ? (gx > 0 ? 1 : -1) : 0, ny = nx ? 0 : (gy > 0 ? 1 : -1);
    if (nx != -dx || ny != -dy) dx = nx, dy = ny;
  }
  if ((acc += dt) < TICK) return;
  acc = 0;
  int x = bx[0] + dx, y = by[0] + dy;
  if (x < 0 || x >= COLS || y < 0 || y >= ROWS || on_body(x, y)) { reset(); return; }
  bool eat = x == fx && y == fy;
  if (eat && len < ROWS * COLS - 1) len++;
  for (int i = len - 1; i > 0; i--) bx[i] = bx[i - 1], by[i] = by[i - 1];
  bx[0] = x, by[0] = y;
  if (eat) food();
}
inline Color color(int c, int r) {
  if (len && bx[0] == c && by[0] == r) return Color::WHITE;
  if (on_body(c, r)) return Color(76, 217, 100);
  return c == fx && r == fy ? Color(255, 69, 58) : water::EMPTY;
}
}  // namespace snake

// 8 ball: shake it (or tap) for an answer.
namespace eightball {
inline const char *const ANSWERS[] = {"yes", "no", "maybe", "for sure", "no way", "likely", "not now", "ask again"};
inline int answer = -1;
inline float roll = 0;
inline void step(float dt) {
  if (shake || tap) roll = 1;  // tuning knob: seconds it thinks
  if (roll > 0 && (roll -= dt) <= 0) answer = rand() % (sizeof ANSWERS / sizeof ANSWERS[0]);
  caption = roll > 0 ? "" : answer < 0 ? "shake me" : ANSWERS[answer];
}
inline Color color(int c, int r) {
  float x = c - (COLS - 1) / 2.0f, y = r - (ROWS - 1) / 2.0f - 1, d2 = x * x + y * y;
  if (d2 > 36) return Color(0, 0, 0);
  if (roll > 0) return scale(Color(60, 90, 255), rnd());
  return d2 < 6 ? Color(60, 90, 255) : Color(22, 26, 64);
}
}  // namespace eightball

// Level: lay it flat and the bubble runs to the high side, green within 1 degree of level. Stand it on an edge to
// measure an angle: a horizon instead, the lower part filled like water that stays level as it tilts, the caption
// the degrees off the nearest side (0/90/180/270), green within 1 degree. Which view: the gravity in the screen's
// plane, with a gap between the two so it doesn't flicker about halfway.
namespace level {
constexpr float DOTS_PER_G = 60;                 // tuning knob: a dot is about a degree
constexpr float EDGE_IN = 0.75f, EDGE_OUT = 0.6f;  // tuning knobs: g in the plane to switch to / back from the horizon
inline bool edge = false;                        // standing on an edge: the horizon
inline float deg() { return asinf(std::min(1.0f, sqrtf(water::gx * water::gx + water::gy * water::gy))) * 57.2958f; }
inline float tilt() {  // the horizon's degrees off the nearest side, signed
  float a = atan2f(water::gx, water::gy) * 57.2958f;
  return a - 90 * roundf(a / 90);
}
inline void step(float) {
  float g = sqrtf(water::gx * water::gx + water::gy * water::gy);
  if (g > EDGE_IN) edge = true;
  if (g < EDGE_OUT) edge = false;
  char buf[16];
  snprintf(buf, sizeof buf, "%.1f deg", edge ? fabsf(tilt()) : deg());
  caption = buf;
}
inline Color color(int c, int r) {
  float cx = (COLS - 1) / 2.0f, cy = (ROWS - 1) / 2.0f;
  if (edge) {  // how far the dot is below the horizon through the middle, along gravity
    float g = std::max(1e-3f, sqrtf(water::gx * water::gx + water::gy * water::gy));
    float d = ((c - cx) * water::gx + (r - cy) * water::gy) / g;
    Color k = fabsf(tilt()) < 1 ? Color(76, 217, 100) : Color(255, 194, 74);
    return d >= 0.5f ? scale(k, 0.3f) : d >= -0.5f ? k : water::EMPTY;  // half-open: one row when the middle is between two
  }
  float bx = cx - std::clamp(water::gx * DOTS_PER_G, -cx, cx), by = cy - std::clamp(water::gy * DOTS_PER_G, -cy, cy);
  if ((c - bx) * (c - bx) + (r - by) * (r - by) < 1.5f) return deg() < 1 ? Color(76, 217, 100) : Color(255, 230, 120);
  float d = sqrtf((c - cx) * (c - cx) + (r - cy) * (r - cy));
  return fabsf(d - 3) < 0.5f ? Color(70, 76, 90) : water::EMPTY;  // the ring to aim for
}
}  // namespace level

// Sound: the mic level over time, newest on the right; green, yellow, then red when it is loud.
// ponytail: fed by the sound_level sensor, one reading per 2 s; read the mic directly for a live meter.
namespace sound_meter {
inline uint8_t hist[COLS];
inline float last = -1;
inline void step(float) {
  if (sound == last) return;
  last = sound;
  memmove(hist, hist + 1, COLS - 1);
  hist[COLS - 1] = (uint8_t) (std::clamp(sound, 0.0f, 1.0f) * ROWS);
}
inline Color color(int c, int r) {
  int y = ROWS - 1 - r;
  if (y >= hist[c]) return water::EMPTY;
  return y < ROWS / 2 ? Color(0, 200, 60) : y < ROWS * 3 / 4 ? Color(220, 180, 0) : Color(220, 40, 0);
}
}  // namespace sound_meter

// Clawd's dots are squares with rounded corners (tuning knob: the corner radius as a share of the dot's).
constexpr float CLAWD_CORNER = 0.35f;
// How Clawd moves with each face, on top of its frames: px off its place at time t (s), as the face is turned.
// x sways as ax * cos(fx t); y as ay * sin(fy t), or with hop it hops up: -ay * |sin(fy t)|. Tuning knobs, all.
struct ClawdMotion { const char *face; float ax, fx, ay, fy; bool hop; };
inline const ClawdMotion CLAWD_MOTIONS[] = {
    {"claude_thinking", 0, 0, 1, 9.0f, false},        // types on a white laptop: a quick little bob
    {"claude_cool", 3, 1.2f, 1, 1.2f, false},         // a slow, easy sway
    {"claude_dizzy", 5, 5.0f, 4, 5.0f, false},        // round in circles
    {"claude_surprised", 2, 22.0f, 0, 0, false},      // a quick shiver
    {"claude_confused", 4, 1.5f, 2, 3.0f, false},     // wanders
    {"claude_sad", 0, 0, 2, 0.8f, false},             // a slow sigh
    {"claude_happy", 0, 0, 5, 5.0f, true},            // hops
    {"claude_joy", 2, 5.0f, 7, 6.0f, true},           // hops higher, wiggling
    {"claude_error", 3, 25.0f, 0, 0, false},          // shakes
    {"claude_yawn", 0, 0, 3, 1.0f, false},
    {"claude_sleeping", 0, 0, 3, 0.8f, false},        // breathes slowly
    {nullptr, 0, 0, 2, 1.6f, false},                  // every other face: breathes
};
inline void clawd_motion(const std::string &face, float t, float &dx, float &dy) {
  const ClawdMotion *m = CLAWD_MOTIONS;
  while (m->face && face != m->face) m++;
  dx = m->ax * cosf(m->fx * t);
  dy = m->hop ? -m->ay * fabsf(sinf(m->fy * t)) : m->ay * sinf(m->fy * t);
}

// Buddy: Clawd shows what a coding agent is up to (HA: "claude" = idle | busy | approve | done | error, or the
// name of any claude_* face without the prefix: "dizzy", "sleeping"...; which one when is HA's business, see
// face_name()). While it asks for approval, a tap fires "buddy:approve" and a shake "buddy:deny".
namespace buddy {
inline std::string state = "idle";
inline void step(float) {
  if (state != "approve") return;
  caption = "tap yes  shake no";
  if (tap) { event = "buddy:approve"; state = "busy"; }
  else if (shake) { event = "buddy:deny"; state = "idle"; }
}
inline std::string face_name() {  // the face for the state: the five states' own, else claude_<state> if there is one
  const char *known = state == "busy" ? "thinking" : state == "approve" ? "surprised" : state == "done" ? "happy"
                    : state == "idle" ? "default" : nullptr;
  std::string n = std::string("claude_") + (known ? known : state.c_str());
  return find_face_exact(n) ? n : "claude_default";
}
inline void draw(MatrixGrid &g) {
  const std::string name = face_name();
  const Face *f = find_face_exact(name);
  const uint8_t *d = f->f[now / 300 % f->nf];
  float dx, dy;
  clawd_motion(name, now / 1000.0f, dx, dy);
  g.set_corner(CLAWD_CORNER);
  g.set_shift(dx, dy);
  for (int i = 0; d[i] != 255; i += 5) g.draw_dot(d[i], d[i + 1], Color(d[i + 2], d[i + 3], d[i + 4]));
  g.set_corner(1);
  g.set_shift(0, 0);
}
}  // namespace buddy

// ---- More apps, all on the device alone. ----

// Stopwatch: tap starts / stops, a shake goes back to zero. "mm:ss" as the countdowns; under it a light runs
// along the 20 dots once a second. The tenths are in the caption.
namespace stopwatch {
inline float t = 0;
inline bool running = false;
inline void step(float dt) {
  if (tap) running = !running;
  if (shake) { t = 0; running = false; }
  if (running) t = std::min(t + dt, 5999.9f);
  int d = (int) (t * 10);
  char buf[12];
  snprintf(buf, sizeof buf, "%d:%02d.%d", d / 600, d / 10 % 60, d % 10);
  caption = buf;
}
inline void draw(MatrixGrid &g) {
  const Color c(100, 210, 255);
  int s = (int) t, at = (int) ((t - s) * 20);
  time_dots(s / 60, s % 60, 0, 0, [&](int x, int y) { g.dot_at(x, y, running ? c : scale(c, 0.45f)); });
  for (int x = 0; x < 20; x++) g.dot_at(x, 8, t > 0 && x == at ? Color::WHITE : x < at ? scale(c, 0.5f) : TRACK);
}
}  // namespace stopwatch

// Metronome: an arm swinging from the bottom edge, at an end on every beat, when the screen flashes (white on
// the first of four). Tap starts / stops, a drag up / down sets the tempo; the weight sits higher the slower.
// It ticks on every beat, higher on the first of four.
namespace metronome {
constexpr int MIN_BPM = 40, MAX_BPM = 208, PX_PER_BPM = 2, DEAD_PX = 8;  // tuning knobs
constexpr int TICK_HZ = 1800, ACCENT_HZ = 2700, TICK_MS = 25;            // tuning knobs: the tick's pitch, length
constexpr float SWING = 0.6f, FLASH = 0.12f;                             // rad either side; seconds
inline int bpm = 100, from = 100;
inline bool running = false, moved = false;
inline float beats = 0;  // since it started
inline void grab() { from = bpm; moved = false; }
inline void drag(int dy_up) {
  if (abs(dy_up) < DEAD_PX) return;
  moved = true;
  bpm = std::clamp(from + (dy_up - (dy_up > 0 ? DEAD_PX : -DEAD_PX)) / PX_PER_BPM, MIN_BPM, MAX_BPM);
}
inline void step(float dt) {
  if (tap && !moved) { running = !running; beats = 0; if (running) beep(ACCENT_HZ, TICK_MS); }
  if (running) {
    int was = (int) beats;
    beats += dt * bpm / 60;
    if ((int) beats != was) beep((int) beats % 4 ? TICK_HZ : ACCENT_HZ, TICK_MS);
  }
  caption = std::to_string(bpm) + " bpm";
}
inline Color color(int c, int r) {
  const Color amber(255, 194, 74);
  const float a = SWING * cosf((float) M_PI * beats), ux = sinf(a), uy = -cosf(a);  // the arm's direction
  const float dx = c - (COLS - 1) / 2.0f, dy = r - (ROWS - 1), len = ROWS - 2;      // from the pivot
  float w = len * (1 - 0.6f * (bpm - MIN_BPM) / (MAX_BPM - MIN_BPM));               // where the weight sits
  float wx = dx - ux * w, wy = dy - uy * w, along = dx * ux + dy * uy;
  if (wx * wx + wy * wy < 2.3f) return amber;
  if (along >= 0 && along <= len && fabsf(dx * uy - dy * ux) < 0.6f) return Color(200, 205, 215);
  float since = (beats - floorf(beats)) * 60 / bpm;  // seconds since the beat
  if (!running || since > FLASH) return water::EMPTY;
  return scale((int) beats % 4 ? amber : Color::WHITE, 0.1f + 0.3f * (1 - since / FLASH));
}
}  // namespace metronome

// Fire: every dot takes the heat of the dots under it (along gravity, as sand rounds it) less a random bit, the
// low edge is the fuel: flames lean as it tilts. A knock or a shake flares it up, a finger lights the dots it is on.
namespace fire {
constexpr float TICK = 0.05f;  // tuning knobs: seconds per step; COOL: the most heat lost per dot of height
constexpr int COOL = 30;
inline uint8_t heat[ROWS][COLS];
inline float acc = 0;
inline int dir = 2;  // down the panel (sand::DX/DY); kept while it lies flat
inline void tick() {
  static uint8_t next[ROWS][COLS];
  auto in = [](int x, int y) { return x >= 0 && x < COLS && y >= 0 && y < ROWS; };
  for (int y = 0; y < ROWS; y++)
    for (int x = 0; x < COLS; x++) {
      bool edge = !in(x + sand::DX[dir], y + sand::DY[dir]);  // on the low edge: fed by the fuel
      int sum = 0;
      for (int k : {dir, dir, (dir + 1) % 8, (dir + 7) % 8}) {
        int sx = x + sand::DX[k], sy = y + sand::DY[k];
        sum += in(sx, sy) ? heat[sy][sx] : edge ? 150 + rand() % 106 : heat[y][x];
      }
      next[y][x] = std::max(0, sum / 4 - rand() % COOL);
    }
  memcpy(heat, next, sizeof heat);
}
inline void step(float dt) {
  if (water::gx * water::gx + water::gy * water::gy > 0.3f * 0.3f)
    dir = ((int) lroundf(atan2f(water::gy, water::gx) / (float) (M_PI / 4)) + 8) % 8;
  acc = std::min(acc + dt, 4 * TICK);
  for (; acc >= TICK; acc -= TICK) tick();
  if (water::kick > 0 || shake)
    for (auto &row : heat) for (auto &h : row) h = std::min(255, h + 90);
  if (touching()) {
    int fx = cell_x(water::touch_x), fy = cell_y(water::touch_y);
    for (int y = std::max(0, fy - 1); y <= std::min(ROWS - 1, fy + 1); y++)
      for (int x = std::max(0, fx - 1); x <= std::min(COLS - 1, fx + 1); x++) heat[y][x] = 255;
  }
}
inline Color color(int c, int r) {
  float h = heat[r][c] / 255.0f * 3;  // black, red, orange, yellow, white
  if (h < 0.3f) return water::EMPTY;
  return Color(255 * std::min(1.0f, h), 215 * std::clamp(h - 1, 0.0f, 1.0f), 150 * std::clamp(h - 2, 0.0f, 1.0f));
}
}  // namespace fire

// Bricks: tilt (or a finger) moves the paddle, the ball breaks the bricks, two dots each. Three balls (the dots
// top left); a cleared wall comes back. The ball leaves the paddle steeper the nearer its end it hit.
namespace bricks {
constexpr float SPEED = 9, TILT = 45;  // tuning knobs: the ball's dots/s; the paddle's dots/s per g of tilt
constexpr int PADDLE = 5, BRICK_ROWS = 4, TOP = 2;  // dots wide; rows of bricks, from lattice row TOP
inline bool brick[BRICK_ROWS][COLS / 2];
inline float px, bx, by, vx, vy, hold;  // the paddle's middle; the ball; hold: seconds until it is served
inline int lives = 0, left = 0, cleared = 0;
inline void fill() {
  for (auto &row : brick) for (auto &b : row) b = true;
  left = BRICK_ROWS * (COLS / 2);
  hold = 0.8f;
}
inline void reset() { fill(); lives = 3; px = (COLS - 1) / 2.0f; }
inline bool hit(float x, float y) {  // a side, the top, or a brick (which breaks)
  int c = (int) lroundf(x), r = (int) lroundf(y) - TOP;
  if (c < 0 || c >= COLS || r < -TOP) return true;
  if (r < 0 || r >= BRICK_ROWS || !brick[r][c / 2]) return false;
  brick[r][c / 2] = false;
  left--;
  return true;
}
inline void step(float dt) {
  if (!lives) reset();
  const float half = (PADDLE - 1) / 2.0f;
  if (touching()) px = cell_x(water::touch_x);
  else if (fabsf(water::gx) > 0.04f) px += water::gx * TILT * dt;
  px = std::clamp(px, half, COLS - 1 - half);
  if (hold > 0) {  // on the paddle, about to go
    hold -= dt;
    bx = px, by = ROWS - 2, vx = SPEED * (rnd() < 0.5f ? -0.5f : 0.5f), vy = -SPEED * 0.87f;
    return;
  }
  int n = std::max(1, (int) ceilf(SPEED * dt / 0.25f));  // steps of a quarter dot at most
  for (float h = dt / n; n > 0; n--) {
    if (hit(bx + vx * h, by)) vx = -vx; else bx += vx * h;
    if (hit(bx, by + vy * h)) vy = -vy; else by += vy * h;
    if (vy > 0 && by >= ROWS - 1.5f && by < ROWS - 0.5f && fabsf(bx - px) <= half + 0.5f) {
      vx = SPEED * 0.8f * (bx - px) / (half + 0.5f);
      if (fabsf(vx) < 1.5f) vx = vx < 0 ? -1.5f : 1.5f;  // never straight up and down
      vy = -sqrtf(SPEED * SPEED - vx * vx);
      by = ROWS - 1.5f;
    }
    if (by > ROWS) { if (--lives) hold = 0.8f; else reset(); return; }
    if (!left) { cleared++; fill(); return; }
  }
}
inline Color color(int c, int r) {
  static const Color ROW[BRICK_ROWS] = {Color(255, 69, 58), Color(255, 136, 0), Color(255, 214, 10), Color(76, 217, 100)};
  if (c == (int) lroundf(bx) && r == (int) lroundf(by)) return Color::WHITE;
  if (r == ROWS - 1) return fabsf(c - px) <= (PADDLE - 1) / 2.0f + 0.01f ? Color(79, 163, 255) : water::EMPTY;
  if (r == 0) return c < lives ? Color(120, 126, 140) : water::EMPTY;
  int b = r - TOP;
  return b >= 0 && b < BRICK_ROWS && brick[b][c / 2] ? scale(ROW[b], c / 2 % 2 ? 1 : 0.8f) : water::EMPTY;
}
}  // namespace bricks

// Repeat: four pads light up in a sequence; tap them back in the same order and it grows by one. A wrong pad
// (all red, the score in the caption) starts over. Each pad has its note, as it lights and as it is tapped; a wrong
// one buzzes low.
namespace repeat {
constexpr float SHOW = 0.45f, GAP = 0.15f;  // tuning knobs: seconds a pad is lit, and dark before the next
constexpr int NOTES[4] = {330, 440, 554, 659}, WRONG_HZ = 110;  // tuning knobs: Hz, the pads' notes (E, A, C#, E)
inline const Color PADS[4] = {Color(190, 80, 255), Color(100, 210, 255), Color(255, 136, 0), Color(255, 90, 150)};
enum { SHOWING, PLAYING, WRONG };
inline uint8_t seq[64];
inline int len = 0, at = 0, lit = -1, press = -1, phase = SHOWING, sung = -1;  // sung: the last shown step played
inline float t = 0, glow = 0;
inline int pad(int c, int r) {  // columns 0-8, 11-19; rows 0-6, 9-15
  if (c == 9 || c == 10 || r == 7 || r == 8) return -1;
  return (r > 8) * 2 + (c > 10);
}
inline void grow() {
  if (len < (int) sizeof seq) seq[len++] = rand() % 4;
  at = 0, phase = SHOWING, t = -0.6f, sung = -1;
}
inline void reset() { len = 0; grow(); }
inline void step(float dt) {
  if (!len) reset();
  glow = std::max(0.0f, glow - dt);
  t += dt;
  lit = -1;
  if (phase == SHOWING) {
    int i = t < 0 ? -1 : (int) (t / (SHOW + GAP));
    if (i >= len) phase = PLAYING;
    else if (i >= 0 && fmodf(t, SHOW + GAP) < SHOW) {
      lit = seq[i];
      if (sung != i) beep(NOTES[lit], (int) (SHOW * 1000)), sung = i;
    }
  } else if (phase == PLAYING) {
    int p = tap && touching() ? pad(cell_x(water::touch_x), cell_y(water::touch_y)) : -1;
    if (p < 0) return;
    press = p, glow = 0.25f;
    beep(p == seq[at] ? NOTES[p] : WRONG_HZ, p == seq[at] ? 250 : 600);
    if (p != seq[at]) phase = WRONG, t = 0;
    else if (++at == len) grow();
  } else {
    caption = "score " + std::to_string(len - 1);
    if (t > 1.2f) reset();
  }
}
inline Color color(int c, int r) {
  int p = pad(c, r);
  if (p < 0) return Color(0, 0, 0);
  if (phase == WRONG) return scale(Color(255, 40, 30), fmodf(t, 0.4f) < 0.2f ? 1 : 0.4f);
  return scale(PADS[p], p == lit || (p == press && glow > 0) ? 1 : 0.3f);
}
}  // namespace repeat

// Blocks: held upright (portrait), pieces of four dots fall down a well 10 wide and 20 deep; a full row goes.
// Tilt left / right (or swipe) moves the piece, tap turns it, a shake drops it. It falls faster as rows go.
namespace blocks {
constexpr int W = 10, H = 20, OX = 3;  // the well, from column OX of the portrait view's 16 x 20 dots
constexpr float MOVE = 0.14f;          // tuning knob: seconds per dot while it is tilted
struct Piece { uint8_t n; uint16_t m; };  // m: n rows of n bits, top row first
inline const Piece PIECES[7] = {{4, 0x0F00},      {2, 0xF},         {3, 0b010111000}, {3, 0b011110000},
                                {3, 0b110011000}, {3, 0b100111000}, {3, 0b001111000}};
inline const Color INKS[8] = {Color(0, 0, 0),     Color(255, 255, 255), Color(255, 69, 58),  Color(255, 136, 0),
                              Color(255, 214, 10), Color(76, 217, 100),  Color(79, 163, 255), Color(190, 80, 255)};  // piece + 1
inline uint8_t field[H][W];  // 0 empty, else the piece + 1 that left it
inline int p = 0, r = 0, x = 3, y = 0, lines = 0, view = 90;
inline float acc = 0, move_acc = MOVE, over = 0;
inline bool started = false;
inline bool cell(int p, int r, int cx, int cy) {  // piece p turned r quarter turns has a dot at (cx, cy) of its box
  int n = PIECES[p].n;
  if (cx < 0 || cy < 0 || cx >= n || cy >= n) return false;
  for (; r > 0; r--) { int t = cx; cx = cy; cy = n - 1 - t; }
  return PIECES[p].m >> (n * n - 1 - (cy * n + cx)) & 1;
}
inline bool fits(int r, int x, int y) {
  for (int j = 0; j < 4; j++)
    for (int i = 0; i < 4; i++) {
      if (!cell(p, r, i, j)) continue;
      int fx = x + i, fy = y + j;
      if (fx < 0 || fx >= W || fy >= H || (fy >= 0 && field[fy][fx])) return false;
    }
  return true;
}
inline void spawn() {
  p = rand() % 7, r = 0, x = (W - PIECES[p].n) / 2, y = p ? 0 : -1, acc = 0;
  if (!fits(r, x, y)) over = 1.2f;  // the well is full
}
inline void reset() { memset(field, 0, sizeof field); lines = 0, over = 0; spawn(); }
inline void lock() {
  for (int j = 0; j < 4; j++)
    for (int i = 0; i < 4; i++)
      if (cell(p, r, i, j) && y + j >= 0) field[y + j][x + i] = p + 1;
  for (int row = H - 1; row >= 0;) {
    bool full = true;
    for (auto v : field[row]) full &= v != 0;
    if (!full) { row--; continue; }
    memmove(field[1], field[0], row * W);
    memset(field[0], 0, W);
    lines++;
  }
  spawn();
}
inline void step(float dt) {
  if (!started) { reset(); started = true; }
  if (ui::portrait(rot)) view = rot;
  if (over > 0) { if ((over -= dt) <= 0) reset(); return; }
  if (tap)
    for (int k : {0, -1, 1, -2, 2})
      if (fits((r + 1) % 4, x + k, y)) { r = (r + 1) % 4, x += k; break; }
  int m = -swipe;  // a swipe left moves it left
  float tilt = tilt_right();
  if (fabsf(tilt) < 0.2f) move_acc = MOVE;  // so the first dot comes at once
  else if ((move_acc += dt) >= MOVE) move_acc = 0, m = tilt > 0 ? 1 : -1;
  if (m && fits(r, x + m, y)) x += m;
  if (shake) { while (fits(r, x, y + 1)) y++; lock(); return; }
  if ((acc += dt) < std::max(0.12f, 0.55f - lines * 0.02f)) return;
  acc = 0;
  if (fits(r, x, y + 1)) y++; else lock();
}
inline Color color(int c, int rr) {
  int col = (view == 90 ? ROWS - 1 - rr : rr) - OX, row = view == 90 ? c : COLS - 1 - c;  // as held upright
  if (col == -1 || col == W) return TRACK;  // the well's sides
  if (col < 0 || col > W) return Color(0, 0, 0);
  int v = field[row][col];
  if (over > 0) return v ? scale(Color::WHITE, fmodf(over, 0.4f) < 0.2f ? 0.9f : 0.3f) : water::EMPTY;
  if (cell(p, r, col - x, row - y)) v = p + 1;
  return v ? INKS[v] : water::EMPTY;
}
}  // namespace blocks

// What HA tells the apps (the app_data service): key, value. Text keeps only what ui_font can print.
inline void set_data(const std::string &key, std::string v) {
  for (auto &ch : v)
    if (!isalnum((unsigned char) ch) && !strchr(" !%&()+,-./:?", ch)) ch = '?';
  char *end;
  float n = strtof(v.c_str(), &end);
  if (end == v.c_str()) n = NAN;
  if (key == "dial") { if (!std::isnan(n)) dial::level = std::clamp(n / 100, 0.0f, 1.0f); }
  else if (key == "claude") buddy::state = v;
}
// The apps that turn with the face: drawn by draw(), not coloured dot by dot.
inline bool upright() {
  return active == POMODORO || active == TIMER || active == DIAL || active == BUDDY ||
         active == STOPWATCH;
}
inline void draw(MatrixGrid &g) {
  switch (active) {
    case POMODORO: pomodoro::draw(g); break;
    case TIMER: timer::draw(g); break;
    case DIAL: dial::draw(g); break;
    case BUDDY: buddy::draw(g); break;
    case STOPWATCH: stopwatch::draw(g); break;
  }
}
// A countdown is running, or the agent wants something: the 60 s without a touch don't close it.
inline bool keep_open() {
  return (active == POMODORO && pomodoro::c.running) || (active == TIMER && timer::c.running) ||
         (active == BUDDY && buddy::state != "idle") || (active == STOPWATCH && stopwatch::running) ||
         (active == METRONOME && metronome::running);
}
inline bool sounds() { return (active == METRONOME && metronome::running) || active == REPEAT; }
// A finger came down / moved up by dy_up px since (as the face is turned): the flashlight's and the dial's drag.
inline void touch_start() {
  flashlight::drag_from = flashlight::level; dial::from = dial::level;
  pomodoro::c.grab(); timer::c.grab(); metronome::grab();
}
inline void drag(int dy_up) {
  if (active == POMODORO) pomodoro::c.drag(dy_up);
  if (active == TIMER) timer::c.drag(dy_up);
  if (active == FLASHLIGHT) flashlight::drag(dy_up);
  if (active == DIAL) dial::drag(dy_up);
  if (active == METRONOME) metronome::drag(dy_up);
}

// Switches to toy i (wraps around the shown ones). Water and sand start fresh, the marble restarts its maze; dice
// and life keep what they had.
// The last toys opened, newest first: the gallery's section at the top (draw_gallery). Not kept over a restart.
constexpr int N_RECENT = 3;
inline int recent[N_RECENT], n_recent = 0;
inline void note_recent(int i) {
  int at = std::find(recent, recent + n_recent, i) - recent;  // where it was, or one past the end
  if (at == n_recent && n_recent < N_RECENT) n_recent++;
  for (int k = std::min(at, N_RECENT - 1); k > 0; k--) recent[k] = recent[k - 1];
  recent[0] = i;
}
inline void open(int i) {
  active = (i % N_SHOWN + N_SHOWN) % N_SHOWN;
  note_recent(active);
  if (active == WATER) water::reset();
  if (active == SAND) sand::reset();
  if (active == MARBLE) marble::reset();
  if (active == SNAKE) snake::reset();
  if (active == BRICKS) bricks::reset();
  if (active == REPEAT) repeat::reset();
  static bool life_seeded = false;
  if (active == LIFE && !life_seeded) { life::reset(); life_seeded = true; }
}
// The gallery scrolls and shows one of two lists. Normally the toys' and apps' tiles: one 3x3 animated icon each,
// three to a row at columns 1 + 7i, TILE_ROWS rows 5 dot rows apart from face row 1. In demo mode (faces_only)
// every face of LED_FACES as a thumbnail instead (the 20x10 face at FACE_W/20 of the dot pitch, so FACE_W dots
// wide, half that tall), two to a row at columns FACE_X from row FACE_ROW0, FACE_PITCH rows apart. Drawn in
// upright px so it turns with the face, shifted up by `scroll` (a drag: on_touch saves scroll_from, on_update adds
// the finger's travel, clamped to max_scroll; it stops where the finger lifts), clipped below the handle row.
// Each icon is a 3x3 animation, icon(i, x, y, t): the dot's colour at second t, EMPTY for none. Patterns are 3 rows
// of 3 bits, top row first.
// With toys in `recent`, the list starts with them: a rounded dark container (the handles' colour) over the list's
// first REC_BOX rows, their icons in the tiles' columns, and the tiles start REC_ROWS rows lower. A tap opens one;
// dragging the container left or right moves it with the finger (rec_dx, fading), and a swipe clears the list.
// While the list moves and NAMES_SHOW_MS after (names_ms: millis() of the last move), each tile's name shows
// under its icon, fading in over NAMES_IN_MS (names_from: when they came up) and out over NAMES_OUT_MS.
// Inertia: a drag keeps its speed (scroll_v, px/s, smoothed over the touch updates) when the finger lifts, and
// step() lets the list coast on, slowing down (COAST_TAU), until it is slow or at an end.
inline int scroll = 0, scroll_from = 0, drag_y0 = 0, drag_x0 = 0;  // px; scroll_from, drag_x0/y0: where the drag started
inline bool dragging = false, handle_held = false;    // a finger is down; it started on the handle row
constexpr int REC_BOX = 5, REC_ROWS = REC_BOX + 1;     // in dot rows: the container, and it with the gap under it
constexpr uint32_t NAMES_SHOW_MS = 700, NAMES_IN_MS = 250, NAMES_OUT_MS = 350;  // tuning knobs: the names stay / fade
constexpr float COAST_TAU = 0.2f, COAST_MAX = 1500;    // tuning knobs: s for the coast to lose 63 % of its speed; px/s cap
inline float scroll_v = 0;                             // px/s the list moves at (dragged, or coasting)
inline uint32_t drag_ms = 0, names_from = 0;           // millis() of the last drag update
inline bool rec_held = false;                          // the finger came down on the recent toys
inline int rec_dx = 0;                                 // px: how far it has dragged them sideways
inline uint32_t names_ms = 0;
inline void names_touch(uint32_t ms) {  // the list moved: the names show, from now if they weren't
  if (!names_ms || ms - names_ms >= NAMES_SHOW_MS) names_from = ms;
  names_ms = ms;
}
inline float names_alpha(uint32_t ms) {  // 0 hidden .. 1 shown
  if (!names_ms || ms - names_ms >= NAMES_SHOW_MS) return 0;
  return std::min({1.0f, (ms - names_from) / (float) NAMES_IN_MS, (names_ms + NAMES_SHOW_MS - ms) / (float) NAMES_OUT_MS});
}
constexpr int TILE_ROWS = (N_SHOWN + 2) / 3, FACE_TILE = 100;  // tile_at: FACE_TILE + j is the j-th face
constexpr int FACE_W = 8, FACE_X[2] = {1, 11};                    // in dots: tiles 8 wide, a 2-dot gap between
constexpr float FACE_ROW0 = 1, FACE_PITCH = 6, FACE_H = FACE_W / 2.0f;  // in dot rows
// The faces shown: in Claude mode every face is replaced by its claude_* twin, so the twins stand in for them and
// the originals are hidden; otherwise the twins are hidden. Scenes and icons (no twin) show in both. shown[] holds
// their LED_FACES indices, rebuilt by set_claude() when the mode changes.
// faces_only (demo mode, set by the display lambda): the faces instead of the toys and apps.
inline bool faces_only = false;
inline int shown[LED_FACES_COUNT], n_shown = 0;
inline bool claude_faces = false;
inline void set_claude(bool claude) {
  claude_faces = claude;
  n_shown = 0;
  scroll = 0;  // the list changes length
  for (int j = 0; j < LED_FACES_COUNT; j++) {
    const char *name = LED_FACES[j].name;
    bool twin = strncmp(name, "claude_", 7) == 0;
    bool has_twin = !twin && find_face_exact(std::string("claude_") + name);
    if (claude ? !has_twin : !twin) shown[n_shown++] = j;
  }
}
inline int list_row0() { return !faces_only && n_recent ? REC_ROWS : 0; }  // the dot row the tiles start on
inline void clear_recent() { n_recent = 0; scroll = 0; scroll_v = 0; }
inline int max_scroll(int rot);
// The finger dragged the list to scroll position to (clamped) at millis() ms.
inline void drag_scroll(int rot, int to, uint32_t ms) {
  to = std::clamp(to, 0, max_scroll(rot));
  if (ms > drag_ms && ms - drag_ms < 200)
    scroll_v = std::clamp(0.5f * scroll_v + 0.5f * (to - scroll) * 1000.0f / (ms - drag_ms), -COAST_MAX, COAST_MAX);
  drag_ms = ms;
  scroll = to;
}
// The finger is up: the list coasts on for dt s.
inline void coast(int rot, float dt) {
  static float carry = 0;  // the part of a px not moved yet
  if (!scroll_v) { carry = 0; return; }
  float move = scroll_v * dt + carry;
  int to = std::clamp(scroll + (int) move, 0, max_scroll(rot));
  carry = move - (int) move;
  scroll_v *= expf(-dt / COAST_TAU);
  if (fabsf(scroll_v) < 30 || to == 0 || to == max_scroll(rot)) scroll_v = 0;
  scroll = to;
  names_touch(now);
}
inline int max_scroll(int rot) {
  int rows = (n_shown + 1) / 2;
  float end = faces_only ? FACE_ROW0 + (rows - 1) * FACE_PITCH + FACE_H : list_row0() + 5 * TILE_ROWS + 1;  // the last row's bottom (its names under the icons too)
  int bottom = ui::grid_oy(rot) + (int) ((end + 0.5f) * ui::cell(rot));
  return std::max(0, bottom - ui::view_h(rot));
}
inline bool bit(const uint8_t pat[3], int x, int y) { return pat[y] >> (2 - x) & 1; }
inline Color icon(int i, int x, int y, float t) {
  const Color blue(0x4f, 0xa3, 0xff), foam(0xd8, 0xee, 0xff), sand(0xe0, 0xb0, 0x60), wall(80, 64, 150),
      hole(30, 160, 80), green(0x4c, 0xd9, 0x64), warm(0xff, 0xf0, 0xc8);
  switch (i) {
    case 0: {  // water sloshing: the surface tilts and ripples across every row, foam on the crest, darker deeper down
      float level = 1.7f + 0.9f * sinf(t * 2.5f + x * 1.1f) + 0.3f * sinf(t * 5.1f - x * 2.0f);  // rows of water
      float top = 3 - level, depth = (y + 1) - top;  // how far under the surface this dot is
      if (depth < 0.3f) return water::EMPTY;
      if (depth < 1.1f) return fmodf(t + x * 0.4f, 1.4f) < 0.35f ? foam : blue;  // the surface dot
      return scale(blue, depth < 2.1f ? 0.85f : 0.65f);
    }
    case 1: {  // sand: the pile sheds its top, slides off its sides, then builds up again
      static const uint8_t F[6][3] = {{0b010, 0b111, 0b111}, {0b000, 0b111, 0b111}, {0b000, 0b010, 0b111},
                                      {0b000, 0b000, 0b111}, {0b010, 0b010, 0b111}, {0b010, 0b111, 0b111}};
      if (!bit(F[(int) (t / 0.4f) % 6], x, y)) return water::EMPTY;
      return scale(sand, 0.8f + 0.2f * ((x + y) % 2));  // two shades, like the grains
    }
    case 2: {  // marble: the walls switch between a + and an x, the hole in the middle, the ball rolling round
      bool plus = (int) (t / 1.5f) % 2 == 0;
      bool w = plus ? (x == 1) != (y == 1) : (x != 1 && y != 1);
      int b = (int) (t * 3) % 8;  // the ball: one of the 8 dots round the middle
      static const int BX[8] = {0, 1, 2, 2, 2, 1, 0, 0}, BY[8] = {0, 0, 0, 1, 2, 2, 2, 1};
      if (x == BX[b] && y == BY[b]) return Color::WHITE;
      if (x == 1 && y == 1) return hole;
      return w ? scale(wall, 0.75f + 0.25f * ((x + y) % 2)) : water::EMPTY;
    }
    case 3:  // dice: the faces one after another
      return dice::PIPS[1 + (int) (t / 0.6f) % 6] >> (y * 3 + x) & 1 ? Color::WHITE : water::EMPTY;
    case 4: {  // life: the classics in turn: blinker (both phases), block, glider, tub, boat
      static const uint8_t F[6][3] = {{0b010, 0b010, 0b010}, {0b000, 0b111, 0b000}, {0b110, 0b110, 0b000},
                                      {0b010, 0b001, 0b111}, {0b010, 0b101, 0b010}, {0b110, 0b101, 0b010}};
      return bit(F[(int) (t / 0.6f) % 6], x, y) ? green : water::EMPTY;
    }
    case 5: {  // flashlight: the LED at the bottom, the beam above it with the real beam's waves (flashlight::color)
      if (y == 2) return x == 1 ? warm : water::EMPTY;
      int r = 2 - y;  // rows from the LED, as in the toy
      return scale(warm, (0.75f + 0.25f * sinf(t * 6 - r * 0.8f)) * (1 - r * 0.15f));
    }
  }
  // The apps: each a 3x3 animation of what the app does. RX/RY: the 8 dots round the middle, clockwise.
  static const int RX[8] = {0, 1, 2, 2, 2, 1, 0, 0}, RY[8] = {0, 0, 0, 1, 2, 2, 2, 1};
  const Color off = water::EMPTY;
  switch (i) {
    case POMODORO: {  // a tomato eaten a dot at a time, as the bar drains; it rings (a flash) and is whole again
      if (y == 0) return x == 1 ? green : off;  // the stalk
      int k = (int) (t / 0.5f) % 8;              // dots gone; 7: the bell
      if (k == 7) return Color(255, 200, 190);
      return scale(Color(255, 69, 58), (y - 1) * 3 + x >= k ? 1 : 0.25f);
    }
    case TIMER: {  // an hourglass: the sand runs from the top to the bottom, the middle first, then it turns over
      const Color orange(255, 136, 0);
      int k = (int) (t / 0.45f) % 5;  // grains fallen; 4: on its side, turning
      if (k == 4) return x != 1 || y == 1 ? scale(orange, 0.6f) : off;
      static const int ORDER[3] = {1, 0, 2};  // the column's turn
      if (y == 1) return x == 1 ? scale(orange, k < 3 && fmodf(t, 0.45f) < 0.25f ? 1 : 0.25f) : off;  // the falling grain
      return scale(orange, (y == 0 ? ORDER[x] >= k : ORDER[x] < k) ? 1 : 0.25f);
    }
    case DIAL: {  // the level dragged up and down, row by row
      const Color amber(255, 194, 74);
      float k = std::clamp(1.5f + 1.9f * sinf(t * 1.8f) - (2 - y), 0.0f, 1.0f);
      return Color(TRACK.r + (amber.r - TRACK.r) * k, TRACK.g + (amber.g - TRACK.g) * k, TRACK.b + (amber.b - TRACK.b) * k);
    }
    case SNAKE: {  // round the edge after the food, a dot longer each time it eats; after three it starts over
      if (x == 1 && y == 1) return off;
      int s = (int) (t / 0.18f), head = s % 8, lap = s / 8, food = 2 + lap * 3 % 6, len = 2 + lap % 3 + (head >= food);
      int at = 0;
      while (RX[at] != x || RY[at] != y) at++;
      int d = (head - at + 8) % 8;  // dots behind the head
      return d == 0 ? Color::WHITE : d < len ? green : at == food && head < food ? Color(255, 69, 58) : off;
    }
    case EIGHTBALL: {  // shaken: it flickers while it thinks, then the answer lights up in the middle
      const Color ball(60, 90, 255);
      if (fmodf(t, 3) < 1) return scale(ball, 0.2f + 0.8f * ((((uint32_t) (t * 12) * 9 + y * 3 + x) * 2654435761u >> 24) / 255.0f));
      return scale(ball, x == 1 && y == 1 ? 1 : x != 1 && y != 1 ? 0.2f : 0.4f);
    }
    case LEVEL: {  // the bubble wanders over its ring and goes green on the middle
      int bx = (int) roundf(1 + sinf(t * 1.6f)), by = (int) roundf(1 + sinf(t * 1.1f + 1));
      if (x == bx && y == by) return bx == 1 && by == 1 ? green : Color(255, 230, 120);
      return x == 1 && y == 1 ? off : Color(70, 76, 90);
    }
    case SOUND: {  // the level's history scrolling by, newest on the right, each bar's top the brightest
      int k = (int) (t / 0.35f) + x, h = 1 + (k + 2 * (k / 3)) % 3;
      return 2 - y < h ? scale(Color(255, 90, 150), y == 3 - h ? 1 : 0.55f) : off;
    }
    case BUDDY: {  // Clawd types on his white laptop, then hops
      static const uint8_t BODY[3] = {0b111, 0b101, 0b101}, DUCK[3] = {0b000, 0b111, 0b101};
      bool typing = fmodf(t, 4) < 2.4f;
      if (bit(typing || fmodf(t, 0.4f) < 0.2f ? BODY : DUCK, x, y)) return Color(255, 92, 43);
      return typing && x == 1 && y == 2 && fmodf(t, 0.3f) < 0.15f ? Color::WHITE : off;
    }
    case STOPWATCH: {  // a hand sweeps round the dial from the top, the seconds behind it lit; a blink when it is full
      const Color c(100, 210, 255);
      if (x == 1 && y == 1) return c;
      int s = (int) (t / 0.25f) % 9, at = 0;
      while (RX[at] != x || RY[at] != y) at++;
      at = (at + 7) % 8;  // from 12 o'clock
      return s == 8 || at == s ? Color::WHITE : scale(c, at < s ? 0.5f : 0.15f);
    }
    case METRONOME: {  // the arm swings from its pivot, flashing at each end
      const Color amber(255, 194, 74);
      int k = (int) (t / 0.25f) % 4, tip = k == 3 ? 1 : k;  // 0 1 2 1
      if (y) return x == 1 ? scale(amber, y == 2 ? 1 : 0.7f) : off;
      return x != tip ? off : tip == 1 ? amber : Color::WHITE;
    }
    case FIRE: {  // flames: each column flickers up and down, hottest at the bottom, red at the tips
      float h = 1.9f + 1.1f * sinf(t * 7 + x * 2.1f) * sinf(t * 3.3f + x), d = h - (2 - y);  // dots under the tip
      return d <= 0 ? off : d > 1.6f ? Color(255, 230, 150) : d > 0.8f ? Color(255, 140, 20) : Color(210, 40, 10);
    }
    case BRICKS: {  // the ball goes side to side over the paddle and knocks the three bricks out, one by one
      static const int HIT[3] = {4, 5, 2};  // the frame each column's brick goes
      static const Color ROW[3] = {Color(255, 69, 58), Color(255, 214, 10), Color(76, 217, 100)};
      int f = (int) (t / 0.3f) % 8, bx = f % 4 == 3 ? 1 : f % 4;
      if (x == bx && y == (f == HIT[bx] ? 0 : 1)) return Color::WHITE;
      return y == 0 ? (f < HIT[x] ? ROW[x] : off) : y == 2 && x == bx ? Color(79, 163, 255) : off;
    }
    case REPEAT: {  // the four pads play a sequence that grows by one each round
      static const int SEQ[4] = {0, 3, 1, 2};
      if (x == 1 || y == 1) return off;
      int pad = y + x / 2, s = (int) (t / 0.3f) % 14, n = 1;  // rounds of 1..4 notes and a rest
      while (s > n) s -= n + 1, n++;
      return scale(repeat::PADS[pad], s < n && SEQ[s] == pad && fmodf(t, 0.3f) < 0.22f ? 1 : 0.3f);
    }
    case BLOCKS: {  // a block drops into the gap in the bottom row; the full row flashes and is gone
      int f = (int) (t / 0.28f), k = f % 5, gap = f / 5 % 3;  // 0-2 falling, 3 the flash, 4 gone
      if (y < 2) return k < 2 && x == gap && y == k ? Color(255, 214, 10) : off;
      return k == 3 ? Color::WHITE : k == 4 ? off : x != gap ? Color(79, 163, 255) : k == 2 ? Color(255, 214, 10) : off;
    }
  }
  return off;
}
inline int tile_x(int i) { return 1 + 7 * (i % 3); }
inline int tile_y(int i) { return 1 + 5 * (i / 3); }
inline void draw_gallery(Recorder &rec, int rot, float t, uint32_t frame_ms, bool claude,
                         esphome::font::Font *font = nullptr) {
  static ui::View v(rec);
  v.set_rotation(rot);
  static bool listed = false;
  if (!listed || claude != claude_faces) { set_claude(claude); listed = true; }
  const int cell = ui::cell(rot), R = cell * MatrixGrid::DOT_R / MatrixGrid::CELL, ox = ui::grid_ox(rot);
  const int oy = ui::grid_oy(rot) - scroll, clip = ui::grid_oy(rot) + (ui::top_row(rot) + 1) * cell, h = ui::view_h(rot);
  auto dot = [&](int ux, int uy, int r, Color c) {
    if ((c.r | c.g | c.b) && uy - r >= clip && uy + r < h) v.circle(ux, uy, r, c);
  };
  const int row0 = list_row0();
  if (row0) {
    // The recent toys' container: columns 0-19, rows 0 to REC_BOX - 1, corners a dot cell round (square where the
    // list's top or the screen's bottom cuts them), moved by rec_dx and fading as it goes.
    const float k = std::max(0.0f, 1 - abs(rec_dx) / (ui::view_w(rot) / 2.0f));
    const Color box = scale(Color(0x12, 0x14, 0x1a), k);
    const int x0 = ox + rec_dx, x1 = x0 + 20 * cell - 1, y0 = oy, y1 = oy + REC_BOX * cell - 1, rad = cell;
    auto band = [&](int xa, int xb, int ya, int yb) {
      ya = std::max(ya, clip), yb = std::min(yb, h - 1);
      if (ya <= yb) v.rect(xa, ya, xb - xa + 1, yb - ya + 1, box);
    };
    band(x0 + rad, x1 - rad, y0, y0 + rad - 1);
    band(x0, x1, y0 + rad, y1 - rad);
    band(x0 + rad, x1 - rad, y1 - rad + 1, y1);
    for (int cy : {y0 + rad, y1 - rad})
      for (int cx : {x0 + rad, x1 - rad}) dot(cx, cy, rad, box);
    for (int j = 0; j < n_recent; j++)
      for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++)
          dot(x0 + (tile_x(j) + x) * cell + cell / 2, oy + (1 + y) * cell + cell / 2, R, scale(icon(recent[j], x, y, t), k));
  }
  const float na = font ? names_alpha(now) : 0;
  for (int i = 0; i < N_SHOWN && !faces_only; i++) {
    for (int y = 0; y < 3; y++)
      for (int x = 0; x < 3; x++)
        dot(ox + (tile_x(i) + x) * cell + cell / 2, oy + (row0 + tile_y(i) + y) * cell + cell / 2, R, icon(i, x, y, t));
    int ny = oy + (row0 + tile_y(i) + 4) * cell;  // the middle of the two rows under the icon
    if (na > 0 && ny - 12 >= clip && ny + 12 < h)
      v.print(ox + (tile_x(i) + 1) * cell + cell / 2, ny, font, scale(Color(0xa0, 0xa8, 0xb8), na), esphome::display::TextAlign::CENTER, NAMES[i]);
  }
  // Scroll bar: a grey pill, BAR_R*2 px wide with round ends, along the right edge, clear of the round corners, as
  // long as the screen's share of the content.
  if (max_scroll(rot) > 0) {
    constexpr int BAR_R = 2;  // tuning knob: half the width
    const int inset = 60, track = h - 2 * inset, bottom = max_scroll(rot) + h, x = ui::view_w(rot) - 10;
    int len = std::max(16, track * h / bottom), y = inset + (track - len) * scroll / max_scroll(rot);
    const Color grey(0x50, 0x56, 0x64);
    v.rect(x - BAR_R, y + BAR_R, 2 * BAR_R + 1, len - 2 * BAR_R, grey);
    v.circle(x, y + BAR_R, BAR_R, grey);
    v.circle(x, y + len - BAR_R - 1, BAR_R, grey);
  }
  const float p = FACE_W * cell / 20.0f;  // the thumbnails' dot pitch
  const int r = std::max(1, (int) (p * 0.42f));
  for (int j = 0; j < n_shown && faces_only; j++) {
    const Face &f = LED_FACES[shown[j]];
    int x0 = ox + FACE_X[j % 2] * cell, y0 = oy + (int) ((FACE_ROW0 + (j / 2) * FACE_PITCH) * cell);
    if (y0 + FACE_H * cell < clip || y0 >= h) continue;
    const uint8_t *d = f.f[(int) (t * 1000 / frame_ms) % f.nf];
    for (int i = 0; d[i] != 255; i += 5)
      dot(x0 + (int) ((d[i] + 0.5f) * p), y0 + (int) ((d[i + 1] + 0.5f) * p), r, Color(d[i + 2], d[i + 3], d[i + 4]));
  }
}
// What a tap at upright (ux, uy) landed on, with the scroll: 0..N_SHOWN-1 a toy's tile, FACE_TILE + j the j-th
// face of LED_FACES (via shown[]), -1 nothing. A column is the tile and the gap beside it (col / 7), so the tiles are easy to hit.
inline int tile_at(int rot, int ux, int uy) {
  int cell = ui::cell(rot), col = (ux - ui::grid_ox(rot)) / cell, k = col / 7;
  float row = (uy + scroll - ui::grid_oy(rot)) / (float) cell;
  if (col < 0 || col >= 21 || row < 0) return -1;
  if (!faces_only) {
    if (list_row0() && row < REC_BOX) return k < n_recent ? recent[k] : -1;
    if ((row -= list_row0()) < 0) return -1;
    int i = (int) (row / 5) * 3 + k;
    return i < N_SHOWN ? i : -1;
  }
  float fr = (row - FACE_ROW0) / FACE_PITCH;
  int fy = (int) floorf(fr);
  if (fr < 0 || fr - fy > FACE_H / FACE_PITCH + 0.15f) return -1;  // the gap under a thumbnail (a bit of it counts)
  int j = fy * 2 + (col >= 10);
  return j < n_shown ? FACE_TILE + shown[j] : -1;
}
// Whether upright y is on the recent toys' container, with the scroll.
inline bool on_recent(int rot, int uy) {
  int y = uy + scroll - ui::grid_oy(rot);
  return list_row0() && y >= 0 && y < REC_BOX * ui::cell(rot);
}
inline void step(float dt) {
  float real = dt;           // the countdowns keep real time, also over a stall or a voice request in between
  dt = std::min(dt, 0.1f);  // a stall (or the first frame after a while) doesn't fast-forward
  if (active < 0 && !dragging) coast(rot, dt);
  caption.clear();
  switch (active) {
    case WATER: water::step(dt); break;
    case SAND: sand::step(dt); break;
    case MARBLE: marble::step(dt); break;
    case DICE: dice::step(dt); break;
    case LIFE: life::step(dt); break;
    case FLASHLIGHT: flashlight::step(dt); break;
    case POMODORO: pomodoro::step(real); break;
    case TIMER: timer::step(real); break;
    case DIAL: dial::step(dt); break;
    case SNAKE: snake::step(dt); break;
    case EIGHTBALL: eightball::step(dt); break;
    case LEVEL: level::step(dt); break;
    case SOUND: sound_meter::step(dt); break;
    case BUDDY: buddy::step(dt); break;
    case STOPWATCH: stopwatch::step(real); break;
    case METRONOME: metronome::step(real); break;
    case FIRE: fire::step(dt); break;
    case BRICKS: bricks::step(dt); break;
    case REPEAT: repeat::step(dt); break;
    case BLOCKS: blocks::step(dt); break;
  }
  water::kick = 0;
  water::touch_x = water::touch_y = -1;
  shake = tap = released = false;
  swipe = 0;
}
// The dot at panel point (px, py). Grid toys need rotation 0's lattice (see above); water takes any.
inline Color color(int px, int py) {
  if (active == WATER) return water::color(px, py);
  int x = cell_x(px), y = cell_y(py);
  switch (active) {
    case SAND: return sand::color(x, y);
    case MARBLE: return marble::color(x, y);
    case DICE: return dice::color(x, y);
    case LIFE: return life::color(x, y);
    case FLASHLIGHT: return flashlight::color(x, y);
    case SNAKE: return snake::color(x, y);
    case EIGHTBALL: return eightball::color(x, y);
    case LEVEL: return level::color(x, y);
    case SOUND: return sound_meter::color(x, y);
    case METRONOME: return metronome::color(x, y);
    case FIRE: return fire::color(x, y);
    case BRICKS: return bricks::color(x, y);
    case REPEAT: return repeat::color(x, y);
    case BLOCKS: return blocks::color(x, y);
    default: return Color(0, 0, 0);  // gallery (draw_gallery), IMU (the graph) and the upright apps (draw)
  }
}
}  // namespace toys

// The Extra LEDs' own patterns, for faces and apps that say more than the screen near the LEDs does. p runs along
// the top from 0 (left) to 1 (right), as strip::X; k scales them (brightness, 0 = dark).
namespace strip {
using esphome::Color;
inline void put(int i, Color c, float a) { target[i] = Color(c.r * a, c.g * a, c.b * a); }
// A light at p, its neighbours fainter.
inline void spot(float p, Color c, float k) { for (int i = 0; i < N; i++) put(i, c, std::max(0.0f, 1 - fabsf(X[i] - p) / REACH) * k); }
// Filled from the left to f (0..1), each LED its own colour, left to right.
inline void bar(float f, const Color (&c)[N], float k) { for (int j = 0; j < N; j++) put(N - 1 - j, c[j], std::clamp(f * N - j, 0.0f, 1.0f) * k); }
// The face's pattern, or false to follow the screen. c: the LED's colour for it, t: seconds.
inline bool face(const std::string &name, Color c, float t, float k) {
  auto is = [&](const char *a) { return name == a || name == std::string("claude_") + a; };
  if (is("thinking") || name == "confused" || name == "kitt") {  // a light sweeping side to side
    spot(0.5f + 0.5f * sinf(t * (name == "kitt" ? 5.0f : 3.5f)), name == "kitt" ? Color(255, 0, 0) : c, k);
  } else if (is("listening")) {  // a wave running right to left
    for (int i = 0; i < N; i++) put(i, c, (0.55f + 0.45f * sinf(t * 5 - i * 1.3f)) * k);
  } else if (name == "music" || name == "dizzy" || name == "color" || name == "rainbow") {  // a rainbow along the top
    for (int i = 0; i < N; i++) put(i, toys::hsv(t * 0.3f + X[i], 1), k);
  } else if (name == "timer_done" || name == "error" || is("angry")) {  // the ends flashing in turn
    bool left = fmodf(t, 0.5f) < 0.25f;
    for (int i = 0; i < N; i++) put(i, c, (i == 1 ? 0.2f : (i == 2) == left) * k);
  } else {
    return false;
  }
  return true;
}
// The app's pattern, or false to follow the screen.
inline bool app(int toy, float k) {
  using namespace toys;
  static const Color GYR[N] = {Color(0, 200, 60), Color(220, 180, 0), Color(220, 40, 0)};
  if (toy == FLASHLIGHT) {  // overdrive: all three in the beam's colour once a drag goes past full
    for (int i = 0; i < N; i++) put(i, flashlight::COLORS[flashlight::hue], flashlight::boost());
  } else if (toy == TIMER || toy == POMODORO) {  // the time left, draining from the right like the bar on screen
    const Countdown &cd = toy == TIMER ? timer::c : pomodoro::c;
    Color col = toy == TIMER ? Color(255, 136, 0) : Color(255, 69, 58);  // as on screen
    bar(cd.left / cd.total, {col, col, col}, (cd.running ? 1 : 0.45f) * k);
  } else if (toy == SOUND) {  // the mic level: green, yellow, red from the left
    bar(sound, GYR, k);
  } else if (toy == METRONOME) {  // follows the arm, flashing on the beat (white on the first of four)
    float since = (metronome::beats - floorf(metronome::beats)) * 60 / metronome::bpm;
    float a = metronome::SWING * cosf((float) M_PI * metronome::beats), p = 0.5f + 0.5f * sinf(a) / sinf(metronome::SWING);
    bool flash = metronome::running && since < metronome::FLASH;
    spot(p, flash && (int) metronome::beats % 4 == 0 ? Color::WHITE : Color(255, 194, 74), (flash ? 1 : 0.35f) * k);
  } else {
    return false;
  }
  return true;
}
}  // namespace strip

// Smooth face (the "Smooth Face" switch): the face drawn as shapes instead of dots. Each face is a pose (eye size,
// lids, mouth, colour, a few motion flags); the drawn face eases toward the current pose every frame, so changing
// face morphs instead of cutting. Blinks on its own and looks toward the tilt. Faces without a pose here (icons,
// kitt, dvd, claude_*) stay dots. Drawn in upright px through ui::View, so it turns with the face.
namespace smooth {
// Motion flags; each is eased in and out like the shape values.
enum { TALK, BOUNCE, ORBIT, WINK, ASYM, BREATHE, SCAN, CHEEKS, TEARS, SHAKE, NFX };
#define FX(f) (1 << (f))
struct Pose {
  const char *name;
  float ew, eh, er;   // eye width, height (px), corner roundness 0..1
  float lid, tilt;    // top lid cut (share of height), lid tilt (px; + angry = inner corner down, - sad)
  float smile;        // cheeks push the eye's bottom up into a ^ (share of height)
  float mw, mc, mo;   // mouth width, curve (+ smile / - frown, px), opening (px)
  uint8_t r, g, b;
  int fx;
};
// Colours match led_faces.h, so "LED Follows Face" still matches.
#define BLUE 24, 188, 242
#define ORANGE 255, 136, 0
#define GREEN 0, 204, 68
#define RED 255, 34, 0
inline const Pose POSES[] = {
  //  name        ew  eh   er   lid  tilt smile mw  mc   mo
  {"default",    64, 96, .9f,   0,   0,   0,  44,   8,   0, BLUE,   0},
  {"neutral",    64, 96, .9f,   0,   0,   0,  40,   0,   0, ORANGE, 0},
  {"happy",      64, 96, .9f,   0,   0, .45f, 70,  16,   0, BLUE,   0},
  {"grin",       64, 96, .9f,   0,   0, .35f, 90,  14,  22, ORANGE, 0},
  {"sad",        64, 84, .9f, .25f, -22,  0,  50, -12,   0, RED,    0},
  {"cry",        64, 84, .9f, .25f, -22,  0,  50, -12,   0, RED,    FX(TEARS) | FX(BREATHE)},
  {"thinking",   64, 90, .9f, .18f,  0,   0,  30,  -4,   0, ORANGE, FX(SCAN)},
  {"surprised",  76, 104, 1,    0,   0,   0,  32,   0,  30, ORANGE, 0},
  {"angry",      66, 90, .8f, .3f,  30,   0,  50, -10,   0, RED,    0},
  {"error",      64, 70, .5f, .2f,  20,   0,  50,  -8,   0, RED,    FX(SHAKE)},
  {"talking",    64, 96, .9f,   0,   0,   0,  54,   6,   4, GREEN,  FX(TALK)},
  {"listening",  70, 104, .9f,  0,   0,   0,  26,   4,   0, BLUE,   FX(BREATHE)},
  {"sleeping",   64,  6, 1,     0,   0,   0,  24,   0,   0, 255, 255, 255, FX(BREATHE)},
  {"yawn",       64, 30, .9f,   0,   0,   0,  30,   0,  34, BLUE,   FX(BREATHE)},
  {"music",      64, 96, .9f,   0,   0, .5f,  60,  14,   0, GREEN,  FX(BOUNCE)},
  {"giggle",     64, 96, .9f,   0,   0, .55f, 60,  14,  14, BLUE,   FX(BOUNCE)},
  {"joy",        64, 96, .9f,   0,   0, .55f, 64,  14,  20, BLUE,   FX(BOUNCE)},
  {"laugh",      64, 96, .9f,   0,   0, .6f,  70,  16,  28, BLUE,   FX(BOUNCE) | FX(SHAKE)},
  {"heart",      64, 96, .9f,   0,   0, .45f, 60,  14,   0, 255, 90, 150, FX(CHEEKS) | FX(BREATHE)},
  {"wink",       64, 96, .9f,   0,   0, .4f,  60,  14,   0, BLUE,   FX(WINK)},
  {"blush",      64, 96, .9f,   0,   0, .45f, 50,  10,   0, BLUE,   FX(CHEEKS)},
  {"confused",   64, 96, .9f,   0,   0,   0,  40,  -4,   0, ORANGE, FX(ASYM)},
  {"dizzy",      60, 80, 1,     0,   0,   0,  40,  -4,  10, ORANGE, FX(ORBIT)},
  {"cool",       92, 44, .35f,  0,   0,   0,  44,   6,   0, BLUE,   0},
};
#undef BLUE
#undef ORANGE
#undef GREEN
#undef RED
inline const Pose *find(const std::string &name) {
  for (const auto &p : POSES)
    if (name == p.name) return &p;
  return nullptr;
}
// One eye, row by row in upright px. dir: +1 when the inner corner (toward the nose) is to the right.
inline void eye(ui::View &v, float ex, float ey, float ew, float eh, float er, float lid, float tilt, float smile, int dir,
                esphome::Color c) {
  float top = ey - eh / 2, bot = ey + eh / 2, hw = ew / 2, rr = er * std::min(ew, eh) / 2;
  float k = tilt * dir / hw;  // lid line: keep a pixel when k * (x - ex) <= y - top - lid * eh
  auto span = [&](float l, float r, int y) {
    int a = lroundf(l), b = lroundf(r);
    if (b > a) v.rect(a, y, b - a, 1, c);
  };
  // Rows clamped to the screen: a bad value can't turn this into a 2-billion-row loop (on the ESP32 a float
  // that isn't finite converts to INT_MAX).
  int y0 = std::max((int) top, -1), y1 = std::min((int) bot, v.get_height());
  for (int y = y0; y <= y1; y++) {
    float fy = y + 0.5f, d = fy < top + rr ? top + rr - fy : fy > bot - rr ? fy - (bot - rr) : 0;
    if (d > rr) continue;
    float inset = rr - sqrtf(rr * rr - d * d), l = ex - hw + inset, r = ex + hw - inset;
    float cut = fy - top - lid * eh;
    if (fabsf(k) < 1e-3f) {
      if (cut < 0) continue;
    } else if (k > 0) {
      r = std::min(r, ex + cut / k);
    } else {
      l = std::max(l, ex + cut / k);
    }
    if (l >= r) continue;
    float q = smile > 0.01f ? (bot - fy) / (smile * eh) : 1;
    if (q < 1) {  // ^ eyes: the middle of the bottom is cut away
      float s = hw * sqrtf(1 - q);
      span(l, std::min(r, ex - s), y);
      span(std::max(l, ex + s), r, y);
    } else {
      span(l, r, y);
    }
  }
}
// Draws the face easing toward pose. look_x/y: -1..1 from the tilt (see interval:). K scales the whole face (poses
// are in px at K = 1), speed is how fast it eases (per s; 10 = a change of face takes ~0.3 s). Call once per frame.
inline void draw(ui::View &v, const Pose &pose, int look_x, int look_y, uint32_t now, float K, float speed) {
  // Eased values: the pose's 9 shape numbers, its colour, the look offset, then one weight per motion flag.
  constexpr int NS = 9, NV = NS + 3 + 2 + NFX;
  static float cur[NV];
  static bool init = false;
  static uint32_t last = 0, blink_at = 0, next_blink = 0;
  float tgt[NV] = {pose.ew, pose.eh, pose.er, pose.lid, pose.tilt, pose.smile, pose.mw, pose.mc, pose.mo,
                   (float) pose.r, (float) pose.g, (float) pose.b, look_x * 24.0f, look_y * 18.0f};
  for (int i = 0; i < NFX; i++) tgt[NS + 5 + i] = (pose.fx >> i) & 1;
  float dt = init ? (now - last) / 1000.0f : 1;
  last = now;
  if (!init) std::copy(tgt, tgt + NV, cur);
  init = true;
  float a = 1 - expf(-dt * speed);
  for (int i = 0; i < NV; i++) cur[i] += (tgt[i] - cur[i]) * a;
  // Never draw from a value that isn't finite: say which one, and start over from the pose next frame.
  if (!std::isfinite(K) || !std::isfinite(a)) {
    ESP_LOGW("smooth", "bad input: K %f, speed %f, dt %f", K, speed, dt);
    return;
  }
  for (int i = 0; i < NV; i++)
    if (!std::isfinite(cur[i])) {
      ESP_LOGW("smooth", "value %d is %f, resetting", i, cur[i]);
      init = false;
      return;
    }
  float s[NS];
  for (int i = 0; i < NS; i++) s[i] = i == 2 || i == 3 || i == 5 ? cur[i] : cur[i] * K;
  const float *w = cur + NS + 5;
  esphome::Color c((uint8_t) cur[NS], (uint8_t) cur[NS + 1], (uint8_t) cur[NS + 2]);
  float t = now / 1000.0f;

  float ox = cur[NS + 3], oy = cur[NS + 4];
  ox += w[SCAN] * (22 + 8 * sinf(t * 1.3f));
  oy -= w[SCAN] * 20;
  ox += w[ORBIT] * 14 * cosf(t * 7);
  oy += w[ORBIT] * 14 * sinf(t * 7);
  oy -= w[BOUNCE] * 8 * fabsf(sinf(t * 7));
  ox += w[SHAKE] * 3 * sinf(t * 45);
  float breathe = 1 + w[BREATHE] * 0.05f * sinf(t * 2.2f);
  // Blink every 2.5-6 s, 160 ms long.
  if (now >= next_blink) { blink_at = now; next_blink = now + 2500 + rand() % 3500; }
  float bt = (now - blink_at) / 160.0f, blink = bt < 1 ? sinf(bt * 3.14159f) : 0;

  int W = v.get_width(), H = v.get_height();
  float cx = W / 2.0f, cy = H / 2.0f, ey0 = cy - 22 * K + oy;
  if (w[CHEEKS] > 0.05f) {
    esphome::Color pink((uint8_t) (255 * w[CHEEKS]), (uint8_t) (90 * w[CHEEKS]), (uint8_t) (150 * w[CHEEKS]));
    for (int side = -1; side <= 1; side += 2) v.circle(cx + side * 118 * K + ox, ey0 + s[1] / 2 + 12 * K, 16 * K, pink);
  }
  for (int side = -1; side <= 1; side += 2) {
    float ex = cx + side * 92 * K + ox, ey = ey0, eh = s[1] * breathe;
    if (side > 0) { eh *= 1 - 0.92f * w[WINK]; ey -= 10 * K * w[ASYM]; }
    else eh *= 1 - 0.3f * w[ASYM];
    eh = std::max(eh * (1 - 0.9f * blink), 6.0f);
    eye(v, ex, ey, s[0] * breathe, eh, s[2], s[3], s[4], s[5], side < 0 ? 1 : -1, c);
  }
  if (w[TEARS] > 0.05f) {
    esphome::Color tear((uint8_t) (24 * w[TEARS]), (uint8_t) (188 * w[TEARS]), (uint8_t) (242 * w[TEARS]));
    v.circle(cx - 76 * K + ox, ey0 + s[1] / 2 + fmodf(t * 90, 70) * K, 6 * K, tear);
  }
  // Mouth: a curved bar that opens around its curve (a third up, the rest down); talking keeps it moving.
  float mw = s[6], mo = s[8] + w[TALK] * 18 * K * fabsf(sinf(t * 9) * sinf(t * 3.1f + 1));
  const int TH = 10;
  if (mw > 4) {
    float mx = cx + ox, my = cy + 62 * K + oy, hw = mw / 2;
    int x1 = std::min((int) hw, v.get_width());
    for (int x = -x1; x <= x1; x++) {
      float u = x / hw, k = std::max(0.0f, 1 - u * u);
      float yc = my + s[7] * k;
      float open = mo * sqrtf(k);
      v.rect(lroundf(mx + x), lroundf(yc - TH / 2.0f - open / 3), 1, TH + lroundf(open), c);
    }
    v.circle(mx - hw, my, TH / 2, c);
    v.circle(mx + hw, my, TH / 2, c);
  }
}
#undef FX
}  // namespace smooth
