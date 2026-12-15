# MicroPython API documentation

These documents describe the Python modules built into this firmware. There
is one document per module:

| Module | Document | What it does |
| --- | --- | --- |
| `bsp` | [bsp.md](bsp.md) | The badge hardware: LEDs, power, input, orientation, display and device information. |
| `pax` | [pax.md](pax.md) | Graphics: buffers, shapes, text, images and colors (the PAX library). |
| `radio` | [radio.md](radio.md) | Connecting to WiFi networks stored on the device. |
| `socket` | [socket.md](socket.md) | TCP and UDP networking. |
| `requests` | [requests.md](requests.md) | HTTP and HTTPS requests (`requests.get()`, `requests.post()`, ...). |
| `tls` | [tls.md](tls.md) | Encrypted (TLS) connections. |
| `ssl` | [ssl.md](ssl.md) | The same, with CPython's `ssl` API. |
| `select` | [select.md](select.md) | Waiting until sockets or the console are ready. |
| `errno` | [errno.md](errno.md) | Error numbers carried by `OSError`. |
| `time` | [time.md](time.md) | Delays and millisecond/microsecond tick counters. |
| `os` | [os.md](os.md) | Files, directories and system information. |
| `nvs` | [nvs.md](nvs.md) | Storing settings in the device's flash (ESP-IDF NVS). |

The firmware also has the usual MicroPython built-in modules `sys`, `gc`,
`micropython`, `io`, `json` and `binascii`. They work as described in the
[MicroPython documentation](https://docs.micropython.org/en/latest/library/index.html).

## Supported boards

The examples were tested on the following boards. BadgePython also builds
for WHY2025, the ESP32-P4 Function EV Board and Kami; see the
[main README](../README.md#supported-boards).

- **Tanmatsu**: ESP32-P4, 800x480 display, keyboard, WiFi through the
  ESP32-C6 radio.
- **MCH2022**: ESP32, 320x240 display, buttons, built-in WiFi.
- **Hackaday 2025**: ESP32-S3, 428x142 display, keyboard, built-in WiFi.
  `bsp.input_inject_event()` doesn't work there yet (a BSP limitation), so
  the examples that use it fail on this board.

Not every board has every feature. Calling a function that the board
doesn't support raises `OSError` with the ESP-IDF error name, for example
`OSError: bsp error 262 (ESP_ERR_NOT_SUPPORTED)`. Each document says which
functions are board-specific.

## Running the examples

Every example is a complete program. Copy it into the REPL with paste mode
(press Ctrl-E, paste, then press Ctrl-D), or save it to a file and run it
with `pyboard.py` from the repository root:

```sh
python3 micropython/tools/pyboard.py -d /dev/ttyACM2 example.py
```

Use `/dev/ttyACM2` for Tanmatsu and `/dev/ttyACM0` for MCH2022.

Some examples change device state (for example, they turn off WiFi or
power off the device). Those are marked in the text before the example.

## Errors

- Hardware failures raise `OSError`, with a message such as
  `bsp error 262 (ESP_ERR_NOT_SUPPORTED)` or
  `radio error 4354 (ESP_ERR_NVS_NOT_FOUND)`.
- Bad argument values raise `ValueError` or `TypeError`.
- Network errors raise `OSError` with an `errno` value; see
  [errno.md](errno.md).
- Ctrl-C interrupts long waits such as `time.sleep()`, socket reads and
  `bsp.input_get_event()`, by raising `KeyboardInterrupt`.
