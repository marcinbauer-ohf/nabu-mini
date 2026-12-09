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
| Apps | Pomodoro, timer, metronome, games and more, talking to Home Assistant both ways |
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
| 3× SK6812 RGBW LEDs *(optional)* | Chained on GPIO39, same power; the `Extra LEDs` light |
| 3D printer or a way to print the parts | For the casita-shaped case; see [3D printed parts](#3d-printed-parts) |

### Software

| Item | Notes |
|---|---|
| [Home Assistant](https://www.home-assistant.io/) | Required for voice; the device connects via the ESPHome API |
| [ESPHome](https://esphome.io/) 2026.12.0 or newer | For compiling and flashing the firmware |

---

## 3D printed parts

Both parts are in the `print/` folder.

| Preview | File | Description | Supports | Notes |
| --- | --- | --- | --- | --- |
| ![top](images/parts/top.png) | `top.3mf` | Casita-shaped shell around the board and screen, with the USB-C opening and two button flaps | — | |
| ![bottom](images/parts/bottom.png) | `bottom.3mf` | Back plate | — | |

The previews are rendered from the 3MF files: `/Applications/Blender.app/Contents/MacOS/Blender -b -P print/render_previews.py`.

---

## Files

| File | What it is |
|------|------------|
| `nabu-amoled.yaml` | The base ESPHome config, with no credentials: board hardware, wake word, voice assistant, and the face lambda and API services copied from `voice-pe-casita-face/home-assistant-voice.yaml` (except: face frames draw with `it.draw_dot`) |
| `nabu-amoled.web.yaml` | What the web installer's firmware adds on top of `nabu-amoled.yaml`: Wi-Fi setup over USB or Bluetooth. GitHub Actions builds it with [ewt-gen](https://github.com/esphome/ewt-gen), which adds adoption in the ESPHome dashboard and OTA updates from the website |
| `amoled_grid.h` | `MatrixGrid`: a 20×10 dot grid on the same 22 px pitch as voice-pe-casita-face (18 px dots, 4 px gaps), just more of them. Faces draw on all 20×10; the rest of the Voice PE code (text, sprites, progress) still draws 16×8, in the middle |
| `intent_faces.h` | `intent_face_for(text)`: the command icon to show for the words heard (see Faces, Command icons); `test/intent_faces_test.cpp` checks it |
| `led_faces.h` | Face bitmaps on the 20×10 grid. Started as `voice-pe-casita-face`'s 16×8 faces moved to x+2, y+1, so there is a border to draw into; don't copy that file over this one |
| `sprite-editor.html` | Face editor for the 20×10 grid, forked from `voice-pe-casita-face`. Open it in a browser; **Copy led_faces.h Code** gives the arrays to paste, **Import led_faces.h** loads the existing faces |
| `print/` | The case as 3MF files, and `render_previews.py`, which renders their previews into `images/parts/` |
| `secrets.yaml` | `wifi_ssid`, `wifi_password`, `api_encryption_key` (git-ignored) |

## Flash the firmware

### From the browser

Open [the build guide](https://marcinbauer-ohf.github.io/nabu-mini/#flash), plug the board in over USB and click the install button (Chrome or Edge). Enter your Wi-Fi details when it asks; the device then shows up in Home Assistant as a discovered ESPHome device. Later releases arrive as an update in Home Assistant.

The firmware is built by GitHub Actions with [ewt-gen](https://github.com/esphome/ewt-gen): every merge to `main` that touches the config builds it and puts it on the website, under `firmware/` (`.github/workflows/firmware.yml`).

### From source

Clone this repository:

```bash
git clone https://github.com/marcinbauer-ohf/nabu-mini.git
cd nabu-mini
```

`nabu-amoled.yaml` is the base config and holds no Wi-Fi details or keys. Build `nabu-amoled.web.yaml`, which uses it as a package and adds Wi-Fi setup over USB or Bluetooth (improv). You can also adopt the device in the ESPHome dashboard, which creates the API key for you.

Plug the board in over USB for the first flash and pass the serial port as `--device`:

```bash
esphome run nabu-amoled.web.yaml --device /dev/cu.usbmodem…
```

After that it updates over Wi-Fi:

```bash
esphome run nabu-amoled.web.yaml --device nabu-amoled.local
```

Logs (and crash backtraces) also come out on the USB cable: `esphome logs nabu-amoled.web.yaml --device /dev/cu.usbmodem…`. HA shows why it last restarted in **Last Restart Reason**.

**A file of your own.** To build your Wi-Fi networks and a fixed API key into the firmware instead (the Fake HA app needs the key, and the phone's hotspot as a second network), keep a file next to the base config, for example `nabu-amoled.local.yaml`, and use it in the commands above:

```yaml
packages:
  core: !include nabu-amoled.yaml

api:
  encryption:
    key: !secret api_encryption_key

wifi:
  networks:
    - ssid: !secret wifi_ssid
      password: !secret wifi_password
    # The phone's hotspot, away from home; the Fake HA app on the phone stands in for HA (fake-ha/).
    - ssid: !secret hotspot_ssid
      password: !secret hotspot_password
```

The values go in `secrets.yaml` (git-ignored); `openssl rand -base64 32` makes a key.

## Faces

- **Face Frame Speed** (number, 100–1000 ms, 300) is how long each frame of a two-frame dot face shows; **Face Crossfade** (switch, off) blends from one frame to the next over that time instead of cutting.
- **Smooth Face** (switch in HA, off by default): the face drawn as shapes instead of dots: eyes and mouth ease from one face to the next, blink by themselves and follow the tilt. Poses live in `smooth::POSES` in `amoled_grid.h`. **Face Size** (60–150 %) and **Face Morph Speed** (2–30; 10 morphs in ~0.3 s) are number entities in HA. Faces without a pose (icons, kitt, dvd, claude_*) are still drawn as dots.
- **Set by the device:** `listening` (equalizer bars beside the eyes while you speak), `confused` (it heard nothing it could understand, `stt-no-text-recognized`), `dizzy` (shaken), `blush` (long press), `yawn` (the last 8 s before it sleeps), `muted` / `unmuted` (see Mic mute), `timer_done` (see Timers).
- **Charging Faces** (switch, on): `charging` for 4 s when USB power is plugged in (the battery as it is: filled to its level in the level's colour, red to 20 %, yellow to 50 %, green above, the charge running on from there; the LED pulses in the same colour; `charging_dots` in `amoled_grid.h`), `unplugged` for 3 s when it's pulled (the AXP2101's VBUS bit, read every 100 ms).
- **Low Battery Face** (switch, on): `low_battery` for 5 s once when the battery drops under 15 % off USB; again only after it has charged past 20 %.
- **Claude Mode** (switch in HA, kept across restarts; also the asterisk on the control sheet): every face with a `claude_*` twin in `led_faces.h` (all the expression faces; the twins of the later ones were generated from the Clawd body with the features cut out) shows the twin, drawn as dots (no smooth pose); the rest are unchanged. Clawd's dots are squares with rounded corners (`toys::CLAWD_CORNER`, the corner radius as a share of the dot's; `MatrixGrid::set_corner`), here and in Buddy. He also moves with each face, a few px on top of its frames (`toys::CLAWD_MOTIONS`, see Buddy).
- **Command icons, on the device:** when a reply starts, the face shows an icon for the command it heard instead of `talking`, and keeps it 1.5 s after a short reply: `light_on` / `light_off`, `switch_on` / `switch_off`, `fan_on` / `fan_off`, `cover_up` / `cover_down`, `lock_closed` / `lock_open`, `scene`, `media_play` / `media_pause` / `media_next` / `media_prev`, `volume_up` / `volume_down`, `brightness`, `color`, `temperature`, `weather`, `clock`, `vacuum`, `list`, `ok` (never mind). HA never tells the device which intent matched, so `intent_faces.h` guesses from the speech-to-text words (Polish and English substrings; timers are left to the timer face). Logged as `intent: heard '…' -> face`. Check the guesses: `c++ -std=c++17 -I. test/intent_faces_test.cpp -o /tmp/intent_test && /tmp/intent_test`.
- **For HA** with `display_face` / `display_face_briefly`: `ok` (a checkmark, after a command), `cool`, plus the older faces and icons.

## Offline

Without Wi-Fi or Home Assistant the device keeps working as usual (face, toys, swipe controls, sleep), only voice does nothing. From 15 s after boot until HA connects, a red dot pulses in the top-left of the screen (the status spot, clear of the handles and the sheet; a blue one there instead while the Mini Home Assistant app has the voice) (`draw_offline` in `amoled_grid.h`, drawn on top of every frame like the battery peek). The same badge for both: no Wi-Fi, or Wi-Fi but no HA.

While the Fake HA app (`fake-ha/`) has the voice, a steady blue dot sits in the same spot (`draw_app_voice`). Only one client can have the voice. **Prefer Phone** (switch, kept across restarts; in HA and in the app's Modes) picks which one: on, the app gets it whenever it is connected, even with HA connected too; off, HA gets it whenever it is there and the app only without it. The device hands it over within a second of a client coming or going, never in the middle of a request (log tag `voice`). It goes by the client's hello name (`Fake HA`, `Home Assistant …`), so `esphome logs` never gets it. While the app has the voice, HA's own voice features are turned away: announcements, its voice timers and its wake word settings.

## Demo

**Demo Mode** (switch in HA, or **Demo** on the control sheet's actions page; off after a restart) runs a loop for showing the thing off where there is no Wi-Fi or HA: the pet's faces, the scenes and icons, a yawn and a sleep, then the `claude_takeover` animation, the same faces as Clawd (Claude Mode is switched on for that part and put back as it was when the demo stops), and round again. While it is on, the gallery lists the faces instead of the toys and apps; the faces are only there in Demo Mode. The steps and their seconds are the `STEPS` table in the `demo_loop` script in `nabu-amoled.yaml`. A step only changes the face while the idle face is showing, so the control sheet, the toys and a voice reply are left alone and the loop picks up after. The screen stays awake and the offline badge is hidden while it runs.

## Timers

Voice timers ("set a timer for 5 minutes") work on the device. While one runs, the default face shows the shortest one counting down in orange (`m:ss`, `h:mm` from an hour) and the screen doesn't sleep. When it finishes, the bell face rings with the Voice PE timer sound (played as an announcement, so it frees the shared I2S bus) until a tap, a shake, a BOOT long press or 60 s.

## Mic mute

**Mute Microphone** (switch, kept across restarts) mutes the mic (`microphone.mute`: it sends silence), stops the wake word and keeps every path that restarts it (HA reconnect, end of a reply, the media player going idle) and tap-to-talk from listening. The default face shows a red mic with a slash, flashing bright/dim; with **LED Follows Face**, the LED pulses dim red, also while the screen sleeps. Unmuting shows a green mic for 2 s. Mute it from HA, with a PWR short press, or with **Mute When Flat** (switch, on): lying face down (screen on the table) for 1 s mutes it; lying on its back doesn't. Standing it up or turning it over unmutes it again (only if lying face down muted it, not a mute by hand). `FACE_DOWN_SIGN` in the IMU lambda flips which side counts as down. A tap while muted shows the muted face instead of listening.

## Toys

Swipe up from the bottom edge of the face (a dark handle line, 6 dots long like the mouth, sits on the bottom row of the idle face as a hint; or double-press BOOT) opens the toy gallery: rows of three animated dot icons (`toys::icon`; the toys, then the apps, see Apps), tap one to open it; the handle shows there too, on the top row: drag it down to close (a pull down elsewhere at the top of the list must cover a third of the screen, so a short one doesn't close it by mistake). Once a toy has been opened, the list starts with the last three (newest first) in a dark rounded container: tap one to open it, swipe the container left or right to clear it (it follows the finger and fades; not kept over a restart; `toys::recent`, `REC_BOX`). While the list moves and 0.7 s after (`NAMES_SHOW_MS`), each tile's name shows under its icon, fading in and out (`NAMES_IN_MS` / `NAMES_OUT_MS`). The list has a little inertia: it coasts on when the finger lifts and slows to a stop (`COAST_TAU`, `COAST_MAX`); a finger stops it. The gallery scrolls (drag it; it stops where the finger lifts), and a scroll bar on the right shows where you are. Dragging the handle down (it lightens while held) closes the gallery from anywhere in the list. In Demo Mode it lists the faces instead of the toys and apps: every face of the current mode in `led_faces.h` (Claude Mode: the `claude_*` twins instead of the faces they replace; scenes and icons in both) as a thumbnail eight dots wide, two to a row, animating at Face Frame Speed. Tap a thumbnail and the gallery closes on that face, its name at the bottom for a moment (as HA's `display_face` would, so it works offline). Layout knobs: `toys::FACE_W` / `FACE_X` / `FACE_ROW0` / `FACE_PITCH`. While a toy is open the back handle sits on the top row, where the gallery has its handle: the same 6 dots as a dot in front, a gap and a line. Swipe it from right to left (starting in the top 50 px, `ui::OPEN_EDGE`) to go back to the face; once, as the toy opens, a glint runs along the line from right to left and the dot flashes as it arrives. It rests dim (`BACK_ALPHA`) and fades out after 5 s left alone like the face's hints (`HINT_SHOW_MS`; a touch brings it back, and the swipe works while it is hidden) (`draw_back_handle`, knobs `BACK_SWEEP_MS` / `BACK_FLASH_MS`). The toy's name shows at the bottom of the screen for a moment after opening. Back handle swipe, long press, BOOT double press again or 60 s without a touch or knock goes back to the face; voice takes over as before. All in `toys::` in `amoled_grid.h`, drawn on the face's dots continued over the whole screen. HA's status sensor shows the toy's name (`gallery`, `water`, `sand`…).

- **Water:** filled like a container, following real gravity. Tip it and it runs to the low side and sloshes, lay it on its back and it spreads over the whole screen, knock it to splash; a finger pushes it away.
- **Sand:** 120 grains fall a dot at a time along gravity and slide off each other diagonally, so they pile up at 45° instead of levelling. Knocks toss grains, a finger pushes them aside. Lying flat, it stays put.
- **Marble:** tilt to roll the ball through a maze into the green hole; the walls flash green and the next maze starts (3, in `marble::LEVELS`: `#` wall, `S` start, `O` hole).
- **Dice:** tap to roll.
- **Life:** Conway's Game of Life, wrapping at the edges. Drag to bring cells to life (a tap adds a small plus); it reseeds itself when it dies out or stops changing.
- **Flashlight:** a cone of warm light flows down the screen to the LED at the bottom edge, and the LED itself goes white (whatever LED Follows Face says) until the toy closes. Drag up on the beam to brighten both, down to dim them (`flashlight::DRAG_PX` per full range); keep dragging past full for **overdrive**: the Extra LEDs on the top edge join in, up to full at `flashlight::OVERDRIVE`, and three more flickering beams pour down the screen from under them; swipe left/right to step through the colours (`flashlight::COLORS`: warm, white, red, orange, green, blue, purple). Level and colour are kept until a restart.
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
| Dial | hidden: not in the gallery or the edge swipes (`toys::active = toys::DIAL` opens it). Drag up / down, the screen fills; reports when the finger lifts | `dial`: `0`…`100` | `dial` (0–100, where it starts) |
| Snake | tilt to steer | | |
| 8 ball | shake or tap for an answer | | |
| Level | lay it flat: the bubble and the degrees off level. Stand it on an edge to measure an angle: a horizon that stays level as it tilts, the lower part filled, the degrees off the nearest side; green within 1° (`level::EDGE_IN` / `EDGE_OUT`: when it switches) | | |
| Sound | the mic level over time (one reading per 2 s, from the Mic Level sensor) | | |
| Buddy | Clawd shows a coding agent's state, moving with it on top of the face's frames (types on a white laptop while thinking, circles when dizzy, hops when happy, shakes on an error…: px offsets per face in `toys::CLAWD_MOTIONS`); while it asks, tap = yes, shake = no. `approve` opens the app by itself. A swipe down from the top edge opens the control sheet as on the face, and closing it comes back to Buddy. With **LED Follows Face** the LED is Clawd's orange: steady, pulsing while `busy`, fast while it asks; red on `error` | `buddy`: `approve`, `deny` | `claude` (`idle`, `busy`, `approve`, `done`, `error`, or any `claude_*` face's name without the prefix: `dizzy`, `sleeping`…; unknown ones show the default) |
| Stopwatch | tap starts / stops, a shake goes back to zero; a light runs along the bar once a second, the tenths are in the caption | | |
| Metronome | an arm swings, at an end on every beat, when the screen flashes (white on the first of four); tap starts / stops, a drag up / down sets the tempo (40-208, `metronome::PX_PER_BPM`). It ticks on every beat, higher on the first of four (`metronome::TICK_HZ` / `ACCENT_HZ` / `TICK_MS`); the wake word is off while it runs (see below) | | |
| Fire | flames rise against gravity, so they lean as it tilts; a knock or a shake flares them up, a finger lights the dots under it (`fire::COOL`: lower = taller flames) | | |
| Bricks | tilt (or a finger) moves the paddle, the ball breaks the bricks; three balls (the dots top left) | | |
| Repeat | four pads light up in a sequence, tap them back in order and it grows by one; a wrong pad shows the score and starts over. Each pad has its note (`repeat::NOTES`), a wrong one buzzes; the wake word is off while it is open | | |
| Blocks | hold it upright (portrait): pieces of four dots fall down a well 10 wide, a full row goes. Tilt or swipe moves the piece, tap turns it, a shake drops it. The game is kept while the app is closed | | |

**Buddy and Claude Code** (set up 2026-11-10). Claude Code hooks in `~/.claude/settings.json` (`UserPromptSubmit` and `PostToolUse` → `busy`, `PermissionRequest` → `approve`, `Stop` → `done`) each POST `{"state": "…", "session": "<session id>"}` (`jq` takes the id from the hook's input; `SessionEnd` → `done` too) with `curl` to an HA webhook; the automation **Nabu Mini: Claude state** picks the face from the workload and sends it as `app_data` `claude`. Busy: thinking, `cool` while two or more sessions are busy, `dizzy` once the work has run 5 min (`long_secs` in the automation). Approve: surprised, `confused` after 30 s unanswered, `sad` after 90 s. Done with no session left busy: happy, or `joy` after a long run; then idle after 10 s, `yawn` after 5 min and `sleeping` a minute later. The busy sessions are kept in `input_text.nabu_claude_sessions`, and `input_boolean.nabu_claude_busy` is on while there are any (its last change is when the work began). A session that dies without its hooks stays in the list until 30 min pass without any hook. The rules live in the automation, so changing them needs no reflash. The hooks post to HA's Nabu Casa URL (the webhook has local-only off), so they work away from home too. The automation sends each face through `script.nabu_mini_action`: while HA can't reach the device (away, on the phone's hotspot) that fires `nabu_mini_remote` and the Fake HA app runs `app_data` on the device, so the app has to be open and connected (it has no background mode). Every Claude Code session on the Mac feeds the same state. A tap or shake on the device only fires `buddy: approve` / `deny` in HA: nothing carries the answer back to Claude Code yet.

A countdown only counts and rings while its app is open (it catches up if voice interrupted it).

**App sounds.** An app asks for a tone with `toys::beep(hz, ms)`; the `Toy sounds` interval in the yaml makes it (a sine fading out, `AMP` its loudness before the volume) and writes it straight to the speaker, as the announcement pipeline only plays files and is too slow for a tick. Mic and speaker share one I2S bus, so while an app with sounds is open (`toys::sounds()`: the metronome while it runs, Repeat) the wake word is stopped and the speaker keeps the bus; leaving the app gives it back. A sound starts within a frame or two (up to ~60 ms) of its beat.

## Battery

- **Frames only when they change, and only the part that did:** the display lambda draws into a `Recorder` (`amoled_grid.h`) that keeps the frame as a list of drawing calls. When the list differs from the last frame's, it draws straight into the driver's frame buffer (no per-pixel calls), only the screen columns the changed calls touch and only the rows they span, and sends each run of those columns as its own window. An unchanged face costs nothing; a blink redraws and sends the eyes, not the screen. Measured on the idle dot face (2026-11-10, ~30 frames per 10 s): drawing and sending a frame takes ~8.5 ms; before, drawing alone took ~13.5 ms (most of it clearing the 330 kB buffer in PSRAM) and the whole frame went over QSPI on top. It logs `frames sent: N in 10 s (draw + send U us each), slowest frame M ms` every 10 s; the slowest frame now includes the sending. `test/recorder_test.cpp` checks an updated frame against one drawn from scratch: `c++ -std=c++17 -Itest -I. test/recorder_test.cpp -o /tmp/recorder_test && /tmp/recorder_test`.
- **Dim when idle:** after half of Sleep After on the idle face (60 s when it never sleeps) it goes down to **Dim Brightness**.
- **Panel sleep:** once the sleep fade reaches 0 the panel is put to sleep (display off, sleep in) and nothing is drawn; waking sends sleep out, waits 130 ms, display on and the brightness again.
- **Clock When Asleep** (switch, off): instead of the black, sleeping panel, a dim clock (HA time) at Dim Brightness, drifting over the whole screen and bouncing off the edges against burn-in. Costs the panel staying on. `esphome.nabu_amoled_display_sleep` puts it to sleep right away.
- **CPU Power Saving** (switch, on): ESP-IDF frequency scaling between 240 and 160 MHz (`CONFIG_PM_ENABLE`). Not lower, because the wake word runs all the time; turn it off if the wake word gets less reliable.
- **Wake word on battery only while awake:** on USB it always listens; on battery only while the screen is awake (a face showing). Once it falls asleep the wake word stops (also when HA reconnecting or a reply ending would restart it), and picking it up, a tap or a button wakes the screen and brings it back. Mute Microphone is left as it is. The log says `wake word asleep (on battery)` / `wake word allowed`.
- **Light sleep** (with CPU Power Saving): while the wake word is off (asleep on battery, or muted), the panel asleep, nothing playing or listening and off USB, it scales 240 to 80 MHz and light-sleeps between its 40 to 100 ms polls. Experimental: needs `CONFIG_FREERTOS_USE_TICKLESS_IDLE`, which is build-wide, so if the wake word gets flaky in normal use, remove that sdkconfig line (the switch can't undo it). The log says `CPU light sleep: ESP_OK` when it applies.
- **Speaker amp:** on only while something plays (an announcement, a timer, toy sounds) and ~0.5 s after; it draws a few mA idle. The `Speaker Amp` switch in HA now only shows it. If switching makes a pop, set its `restore_mode` back to `ALWAYS_ON` and delete the amp line in the power interval.
- **Wi-Fi power save:** high (max modem sleep) while idle, light while voice or a reply runs (the power interval). Commands from HA can take up to ~300 ms longer while idle. If it drops off HA or HA can't find it, set `power_save_mode` back to `light`.
- **Wi-Fi off when away:** after 90 s without either network it turns Wi-Fi off instead of scanning nonstop; a touch, a button or 10 min later it looks again for 90 s. Not while no network is saved yet (a fresh flash from the website), so Wi-Fi setup stays up. With the phone's hotspot: if the device was on before the hotspot came up, tap it once. At home, a router outage over 90 s can leave it offline up to 10 min. No more reboots every 15 min without Wi-Fi (`reboot_timeout: 0s`).

## Board notes

- **Display:** CO5300, 368×448 with `offset_width: 16`, rotated 270°. The reset line sits on the TCA9554 expander (0x20, pins 0–2) and is toggled in `on_boot`. QSPI runs at 40 MHz, 25 fps. Redraw windows must be full native rows: mipi_spi garbles narrower ones. They must also start on an even row and be an even number of rows long, or the panel leaves artifacts where frames switch (the `dirty` callback in the display lambda rounds them out).
- **Touch:** CST816 at 0x15 (it reports as CST820). Polled every 50 ms: with its interrupt pin (GPIO13) no touch arrived. Its axes are portrait and don't follow the display rotation, so `transform` (swap_xy, mirror_x) and `calibration` map them onto the 448×368 display. Tap = talk / stop (stops a ringing timer; while muted, shows the muted face). **Hold** on the idle face: the LED ramps up blue over 700 ms (`HOLD_MS`) while the dot face shrinks by up to 15 % (pressed down), then it pops back to size and into listening; while it listens or thinks, a hold ramps the LED down red and then cancels. Lifting early just restores the LED. A touch starting in the top or bottom 50 px is a drawer / gallery swipe, never a hold. A long press otherwise (muted, timer ringing) = blush face; volume is on the control sheet (swipe up/down on the face do nothing locally). Swipe down from the top edge (a short dark line top-right on the idle face hints at it; it and the bottom handle fade out after 5 s left alone, `HINT_SHOW_MS`, and come back on a touch or a move; one lightens while a finger is down in its edge band) opens the control drawer, drawn in dots: a blue volume wave (a dot high, one half-wave per dot cell over 16 cells) a yellow brightness bar of dots and a violet **LED Max Brightness** bar of dots, all lit to the level on a dim track, and a solid green/yellow/red battery bar (it pulses past the fill while charging). The bars sit three rows apart (`ui::VOL_ROW` …), each one's touch band its row and one either side. Drag across the volume, brightness or LED bar to set it (its percentage prints under the sheet while you drag and 1.5 s after; while the LED bar is dragged the Extra LEDs light white at the cap; a tap on the battery bar prints the charge). The drawer is taller than the screen in landscape, so a swipe up / down scrolls it by dot rows (`ui::sheet_move`; a touch is a drag or a scroll once it moves `ui::DECIDE_PX`); swipe up once it is scrolled to the end, or tap below it, to close (it also closes after 8 s untouched). **LED Max Brightness** (number, 0–100 %, kept across restarts; also in HA) caps both LEDs, the LED and the Extra LEDs, whatever they show (their colour correction). Under a separator: a little orange Clawd (tap: **Claude Mode** on / off, dim while off), a mic (tap: **Mute Microphone** on / off, red while muted, dim while not) and three grey dots, the only way to the actions page: **Restart** and **Power off** (long press on the label; the PWR button turns it back on) and **Demo** (tap; the dot at the end is lit while on): the show for places without Wi-Fi or HA, see Demo. Swipe up goes back to the bars. **Offline Mode** (the pet acts as if HA were away, badge on and talking does nothing, while Wi-Fi and HA stay connected; a reboot clears it) is only in HA and the app, not on the drawer. Restart, Power Off, Offline Mode and Demo Mode are in HA too. It turns with the face (face_rotation from the IMU): top means the top as the face is shown. HA can open it with `esphome.nabu_amoled_display_controls`. Swipe up from the bottom edge (or double-press BOOT) opens the **toys** gallery (see Toys). Every gesture fires `esphome.nabu_mini_touch` in HA with `gesture: tap | hold | long_press | swipe_up | swipe_down | swipe_left | swipe_right` and `toy` (the open toy's name, empty on the face). While asleep, any touch only wakes the screen.
- **Motion (QMI8658, read every 50 ms):** the face turns to match how the device is held. Tilting it makes the face look that way by a dot. Moving it resets the sleep timer and wakes the screen. Shaking it gets out of whatever is going on: a voice request, a reply or a ringing timer is cancelled; the control sheet, the toy gallery, any other display mode or any face (one from the gallery, say) goes back to the default face; on the default face it shows dizzy. Inside a toy the shake belongs to the toy (dice roll, sand toss, life reseed). Picking it up while asleep and shaking it both fire `esphome.nabu_mini_motion` in HA, with `motion: picked_up | shake`. Thresholds and axis signs are commented as tuning knobs in the `interval:` lambda.
- **External LED:** one WS2812B on GPIO17, the `LEDs` light in HA. Power it from battery + (VBAT), not VBUS: VBUS is only live on USB. Effects: Pulse, Fast Pulse, Slow Pulse, Strobe, Flicker, Rainbow. With **LED Follows Face** on, it lights up only for attention-grabbing and fun faces: the ones in a table in `display_status` `on_value`, each with its effect (listening pulse, thinking fast pulse, talking flicker, sad slow pulse, wake word / fun faces / command icons steady…). Colour is the face's most common dot colour from `led_faces.h`. The default face, neutral, sleeping, any face not in the table and non-face modes turn it off; add a face to the table to make it light up. RGBW parts (SK6812) need `chipset: SK6812` + `is_rgbw: true`, or every LED after the first shows wrong colours.
- **Extra LEDs:** three SK6812 RGBW chained on GPIO39 (a free header pin, so the touch controller has no reset pin), the `Extra LEDs` light in HA (effects: Screen, Scan, Rainbow, Pulse; it has the white channel too). They sit along the top edge, LED 1 right to LED 3 left as you face the screen, and run the **Screen** effect from boot (`strip::` in `amoled_grid.h`): each LED shows the brightest thing on screen near it, fainter further away, so something on the left lights LED 3, some of LED 2 and none of LED 1. It works in panel coordinates, so it stays right however the face is turned. With **LED Follows Face** on, they follow toys and apps always, and faces only while the LED lights for them (in step with its pulse); dark on the gallery, the control sheet and while asleep. Some have patterns of their own instead (`strip::face`, `strip::app`): thinking and confused sweep a light side to side (KITT in red), listening runs a wave right to left, music / dizzy / colour / rainbow a rainbow along the top, timer done / error / angry flash the ends in turn; Timer and Pomodoro show the time left as a bar draining from the right, Sound the mic level green-yellow-red from the left, Metronome a light following the arm that flashes on the beat (white on the first of four), and the flashlight lights all three only in overdrive (a drag past full), in its colour, the white part on the W channel. Tuning knobs (LED positions, reach, how much the bottom counts, easing) are at the top of `strip::`. The S3 has 4 RMT TX channels × 48 symbols = 192, and a strip takes all 192 by default, so the second one fails at boot: the GPIO17 LED gets 48, these get 144 (3 × 32 bits, the whole frame, so the driver never refills mid-frame). Sent as WS2812 (24 bits each) the colours shift down the chain and the third LED sticks on white.
- **Buttons:** every press fires `esphome.nabu_mini_button` in HA (`button: boot | power`, `press: short | double | long`). On the device: PWR short press mutes / unmutes the mic, BOOT long press stops a reply or a ringing timer, BOOT double press opens / closes the toys. **Walkie-talkie:** hold BOOT and talk, let go to send (`walkie.h`). Held past a click (250 ms, `walkie::HOLD_MS`; shorter starts nothing, so short and double presses work as before) it plays the press sound (a burst of squelch and a rising two-tone chirp), shows the `walkie` face (yellow Nabu talking into a walkie-talkie, its antenna blinking; Clawd holding it in Claude Mode, `claude_walkie`) and records from the end of the chirp; talk after it. Letting go plays the release sound (a falling roger beep and a squelch tail) and shows `ok` once sent (`error` if it couldn't be); a recording under 300 ms (`walkie::MIN_MS`) is dropped quietly. The sounds are made in `walkie.h` (`press_sound` / `release_sound`, loudness `walkie::AMP`) and played straight to the speaker; the mic waits for the speaker to let go of the shared I2S bus. The clip (up to 30 s, in PSRAM, scaled up to `walkie::PEAK` by at most `MAX_GAIN`) is served at `http://<device>/walkie.wav` and the device fires `esphome.nabu_mini_walkie` with its `url`; the HA automation *Nabu Mini walkie-talkie to Vanity* plays it on the Vanity Voice PE with `assist_satellite.announce` (chime first). Away from home through the Fake HA app (`fake-ha/`), HA can't reach the device, so the app picks up the event, fetches the clip from the device, uploads it to HA's local media (Media > My media, `nabu_mini_walkie.wav`, overwritten each time; the app's token must be an admin's) and fires the same event in HA with that media id, so the same automation plays it. The event says whether HA got it too (`ha`: `1` / `0`, from the device's own list of API clients; HA's satellite entity stays `idle` for minutes after the device has left for the hotspot, so it can't tell); when it did, the app leaves it to HA. Not while muted, offline, or while something else has the mic or speaker (a reply, a ringing timer, an app with sounds): then a hold is the old long press. The wake word is off while recording. `test/walkie_test.cpp` checks the WAV header and the gain: `c++ -std=c++17 -I. test/walkie_test.cpp -o /tmp/walkie_test && /tmp/walkie_test`. Holding PWR powers it off after 4 s (the PMU does it, reg 0x27): from the long press (1 s) the screen plays the boot logo backwards, the house shrinking to a dot and going dark just before the cut; letting go before then cancels it.
- **I2C (400 kHz):** 0x15 touch, 0x18 ES8311, 0x20 TCA9554, 0x34 AXP2101 PMU, 0x51 PCF85063 RTC, 0x6B QMI8658 IMU.
- **Audio:** one ES8311 handles both the speaker and the mic, at 16 kHz. Leave `use_microphone` unset: in ESPHome it switches the codec to a PDM mic, but this board's mic is analog.
- **Shared I2S bus:** the mic and speaker can't run at the same time. Wake word pauses while an announcement plays (`on_announcement` / `on_idle`), otherwise the speaker can't start. ESPHome frees the voice assistant's mic only on a VAD-end event, which HA Cloud STT never sends, so the firmware owns that mic source (`va_mic`, made in `on_boot`) and stops it in `on_stt_end`. Without it the reply never plays: "Parent bus is busy" and the face stays on talking.
- **Wake word check (HA's next-generation voice):** with *Next-generation voice* on in HA's Labs, HA gets the 1.5 s before each "Okay Nabu" (`wake_word_audio`) and checks it again with a bigger model, so you can say the command right after it, without a pause. A wake word HA turns down (a TV, a false wake), or doesn't answer within 2 s, ends quietly: the face stays idle and the wake word listens again (`on_wake_word_rejected`, `wake-word-verification-timeout` in `on_error`). When the voice goes back to HA from the Fake HA app, the firmware asks for wake word audio as HA last did (log tag `voice`). Without the Labs feature nothing changes.
- **Brightness:** set on the panel itself (register 0x51), not by scaling colours, so the boot fade and the Brightness slider work without losing hue. **Dim Brightness** is where it dims to when idle and the sleep clock's brightness (and still read by the voice-pe-casita-face dim blueprints).
- **Sleep:** on battery, after **Sleep After** minutes (0 = never) on the idle face, it dims at half that, yawns 8 s before, then fades to black and the panel sleeps (see Battery). On USB it never sleeps, as with Sleep After 0: it dims after 60 s and stays on (Sleep Now still puts it to sleep). A running timer keeps it awake. Picking it up, a tap (which then only wakes), a button or any display service brings it back; the wake word too, if it was put to sleep on USB (on battery the wake word stops while asleep, see Battery).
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
