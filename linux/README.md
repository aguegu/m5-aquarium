# The aquarium on Linux

The game from `../src` (its CoreS3 build unchanged) on a Linux framebuffer
with a touch screen. Made for the Luckfox Pico Ultra W (Rockchip RV1106,
480x480 RGB panel, Goodix touch) running Alpine on a mainline kernel;
nothing in it is specific to that board beyond the defaults below.

## What the shim does

`include/` stands in for Arduino, M5Unified, Preferences and the ESP32
headers; `shim.cpp` is the Linux side:

- **Drawing**: the real LovyanGFX (M5GFX is its fork). The canvas is
  written to `/dev/fb0` by the shim, in the pixel format the kernel
  reports (16 or 32 bpp), centred.
- **Touch**: evdev, the first device with multitouch positions. With
  `AQUA_TOUCH=1` (the default here) a tap near the surface feeds, a tap in
  the water knocks on the glass, a hold switches to the snowy night.
- **Clock**: the system clock and zone (`/etc/localtime`); the shim sends
  the game the "time" line the phone would, at start and every hour.
- **A desk clock**, HH:MM top right (`AQUA_CLOCK=0` hides it), and a
  **Wi-Fi icon** left of it: three arcs at -55 dBm or better, two to -67,
  one to -78, the dot alone below; no link, the dot turns orange. The
  level comes from `iw dev wlan0 link` every 5 s on a thread
  (`AQUA_NET=0` hides it, `AQUA_WIFI_IF` picks the interface).
- **The tank's day**, `DAY n` under the clock (or in its place when the clock
  is off): the reef's age, DAY 1 on the day it is born, so a reset starts the
  count again (`AQUA_DAYS=0` hides it).
- **Saves**: one file per key under `$AQUA_DATA`.
- **Serial**: the game's output on stdout, its test commands from stdin
  (`feed 8`, `hour 22`, `moon 1`, `whale`, ...; see `../src/main.cpp`).
- Not there: the CoreS3's IMU, proximity sensor and BLE (stubbed).

## Build

On the board itself (Alpine: `gcc g++ make musl-dev`), with LovyanGFX
cloned next to this repo:

```
git clone --depth 1 https://github.com/lovyan03/LovyanGFX.git
cd m5-aquarium/linux
make            # AQUA_W/AQUA_H=480 (the tank's size), AQUA_TOUCH=1
```

About 15 minutes on a single Cortex-A7 the first time (LovyanGFX's
fonts are most of it), a minute for a change in the shim. LovyanGFX's
CJK bitmap fonts are not built: the game draws no text.

### Cross-compiled, for a small board

A board with too little RAM or flash for g++ (the Luckfox Pico Mini B,
RV1103: 64 MB, a 240x240 SPI panel, no touch) gets a static binary from
a host with a musl cross toolchain (musl.cc's
`armv7l-linux-musleabihf-cross`):

```
T=~/tools/armv7l-linux-musleabihf-cross/bin/armv7l-linux-musleabihf-
make OUT=build-minib AQUA_W=240 AQUA_H=240 AQUA_TOUCH=0 \
  CC=${T}gcc CXX=${T}g++ AR=${T}ar LDFLAGS="-Wl,--gc-sections -static" -j16
${T}strip -o m5-aquarium-minib m5-aquarium
```

10 seconds on 16 cores; 347 KB stripped, no libraries needed on the
board. Run there with `AQUA_NET=0 AQUA_CLOCK=0`: 22.6 fps at about 10%
of the CPU, the SPI panel close to its limit (115 KB a frame at 32 MHz).
The shim unblanks the framebuffer at start: with no text console on the
panel, nothing else does.

## Run

```
./m5-aquarium
```

| Variable | Default | |
|---|---|---|
| `AQUA_FB` | `/dev/fb0` | the framebuffer |
| `AQUA_TOUCH_DEV` | the first touch screen | an evdev device |
| `AQUA_FPS` | 30 | frame cap (the game scales by the real frame time) |
| `AQUA_DATA` | `~/.local/share/m5-aquarium` | the saved reef |
| `AQUA_CLOCK` | on | `0` hides the desk clock |
| `AQUA_NET` | on | `0` hides the Wi-Fi icon |
| `AQUA_DAYS` | on | `0` hides the tank's day |
| `AQUA_HOLD` | on | `0`: a hold doesn't switch to the snowy night, the tank always first (when another program switches scenes) |
| `AQUA_WIFI_IF` | `wlan0` | the interface the icon follows |
| `AQUA_FLIP` | off | `h`, `v` or `hv`: the picture mirrored left-right, top-bottom or both, for a prism on the screen; taps follow the mirror |

The text console is put in graphics mode while it runs.

## Start at boot

BusyBox init (`/etc/inittab`):

```
install -m 755 m5-aquarium /usr/local/bin/
install -m 755 aquarium /usr/local/sbin/
echo '::respawn:/usr/local/sbin/aquarium' >> /etc/inittab
kill -HUP 1
```

On the Ultra W: 30 fps at about 30% of the CPU at 480x480.
