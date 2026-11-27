#include <set>
#include "amoled_grid.h"
#include <cassert>
#include <cstdio>
#include <queue>
using namespace toys;
struct Panel : esphome::display::Display {
  void draw_pixel_at(int, int, esphome::Color) override {}
  esphome::display::DisplayType get_display_type() override { return esphome::display::DISPLAY_TYPE_COLOR; }
  int get_width_internal() override { return 448; } int get_height_internal() override { return 368; } };
int count_sand() { int n = 0; for (auto &r : sand::g) for (auto v : r) n += v != 0; return n; }
int main() {
  // Lattice matches fill_screen_dots at rotation 0, and every dot maps to its own cell.
  Panel panel; Recorder rec(panel); MatrixGrid grid(rec); grid.set_rotation(0);
  static int hits[ROWS][COLS]; int dots = 0;
  grid.fill_screen_dots([&](int px, int py) { hits[cell_y(py)][cell_x(px)]++; dots++;
    assert((px - X0) % C == 0 && (py - Y0) % C == 0); return esphome::Color(); });
  assert(dots == COLS * ROWS);
  for (auto &r : hits) for (int h : r) assert(h == 1);
  // Sand keeps its grains whatever gravity, knocks and fingers do, and settles on the low side.
  open(1); assert(count_sand() == sand::N);
  float gs[][2] = {{0, 1}, {1, 0}, {0.7f, -0.7f}, {-1, 0.2f}, {0, 0}, {0, -1}};
  for (auto &gv : gs) { water::gx = gv[0]; water::gy = gv[1];
    for (int i = 0; i < 200; i++) { if (i % 20 == 0) water::kick = 80; if (i % 7 == 0) water::touch_x = 200, water::touch_y = 150; step(0.04f); }
    assert(count_sand() == sand::N); }
  water::gx = 0; water::gy = -1; for (int i = 0; i < 200; i++) step(0.04f);  // upside down: all in the top rows
  // Settled: no grain can fall up or slide up-diagonally any more.
  for (int y = 0; y < ROWS; y++) for (int x = 0; x < COLS; x++) if (sand::g[y][x])
    assert(!sand::free_at(x, y - 1) && !sand::free_at(x - 1, y - 1) && !sand::free_at(x + 1, y - 1));
  // Mazes: 20 wide, one S and one O, O reachable from S.
  for (int l = 0; l < marble::N_LEVELS; l++) { int s = 0, o = 0;
    for (int r = 0; r < ROWS; r++) { assert(strlen(marble::LEVELS[l][r]) == COLS);
      for (int c = 0; c < COLS; c++) { s += marble::LEVELS[l][r][c] == 'S'; o += marble::LEVELS[l][r][c] == 'O'; } }
    assert(s == 1 && o == 1);
    marble::level = l; int sc, sr, oc, orr; marble::find('S', sc, sr); marble::find('O', oc, orr);
    bool seen[ROWS][COLS] = {}; std::queue<std::pair<int,int>> q; q.push({sc, sr}); seen[sr][sc] = true;
    while (!q.empty()) { auto [c, r] = q.front(); q.pop();
      for (auto [dc, dr] : {std::pair{1,0}, {-1,0}, {0,1}, {0,-1}}) { int nc = c + dc, nr = r + dr;
        if (!marble::wall(nc, nr) && !seen[nr][nc]) { seen[nr][nc] = true; q.push({nc, nr}); } } }
    assert(seen[orr][oc]); }
  // Marble: never ends up inside a wall or off screen, whatever the tilt.
  marble::level = 0; open(2);
  for (int i = 0; i < 3000; i++) { float a = i * 0.01f; water::gx = cosf(a); water::gy = sinf(a); step(0.04f);
    if (marble::win_t > 0) continue;
    assert(marble::x >= -0.11f && marble::x <= COLS - 1 + 0.11f && marble::y >= -0.11f && marble::y <= ROWS - 1 + 0.11f);
    assert(!marble::wall((int) lroundf(marble::x), (int) lroundf(marble::y))); }
  // Marble: dropped next to the hole with gravity toward it, it wins and the next level starts.
  marble::level = 0; marble::reset(); marble::x = 4; marble::y = 15; water::gx = -1; water::gy = 0; active = 2;
  for (int i = 0; i < 100 && marble::level == 0; i++) step(0.04f);
  assert(marble::level == 1);
  // Marble, as played: resting against a wall and rolled along it toward the hole, it drops in. Per level: a start
  // on the wall the hole sits against, and the tilt that rolls it there.
  float plays[][4] = {{10, 15, -0.7f, 0.7f}, {14, 15, 0.7f, 0.7f}, {9, 7, -0.7f, 0.7f}};
  for (int l = 0; l < marble::N_LEVELS; l++) {
    marble::level = l; marble::reset(); marble::x = plays[l][0]; marble::y = plays[l][1];
    water::gx = plays[l][2]; water::gy = plays[l][3];
    for (int i = 0; i < 150 && marble::win_t <= 0; i++) step(0.04f);
    assert(marble::win_t > 0); }
  open(3);
  for (int k = 0; k < 50; k++) { int before = dice::value; tap = true; for (int i = 0; i < 40; i++) step(0.04f);
    assert(dice::value >= 1 && dice::value <= 6 && dice::jx == 0 && dice::jy == 0 && dice::roll <= 0); (void) before; }
  // Dice faces have the right number of pips (each pip = 4 dots).
  for (int v = 1; v <= 6; v++) { dice::value = v; int white = 0;
    for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) white += dice::color(c, r).r == 250;
    assert(white == 4 * v); }
  // Life: a blinker blinks; an empty board reseeds.
  open(4); memset(life::age, 0, sizeof life::age); life::age[5][4] = life::age[5][5] = life::age[5][6] = 1;
  life::gen(); assert(life::age[4][5] && life::age[6][5] && !life::age[5][4] && life::age[5][5] == 2);
  life::gen(); assert(life::age[5][4] && life::age[5][6] && !life::age[4][5]);
  memset(life::age, 0, sizeof life::age); life::age[0][0] = 1; life::gen();
  int alive = 0; for (auto &r : life::age) for (auto a : r) alive += a != 0; assert(alive > 30);
  // Every toy colours every dot without going out of range.
  for (int t = 0; t < N_SHOWN; t++) { open(t); step(0.04f); for (int py = 0; py < 368; py += 7) for (int px = 0; px < 448; px += 7) toys::color(px, py); }
  open(-1); assert(active == N_SHOWN - 1); open(N_SHOWN); assert(active == 0);
  // Flashlight: brightest at the bottom middle (the LED), dark in the top corners.
  open(FLASHLIGHT); step(0.04f);
  assert(flashlight::color(COLS / 2, ROWS - 1).r > 150 && flashlight::color(0, 0).r < 30);
  // The recent toys: the last three opened, newest first, each once. With them the tiles start REC_ROWS lower, a
  // tap on the container opens the one in that column, and clearing them puts the tiles back.
  assert(n_recent == 3 && recent[0] == FLASHLIGHT && recent[1] == 0 && recent[2] == N_SHOWN - 1);
  open(0); assert(n_recent == 3 && recent[0] == 0 && recent[1] == FLASHLIGHT && recent[2] == N_SHOWN - 1);
  { int c = ui::cell(0), x = ui::grid_ox(0) + (tile_x(1) + 1) * c, y = ui::grid_oy(0) + 2 * c, plain;
    assert(tile_at(0, x, y) == FLASHLIGHT && on_recent(0, y) && !on_recent(0, y + REC_ROWS * c));
    assert(tile_at(0, x, y + REC_ROWS * c) == 1 && tile_at(0, x, y + 3 * c) == -1);  // a tile; the row under the container
    int with = max_scroll(0);
    clear_recent(); plain = max_scroll(0);
    assert(n_recent == 0 && !on_recent(0, y) && tile_at(0, x, y) == 1 && with == plain + REC_ROWS * c); }
  // Inertia: a drag of 300 px/s coasts on after the finger lifts, slows to a stop within 2 s short of 150 px, and
  // the names fade: hidden, in, shown, out, hidden. A finger that rested first leaves no speed.
  { active = -1; dragging = false; scroll = 0; scroll_v = 0; drag_ms = 0; names_ms = 0;
    for (int i = 0; i <= 4; i++) drag_scroll(0, i * 15, 1000 + i * 50);
    assert(scroll == 60 && scroll_v > 200 && scroll_v <= 300);
    now = 1200; assert(names_alpha(now) == 0);
    int at = scroll;
    for (int i = 0; i < 50 && scroll_v; i++) { now += 40; step(0.04f); assert(scroll >= at); at = scroll; }
    assert(scroll_v == 0 && scroll > 80 && scroll < 150);
    uint32_t end = names_ms;
    assert(names_alpha(end) == 1 && names_alpha(end + NAMES_SHOW_MS - NAMES_OUT_MS / 2) < 0.6f && names_alpha(end + NAMES_SHOW_MS) == 0);
    names_touch(end + 5000); assert(names_alpha(end + 5000) == 0 && names_alpha(end + 5000 + NAMES_IN_MS) == 1);
    drag_scroll(0, 0, 9000); drag_scroll(0, 0, 9050); assert(scroll_v < 300);
    scroll = 0; scroll_v = 0; names_ms = 0; }
  // The drawer's icons: Clawd, the mic and the dots, each found by a tap on its middle dot.
  for (int k = 0; k < 3; k++)
    assert(ui::icon_at(0, ui::grid_ox(0) + (ui::ICON_X[k] + (k ? 1 : 2)) * ui::cell(0) + 5,
                       ui::grid_oy(0) + (ui::top_row(0) + ui::ICON_ROW) * ui::cell(0) + 5) == (k == 0 ? 1 : k == 1 ? 3 : 2));
  // The drawer scrolls in landscape only (taller than the screen), by rows. A touch moving across drags a bar (the
  // LED one is the third), up scrolls it to the end and no further; scrolled, a touch finds the rows they moved to.
  {
    auto y_of = [](int row) { return ui::grid_oy(0) + (ui::sheet_top(0) + row) * ui::cell(0) + 5; };
    assert(ui::max_scroll(0) >= 1 && ui::max_scroll(90) == 0 && ui::sheet_h(90) <= ui::view_h(90));
    assert(ui::slider_at(0, y_of(ui::LED_ROW)) == 3 && ui::slider_at(0, y_of(ui::BAT_ROW)) == 4);
    ui::sheet_drag = 0; ui::sheet_scroll_from = ui::sheet_scroll = 0;
    ui::sheet_move(0, 30, -5); ui::sheet_move(0, 30, -200); assert(ui::sheet_drag == 1 && ui::sheet_scroll == 0);
    ui::sheet_drag = 0; ui::sheet_move(0, 2, -200); assert(ui::sheet_drag == 2 && ui::sheet_scroll == ui::max_scroll(0));
    assert(ui::sheet_h(0) <= ui::view_h(0));  // scrolled to the end: the handle is on screen
    assert(ui::slider_at(0, y_of(ui::LED_ROW)) == 3 && ui::icon_at(0, ui::grid_ox(0) + 10 * ui::cell(0), y_of(ui::ICON_ROW)) == 3);
    ui::sheet_move(0, 2, 200); assert(ui::sheet_scroll == 0);
    ui::sheet_drag = 0;
  }
  // Gallery: rows of three tiles; a tap on each icon's middle dot finds it, outside the grid none.
  for (int i = 0; i < N_SHOWN; i++)
    assert(tile_at(0, ui::grid_ox(0) + (tile_x(i) + 1) * ui::cell(0), ui::grid_oy(0) + (tile_y(i) + 1) * ui::cell(0)) == i);
  assert(tile_at(0, 0, 0) == -1 && tile_at(0, 447, ui::grid_oy(0) + 5 * TILE_ROWS * ui::cell(0) + 5) == -1);  // above the toys, under the last row
  // It scrolls just far enough to bring the last row's names onto the screen (draw_gallery's name: centre ny,
  // drawn while ny + 12 < h), landscape and portrait, with and without the recent toys.
  for (int r : {0, 90}) for (int with : {0, 1}) {
    n_recent = with; recent[0] = 0;
    int ny = ui::grid_oy(r) + (list_row0() + tile_y(N_SHOWN - 1) + 4) * ui::cell(r) - max_scroll(r);
    assert(max_scroll(r) > 0 && ny + 12 < ui::view_h(r) && ny > ui::view_h(r) - 2 * ui::cell(r)); }
  n_recent = 0;
  // Demo mode lists the faces instead: scrolled to the bottom, the last face's tile is on screen and a tap
  // in it names that face; the gap under the separator is nothing.
  faces_only = true;
  set_claude(false);
  assert(n_shown > 0 && n_shown < LED_FACES_COUNT);
  for (int j = 0; j < n_shown; j++) assert(strncmp(LED_FACES[shown[j]].name, "claude_", 7) != 0);
  set_claude(true);
  assert(find_face_exact("claude_dizzy") && find_face_exact("claude_cool"));
  bool seen_default = false, seen_claude = false, seen_logo = false;
  for (int j = 0; j < n_shown; j++) {
    std::string n = LED_FACES[shown[j]].name;
    seen_default |= n == "default"; seen_claude |= n == "claude_default"; seen_logo |= n == "logo";
  }
  assert(!seen_default && seen_claude && seen_logo);
  scroll = max_scroll(0);
  assert(scroll > 0);
  int last = n_shown - 1;
  int fx = ui::grid_ox(0) + (FACE_X[last % 2] + 4) * ui::cell(0);
  int fy = ui::grid_oy(0) + (int) ((FACE_ROW0 + (last / 2) * FACE_PITCH + 2) * ui::cell(0)) - scroll;
  assert(fy >= 0 && fy < ui::view_h(0));
  assert(tile_at(0, fx, fy) == FACE_TILE + shown[last]);
  assert(tile_at(0, fx, fy + (int) ((FACE_PITCH - 0.2f) * ui::cell(0))) == -1);
  scroll = 0;
  // Where the first toy's tile was is now the first face.
  assert(tile_at(0, ui::grid_ox(0) + 2 * ui::cell(0), ui::grid_oy(0) + 2 * ui::cell(0)) == FACE_TILE + shown[0]);
  assert(max_scroll(0) > 0);
  faces_only = false;
  assert(tile_at(0, ui::grid_ox(0) + 2 * ui::cell(0), ui::grid_oy(0) + 2 * ui::cell(0)) == 0);
  // Icons: every one has a lit dot at some time; the dice cycle through all six faces.
  for (int i = 0; i < N_SHOWN; i++) { int lit = 0;
    for (float t = 0; t < 4; t += 0.1f) for (int y = 0; y < 3; y++) for (int x = 0; x < 3; x++) { auto c = icon(i, x, y, t); lit += (c.r | c.g | c.b) > 30; }
    assert(lit > 0); }
  // The apps' icons move: the lit dots' shape changes over time, not just their brightness.
  for (int i = POMODORO; i < N_SHOWN; i++) { std::set<int> shapes;
    for (float t = 0; t < 6; t += 0.05f) { int m = 0;
      for (int k = 0; k < 9; k++) { auto c = icon(i, k % 3, k / 3, t); m |= (c.r + c.g + c.b > 250) << k; }
      shapes.insert(m); }
    assert(shapes.size() >= 3); }
  { int faces = 0; for (float t = 0; t < 3.6f; t += 0.6f) faces += icon(3, 1, 1, t).r > 200; assert(faces == 3); }
  // The charging face starts from the battery as it is: 10 % is one red column, 60 % five green ones, and only
  // later steps add the white column running on from there. Full: nothing runs.
  { auto cols = [](float pct, int step, int &white) { std::set<int> lit; white = 0; esphome::Color col = battery_color(pct);
      charging_dots(pct, step, [&](int x, int y, esphome::Color c) { if (x < 5 || x > 12 || y != 3) return;
        if (c.r == 255 && c.g == 255 && c.b == 255) white++; else if (c.r == col.r && c.g == col.g) lit.insert(x); });
      return (int) lit.size(); };
    int w;
    assert(cols(10, 0, w) == 1 && w == 0 && battery_color(10).g < 0x80);
    assert(cols(60, 0, w) == 5 && w == 0 && battery_color(60).r < 0x80);
    assert(cols(60, 2, w) == 5 && w == 1);
    for (int s = 0; s < 20; s++) assert(cols(100, s, w) == 8 && w == 0); }
  // The drifting clock stays inside the lattice at both orientations, and the time's digits count up as
  // draw_time's did (two 3x5 digits of "12", two of "34", the colon).
  { Panel p; Recorder rec(p); MatrixGrid g(rec);
    for (int rot : {0, 90}) { g.set_rotation(rot); for (float t = 0; t < 60; t += 0.04f) { draw_drifting_time(g, rot, 23, 59, esphome::Color::WHITE, t); rec.flush(); } }
    int dots = 0, d1234 = 0;
    time_dots(12, 34, 0, 0, [&](int, int) { dots++; });
    for (int d : {1, 2, 3, 4}) digit_dots(d, 0, 0, [&](int, int) { d1234++; });
    assert(dots == d1234 + 2); }
  // Apps. The upright ones draw without leaving the screen's dot rows at either orientation, with and without data.
  for (int pass = 0; pass < 2; pass++) {
    for (int r : {0, 90}) { rot = r; grid.set_rotation(r);
      for (int t = POMODORO; t < N_SHOWN; t++) { open(t); tap = pass; step(0.04f); if (upright()) draw(grid); rec.flush(); } }
    set_data("claude", "Zażółć: gęś"); assert(buddy::state.find('?') != std::string::npos && buddy::state.find(':') != std::string::npos);
    set_data("claude", "approve"); set_data("dial", "80");
  }
  assert(fabsf(dial::level - 0.8f) < 1e-3f);
  set_data("dial", "unavailable"); assert(fabsf(dial::level - 0.8f) < 1e-3f);
  rot = 0; event.clear();
  // Pomodoro: tap starts it, it counts down, runs out once with an event, and is ready again.
  open(POMODORO); pomodoro::c.set(1); tap = true; step(0.05f); assert(pomodoro::c.running && keep_open());
  for (int i = 0; i < 30 && event.empty(); i++) step(0.05f);
  assert(event == "pomodoro:done" && !pomodoro::c.running && pomodoro::c.left == 1); event.clear();
  // A drag sets the minutes while paused: past the dead zone, a minute per MIN_PX, 1-99; not while running.
  pomodoro::c.set(25 * 60); touch_start(); drag(5); assert(pomodoro::c.left == 25 * 60);
  drag(Countdown::DEAD_PX + 5 * Countdown::MIN_PX); assert(pomodoro::c.left == 30 * 60);
  tap = true; step(0.05f); assert(!pomodoro::c.running);  // a short drag is not a tap
  drag(-5000); assert(pomodoro::c.left == 60); drag(5000); assert(pomodoro::c.left == 99 * 60);
  pomodoro::c.set(25 * 60); pomodoro::c.running = true; touch_start(); drag(200); assert(pomodoro::c.total == 25 * 60);
  pomodoro::c.set(pomodoro::LENGTH);
  // Timer: tilting right adds minutes, left takes them, never under one.
  open(TIMER); water::gx = 1; water::gy = 0; for (int i = 0; i < 25; i++) step(0.05f);
  assert(timer::c.total > 300 && timer::c.left == timer::c.total);
  water::gx = -1; for (int i = 0; i < 400; i++) step(0.05f); assert(timer::c.total == 60);
  // Dial (hidden, so not in open()'s range): a drag sets it, lifting the finger reports it once.
  active = DIAL; dial::level = 0.5f; touch_start(); drag(100); released = true; step(0.04f);
  assert(event == "dial:100"); event.clear(); released = true; step(0.04f); assert(event.empty());
  // Buddy's face: the five states, any claude_* face by name, and the default for what it doesn't know.
  for (auto [st, face] : {std::pair{"busy", "claude_thinking"}, {"approve", "claude_surprised"}, {"done", "claude_happy"},
                          {"error", "claude_error"}, {"idle", "claude_default"}, {"dizzy", "claude_dizzy"},
                          {"sleeping", "claude_sleeping"}, {"nonsense", "claude_default"}, {"", "claude_default"}}) {
    buddy::state = st; assert(buddy::face_name() == face); }
  // Clawd's motion stays within a third of a dot, and a hop only goes up.
  for (auto *m = CLAWD_MOTIONS; ; m++) { for (float t = 0; t < 20; t += 0.04f) { float dx, dy;
      clawd_motion(m->face ? m->face : "claude_default", t, dx, dy);
      assert(fabsf(dx) <= 7.5f && fabsf(dy) <= 7.5f && (!m->hop || dy <= 0)); }
    if (!m->face) break; }
  // Buddy: gestures become events.
  open(BUDDY); buddy::state = "approve"; assert(keep_open()); shake = true; step(0.04f);
  assert(event == "buddy:deny" && buddy::state == "idle"); event.clear();
  // Snake: steered round in circles it never leaves the lattice, and it grows when it eats.
  open(SNAKE); water::gx = 1; water::gy = 0;
  snake::fx = snake::bx[0] + 1; snake::fy = snake::by[0]; step(0.1f); step(0.1f); assert(snake::len == 4);
  for (int i = 0; i < 2000; i++) { float a = i * 0.05f; water::gx = cosf(a); water::gy = sinf(a); step(0.1f);
    for (int k = 0; k < snake::len; k++) assert(snake::bx[k] < COLS && snake::by[k] < ROWS); }
  // The level's bubble is green when flat.
  open(LEVEL); water::gx = water::gy = 0; step(0.04f); assert(!level::edge && level::color(COLS / 2, ROWS / 2).g > 200 && level::deg() < 0.1f);
  // Stood on an edge it shows the horizon: tilted 30 degrees, filled on gravity's side, empty on the other; green
  // when level, on any side; back to the bubble only once it is well on its way to flat.
  water::gx = 0.5f; water::gy = 0.866f; step(0.04f); assert(level::edge && caption == "30.0 deg");
  assert(level::color(COLS / 2 + 3, ROWS - 1).r > 0 && level::color(COLS / 2 - 3, 0).r == water::EMPTY.r);
  assert(level::color(COLS / 2, ROWS - 1).g < 200);
  water::gx = 0; water::gy = 1; step(0.04f); assert(caption == "0.0 deg");
  { int line = 0; for (int r = 0; r < ROWS; r++) line += level::color(COLS / 2, r).g > 200; assert(line == 1); }
  water::gx = -1; water::gy = 0.01f; step(0.04f); assert(fabsf(level::tilt()) < 1);
  water::gx = 0; water::gy = 0.65f; step(0.04f); assert(level::edge);
  water::gy = 0.5f; step(0.04f); assert(!level::edge);
  // Stopwatch: a tap starts it, it keeps real time, a shake zeroes it.
  open(STOPWATCH); stopwatch::running = false; stopwatch::t = 0; tap = true; step(0); for (int i = 0; i < 50; i++) step(0.03f);
  assert(stopwatch::running && fabsf(stopwatch::t - 1.5f) < 0.01f && keep_open());
  shake = true; step(0.04f); assert(stopwatch::t == 0 && !stopwatch::running && caption == "0:00.0");
  // Metronome: a drag sets the tempo within its range and is not a tap; a tap starts it, a beat every 60 / bpm s.
  open(METRONOME); metronome::running = false; touch_start(); drag(10000); assert(metronome::bpm == metronome::MAX_BPM);
  drag(-10000); assert(metronome::bpm == metronome::MIN_BPM); tap = true; step(0.04f); assert(!metronome::running);
  metronome::bpm = 120; touch_start(); tap = true; step(0); for (int i = 0; i < 100; i++) step(0.02f);
  assert(metronome::running && fabsf(metronome::beats - 4) < 0.01f);
  // It ticks once a beat from the tap on, higher on the first of four: 2.3 s at 120 bpm is beats 0-4.
  { metronome::running = false; touch_start(); tap = true; int ticks = 0, accents = 0;
    for (int i = 0; i < 116; i++) { step(i ? 0.02f : 0); if (tone) { ticks++; accents += tone == metronome::ACCENT_HZ; tone = 0; } }
    assert(ticks == 5 && accents == 2 && sounds()); }
  tap = true; step(0); assert(!metronome::running && !sounds()); tone = 0;
  // Fire: hot at the low edge and cold at the far one, whichever way is down.
  open(FIRE);
  for (auto &gv : {std::pair{0.0f, 1.0f}, {1.0f, 0.0f}}) { water::gx = gv.first; water::gy = gv.second;
    for (int i = 0; i < 100; i++) step(0.05f);
    int low = 0, far = 0;
    for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) {
      if (gv.second ? r == ROWS - 1 : c == COLS - 1) low += fire::heat[r][c];
      if (gv.second ? r == 0 : c == 0) far += fire::heat[r][c]; }
    assert(low > 100 * (gv.second ? COLS : ROWS) && far < 20 * (gv.second ? COLS : ROWS)); }
  // Bricks: the ball stays on the lattice and bricks only go; with the paddle kept under the ball the wall is cleared.
  open(BRICKS); water::gx = 0; water::gy = 1;
  for (int i = 0, was = bricks::left; i < 200000 && !bricks::cleared; i++) {
    water::touch_x = X0 + C * std::clamp((int) lroundf(bricks::bx) + rand() % 5 - 2, 0, COLS - 1); water::touch_y = 300;
    step(0.04f);
    assert(bricks::bx >= -0.5f && bricks::bx <= COLS - 0.5f && bricks::by >= -0.5f && bricks::by <= ROWS + 1);
    assert(bricks::left <= was || bricks::left == bricks::BRICK_ROWS * COLS / 2); was = bricks::left; }
  assert(bricks::cleared == 1);
  // ... and left alone, the balls run out and it starts over with three.
  for (int i = 0; i < 20000; i++) { water::gx = -1; step(0.04f); assert(bricks::lives >= 1 && bricks::lives <= 3); }
  // Repeat: tapping the sequence back grows it by one; a wrong pad starts over.
  auto press = [](int pad) { water::touch_x = X0 + C * (pad % 2 ? 15 : 4); water::touch_y = Y0 + C * (pad / 2 ? 12 : 3); tap = true; step(0.04f); };
  // Each step shown plays its pad's note once, a tap on the right pad too, a wrong one buzzes.
  open(REPEAT); assert(repeat::len == 1 && sounds()); tone = 0;
  for (int round = 1; round <= 5; round++) { int notes = 0;
    for (int i = 0; i < 400 && repeat::phase != repeat::PLAYING; i++) { step(0.04f);
      if (tone) { assert(notes < round && tone == repeat::NOTES[repeat::seq[notes]]); notes++; tone = 0; } }
    assert(repeat::phase == repeat::PLAYING && repeat::len == round && notes == round);
    for (int k = 0; k < round; k++) { press(repeat::seq[k]); assert(tone == repeat::NOTES[repeat::seq[k]]); tone = 0; } }
  assert(repeat::len == 6);
  for (int i = 0; i < 400 && repeat::phase != repeat::PLAYING; i++) step(0.04f);
  press((repeat::seq[0] + 1) % 4); assert(repeat::phase == repeat::WRONG && tone == repeat::WRONG_HZ);
  for (int i = 0; i < 60; i++) step(0.04f);
  assert(repeat::len == 1);
  // Blocks: every piece has four dots at every turn; a full row goes and what was above comes down; whatever the
  // tilt, taps and shakes, the piece stays in the well and off the settled dots.
  for (int p = 0; p < 7; p++) for (int r = 0; r < 4; r++) { int n = 0;
    for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) n += blocks::cell(p, r, i, j);
    assert(n == 4); }
  open(BLOCKS); blocks::reset();
  memset(blocks::field, 0, sizeof blocks::field); memset(blocks::field[blocks::H - 1], 1, blocks::W);
  blocks::field[blocks::H - 2][0] = 2; blocks::field[blocks::H - 1][4] = 0;
  blocks::p = 0; blocks::r = 1; blocks::y = 0;  // the long one upright, dropped into the gap
  { int i = 0; while (!blocks::cell(0, 1, i, 0)) i++; blocks::x = 4 - i; }
  assert(blocks::fits(1, blocks::x, 0));
  shake = true; step(0.04f);
  assert(blocks::lines == 1 && blocks::field[blocks::H - 1][0] == 2 && blocks::field[blocks::H - 1][4] == 1 && !blocks::field[blocks::H - 1][1]);
  rot = 90;
  for (int i = 0; i < 20000; i++) { water::gy = sinf(i * 0.013f); water::gx = 0; tap = i % 17 == 0; shake = i % 211 == 0; swipe = i % 37 == 0;
    step(0.04f);
    if (blocks::over <= 0) assert(blocks::fits(blocks::r, blocks::x, blocks::y)); }
  rot = 0; water::gx = 0; water::gy = 1;
  // The Extra LEDs, right to left: a dot on the far left lights LED 3, some of LED 2 and none of LED 1; one in the
  // middle lights LED 2 and its neighbours alike, less; at the bottom it counts half; nothing drawn, nothing lit.
  { using esphome::Color; auto &t = strip::target;
    auto dot = [](int x, int y) { strip::clear(); strip::add(x, y, x, y, Color(200, 0, 0), 448, 368); };
    dot(0, 0); assert(t[2].r == 200 && t[1].r > 30 && t[1].r < 100 && t[0].r == 0);
    dot(224, 0); assert(t[1].r == 200 && t[0].r == t[2].r && t[0].r > 30 && t[0].r < 100);
    dot(447, 367); assert(t[0].r > 90 && t[0].r < 110 && t[2].r == 0);
    Panel panel; Recorder empty(panel); empty.flush();
    strip::sample(empty, 448, 368, 1, 0); for (auto &c : t) assert(c.r == 0 && c.g == 0 && c.b == 0);
    // The Screen effect eases there, white on the W channel; a stale sample goes dark.
    struct Leds { Color c[3]; int size() { return 3; }
      struct V { Color &c; void operator=(Color v) { c = v; } };  // no get(): show() never reads the LEDs back
      V operator[](int i) { return {c[i]}; } } leds;
    // The flashlight: the Extra LEDs dark up to full, then overdrive; the beam grows from the top under them.
    flashlight::hue = 0; flashlight::level = 1; assert(strip::app(FLASHLIGHT, 1) && t[0].r == 0);
    int top = flashlight::color(3, 0).r;
    flashlight::drag_from = 1; flashlight::drag(10000); assert(flashlight::level == flashlight::OVERDRIVE);
    assert(flashlight::color(3, 0).r > top + 100 && flashlight::led_level() == 1);
    assert(strip::app(FLASHLIGHT, 0)); strip::sampled_ms = 1000;  // warm white, any k
    for (int i = 0; i < 40; i++) strip::show(leds, 1000);
    assert(leds.c[0].w == 200 && leds.c[0].r == 55 && leds.c[0].g == 40 && leds.c[0].b == 0);
    for (int i = 0; i < 40; i++) strip::show(leds, 1300);
    for (auto &c : leds.c) assert(c.r == 0 && c.g == 0 && c.b == 0 && c.w == 0); }  // all the way to black
  // Patterns: a timer half run lights the left LED and half of the middle; the sound meter full is green, yellow,
  // red from the left; thinking sweeps (the light moves); a face not in the list follows the screen.
  { auto &t = strip::target; timer::c.set(60); timer::c.left = 30; timer::c.running = true;
    assert(strip::app(TIMER, 1) && t[2].r == 255 && t[1].r > 100 && t[1].r < 160 && t[0].r == 0);
    sound = 1; assert(strip::app(SOUND, 1) && t[2].g == 200 && t[1].r == 220 && t[0].r == 220 && t[0].g == 40); sound = 0;
    strip::face("thinking", esphome::Color(0, 0, 255), 0.45f, 1); int b0 = t[0].b;
    strip::face("thinking", esphome::Color(0, 0, 255), 1.3f, 1); assert(b0 != t[0].b);
    assert(!strip::face("happy", esphome::Color(0, 0, 255), 0, 1) && !strip::app(WATER, 1)); }
  puts("ok");
}
