# dac_radio

An ESP32 internet radio that plays MP3 streams over HTTP, shows the station and song title on a small OLED, and is controlled over UDP from any computer or phone on your network. No Bluetooth, no external control board.

## Features

- Output to the built-in DAC (WROOM only), PDM, or an external I2S DAC/amplifier (PCM5102A, MAX98357A)
- 32 KB ring buffer between network and decoder to avoid clicks on slow Wi-Fi
- Station list stored on flash (`/stations.csv`), editable over UDP without reflashing
- Remembers the last station across restarts
- Song titles shown on the OLED (scrolls if too long) and broadcast on UDP
- Slow or dead stations: after 5 strikes the radio skips to the next station and reports it
- Hang watchdog restarts the ESP if the main loop stops
- Status line with RSSI, free heap, minimum heap, largest block and buffer level
- Wi-Fi set-up through WiFiManager (no passwords in the code)

## Hardware

| Part | Notes |
|---|---|
| ESP32 board | WROOM, S3 or C3 (the DAC output needs WROOM) |
| Audio output | Internal DAC, PDM, or external I2S DAC/amplifier |
| OLED | SSD1306, 128x32 or 128x64 (I2C) |

### Output modes

Choose one in the main tab (`#define MODE_DAC`, `MODE_PDM` or `MODE_I2S`).

| Mode | Wiring |
|---|---|
| `MODE_DAC` | WROOM only. GPIO25 = right, GPIO26 = left. Pin, then 10 µF capacitor, then amplifier input. |
| `MODE_PDM` | PDM data on GPIO4. Needs a low-pass filter, for example 1 kΩ in series and 10 nF to ground. |
| `MODE_I2S` | WROOM: BCK = 26, LRC/WS = 25, DIN = 27. S3: BCK = 5, WS = 6, DIN = 7. |

PCM5102A: tie SCK to GND and power it from 3.3 V. MAX98357A: power it from 5 V and connect the speaker straight to its output.

### OLED

I2C pins are set in the main tab: SDA 21 and SCL 22 on WROOM, SDA 8 and SCL 9 on other chips. For a 128x32 screen use:

```cpp
U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);
```

On some ESP32-C3 boards the blue LED shares GPIO8, so it flickers with screen updates. Use other pins if that bothers you.

## Software

Libraries (install via the Arduino Library Manager or as ZIPs):

- [arduino-audio-tools](https://github.com/pschatzmann/arduino-audio-tools)
- [arduino-libhelix](https://github.com/pschatzmann/arduino-libhelix)
- [WiFiManager](https://github.com/tzapu/WiFiManager) (tzapu)
- [U8g2](https://github.com/olikraus/u8g2)

Arduino IDE settings:

- Board: ESP32 Dev Module (WROOM) or the matching board for S3 / C3
- Partition scheme: **Huge APP (3MB No OTA/1MB SPIFFS)**, which gives LittleFS 1 MB so the station list is kept

## First start

1. Upload the sketch.
2. On first boot the ESP opens a Wi-Fi access point called **DAC-Radio**. Connect to it and enter your Wi-Fi details.
3. Open the Serial Monitor at 115200 baud. The line `Ready. IP: ...` shows the radio's address.
4. Send UDP commands to that address on port **4210**.

## Sketch layout

| Tab | Contents |
|---|---|
| `dac_radio_v9_tabs.ino` | Settings, global variables, `setup()`, `loop()` |
| `audio.ino` | Station start/stop, network reader task, volume, song titles |
| `commands.ino` | UDP command handling and replies |
| `stations.ino` | Station file, search and last-station memory |
| `health.ino` | Status report, 5-strike rule, watchdog, dead-station reports |
| `display.ino` | OLED drawing and title scrolling |

## Stations file

`/stations.csv` on the flash, one station per line:

```
Name,http://stream-url
```

`Name|url` is also accepted when reading. Lines starting with `#` are ignored. If the file is missing, a small built-in list is created. Plain `http://` streams are recommended because HTTPS needs a lot of RAM.

## UDP commands

Send commands to the radio's IP on port **4210**. Commands are not case-sensitive. Replies go back to the sender.

```bash
echo -n "next" | nc -u -w1 192.168.1.50 4210
```

### Playback

| Command | What it does |
|---|---|
| `next` | Next station |
| `prev` | Previous station |
| `st <n>` | Play station number *n* |
| `play <name or n>` | Play by number or by name (partial, any case) |
| `off` | Stop the music, stop status lines and turn the OLED off |
| `on` | Resume the current station (`next`, `prev`, `st` and `play` also wake the radio) |

### Volume

| Command | What it does |
|---|---|
| `vol+` | Volume +5 % |
| `vol-` | Volume −5 % |
| `vol <0-150>` | Set volume; 100 = original level, above 100 boosts |

### Station list

| Command | What it does |
|---|---|
| `list` | Next 10 stations after the current one (`*` marks the one playing) |
| `list <n>` | 10 stations starting at number *n* (wraps around the end) |
| `add <name>\|<url>` | Add a station and save it to the file (a comma instead of `\|` also works) |
| `del <n or name>` | Delete by number, or by an exact or unique name; saved to the file |
| `reload` | Re-read the station file |

Deleting the playing station moves to the next one and restarts the ESP to clear memory (`REBOOT_AFTER_DELETING_CURRENT`, set to 0 to disable).

### Information and maintenance

| Command | What it does |
|---|---|
| `info` | Current station number, volume, name and song title |
| `status` | Output mode, playing state, volume, RSSI, free heap, minimum heap, largest block, buffer level |
| `report on` / `report off` | Turn the periodic Serial status line on or off |
| `reboot` | Restart the ESP; it comes back on the same station |

## UDP ports

| Port | Direction | Content |
|---|---|---|
| 4210 | Into the radio | Commands |
| 4211 | Broadcast from the radio | Song titles, `list` pages, dead-station messages |

The title, event and list ports can be split in the settings (`UDP_TITLE_PORT`, `UDP_EVENT_PORT`, `UDP_LIST_PORT`). Listen with:

```bash
nc -u -l 4211
```

A dead station is reported like this:

```
station 7 (Lush) failed 5 times, skipping - remove it with: del 7
```

## Serial status line

Printed every 5 seconds:

```
RSSI: -65 dBm | heap: 47800 | min: 30120 | largest: 30708 | ring: 99%
```

- **RSSI**: above −67 dBm is good, below −75 dBm tends to cause dropouts
- **min**: lowest free heap since boot
- **largest**: largest free block; a big gap to `heap` means fragmentation
- **ring**: network buffer fill; a level that keeps falling points to a slow stream or weak Wi-Fi

## Troubleshooting

- **Stutters on one station:** the stream is slow. After 5 stalls the radio skips it automatically.
- **Buzzing between stations:** the output is repeating its last buffer. The sketch mutes it before connecting, so check wiring and power.
- **Out of memory when opening a station:** avoid HTTPS streams, and send `reboot` to clear a fragmented heap.
- **Station list lost after upload:** use the Huge APP partition scheme so LittleFS has space.

## Licence

Add your preferred licence here (for example MIT).
