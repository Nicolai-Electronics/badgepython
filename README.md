# BadgePython

BadgePython is a [MicroPython](https://micropython.org) firmware for event
badges and other ESP32-based devices, such as the Tanmatsu, the MCH2022 badge
and the Hackaday 2025 badge. It runs MicroPython on top of ESP-IDF and the
badge BSP, and adds Python modules for the badge hardware, graphics and
networking, with the full MicroPython REPL on the serial console and, on
most boards, on the badge's own display.

## Features

- The standard MicroPython REPL: line editing, history, tab completion,
  paste mode, raw REPL (so `mpremote` and `pyboard.py` work), Ctrl-C and
  soft reset (Ctrl-D).
- An on-screen REPL on the display, which you can type into on boards with a
  keyboard.
- `bsp`: LEDs, power and battery, input events (keyboard, buttons),
  orientation sensors, display backlight, and device information.
- `pax`: the [PAX graphics library](https://github.com/robotman2412/pax-graphics):
  shapes, text, images and buffers.
- Networking: `radio` (WiFi), `socket`, `select`, `tls`/`ssl`, and
  `requests` for HTTP and HTTPS.
- On Tanmatsu: the radio co-processor's services through `radio`
  (firmware information, its NVS storage, and the infrared transmitter).
- `os` for files and directories on the internal flash (`/int`) and the SD
  card (`/sd`), and `nvs` for settings in ESP-IDF's non-volatile storage.
- A MicroPython heap of up to 4 MB in PSRAM.

The [`docs/`](docs/README.md) folder documents every module, with an example
for every function.

## Supported boards

| Board | `DEVICE` | Chip | Console | On-screen REPL | Python heap |
| --- | --- | --- | --- | --- | --- |
| Tanmatsu | `tanmatsu` | ESP32-P4 | USB Serial/JTAG | with keyboard | 4 MB |
| Hackaday 2025 | `hackaday2025` | ESP32-S3 | USB Serial/JTAG | with keyboard | 2 MB |
| WHY2025 | `why2025` | ESP32-P4 | UART0 | with keyboard | 4 MB |
| MCH2022 | `mch2022` | ESP32 | UART0 (USB through the RP2040) | output only | 1 MB |
| ESP32-P4 Function EV Board | `esp32-p4-function-ev-board` | ESP32-P4 | UART0 | output only | 4 MB |
| Kami | `kami` | ESP32 | UART0 | no (e-paper) | 1 MB |

Tanmatsu, MCH2022 and Hackaday 2025 are tested on hardware; the other boards
are build-tested. Not every board has every feature: a function the board
doesn't support raises `OSError` with the ESP-IDF error name, for example
`bsp error 262 (ESP_ERR_NOT_SUPPORTED)`.

## Building and flashing

You need ESP-IDF v6.0.2: install it with `make prepare` (into this folder)
or `make eim-sdk` (with the Espressif installation manager), or point
`IDF_PATH` and `IDF_TOOLS_PATH` (or the files `.IDF_PATH` and
`.IDF_TOOLS_PATH`) to an existing installation.

```sh
git submodule update --init micropython   # the MicroPython sources
make python                               # generate the MicroPython package (build_python.sh)
make build DEVICE=tanmatsu                # build the firmware
make flash DEVICE=tanmatsu PORT=/dev/ttyACM0
```

`make python` runs `build_python.sh`, which generates
`components/python/micropython` from the `micropython` submodule (and
initialises `micropython/lib/micropython-lib` if needed). Run it again after
updating the submodule, changing `components/python/port/mpconfigport.h` or
`components/python/manifest.py`, or adding modules or `MP_QSTR_` names in
`components/python/`.

Board settings live in `sdkconfigs/general` and `sdkconfigs/<board>`. The
generated `sdkconfig_<board>` files are local and not tracked: put lasting
changes in `sdkconfigs/`.

## Using the REPL

Connect to the console with any serial terminal (115200 baud for UART), or
run scripts with `mpremote` or `pyboard.py`:

```sh
python3 micropython/tools/pyboard.py -d /dev/ttyACM0 script.py
```

Opening the Tanmatsu's USB Serial/JTAG port can reset the device.

At startup, the REPL shows the BadgePython version and the board:

```
BadgePython v1.2.3 for Tanmatsu
Type "help()" for more information.
>>>
```

The version is the application version (`esp_app_get_description()`). The
MicroPython version is in `sys.version` and `sys.implementation`, and
`os.uname()` shows both.

On every (soft) reset, `/int/boot.py` and then `/int/main.py` run if they
exist. `import` searches `''`, `.frozen` (modules built into the firmware),
`/int` and `/int/lib`.

### The on-screen REPL

On the boards marked in the table above (option
`MICROPYTHON_DISPLAY_CONSOLE`), the REPL is also shown on the display.
Everything printed goes to both the display and the serial console.

- On boards with a keyboard, key presses are REPL input while the REPL (or
  `input()`) waits for input. While Python code runs, keys go to Python
  (`bsp.input_add_listener()`, `bsp.input_get_event()`), except Ctrl-C,
  which interrupts the code.
- The console draws into its own buffer. When Python shows its own image
  with `bsp.display_blit()`, the console stops drawing so the image stays
  on screen; typing at the `>>>` prompt (or a soft reset) brings the console
  back.

### Starting an app instead of the REPL

`mp_repl_start_module(paths, num_paths, module)` (in
`components/python/include/mp_repl.h`) starts a Python app instead of the
REPL: it adds the given directories to `sys.path` and imports `module`, which
runs a package's `__init__.py`. `start_python_app_example()` in
`main/main.c` shows how.

## Examples

Draw on the display:

```python
import bsp, pax

pax.background(0xFF000000)
pax.draw_rect(0xFFFF0000, 10, 10, 100, 50)
pax.draw_text(0xFFFFFFFF, pax.FONT_SAIRA_REGULAR, 24, 10, 80, "Hello")
bsp.display_blit()
```

React to input:

```python
import bsp

def on_nav(event):
    print(event["key"], event["state"])

bsp.input_add_listener(bsp.INPUT_EVENT_TYPE_NAVIGATION, on_nav)
```

Fetch a web page:

```python
import radio, requests

radio.wifi_connect_try_all()          # uses the WiFi networks stored on the badge
r = requests.get("https://example.com/")
print(r.status_code, len(r.text))
```

## Development

| Path | Contents |
| --- | --- |
| `micropython/` | The MicroPython submodule. Don't edit it. |
| `build_python.sh` | Generates `components/python/micropython`: runs MicroPython's embed port build, copies the extra upstream sources it lists, scans our own sources for qstrs and `MP_REGISTER_MODULE()`, freezes the packages from `manifest.py`, and patches the REPL banner. |
| `components/python/manifest.py` | Python packages frozen into the firmware (`requests`, `ssl`). |
| `components/python/modules/` | The Python modules: one `.c` file per module (or per part of `bsp`). Every `.c` file in it is built. |
| `components/python/port/` | `mpconfigport.h`, the console (`mphal_console.c`), the on-screen REPL (`display_console.c`), timing (`mphal_esp.c`), files and paths (`port_stubs.c`, `port_path.c`). |
| `components/python/repl/mp_repl.c` | The REPL task: heap, soft reset loop, banner. |
| `components/radio_protocol/` | Clients for the radio co-processor's system and IR services (esp-hosted custom data), used by `main.c` and the `radio` module. |
| `main/main.c` | Hardware setup (including the global event handler for SD card, audio jack and volume keys), then starts the REPL. |
| `docs/` | Module documentation. |

### Bluetooth

The firmware brings up the NimBLE Bluetooth LE host in `main/main.c`, after
the WiFi link. If you don't need BLE, disable Bluetooth in `sdkconfigs/<board>`
(`CONFIG_BT_ENABLED=n`) and remove the BLE code from `main/main.c` and `bt`
from `main/CMakeLists.txt`. Don't just remove the `ble_init()` call while
leaving NimBLE enabled: on boards where Bluetooth runs on a co-processor
(such as Tanmatsu's ESP32-C6), the co-processor can send Bluetooth traffic
as soon as the link is up, and the firmware crashes if the NimBLE host was
never started.

## License

BadgePython is released under the [MIT license](LICENSE).

- Copyright (c) 2027 Nicolai Electronics
- MicroPython: Copyright (c) 2013-2026 Damien P. George, also under the MIT
  license (see [`micropython/LICENSE`](micropython/LICENSE))

The components BadgePython is built with, such as ESP-IDF, the badge BSP,
PAX and micropython-lib, keep their own licenses.
