# Nabu Mini

A small Home Assistant voice satellite on the **Waveshare ESP32-S3-Touch-AMOLED-1.8 (v2)**. It wears the Casita face from the [Voice PE: Casita LED mod](https://github.com/marcinbauer-ohf/voice-pe-casita-face), drawn as a 20×10 grid of round dots on the AMOLED. Faces react to voice assistant state in real time; it also has toys, small apps and a battery.

![Nabu Mini in its casita-shaped case, showing the happy face](images/nabu-mini.jpg)

---

> [!NOTE]
> This is **not** an official Open Home Foundation (OHF) or Nabu Casa product. It was made by me as a personal project. No support is provided beyond this documentation.

---

## Capabilities

| Feature | Description |
|---|---|
| Voice satellite | Wake word, tap-to-talk and voice timers, through Home Assistant's Assist |
| Faces | The Casita faces on a 20×10 dot grid, or drawn as smooth shapes that morph, blink and follow the tilt |
| Command icons | An icon for the command it heard (light, cover, media, weather…) instead of the talking face |
| Motion | The face turns with the device; shake to cancel, lie it face down to mute |
| Toys | Water, sand, marble maze, dice, Game of Life, flashlight |
| Apps | Pomodoro, timer, remote, media, dial, games and more, talking to Home Assistant both ways |
| Buddy | Clawd shows a coding agent's state, and asks for approvals |
| Scrolling text and sprites | The same Home Assistant actions as the Voice PE mod |
| Battery | Redraws only what changed, dims, sleeps the panel; charging and low-battery faces |
| Offline | Face, toys and controls keep working without Wi-Fi or Home Assistant |

---

## What you need

### Hardware

| Item | Notes |
|---|---|
| Waveshare ESP32-S3-Touch-AMOLED-1.8 (v2) | The v2 board: CO5300 panel, CST816 touch. Speaker, mic, IMU and PMU are on the board |
| USB-C cable | For the first flash, logs and charging |
| Li-ion battery *(optional)* | Plugs into the board's battery connector |
| 1× WS2812B LED *(optional)* | On GPIO17, powered from battery + (VBAT); see [Board notes](#board-notes) |

### Software

| Item | Notes |
|---|---|
| [Home Assistant](https://www.home-assistant.io/) | Required for voice; the device connects via the ESPHome API |
| [ESPHome](https://esphome.io/) 2026.4.0 or newer | For compiling and flashing the firmware |

---

## Files

| File | What it is |
|------|------------|
| `nabu-amoled.yaml` | The base ESPHome config, with no credentials: board hardware, wake word, voice assistant, and the face lambda and API services copied from `voice-pe-casita-face/home-assistant-voice.yaml` (except: face frames draw with `it.draw_dot`) |
| `amoled_grid.h` | `MatrixGrid`: a 20×10 dot grid on the same 22 px pitch as voice-pe-casita-face (18 px dots, 4 px gaps), just more of them. Faces draw on all 20×10; the rest of the Voice PE code (text, sprites, progress) still draws 16×8, in the middle |
| `intent_faces.h` | `intent_face_for(text)`: the command icon to show for the words heard (see Faces, Command icons); `test/intent_faces_test.cpp` checks it |
| `led_faces.h` | Face bitmaps on the 20×10 grid. Started as `voice-pe-casita-face`'s 16×8 faces moved to x+2, y+1, so there is a border to draw into; don't copy that file over this one |
| `sprite-editor.html` | Face editor for the 20×10 grid, forked from `voice-pe-casita-face`. Open it in a browser; **Copy led_faces.h Code** gives the arrays to paste, **Import led_faces.h** loads the existing faces |
| `nabu-amoled.factory.yaml` | What the pre-built firmware adds on top of `nabu-amoled.yaml`: Wi-Fi setup over USB or Bluetooth, adoption in the ESPHome dashboard, and OTA updates from the release. Built by GitHub Actions |

## Flash the firmware

### From the browser

Open [the build guide](https://marcinbauer-ohf.github.io/nabu-mini/#flash), plug the board in over USB and click the install button (Chrome or Edge). Enter your Wi-Fi details when it asks; the device then shows up in Home Assistant as a discovered ESPHome device. Later releases arrive as an update in Home Assistant.

The firmware is built by GitHub Actions: every merge to `main` updates a draft release with a fresh build, and publishing that release (run the **Release** workflow) puts the firmware on the website.

### From source

Clone this repository:

```bash
git clone https://github.com/marcinbauer-ohf/nabu-mini.git
cd nabu-mini
```

`nabu-amoled.yaml` is the base config and holds no Wi-Fi details or keys. Build `nabu-amoled.factory.yaml`, which uses it as a package and adds Wi-Fi setup over USB or Bluetooth (improv), dashboard adoption and OTA updates. You can also adopt the device in the ESPHome dashboard, which creates the API key for you.

Plug the board in over USB for the first flash and pass the serial port as `--device`:

```bash
esphome run nabu-amoled.factory.yaml --device /dev/cu.usbmodem…
```

After that it updates over Wi-Fi:

```bash
esphome run nabu-amoled.factory.yaml --device nabu-amoled.local
```

Logs (and crash backtraces) also come out on the USB cable: `esphome logs nabu-amoled.factory.yaml --device /dev/cu.usbmodem…`. HA shows why it last restarted in **Last Restart Reason**.

## Faces

- **Face Frame Speed** (number, 100–1000 ms, 300) is how long each frame of a two-frame dot face shows; **Face Crossfade** (switch, off) blends from one frame to the next over that time instead of cutting.
- **Smooth Face** (switch in HA, off by default): the face drawn as shapes instead of dots: eyes and mouth ease from one face to the next, blink by themselves and follow the tilt. Poses live in `smooth::POSES` in `amoled_grid.h`. **Face Size** (60–150 %) and **Face Morph Speed** (2–30; 10 morphs in ~0.3 s) are number entities in HA. Faces without a pose (icons, kitt, dvd, claude_*) are still drawn as dots.
- **Set by the device:** `listening` (equalizer bars beside the eyes while you speak), `confused` (it heard nothing it could understand, `stt-no-text-recognized`), `dizzy` (shaken), `blush` (long press), `yawn` (the last 8 s before it sleeps), `muted` / `unmuted` (see Mic mute), `timer_done` (see Timers).
- **Charging Faces** (switch, on): `charging` for 4 s when USB power is plugged in, `unplugged` for 3 s when it's pulled (the AXP2101's VBUS bit, read every 100 ms).
- **Low Battery Face** (switch, on): `low_battery` for 5 s once when the battery drops under 15 % off USB; again only after it has charged past 20 %.
- **Claude Mode** (switch in HA, kept across restarts; also the asterisk on the control sheet): every face with a `claude_*` twin in `led_faces.h` (all the expression faces; the twins of the later ones were generated from the Clawd body with the features cut out) shows the twin, drawn as dots (no smooth pose); the rest are unchanged. Clawd's dots are squares with rounded corners (`toys::CLAWD_CORNER`, the corner radius as a share of the dot's; `MatrixGrid::set_corner`), here and in Buddy. He also moves with each face, a few px on top of its frames (`toys::CLAWD_MOTIONS`, see Buddy).
- **Command icons, on the device:** when a reply starts, the face shows an icon for the command it heard instead of `talking`, and keeps it 1.5 s after a short reply: `light_on` / `light_off`, `switch_on` / `switch_off`, `fan_on` / `fan_off`, `cover_up` / `cover_down`, `lock_closed` / `lock_open`, `scene`, `media_play` / `media_pause` / `media_next` / `media_prev`, `volume_up` / `volume_down`, `brightness`, `color`, `temperature`, `weather`, `clock`, `vacuum`, `list`, `ok` (never mind). HA never tells the device which intent matched, so `intent_faces.h` guesses from the speech-to-text words (Polish and English substrings; timers are left to the timer face). Logged as `intent: heard '…' -> face`. Check the guesses: `c++ -std=c++17 -I. test/intent_faces_test.cpp -o /tmp/intent_test && /tmp/intent_test`.
- **For HA** with `display_face` / `display_face_briefly`: `ok` (a checkmark, after a command), `cool`, plus the older faces and icons.

## Offline

Without Wi-Fi or Home Assistant the device keeps working as usual (face, toys, swipe controls, sleep), only voice does nothing. From 15 s after boot until HA connects, a red dot pulses at the top centre of the screen (the status spot; the top-left corner is kept free for a back control) (`draw_offline` in `amoled_grid.h`, drawn on top of every frame like the battery peek). The same badge for both: no Wi-Fi, or Wi-Fi but no HA.

## Demo

**Demo Mode** (switch in HA, or **Demo** on the control sheet's actions page; off after a restart) runs a loop for showing the thing off where there is no Wi-Fi or HA: the pet's faces, the scenes and icons, a yawn and a sleep, then the `claude_takeover` animation, the same faces as Clawd (Claude Mode is switched on for that part and put back as it was when the demo stops), and round again. While it is on, the gallery lists the faces instead of the toys and apps; the faces are only there in Demo Mode. The steps and their seconds are the `STEPS` table in the `demo_loop` script in `nabu-amoled.yaml`. A step only changes the face while the idle face is showing, so the control sheet, the toys and a voice reply are left alone and the loop picks up after. The screen stays awake and the offline badge is hidden while it runs.

## Timers

Voice timers ("set a timer for 5 minutes") work on the device. While one runs, the default face shows the shortest one counting down in orange (`m:ss`, `h:mm` from an hour) and the screen doesn't sleep. When it finishes, the bell face rings with the Voice PE timer sound (played as an announcement, so it frees the shared I2S bus) until a tap, a shake, a BOOT long press or 60 s.

## Mic mute

**Mute Microphone** (switch, kept across restarts) mutes the mic (`microphone.mute`: it sends silence), stops the wake word and keeps every path that restarts it (HA reconnect, end of a reply, the media player going idle) and tap-to-talk from listening. The default face shows a red mic with a slash, flashing bright/dim; with **LED Follows Face**, the LED pulses dim red, also while the screen sleeps. Unmuting shows a green mic for 2 s. Mute it from HA, with a PWR short press, or with **Mute When Flat** (switch, on): lying face down (screen on the table) for 1 s mutes it; lying on its back doesn't. Standing it up or turning it over unmutes it again (only if lying face down muted it, not a mute by hand). `FACE_DOWN_SIGN` in the IMU lambda flips which side counts as down. A tap while muted shows the muted face instead of listening.

## Toys

Swipe up from the bottom edge of the face (a dark handle line, 6 dots long like the mouth, sits on the bottom row of the idle face as a hint; or double-press BOOT) opens the toy gallery: rows of three animated dot icons (`toys::icon`; the toys, then the apps, see Apps), tap one to open it; the handle shows there too, on the top row: swipe down to close. The gallery scrolls (drag it; it stops where the finger lifts), and a scroll bar on the right shows where you are. Dragging the handle down (it lightens while held) closes the gallery from anywhere in the list. In Demo Mode it lists the faces instead of the toys and apps: every face of the current mode in `led_faces.h` (Claude Mode: the `claude_*` twins instead of the faces they replace; scenes and icons in both) as a thumbnail eight dots wide, two to a row, animating at Face Frame Speed. Tap a thumbnail and the gallery closes on that face, its name at the bottom for a moment (as HA's `display_face` would, so it works offline). Layout knobs: `toys::FACE_W` / `FACE_X` / `FACE_ROW0` / `FACE_PITCH`. While a toy is open the back handle sits on the top row, where the gallery has its handle: the same 6 dots as a dot in front, a gap and a line. Swipe it from right to left (starting in the top 50 px, `ui::OPEN_EDGE`) to go back to the face; once, as the toy opens, a glint runs along the line from right to left and the dot flashes as it arrives. It rests dim (`BACK_ALPHA`) and fades out after 5 s left alone like the face's hints (`HINT_SHOW_MS`; a touch brings it back, and the swipe works while it is hidden) (`draw_back_handle`, knobs `BACK_SWEEP_MS` / `BACK_FLASH_MS`). The toy's name shows at the bottom of the screen for a moment after opening. Back handle swipe, long press, BOOT double press again or 60 s without a touch or knock goes back to the face; voice takes over as before. All in `toys::` in `amoled_grid.h`, drawn on the face's dots continued over the whole screen. HA's status sensor shows the toy's name (`gallery`, `water`, `sand`…).

- **Water:** filled like a container, following real gravity. Tip it and it runs to the low side and sloshes, lay it on its back and it spreads over the whole screen, knock it to splash; a finger pushes it away.
- **Sand:** 120 grains fall a dot at a time along gravity and slide off each other diagonally, so they pile up at 45° instead of levelling. Knocks toss grains, a finger pushes them aside. Lying flat, it stays put.
- **Marble:** tilt to roll the ball through a maze into the green hole; the walls flash green and the next maze starts (3, in `marble::LEVELS`: `#` wall, `S` start, `O` hole).
- **Dice:** tap to roll.
- **Life:** Conway's Game of Life, wrapping at the edges. Drag to bring cells to life (a tap adds a small plus); it reseeds itself when it dies out or stops changing.
- **Flashlight:** a cone of warm light flows down the screen to the LED at the bottom edge, and the LED itself goes white (whatever LED Follows Face says) until the toy closes. Drag up on the beam to brighten both, down to dim them (`flashlight::DRAG_PX` per full range); swipe left/right to step through the colours (`flashlight::COLORS`: warm, white, red, orange, green, blue, purple). Level and colour are kept until a restart.
- **IMU** (hidden: not in the gallery or the edge swipes; `toys::active = toys::IMU` opens it): impact test for magnet snapping. The IMU now runs at ±16 g, 500 Hz into its FIFO, so short slams aren't missed. Three lanes show the X (left/right), Y (up/down), Z (front/back) swings over the last 4 s; above them the live pose, roll, pitch and slope; below the last slam: `SNAP LEFT/RIGHT` (a hit mostly along X with under 12° of turning, e.g. a side magnet onto a fridge door) or `HIT > <pose>` (upright, on back, face down, left/right side, roof L/R). Each slam is also logged (`imu` tag). On a roof slope it reads roll ±137.5° and slope 42.5°. Tuning knobs at the top of `imu_snap.h`; `imu_snap_test.cpp` checks the classifier (`clang++ -std=c++17 imu_snap_test.cpp -o /tmp/snap && /tmp/snap`).

Water follows the face's dots (18 px in portrait); the others always use the landscape 20×16 dots, so they don't reshuffle when the device turns. The toys' sims and the apps have a host test with stubbed ESPHome headers in `test/` (sand keeps its grains and settles, every maze is solvable and its hole is found by rolling along the wall, the ball never enters a wall, pip counts, a blinker blinks):

```bash
c++ -std=c++17 -Itest -I. test/toys_test.cpp -o /tmp/toys_test && /tmp/toys_test
```

## Apps

In the gallery under the toys (three tiles to a row, scroll down). They open and close like toys: a long press goes back to the face, and so do 60 s without a touch, except while a countdown, the stopwatch or the metronome runs, or the agent wants an answer. The ones made of digits turn with the face; the others sit on the landscape dots like the toys. All in `toys::` in `amoled_grid.h`; the host test covers them.

Apps talk to HA both ways, so the firmware knows no entity names:

- **To HA:** the event `esphome.nabu_mini_app` with `app` and `action` (below). Write an automation per action.
- **From HA:** the action `esphome.nabu_amoled_app_data` with `key` and `value` (both text). Text keeps only letters, digits and ` !%&()+,-./:?` (the font's glyphs); anything else, Polish letters too, shows as `?`.

| App | On the device | To HA (`app`: `action`) | From HA (`key`) |
|-----|---------------|-------------------------|-----------------|
| Pomodoro | 25 min (`pomodoro::LENGTH`); tap starts / pauses, a drag up / down while paused adds / takes minutes (1-99, `Countdown::MIN_PX` px each), a shake starts over at 25; rings the timer bell | `pomodoro`: `done` | |
| Timer | tilt right / left, or a drag up / down, adds / takes minutes while paused, tap starts / pauses, a shake goes back to 5 min; rings | `timer`: `done` | |
| Remote | six buttons | `remote`: `1`…`6` | |
| Media | bars while it plays, the title at the bottom; tap, swipe left / right | `media`: `toggle`, `next`, `prev` | `media` (title), `media_state` (`playing` or anything else) |
| Dial | drag up / down, the screen fills; reports when the finger lifts | `dial`: `0`…`100` | `dial` (0–100, where it starts) |
| Snake | tilt to steer | | |
| 8 ball | shake or tap for an answer | | |
| Level | lay it flat: the bubble and the degrees off level | | |
| Sound | the mic level over time (one reading per 2 s, from the Mic Level sensor) | | |
| Paint | draw with a finger; bottom row = colours, the grey one rubs out; a shake clears. Not saved | | |
| Buddy | Clawd shows a coding agent's state, moving with it on top of the face's frames (types on a white laptop while thinking, circles when dizzy, hops when happy, shakes on an error…: px offsets per face in `toys::CLAWD_MOTIONS`); while it asks, tap = yes, shake = no. `approve` opens the app by itself | `buddy`: `approve`, `deny` | `claude` (`idle`, `busy`, `approve`, `done`, `error`, or any `claude_*` face's name without the prefix: `dizzy`, `sleeping`…; unknown ones show the default) |
| Stopwatch | tap starts / stops, a shake goes back to zero; a light runs along the bar once a second, the tenths are in the caption | | |
| Metronome | an arm swings, at an end on every beat, when the screen flashes (white on the first of four); tap starts / stops, a drag up / down sets the tempo (40-208, `metronome::PX_PER_BPM`). Silent: the speaker only plays files | | |
| Fire | flames rise against gravity, so they lean as it tilts; a knock or a shake flares them up, a finger lights the dots under it (`fire::COOL`: lower = taller flames) | | |
| Bricks | tilt (or a finger) moves the paddle, the ball breaks the bricks; three balls (the dots top left) | | |
| Repeat | four pads light up in a sequence, tap them back in order and it grows by one; a wrong pad shows the score and starts over. Silent | | |
| Blocks | hold it upright (portrait): pieces of four dots fall down a well 10 wide, a full row goes. Tilt or swipe moves the piece, tap turns it, a shake drops it. The game is kept while the app is closed | | |

**Buddy and Claude Code** (set up 2026-11-10). Claude Code hooks in `~/.claude/settings.json` (`UserPromptSubmit` and `PostToolUse` → `busy`, `PermissionRequest` → `approve`, `Stop` → `done`) each POST `{"state": "…", "session": "<session id>"}` (`jq` takes the id from the hook's input; `SessionEnd` → `done` too) with `curl` to an HA webhook; the automation **Nabu Mini: Claude state** picks the face from the workload and sends it as `app_data` `claude`. Busy: thinking, `cool` while two or more sessions are busy, `dizzy` once the work has run 5 min (`long_secs` in the automation). Approve: surprised, `confused` after 30 s unanswered, `sad` after 90 s. Done with no session left busy: happy, or `joy` after a long run; then idle after 10 s, `yawn` after 5 min and `sleeping` a minute later. The busy sessions are kept in `input_text.nabu_claude_sessions`, and `input_boolean.nabu_claude_busy` is on while there are any (its last change is when the work began). A session that dies without its hooks stays in the list until 30 min pass without any hook. The rules live in the automation, so changing them needs no reflash. The webhook is local-only, so it works on the home network; elsewhere the hooks time out after 3 s in the background. Every Claude Code session on the Mac feeds the same state. A tap or shake on the device only fires `buddy: approve` / `deny` in HA: nothing carries the answer back to Claude Code yet.

A countdown only counts and rings while its app is open (it catches up if voice interrupted it). An example, the title of what is playing:

```yaml
- alias: "Nabu Mini: media"
  triggers:
    - trigger: state
      entity_id: media_player.living_room
  actions:
    - action: esphome.nabu_amoled_app_data
      data: {key: media, value: "{{ state_attr('media_player.living_room', 'media_title') }}"}
    - action: esphome.nabu_amoled_app_data
      data: {key: media_state, value: "{{ states('media_player.living_room') }}"}
```

## Battery

- **Frames only when they change, and only the part that did:** the display lambda draws into a `Recorder` (`amoled_grid.h`) that keeps the frame as a list of drawing calls. When the list differs from the last frame's, it draws straight into the driver's frame buffer (no per-pixel calls), only the screen columns the changed calls touch and only the rows they span, and sends each run of those columns as its own window. An unchanged face costs nothing; a blink redraws and sends the eyes, not the screen. Measured on the idle dot face (2026-11-10, ~30 frames per 10 s): drawing and sending a frame takes ~8.5 ms; before, drawing alone took ~13.5 ms (most of it clearing the 330 kB buffer in PSRAM) and the whole frame went over QSPI on top. It logs `frames sent: N in 10 s (draw + send U us each), slowest frame M ms` every 10 s; the slowest frame now includes the sending. `test/recorder_test.cpp` checks an updated frame against one drawn from scratch: `c++ -std=c++17 -Itest -I. test/recorder_test.cpp -o /tmp/recorder_test && /tmp/recorder_test`.
- **Dim when idle:** after half of Sleep After on the idle face (60 s when it never sleeps) it goes down to **Dim Brightness**.
- **Panel sleep:** once the sleep fade reaches 0 the panel is put to sleep (display off, sleep in) and nothing is drawn; waking sends sleep out, waits 130 ms, display on and the brightness again.
- **Clock When Asleep** (switch, off): instead of the black, sleeping panel, a dim clock (HA time) at Dim Brightness, drifting over the whole screen and bouncing off the edges against burn-in. Costs the panel staying on. `esphome.nabu_amoled_display_sleep` puts it to sleep right away.
- **CPU Power Saving** (switch, on): ESP-IDF frequency scaling between 240 and 160 MHz (`CONFIG_PM_ENABLE`). Not lower, because the wake word runs all the time; turn it off if the wake word gets less reliable.
- **Wi-Fi:** already in light power save (ESPHome's ESP32 default).

## Board notes

- **Display:** CO5300, 368×448 with `offset_width: 16`, rotated 270°. The reset line sits on the TCA9554 expander (0x20, pins 0–2) and is toggled in `on_boot`. QSPI runs at 40 MHz, 25 fps. Redraw windows must be full native rows: mipi_spi garbles narrower ones. They must also start on an even row and be an even number of rows long, or the panel leaves artifacts where frames switch (the `dirty` callback in the display lambda rounds them out).
- **Touch:** CST816 at 0x15 (it reports as CST820). Polled every 50 ms: with its interrupt pin (GPIO13) no touch arrived. Its axes are portrait and don't follow the display rotation, so `transform` (swap_xy, mirror_x) and `calibration` map them onto the 448×368 display. Tap = talk / stop (stops a ringing timer; while muted, shows the muted face). **Hold** on the idle face: the LED ramps up blue over 700 ms (`HOLD_MS`) while the dot face shrinks by up to 15 % (pressed down), then it pops back to size and into listening; while it listens or thinks, a hold ramps the LED down red and then cancels. Lifting early just restores the LED. A touch starting in the top or bottom 50 px is a drawer / gallery swipe, never a hold. A long press otherwise (muted, timer ringing) = blush face; volume is on the control sheet (swipe up/down on the face do nothing locally). Swipe down from the top edge (a short dark line top-right on the idle face hints at it; it and the bottom handle fade out after 5 s left alone, `HINT_SHOW_MS`, and come back on a touch or a move; one lightens while a finger is down in its edge band) opens the control drawer, drawn in dots: a blue volume wave (a dot high, one half-wave per dot cell over 16 cells) and a yellow brightness bar of dots, both lit to the level on a dim track, and a solid green/yellow/red battery bar (it pulses past the fill while charging). The bars sit three rows apart (`ui::VOL_ROW` …), each one's touch band its row and one either side. Drag on the volume or brightness bar to set it (its percentage prints under the sheet while you drag and 1.5 s after; a tap on the battery bar prints the charge), swipe up or tap below the drawer to close (it also closes after 8 s untouched). Under a separator: a little orange Clawd (tap: **Claude Mode** on / off, dim while off) and three grey dots, the only way to the actions page: **Restart** and **Power off** (long press on the label; the PWR button turns it back on), **Offline** (tap: the pet acts as if HA were away, badge on and talking does nothing, while Wi-Fi and HA stay connected; the dot at the end is lit while on, and a reboot clears it). Swipe up goes back to the bars.  Under them, **Demo** (tap; the dot lit while on): the show for places without Wi-Fi or HA, see Demo. Restart, Power Off, Offline Mode and Demo Mode are in HA too. It turns with the face (face_rotation from the IMU): top means the top as the face is shown. HA can open it with `esphome.nabu_amoled_display_controls`. Swipe up from the bottom edge (or double-press BOOT) opens the **toys** gallery (see Toys). Every gesture fires `esphome.nabu_mini_touch` in HA with `gesture: tap | hold | long_press | swipe_up | swipe_down | swipe_left | swipe_right` and `toy` (the open toy's name, empty on the face). While asleep, any touch only wakes the screen.
- **Motion (QMI8658, read every 50 ms):** the face turns to match how the device is held. Tilting it makes the face look that way by a dot. Moving it resets the sleep timer and wakes the screen. Shaking it gets out of whatever is going on: a voice request, a reply or a ringing timer is cancelled; the control sheet, the toy gallery, any other display mode or any face (one from the gallery, say) goes back to the default face; on the default face it shows dizzy. Inside a toy the shake belongs to the toy (dice roll, sand toss, life reseed). Picking it up while asleep and shaking it both fire `esphome.nabu_mini_motion` in HA, with `motion: picked_up | shake`. Thresholds and axis signs are commented as tuning knobs in the `interval:` lambda.
- **External LED:** one WS2812B on GPIO17, the `LEDs` light in HA. Power it from battery + (VBAT), not VBUS: VBUS is only live on USB. Effects: Pulse, Fast Pulse, Slow Pulse, Strobe, Flicker, Rainbow. With **LED Follows Face** on, it lights up only for attention-grabbing and fun faces: the ones in a table in `display_status` `on_value`, each with its effect (listening pulse, thinking fast pulse, talking flicker, sad slow pulse, wake word / fun faces / command icons steady…). Colour is the face's most common dot colour from `led_faces.h`. The default face, neutral, sleeping, any face not in the table and non-face modes turn it off; add a face to the table to make it light up. RGBW parts (SK6812) need `chipset: SK6812` + `is_rgbw: true`, or every LED after the first shows wrong colours.
- **Buttons:** every press fires `esphome.nabu_mini_button` in HA (`button: boot | power`, `press: short | double | long`). On the device: PWR short press mutes / unmutes the mic, BOOT long press stops a reply or a ringing timer, BOOT double press opens / closes the toys.
- **I2C (400 kHz):** 0x15 touch, 0x18 ES8311, 0x20 TCA9554, 0x34 AXP2101 PMU, 0x51 PCF85063 RTC, 0x6B QMI8658 IMU.
- **Audio:** one ES8311 handles both the speaker and the mic, at 16 kHz. Leave `use_microphone` unset: in ESPHome it switches the codec to a PDM mic, but this board's mic is analog.
- **Shared I2S bus:** the mic and speaker can't run at the same time. Wake word pauses while an announcement plays (`on_announcement` / `on_idle`), otherwise the speaker can't start. ESPHome frees the voice assistant's mic only on a VAD-end event, which HA Cloud STT never sends, so the firmware owns that mic source (`va_mic`, made in `on_boot`) and stops it in `on_stt_end`. Without it the reply never plays: "Parent bus is busy" and the face stays on talking.
- **Brightness:** set on the panel itself (register 0x51), not by scaling colours, so the boot fade and the Brightness slider work without losing hue. **Dim Brightness** is where it dims to when idle and the sleep clock's brightness (and still read by the voice-pe-casita-face dim blueprints).
- **Sleep:** after **Sleep After** minutes (0 = never) on the idle face, it dims at half that, yawns 8 s before, then fades to black and the panel sleeps (see Battery). A running timer keeps it awake. The wake word, a tap (which then only wakes) or any display service brings it back.
- **Smooth Face hang (fixed 2026-11-04):** the smooth renderer's row loops are clamped to the screen. Before, turning it on hung the main loop for minutes (the API dropped, nothing logged); the same code ran fine on a Mac. Likely a value out of range turning a loop bound huge; the exact value never showed up. A smooth frame over 30 ms logs a warning.

## My Home Assistant setup

- **Controls:** a "Nabu Mini" section on the **Nabu** dashboard (`/dashboard-nabu`): faces, icons and animations, text, Face Style (smooth and dot settings), Sleep (Sleep After, Clock When Asleep, Dim Brightness, Sleep Now, Open Drawer), the LED, Voice & Sound (speaker volume, assistant, wake word, amp, mic level) and Microphone & Power.
- **Voice pipeline:** Gemini (shared with my Voice PE, its preferred pipeline), with Home Assistant Cloud speech-to-text (`pl-PL`; was the local `faster_whisper` until 2026-11-04) and "prefer handling commands locally" on. **Finished speaking detection** is `default` (it was `relaxed`; `aggressive` answers sooner but may cut you off). Measured on 2026-11-04 (HA's pipeline debug): speech-to-text took 12–15 s for ~2 s of speech and Gemini 20–28 s (about 10 s per model turn); end-of-speech detection and TTS are under a second, so the speed is in those two engines, not the device. Speech-to-text was then moved to HA Cloud; Gemini's time is unchanged.

---

## Contributing

Pull requests welcome: new faces, toys, apps, other boards.

Please open an issue before starting large changes.

---

## License

MIT — see [LICENSE](LICENSE).

---

## Acknowledgements

Built on top of the official [Home Assistant Voice PE ESPHome firmware](https://github.com/esphome/home-assistant-voice-pe) by Nabu Casa. Board pins from Waveshare's xiaozhi-esp32 board definition.
