# momocoder-ggkp

Momocoder GGKP / Smart controller w/ Air Mouse 📝 [Blog post](https://anilmaharjan.com.np/blog/momocoder-ggkp-a-diy-smart-controller/)
![](https://res.cloudinary.com/anilmaharjan-com-np/image/upload/c_scale,h_620,w_827/v1/Blog/Momocoder_GGKP_smart_controller.png?_a=ATFGlAA0)
![](https://res.cloudinary.com/anilmaharjan-com-np/image/upload/v1695149918/Blog/1845356405208.png)

A 3×3 keypad that pairs with a computer as a Bluetooth keyboard and mouse. It has an air mouse (move the device to move the pointer), a 64×48 OLED that shows what each key does, pages of key bindings you edit from a browser, and a Wi-Fi mode that sends button presses to a web app.

## Hardware

- ESP32-S3-WROOM-1-N8
- GY521 MPU 6050 module (gyroscope + accelerometer)
- OLED 0.66in 64 × 48 px (SSD1306)
- Red status LED (GPIO 45)

The PCB is under 3 cm × 5 cm and breaks out most ESP32-S3 pins, with dedicated JTAG and UART pads. It reprograms over USB.

## Keypad

```
Button names       Pin numbers (GPIO)
+---+---+---+      +---+---+---+
| A | UP| B |      |  6|  8| 18|
+---+---+---+      +---+---+---+
| LT| OK| RT|      |  5| 15| 17|
+---+---+---+      +---+---+---+
| C | DN| D |      |  4|  7| 16|
+---+---+---+      +---+---+---+

I²C: SDA = GPIO 2, SCL = GPIO 1 (MPU6050 @ 0x68, OLED @ 0x3C)
```

UP and DN always move between pages. The other seven keys do whatever the current page says.

## Build and flash

You need [PlatformIO](https://platformio.org/) (CLI or the VS Code extension).

1. Copy `wifi_secrets.ini.example` to `wifi_secrets.ini` and set `DEVICE_TOKEN` (the token for the `momoggkp` web app; only the Remote page and cloud backups use it). Wi-Fi networks are not set here; you add them on the device.
2. Plug the board in over USB and run, from the project root:

```bash
pio run -t upload           # build and flash the firmware
pio run -t uploadfs         # flash the filesystem: data/pages.json and the editor UI
pio device monitor -b 115200
```

`uploadfs` is needed once on a new board, and again whenever `data/editor.html` changes. **It also replaces the pages on the device**, so export them from the editor first if you've changed them. Flashing firmware alone never touches your pages.

## Pages

The OLED shows the current page's icons in the same 3×3 layout as the keys. Pages go round in a loop with UP and DN:

**your pages (1–8)** → **Editor** → **Wifi** → **Settings** → back to the first.

### Default pages

A new device starts with these five. Change, reorder, add or delete them in the editor.

| Page | What the keys do |
|---|---|
| **Mouse** | Air mouse on. LT left click, OK right click, RT back, D forward, B toggles scroll mode, C toggles drag (holds the left button), A Esc. |
| **Media** | OK play/pause, LT/RT ← →, C/D volume down/up, B `F` (fullscreen in most players), A Esc. |
| **Remote** | Each key sends an HTTPS request to the `momoggkp` web app (`/buttonPress/<name>`) over Wi-Fi. About 1.5 s per press. |
| **Claude** | For Claude Code in a terminal: A Esc, B Enter, LT Shift+Tab, RT ↑, and three picker keys: OK slash commands (`/clear`, `/compact`, …), C replies (`yes`, `no`, `continue`, …), D the digits 1–4. |
| **Stream** | Controls Minimal Streamer (a companion desktop streaming app) through its global shortcuts: OK start, D stop, A mute, B unmute, LT hide camera, RT show camera. C does nothing. |

Picker keys open a list on the OLED: A/B/C/D pick a row, LT/RT page through, OK types it. UP/DN or a long press on A closes it.

The Stream page sends ⌘⌥⇧ + S/X/M/U/H/C, which is what the streamer uses on macOS. On Windows the streamer uses Ctrl instead of ⌘, so swap `GUI` for `CTRL` in that page's keys.

### Editor page

Edit your pages from a phone or laptop on the same network.

1. Make sure a Wi-Fi network is saved (Wifi page).
2. Go to the Editor page and press OK. The device joins Wi-Fi and the OLED shows when it's ready.
3. Open `http://ggkp.local`.

You get a 3×3 grid per page. Click a key to choose its icon (or a short text label), its action and the action's details. You can rename, reorder, add and delete pages, and turn the air mouse on per page. Below the grid:

- **Save** checks the pages and applies them straight away. If something is wrong, it says which key.
- **Reset** goes back to the default pages.
- **Export / Import** download and load the pages as a JSON file.
- **Cloud** backs the pages up to the `momoggkp` web app and restores any earlier backup.

Actions: key (with Shift/Ctrl/Alt/GUI), media key, mouse click, scroll and drag toggles, page next/previous, Wi-Fi request, type text (a picker of up to 8 snippets) and **none** (a blank key that does nothing; the only one that needs no icon).

Press OK again, change page, or long-press A to stop the editor. The device stays awake while it runs.

### Wifi page

A list of saved networks. A/B/C/D pick a row, LT/RT page through, OK confirms.

- Pick a network to make it the active one (used by the Remote page, the editor and cloud backups).
- **+ Add new...** scans for networks. Pick one, then connect your phone to the `GGKP-Setup` hotspot and open `http://192.168.4.1` (or press B for a QR code) to type the password. The device checks the password before saving it. Long-press A cancels.
- **Delete current** removes the active network.

### Settings page

| Key | Does |
|---|---|
| OK | Pair with a new computer |
| A | Forget all paired computers |
| B | Screen brightness (low / mid / high) |
| LT / RT | Air mouse sensitivity − / + |
| C / D | Air mouse delay − / + (lower is smoother and uses more power) |

The air mouse is on while Settings is open, so you can try changes. Settings are kept across restarts.

## Bluetooth, LED and sleep

- It pairs with one computer at a time. If the link drops, OK (pair again) and A (forget all) work from any page.
- The red LED blinks quickly while waiting to pair, pulses slowly while reconnecting, and is off when connected.
- The screen turns off after 30 s without a press; the first press only wakes it.
- The device sleeps after 1 minute without a press. Press any key to wake it.
- After a restart or a wake it reconnects to the paired computer by itself; there is no Connect button to press on a Mac.

## Development

`CLAUDE.md` describes the firmware's structure in detail. Design notes and plans are in `docs/`.

```bash
python3 -I tools/sync_default_pages.py           # check the built-in default pages match data/pages.json
python3 -I tools/sync_default_pages.py --write   # regenerate them after editing data/pages.json
npm --prefix tools/editor-test install            # once
npm --prefix tools/editor-test test               # headless test of the editor UI (needs Google Chrome)
```

To change the default pages, edit `data/pages.json`, then run the sync script so a new or reset device gets the same pages.
