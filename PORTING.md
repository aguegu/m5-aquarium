# Porting the aquarium to another board

The game in `src/` was written for the M5Stack CoreS3 (ESP32-S3, Arduino,
M5Unified). It now runs in three other places, and each one leaves `src/`
untouched:

| Port | Where | What stands in for the CoreS3 |
|---|---|---|
| Linux framebuffer | [linux/](linux/README.md) | `linux/include/` (Arduino, M5Unified, Preferences, ESP32 headers) + `linux/shim.cpp`; drawing by the real LovyanGFX |
| Behaviour simulator | [tools/sim/](tools/sim) | `tools/sim/stub/`: a canvas whose drawing calls do nothing |
| Fish portraits | [tools/portraits/](tools/portraits) | the firmware's line art drawn off-screen |

A new board is a new directory next to `linux/`, holding the same kind of
stand-ins, plus a build that compiles `src/*.cpp` with them. This guide lists
everything the game asks of its platform, what is optional, and the traps.

## 1. Where the boundary is

The game includes only `<Arduino.h>`, `<M5Unified.h>` and `<Preferences.h>`
from outside `src/`. Provide those three headers in your port's include
directory, put it before `src/` on the include path, and the game compiles.
`linux/include/` is the worked example; copy it and change the inside.

The game's entry points are Arduino's: `setup()` once, then `loop()` forever
(`src/main.cpp`). Your `main()` calls them, as `linux/shim.cpp` does, and
paces the frames (the Linux port: `AQUA_FPS`, default 30).

## 2. What the game calls

Counted from `src/` (2026-12-21); `grep` again before you trust it.

### Drawing: `M5Canvas`

One full-screen canvas, created once in `setup()`:

```cpp
canvas.setColorDepth(16);
canvas.setPsram(false);
canvas.createSprite(W, H);   // must not fail: the game stops if it does
```

then every frame drawn into and sent with `canvas.pushSprite(0, 0)`. The
calls it draws with:

| Call | Uses |
|---|---|
| `drawLine` | 43 |
| `drawPixel` | 17 |
| `drawCircle` | 15 |
| `fillTriangle` | 13 |
| `fillCircle` | 12 |
| `drawEllipse` | 8 |
| `drawArc` | 5 |
| `fillScreen`, `fillRect` | 2 each |
| `getBuffer` | 2 (see the traps below) |

Colours are RGB565 values (`src/neon.h`: `rgb565()`, the same packing as
M5GFX's `color565()`). No text is drawn; the clock and the icons are lines.

Two ways to provide the canvas:

- **LovyanGFX's `LGFX_Sprite`**, as the Linux port does: `M5Canvas` is a
  subclass whose `pushSprite` sends the pixels to your screen. Exact same
  rendering as the CoreS3 (M5GFX is LovyanGFX's fork). Its core builds
  without the bitmap fonts (`linux/Makefile` shows which files).
- **Your own canvas** with just the calls above. Needed where LovyanGFX
  doesn't fit or isn't wanted. Match LovyanGFX's results where it matters:
  `drawArc` takes an inner and outer radius and angles in degrees, and
  `drawEllipse` takes the radii, not the box. Compare a frame against the
  Linux build (section 5) before trusting it.

### `M5` (M5Unified)

| Member | Used for | If the board lacks it |
|---|---|---|
| `M5.begin(cfg)`, `M5.config()`, `M5.update()` | start, once per frame | empty |
| `M5.Display.setRotation`/`getRotation` | turning the picture upside down (0 or 2) | keep the rotation, apply it in `pushSprite` |
| `M5.Display.setBrightness` | backlight | empty |
| `M5.Touch.getDetail()`, `setHoldThresh` | tap = feed or knock, hold = switch scene (`AQUA_TOUCH=1`); on the CoreS3 a hold flips the picture | report nothing |
| `M5.Rtc.isEnabled`/`getDateTime`/`setDateTime` | the real clock (day, night, moon, reef growth) | `isEnabled()` false: it stays day until a phone sets the time |
| `M5.Imu.update`/`getAccel`/`getType` | tilt (food sways), taps on the case | `update()` false |
| `M5.In_I2C` register reads | the CoreS3's LTR-553 proximity sensor and the BMI270's FIFO (taps) | every read fails |

`linux/include/M5Unified.h` has the exact signatures, with each one's
"not there" behaviour.

### Arduino and ESP32 pieces

`millis()`, `micros()`, `delay()`, `esp_random()`, `min`/`max` taking mixed
types, `PI`/`DEG_TO_RAD`, `Serial.printf/available/read/begin` (stats line
every 2 s and debug commands: route them to a UART or drop them),
`ESP.restart()`, `ESP.getFreeHeap()`, and `portMUX_TYPE` (declared in
`ble_link.h` only). See `linux/include/Arduino.h`.

### Saving: `Preferences`

Three namespaces, all small, binary:

| Namespace / key | What | When written |
|---|---|---|
| `reef` / `save`, `nest` | the reef: every species' record, homes, families | a minute after a change, at least every 5 minutes, and on events such as `reset` (`Reef::saveNow`) |
| `scene` / `id` | which scene shows | on a scene switch |
| `aquarium` / `flip` | the picture turned over (`device_pose.cpp`) | on a flip |

`getBytes` returning anything but the full size, or a bad magic number, means
a fresh reef. A board without storage can return 0 from every read and drop
the writes: the tank starts over at each power-up.

### The phone: `BleLink`

`src/ble_link.cpp` is NimBLE on the ESP32. A port either:

- replaces it with a stub (`linux/ble_link_stub.cpp`: never connected, no
  food, no time), or
- implements the same GATT contract on its own Bluetooth stack. The contract
  is at the top of `src/ble_link.h` and the web page (`web/`) depends on it:
  device name, one service, a write characteristic (food `0x01`, time `0x02`)
  and a read characteristic (the fish archive). Keep the name and the UUIDs
  and the existing food jar page works unchanged.

## 3. Build-time settings

`src/config.h`, set with `-D`:

| | Default | Meaning |
|---|---|---|
| `AQUA_W`, `AQUA_H` | 320, 240 | the tank in pixels. A bigger tank is wider and deeper water, not a zoom: x positions scale by `SX = W / 320`, animals keep their pixel size |
| `AQUA_TOUCH` | 0 | 1 = a touch screen in front: taps feed and knock |

Sizes that run today: 320x240 (CoreS3), 480x480 (Ultra W), 240x240 (Mini B
ST7789), 800x480 (Raspberry Pi 7-inch). Under 240 px wide hasn't been tried.

## 4. Traps

- **`getBuffer()` assumes a 16-bit, byte-swapped RGB565 canvas of exactly
  `W*H` pixels.** Two passes write it directly: the night dimming
  (`src/night.cpp`, every pixel once per frame at night) and the snow
  scene's lantern glow (`src/snow_scene.cpp`, per pixel). A canvas in another
  format (8-bit palette), another byte order, or drawn in bands breaks both:
  rework those two functions in your port, don't fake the buffer.
- **The frame buffer is the big allocation.** 16 bits per pixel: 320x240 is
  150 KB, 240x240 is 113 KB, 480x480 is 450 KB. The CoreS3 keeps it in
  internal RAM (`setPsram(false)`: PSRAM cost ~29 → ~20 fps). On a chip
  without PSRAM and ~200-300 KB of SRAM shared with a radio stack, consider:
  - a smaller tank (240x240, or 240x135);
  - **bands**: a canvas of `W x H/n`, the scene drawn n times with the
    origin moved and each band sent as it's done (drawing cost x n; the line
    art is cheap). The two `getBuffer` passes then work per band;
  - an 8-bit canvas with a palette expanded to RGB565 on the way out. The
    game uses about 25 fixed colours, each with a 30 % glow shade, but the
    snow scene computes gradients at run time and the night pass dims every
    colour: the palette has to cover those (dim the palette instead of the
    pixels at night).
- **Float maths everywhere** (`sinf`, `cosf`, `sqrtf`, per animal per frame).
  A core with a single-precision FPU is fine; without one, expect a slow
  tank.
- **`setup()` and `loop()` are C++ with globals:** static constructors must
  run (`.init_array`) before `setup()`. Exceptions and RTTI aren't used
  (`-fno-exceptions -fno-rtti` builds).
- **Sending the frame:** at 16 bits, a 240x240 frame over SPI at 40 MHz is
  ~23 ms, so ~40 fps at most before drawing; use DMA if you have it.
  `pushSprite` is where the per-port extras go: the Linux port draws the desk
  clock and applies the rotation and the prism flip (`AQUA_FLIP`) there.
- **The CoreS3-only inputs** (proximity, taps on the case, tilt) disappear
  quietly when their reads fail. The game stays playable through the phone
  (`BleLink`) or a touch screen (`AQUA_TOUCH=1`); with neither, nobody can
  feed the fish, but residents still come and go.

## 5. Checking a port

1. **Build `linux/` on a PC first** (it needs a framebuffer device, `AQUA_FB`)
   and keep its frames as the reference: same `AQUA_W`/`AQUA_H`, same scene.
2. **Behaviour** doesn't depend on the platform: `tools/sim/run.sh <seed>
   <seconds>` runs the fish logic with no screen. If the fish behave
   differently on your board, suspect `millis()` or `esp_random()`.
3. **Frame rate:** the stats line (`Serial`, every 2 s) starts with `fps=`. The
   CoreS3 does ~29.
4. **Saving:** feed, wait for a save, power-cycle, see the same residents.
5. **The phone:** open `web/` and pour food; the time sync on connect makes
   the clock real (night falls at 20:00 local).

## A worked plan: a microcontroller without PSRAM

For example a RISC-V Wi-Fi/BLE chip with ~276 KB SRAM and an ST7789 on SPI:

1. A port directory with `Arduino.h`, `M5Unified.h`, `Preferences.h`
   stand-ins and a `main()` calling `setup()`/`loop()` from a 1 ms tick.
2. Your own canvas for the 11 drawing calls (or LovyanGFX's sprite), tried
   first on the PC against the Linux build's frames.
3. 240x240, in bands if the full 113 KB doesn't fit next to the radio.
4. Night and the snow scene reworked for the canvas you chose.
5. The panel: SPI + DMA in `pushSprite`.
6. `BleLink` on the chip's own BLE host with the contract above, so the food
   jar page feeds it and sets its clock.
7. `Preferences` on a flash sector, or nothing at first.
