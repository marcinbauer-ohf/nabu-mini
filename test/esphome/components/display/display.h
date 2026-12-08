#pragma once
#include <cstdint>
namespace esphome {
struct Color { uint8_t r = 0, g = 0, b = 0, w = 0;
  constexpr Color() {}
  constexpr Color(uint8_t r, uint8_t g, uint8_t b) : r(r), g(g), b(b) {}
  constexpr Color(uint8_t r, uint8_t g, uint8_t b, uint8_t w) : r(r), g(g), b(b), w(w) {}
  bool operator==(const Color &o) const { return r == o.r && g == o.g && b == o.b; }
  static const Color BLACK, WHITE; };
inline const Color Color::BLACK(0, 0, 0), Color::WHITE(255, 255, 255);
namespace font { class Font; }
namespace display {
enum DisplayType { DISPLAY_TYPE_COLOR };
enum class TextAlign { CENTER_LEFT, CENTER };
class Display { public:
  virtual ~Display() {}
  virtual void draw_pixel_at(int, int, Color) = 0;
  virtual void fill(Color) {}
  virtual void update() {}
  virtual DisplayType get_display_type() = 0;
  int get_width() { return get_width_internal(); }
  int get_height() { return get_height_internal(); }
  void filled_circle(int, int, int, Color) {}
  void filled_rectangle(int, int, int, int, Color) {}
  void print(int, int, font::Font *, Color, TextAlign, const char *) {}
 protected:
  virtual int get_width_internal() = 0;
  virtual int get_height_internal() = 0; };
}}
