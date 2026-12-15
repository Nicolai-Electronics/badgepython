# `bsp`: badge hardware

The `bsp` module gives Python access to the badge's hardware through the
badge BSP (board support package): LEDs, power, input, orientation sensors
and the display. Function names follow the BSP's C functions without the
`bsp_` prefix: `bsp_power_get_battery_voltage()` in C is
`bsp.power_get_battery_voltage()` in Python.

Not every board has every feature. A function the board doesn't support
raises `OSError: bsp error 262 (ESP_ERR_NOT_SUPPORTED)`. The sections below
say which functions work where.

- [LEDs](#leds)
- [Power](#power)
- [Input](#input)
- [Orientation](#orientation)
- [Display](#display)
- [Device](#device)

## LEDs

Tanmatsu has 6 RGB LEDs and MCH2022 has 5. The usual way to change them is
to set pixels with `led_set_pixel*()` and then send them all at once with
`led_send()`.

On Tanmatsu, the LEDs start in automatic mode, where the system controls
them. Call `led_set_mode(False)` before setting them yourself.

### `bsp.led_get_count()`

Returns the number of LEDs.

```python
import bsp

print("This board has", bsp.led_get_count(), "LEDs")
```

### `bsp.led_set_mode(automatic)` and `bsp.led_get_mode()`

`led_set_mode(False)` gives Python control of the LEDs;
`led_set_mode(True)` gives control back to the system. `led_get_mode()`
returns `True` in automatic mode.

```python
import bsp

was_automatic = bsp.led_get_mode()
bsp.led_set_mode(False)
print("automatic mode:", bsp.led_get_mode())
bsp.led_set_mode(was_automatic)
```

### `bsp.led_set_pixel(index, color)`

Sets LED `index` (counting from 0) to `color`, an int in `0xRRGGBB` form.
The change shows after `led_send()`.

```python
import bsp

bsp.led_set_mode(False)
bsp.led_set_pixel(0, 0xFF0000)   # red
bsp.led_set_pixel(1, 0x00FF00)   # green
bsp.led_send()
```

### `bsp.led_set_pixel_rgb(index, red, green, blue)`

Sets LED `index` from separate red, green and blue values (0–255).

```python
import bsp

bsp.led_set_mode(False)
for i in range(bsp.led_get_count()):
    bsp.led_set_pixel_rgb(i, 0, 0, 64)   # dim blue
bsp.led_send()
```

### `bsp.led_set_pixel_rgbw(index, red, green, blue, white)`

Like `led_set_pixel_rgb()`, with an extra white value (0–255) for RGBW
LEDs. Tanmatsu has RGB LEDs and adds the white value to each color
channel. MCH2022 raises `OSError` with `ESP_ERR_INVALID_ARG`.

```python
import bsp

bsp.led_set_mode(False)
try:
    bsp.led_set_pixel_rgbw(0, 64, 0, 0, 32)   # red plus some white
    bsp.led_send()
except OSError as e:
    print("RGBW not supported:", e)
```

### `bsp.led_set_pixel_hsv(index, hue, saturation, value)`

Sets LED `index` from a hue, saturation and value. Saturation and value
range from 0 to 255. The hue range differs per board: 0–65535 on Tanmatsu
and 0–360 on MCH2022.

```python
import bsp, sys

full_circle = 360 if "MCH2022" in sys.implementation._machine else 65536
bsp.led_set_mode(False)
count = bsp.led_get_count()
for i in range(count):
    bsp.led_set_pixel_hsv(i, i * full_circle // count, 255, 64)   # a rainbow
bsp.led_send()
```

### `bsp.led_send()`

Sends the pixels set with `led_set_pixel*()` to the LEDs.

```python
import bsp, time

bsp.led_set_mode(False)
for step in range(10):
    bsp.led_set_pixel(0, 0xFFFFFF if step % 2 else 0x000000)
    bsp.led_send()
    time.sleep_ms(100)
```

### `bsp.led_clear()`

Sets all pixels to off. The change shows after `led_send()`.

```python
import bsp

bsp.led_set_mode(False)
bsp.led_clear()
bsp.led_send()
```

### `bsp.led_set_brightness(percentage)` and `bsp.led_get_brightness()`

Sets or returns the overall LED brightness, 0–100%.

```python
import bsp

old = bsp.led_get_brightness()
bsp.led_set_brightness(20)
print("brightness:", bsp.led_get_brightness())
bsp.led_set_brightness(old)
```

### `bsp.led_write(data)`

Writes raw LED data straight to the LEDs: 3 bytes per LED, in the order
the LED hardware expects. This is the BSP's deprecated interface; prefer
`led_set_pixel*()` with `led_send()`.

```python
import bsp

bsp.led_set_mode(False)
bsp.led_write(bytes([0, 32, 0] * bsp.led_get_count()))
```

## Power

Battery and charger information, the USB host port's power, the radio's
power state, and powering off.

| Function | Tanmatsu | MCH2022 |
| --- | --- | --- |
| Battery information and voltages | yes | yes |
| Charging configuration, USB boost, radio state, `power_off()` | yes | no |

### `bsp.power_get_battery_information()`

Returns a dict:

| Key | Type | Meaning |
| --- | --- | --- |
| `type` | str or None | Battery type, for example `"LiPo"` |
| `power_supply_available` | bool | External power is connected |
| `battery_available` | bool | A battery is installed |
| `charging_disabled` | bool | Charging is turned off |
| `battery_charging` | bool | The battery is charging now |
| `maximum_charging_current` | int | Maximum charging current, in mA |
| `current_charging_current` | int | Charging current right now, in mA |
| `voltage` | int | Battery voltage, in mV |
| `charging_target_voltage` | int | Voltage when full, in mV |
| `remaining_percentage` | float | Estimated charge left, in % |

```python
import bsp

info = bsp.power_get_battery_information()
print("Battery:", info["type"], info["voltage"], "mV,",
      "%.0f%%" % info["remaining_percentage"])
if info["battery_charging"]:
    print("Charging at", info["current_charging_current"], "mA")
```

### `bsp.power_get_battery_voltage()`

Returns the battery voltage in mV.

```python
import bsp

print("Battery:", bsp.power_get_battery_voltage(), "mV")
```

### `bsp.power_get_system_voltage()`

Returns the system supply voltage in mV. On MCH2022 this is always
3300.

```python
import bsp

print("System:", bsp.power_get_system_voltage(), "mV")
```

### `bsp.power_get_input_voltage()`

Returns the charger input (USB) voltage in mV.

```python
import bsp

mv = bsp.power_get_input_voltage()
print("USB power:", "connected" if mv > 4000 else "not connected", mv, "mV")
```

### `bsp.power_get_charging_configuration()`

Returns `(charging_disabled, current_ma)`. Tanmatsu only.

```python
import bsp

disabled, current = bsp.power_get_charging_configuration()
print("charging", "off" if disabled else "on", "- max", current, "mA")
```

### `bsp.power_configure_charging(disable, current_ma)`

Turns charging off (`disable=True`) or on, and sets the maximum charging
current in mA. Tanmatsu only.

The example writes back the current settings, so nothing changes.

```python
import bsp

disabled, current = bsp.power_get_charging_configuration()
bsp.power_configure_charging(disabled, current)
```

### `bsp.power_get_usb_host_boost_enabled()` and `bsp.power_set_usb_host_boost_enabled(enable)`

Returns or sets whether the USB host port supplies 5 V to connected
devices. Tanmatsu only.

```python
import bsp

enabled = bsp.power_get_usb_host_boost_enabled()
print("USB host power:", enabled)
bsp.power_set_usb_host_boost_enabled(enabled)
```

### `bsp.power_get_radio_state()`

Returns the radio chip's power state, one of the `POWER_RADIO_STATE_*`
constants. Tanmatsu only.

```python
import bsp

names = {bsp.POWER_RADIO_STATE_OFF: "off",
         bsp.POWER_RADIO_STATE_BOOTLOADER: "bootloader",
         bsp.POWER_RADIO_STATE_APPLICATION: "running"}
print("radio:", names[bsp.power_get_radio_state()])
```

### `bsp.power_set_radio_state(state)`

Sets the radio chip's power state. Turning the radio off stops WiFi and
Bluetooth until you set it back to `POWER_RADIO_STATE_APPLICATION` and the
WiFi stack is restarted, which in practice means a reboot. Other values
raise `ValueError`. Tanmatsu only.

The example switches the radio off.

<!-- not run in tests: turns off WiFi until the next reboot -->
```python
import bsp

bsp.power_set_radio_state(bsp.POWER_RADIO_STATE_OFF)
print("radio:", bsp.power_get_radio_state())
```

### `bsp.power_off(enable_alarm_wakeup=False)`

Turns the device off. With `enable_alarm_wakeup=True`, the real-time
clock alarm can turn it on again. Tanmatsu only.

The example turns the device off.

<!-- not run in tests: turns the device off -->
```python
import bsp

bsp.power_off()
```

### Power constants

| Name | Value | Meaning |
| --- | --- | --- |
| `POWER_RADIO_STATE_OFF` | 0 | The radio is off. |
| `POWER_RADIO_STATE_BOOTLOADER` | 1 | The radio is in its bootloader (for flashing it). |
| `POWER_RADIO_STATE_APPLICATION` | 2 | The radio runs normally. |
| `POWER_CHARGING_FAULT_NONE` | 0 | No charging fault. |
| `POWER_CHARGING_FAULT_TEMPERATURE` | 1 | Battery temperature out of range. |
| `POWER_CHARGING_FAULT_SAFETY` | 2 | Safety timer expired. |
| `POWER_CHARGING_FAULT_INPUT` | 3 | Problem with the input power. |

```python
import bsp

print(bsp.POWER_RADIO_STATE_APPLICATION, bsp.POWER_CHARGING_FAULT_NONE)
```

## Input

Keys, buttons, keyboard text, and events such as an SD card being
inserted. You can read input in two ways:

- **Events.** The firmware reads the BSP's event queue in a background
  task. Register a listener for an event type with `input_add_listener()`,
  or poll with `input_get_event()`.
- **Current state.** `input_read_navigation_key()`, `input_read_scancode()`
  and `input_read_action()` return whether a key is down right now.

### Events

Each event is a dict with a `type` key and, depending on the type:

| `type` | Other keys |
| --- | --- |
| `INPUT_EVENT_TYPE_NAVIGATION` | `key` (an `INPUT_NAVIGATION_KEY_*` value), `state` (True when pressed), `modifiers` |
| `INPUT_EVENT_TYPE_KEYBOARD` | `ascii` (a 1-character str, or `""`), `utf8` (str), `modifiers` |
| `INPUT_EVENT_TYPE_ACTION` | `action` (an `INPUT_ACTION_TYPE_*` value), `state` |
| `INPUT_EVENT_TYPE_SCANCODE` | `scancode` (an `INPUT_SCANCODE_*` value, with `INPUT_SCANCODE_RELEASE_MODIFIER` added on release), `state` (True when pressed) |

`modifiers` is a combination of `INPUT_MODIFIER_*` flags, for example
Shift or Ctrl held down.

Each event goes to exactly one place: to the listeners for its type if
there are any (including catch-all listeners), otherwise to the queue
that `input_get_event()` reads. That queue keeps the last 32 events.

On boards with a keyboard (Tanmatsu, Hackaday 2025 and WHY2025), the REPL
is also shown on the display and can be typed into with the keyboard. While the REPL waits for input (at the `>>>` prompt, or
in `input()`), keyboard events and the matching navigation and scancode
events go to the REPL instead, and Python doesn't see them. While your code
runs, all events reach Python, except Ctrl-C, which interrupts the code.

Which event types a key produces depends on the board and the key. A
keyboard key can produce a scancode event and also a keyboard (text) or
navigation event. To find out, register a catch-all listener with
`bsp.input_add_listener(None, print)` and press the key.

### `bsp.input_add_listener(event_type, fn)`

Calls `fn(event)` for every event of `event_type`. Use `None` as the type
to get events of all types. A type can have several listeners, which are
called in the order they were added; catch-all listeners run after the
type's own listeners. An exception in a listener is printed, and the other
listeners still run.

Listeners run in the MicroPython task, between Python statements and while
the REPL waits for input. A soft reset (Ctrl-D) removes all listeners.

```python
import bsp, time

def on_navigation(event):
    print("key", event["key"], "pressed" if event["state"] else "released")

bsp.input_add_listener(bsp.INPUT_EVENT_TYPE_NAVIGATION, on_navigation)
bsp.input_inject_event({"type": bsp.INPUT_EVENT_TYPE_NAVIGATION,
                        "key": bsp.INPUT_NAVIGATION_KEY_UP, "state": True})
time.sleep_ms(100)
bsp.input_remove_listener(bsp.INPUT_EVENT_TYPE_NAVIGATION, on_navigation)
```

### `bsp.input_remove_listener(event_type, fn=None)`

Removes listener `fn` for `event_type`, or all listeners for that type if
`fn` is left out. Raises `ValueError` if `fn` isn't registered for that
type.

```python
import bsp

bsp.input_add_listener(None, print)
bsp.input_add_listener(bsp.INPUT_EVENT_TYPE_ACTION, print)
bsp.input_remove_listener(None, print)
bsp.input_remove_listener(bsp.INPUT_EVENT_TYPE_ACTION)   # removes all action listeners
```

### `bsp.input_set_callback(fn)`

Makes `fn` the only catch-all listener. `bsp.input_set_callback(None)`
removes all catch-all listeners. This is a shortcut for
`input_remove_listener(None)` followed by `input_add_listener(None, fn)`.

```python
import bsp, time

bsp.input_set_callback(lambda event: print("event:", event))
bsp.input_inject_event({"type": bsp.INPUT_EVENT_TYPE_ACTION,
                        "action": bsp.INPUT_ACTION_TYPE_SD_CARD, "state": True})
time.sleep_ms(100)
bsp.input_set_callback(None)
```

### `bsp.input_get_event(timeout_ms=0)`

Returns the next event that has no listener, or `None` if none arrives
within `timeout_ms` milliseconds. `0` checks without waiting; a negative
value or `None` waits forever. Ctrl-C interrupts the wait, and listeners
keep running while it waits.

```python
import bsp

bsp.input_inject_event({"type": bsp.INPUT_EVENT_TYPE_KEYBOARD, "ascii": "a"})
event = bsp.input_get_event(500)
print(event)   # {'ascii': 'a', 'type': 2, 'utf8': 'a', 'modifiers': 0}

print("Press a key within 2 seconds...")
event = bsp.input_get_event(2000)
print("got:", event)
```

### `bsp.input_clear_events()`

Throws away all events waiting for `input_get_event()`.

```python
import bsp

bsp.input_inject_event({"type": bsp.INPUT_EVENT_TYPE_ACTION, "action": 1, "state": True})
bsp.input_clear_events()
print(bsp.input_get_event(100))   # None
```

### `bsp.input_dropped_events()`

Returns how many events were thrown away because nobody read them in time
(the event queues hold 32 events each), and resets the count.

```python
import bsp, time

for i in range(40):
    bsp.input_inject_event({"type": bsp.INPUT_EVENT_TYPE_ACTION, "action": 1, "state": True})
time.sleep_ms(100)
print("dropped:", bsp.input_dropped_events())   # about 8
bsp.input_clear_events()
```

### `bsp.input_inject_event(event)`

Adds an event to the BSP's event queue, as if it came from the hardware.
`event` is a dict in the same form as the events above; missing keys
default to 0, `False` or `""`. Useful for testing input handling without
pressing keys. On Hackaday 2025 this raises `OSError` with `ESP_ERR_INVALID_ARG`:
its BSP doesn't implement event injection yet.

```python
import bsp

bsp.input_inject_event({"type": bsp.INPUT_EVENT_TYPE_KEYBOARD, "ascii": "x",
                        "modifiers": bsp.INPUT_MODIFIER_SHIFT_L})
print(bsp.input_get_event(500))
```

### `bsp.input_read_navigation_key(key)`

Returns `True` if navigation key `key` is pressed right now.

```python
import bsp

if bsp.input_read_navigation_key(bsp.INPUT_NAVIGATION_KEY_UP):
    print("Up is pressed")
else:
    print("Up is not pressed")
```

### `bsp.input_read_scancode(scancode)`

Returns `True` if the keyboard key with scancode `scancode` is pressed
right now. Tanmatsu only.

```python
import bsp

print("Space pressed:", bsp.input_read_scancode(bsp.INPUT_SCANCODE_SPACE))
```

### `bsp.input_read_action(action)`

Returns the current state of an action, for example whether an SD card
is inserted (Tanmatsu) or whether the FPGA is configured (MCH2022).

```python
import bsp

print("SD card inserted:", bsp.input_read_action(bsp.INPUT_ACTION_TYPE_SD_CARD))
print("Headphones plugged in:", bsp.input_read_action(bsp.INPUT_ACTION_TYPE_AUDIO_JACK))
```

### `bsp.input_needs_on_screen_keyboard()`

Returns `True` if the board has no keyboard, so apps should show an
on-screen keyboard for text input. `False` on Tanmatsu, `True` on
MCH2022.

```python
import bsp

if bsp.input_needs_on_screen_keyboard():
    print("No keyboard: show an on-screen keyboard")
```

### `bsp.input_get_backlight_brightness()` and `bsp.input_set_backlight_brightness(percentage)`

Returns or sets the keyboard backlight brightness, 0–100%. Tanmatsu only.

```python
import bsp

old = bsp.input_get_backlight_brightness()
bsp.input_set_backlight_brightness(100)
print("keyboard backlight:", bsp.input_get_backlight_brightness(), "%")
bsp.input_set_backlight_brightness(old)
```

### `bsp.input_get_touch_coordinates(max_count=10)`

Returns a list of `(x, y, strength)` tuples, one per finger touching the
screen. Neither Tanmatsu nor MCH2022 has a touch screen, so on these boards
it raises `ESP_ERR_NOT_SUPPORTED`.

```python
import bsp

try:
    for x, y, strength in bsp.input_get_touch_coordinates():
        print("touch at", x, y)
except OSError as e:
    print("no touch screen:", e)
```

### `bsp.input_get_queue()`

Returns the BSP event queue's handle as a number. It is only useful for
passing to C code: the firmware's input task reads this queue, so don't
read from it yourself.

```python
import bsp

print(hex(bsp.input_get_queue()))
```

### Input constants

Event types:

```text
INPUT_EVENT_TYPE_NONE    INPUT_EVENT_TYPE_NAVIGATION    INPUT_EVENT_TYPE_KEYBOARD
INPUT_EVENT_TYPE_ACTION    INPUT_EVENT_TYPE_SCANCODE
```

Navigation keys (`key` in navigation events, and `input_read_navigation_key()`):

```text
INPUT_NAVIGATION_KEY_NONE    INPUT_NAVIGATION_KEY_ESC    INPUT_NAVIGATION_KEY_LEFT
INPUT_NAVIGATION_KEY_RIGHT    INPUT_NAVIGATION_KEY_UP    INPUT_NAVIGATION_KEY_DOWN
INPUT_NAVIGATION_KEY_HOME    INPUT_NAVIGATION_KEY_END    INPUT_NAVIGATION_KEY_PGUP
INPUT_NAVIGATION_KEY_PGDN    INPUT_NAVIGATION_KEY_MENU    INPUT_NAVIGATION_KEY_START
INPUT_NAVIGATION_KEY_SELECT    INPUT_NAVIGATION_KEY_RETURN    INPUT_NAVIGATION_KEY_SUPER
INPUT_NAVIGATION_KEY_TAB    INPUT_NAVIGATION_KEY_BACKSPACE    INPUT_NAVIGATION_KEY_SPACE_L
INPUT_NAVIGATION_KEY_SPACE_M    INPUT_NAVIGATION_KEY_SPACE_R    INPUT_NAVIGATION_KEY_F1
INPUT_NAVIGATION_KEY_F2    INPUT_NAVIGATION_KEY_F3    INPUT_NAVIGATION_KEY_F4
INPUT_NAVIGATION_KEY_F5    INPUT_NAVIGATION_KEY_F6    INPUT_NAVIGATION_KEY_F7
INPUT_NAVIGATION_KEY_F8    INPUT_NAVIGATION_KEY_F9    INPUT_NAVIGATION_KEY_F10
INPUT_NAVIGATION_KEY_F11    INPUT_NAVIGATION_KEY_F12    INPUT_NAVIGATION_KEY_GAMEPAD_A
INPUT_NAVIGATION_KEY_GAMEPAD_B    INPUT_NAVIGATION_KEY_GAMEPAD_X    INPUT_NAVIGATION_KEY_GAMEPAD_Y
INPUT_NAVIGATION_KEY_JOYSTICK_PRESS    INPUT_NAVIGATION_KEY_VOLUME_UP    INPUT_NAVIGATION_KEY_VOLUME_DOWN
```

Actions (`action` in action events, and `input_read_action()`):

```text
INPUT_ACTION_TYPE_NONE    INPUT_ACTION_TYPE_SD_CARD    INPUT_ACTION_TYPE_AUDIO_JACK
INPUT_ACTION_TYPE_POWER_BUTTON    INPUT_ACTION_TYPE_FPGA_CDONE    INPUT_ACTION_TYPE_PMIC_FAULT
```

Modifiers (flags combined in `modifiers`). The ones without `_L` or `_R`
cover both sides of the keyboard:

```text
INPUT_MODIFIER_CAPSLOCK    INPUT_MODIFIER_SHIFT_L    INPUT_MODIFIER_SHIFT_R
INPUT_MODIFIER_SHIFT    INPUT_MODIFIER_UPPERCASE    INPUT_MODIFIER_CTRL_L
INPUT_MODIFIER_CTRL_R    INPUT_MODIFIER_CTRL    INPUT_MODIFIER_ALT_L
INPUT_MODIFIER_ALT_R    INPUT_MODIFIER_ALT    INPUT_MODIFIER_SUPER_L
INPUT_MODIFIER_SUPER_R    INPUT_MODIFIER_SUPER    INPUT_MODIFIER_FUNCTION
```

Scancodes (`scancode` in scancode events, and `input_read_scancode()`) are
the PC keyboard key codes. The `ESCAPED_` ones are extended keys, such as
`INPUT_SCANCODE_ESCAPED_GREY_UP` for the arrow up key.
`INPUT_SCANCODE_RELEASE_MODIFIER` is added to a scancode when the key is
released, and `INPUT_NUM_SCANCODES` is the number of scancodes:

```text
INPUT_SCANCODE_NONE    INPUT_SCANCODE_ESC    INPUT_SCANCODE_1
INPUT_SCANCODE_2    INPUT_SCANCODE_3    INPUT_SCANCODE_4
INPUT_SCANCODE_5    INPUT_SCANCODE_6    INPUT_SCANCODE_7
INPUT_SCANCODE_8    INPUT_SCANCODE_9    INPUT_SCANCODE_0
INPUT_SCANCODE_MINUS    INPUT_SCANCODE_EQUAL    INPUT_SCANCODE_BACKSPACE
INPUT_SCANCODE_TAB    INPUT_SCANCODE_Q    INPUT_SCANCODE_W
INPUT_SCANCODE_E    INPUT_SCANCODE_R    INPUT_SCANCODE_T
INPUT_SCANCODE_Y    INPUT_SCANCODE_U    INPUT_SCANCODE_I
INPUT_SCANCODE_O    INPUT_SCANCODE_P    INPUT_SCANCODE_LEFTBRACE
INPUT_SCANCODE_RIGHTBRACE    INPUT_SCANCODE_ENTER    INPUT_SCANCODE_LEFTCTRL
INPUT_SCANCODE_A    INPUT_SCANCODE_S    INPUT_SCANCODE_D
INPUT_SCANCODE_F    INPUT_SCANCODE_G    INPUT_SCANCODE_H
INPUT_SCANCODE_J    INPUT_SCANCODE_K    INPUT_SCANCODE_L
INPUT_SCANCODE_SEMICOLON    INPUT_SCANCODE_APOSTROPHE    INPUT_SCANCODE_GRAVE
INPUT_SCANCODE_LEFTSHIFT    INPUT_SCANCODE_BACKSLASH    INPUT_SCANCODE_Z
INPUT_SCANCODE_X    INPUT_SCANCODE_C    INPUT_SCANCODE_V
INPUT_SCANCODE_B    INPUT_SCANCODE_N    INPUT_SCANCODE_M
INPUT_SCANCODE_COMMA    INPUT_SCANCODE_DOT    INPUT_SCANCODE_SLASH
INPUT_SCANCODE_RIGHTSHIFT    INPUT_SCANCODE_KPASTERISK    INPUT_SCANCODE_LEFTALT
INPUT_SCANCODE_SPACE    INPUT_SCANCODE_CAPSLOCK    INPUT_SCANCODE_F1
INPUT_SCANCODE_F2    INPUT_SCANCODE_F3    INPUT_SCANCODE_F4
INPUT_SCANCODE_F5    INPUT_SCANCODE_F6    INPUT_SCANCODE_F7
INPUT_SCANCODE_F8    INPUT_SCANCODE_F9    INPUT_SCANCODE_F10
INPUT_SCANCODE_NUMLOCK    INPUT_SCANCODE_SCROLLLOCK    INPUT_SCANCODE_KP7
INPUT_SCANCODE_KP8    INPUT_SCANCODE_KP9    INPUT_SCANCODE_KPMINUS
INPUT_SCANCODE_KP4    INPUT_SCANCODE_KP5    INPUT_SCANCODE_KP6
INPUT_SCANCODE_KPPLUS    INPUT_SCANCODE_KP1    INPUT_SCANCODE_KP2
INPUT_SCANCODE_KP3    INPUT_SCANCODE_KP0    INPUT_SCANCODE_KPDOT
INPUT_SCANCODE_SYSREQ    INPUT_SCANCODE_FN    INPUT_SCANCODE_F11
INPUT_SCANCODE_F12    INPUT_SCANCODE_ESCAPED_PREV_TRACK    INPUT_SCANCODE_ESCAPED_NEXT_TRACK
INPUT_SCANCODE_ESCAPED_KPENTER    INPUT_SCANCODE_ESCAPED_RCTRL    INPUT_SCANCODE_ESCAPED_VOLUME_MUTE
INPUT_SCANCODE_ESCAPED_CALCULATOR    INPUT_SCANCODE_ESCAPED_PLAY    INPUT_SCANCODE_ESCAPED_FAKE_LSHIFT
INPUT_SCANCODE_ESCAPED_VOLUME_DOWN    INPUT_SCANCODE_ESCAPED_VOLUME_UP    INPUT_SCANCODE_ESCAPED_KPMINUS
INPUT_SCANCODE_ESCAPED_FAKE_RSHIFT    INPUT_SCANCODE_ESCAPED_CTRL_PRTSCN    INPUT_SCANCODE_ESCAPED_RALT
INPUT_SCANCODE_ESCAPED_CTRL_BREAK    INPUT_SCANCODE_ESCAPED_GREY_HOME    INPUT_SCANCODE_ESCAPED_GREY_UP
INPUT_SCANCODE_ESCAPED_GREY_PGUP    INPUT_SCANCODE_ESCAPED_GREY_KPSLASH    INPUT_SCANCODE_ESCAPED_GREY_LEFT
INPUT_SCANCODE_ESCAPED_GREY_RIGHT    INPUT_SCANCODE_ESCAPED_GREY_END    INPUT_SCANCODE_ESCAPED_GREY_DOWN
INPUT_SCANCODE_ESCAPED_GREY_PGDN    INPUT_SCANCODE_ESCAPED_GREY_INSERT    INPUT_SCANCODE_ESCAPED_GREY_DEL
INPUT_SCANCODE_ESCAPED_LEFTMETA    INPUT_SCANCODE_ESCAPED_RIGHTMETA    INPUT_SCANCODE_ESCAPED_MENU
INPUT_SCANCODE_ESCAPED_SLEEP    INPUT_SCANCODE_ESCAPED_STOP    INPUT_SCANCODE_ESCAPED_FORWARD
INPUT_SCANCODE_ESCAPED_BACK    INPUT_SCANCODE_ESCAPED_MYCOMPUTER    INPUT_SCANCODE_ESCAPED_MAIL
INPUT_SCANCODE_ESCAPED_MEDIA    INPUT_SCANCODE_RELEASE_MODIFIER    INPUT_NUM_SCANCODES
```

```python
import bsp

def on_key(event):
    mods = event["modifiers"]
    if mods & bsp.INPUT_MODIFIER_CTRL and event["ascii"] == "q":
        print("Ctrl-Q pressed")

bsp.input_add_listener(bsp.INPUT_EVENT_TYPE_KEYBOARD, on_key)
print(bsp.INPUT_SCANCODE_A, bsp.INPUT_SCANCODE_RELEASE_MODIFIER, bsp.INPUT_NUM_SCANCODES)
bsp.input_remove_listener(bsp.INPUT_EVENT_TYPE_KEYBOARD)
```

## Orientation

The accelerometer and gyroscope. Tanmatsu only: MCH2022 has no
orientation sensor driver, so these functions raise
`ESP_ERR_NOT_SUPPORTED` there.

### `bsp.orientation_enable_accelerometer()` and `bsp.orientation_disable_accelerometer()`

Turns the accelerometer on or off.

```python
import bsp, time

bsp.orientation_enable_accelerometer()
time.sleep_ms(100)
print(bsp.orientation_get())
bsp.orientation_disable_accelerometer()
```

### `bsp.orientation_enable_gyroscope()` and `bsp.orientation_disable_gyroscope()`

Turns the gyroscope on or off.

```python
import bsp, time

bsp.orientation_enable_gyroscope()
time.sleep_ms(100)
print(bsp.orientation_get())
bsp.orientation_disable_gyroscope()
```

### `bsp.orientation_get()`

Returns `(gyro_ready, accel_ready, gyro, accel)`:

- `gyro` is `(x, y, z)` in degrees per second, or `None` if `gyro_ready`
  is `False`;
- `accel` is `(x, y, z)` in m/s², or `None` if `accel_ready` is
  `False`.

Lying still, the accelerometer measures gravity: about 9.8 m/s² in total.

```python
import bsp, time

bsp.orientation_enable_accelerometer()
bsp.orientation_enable_gyroscope()
time.sleep_ms(200)
gyro_ready, accel_ready, gyro, accel = bsp.orientation_get()
if accel_ready:
    x, y, z = accel
    print("acceleration: %.2f %.2f %.2f m/s2" % (x, y, z))
    print("total: %.2f m/s2" % ((x * x + y * y + z * z) ** 0.5))
if gyro_ready:
    print("rotation: %.1f %.1f %.1f deg/s" % gyro)
```

## Display

Backlight control, waiting for display transfers, and showing a graphics
buffer on the screen. Draw with the [`pax`](pax.md) module, then call
`display_blit()`.

| Function | Tanmatsu | MCH2022 |
| --- | --- | --- |
| `display_blit`, `display_wait`, `display_get_busy`, `display_interrupt` | yes | yes |
| Backlight | yes | no |

On MCH2022 `display_get_busy()` is always `False`, because its display
driver sends data synchronously.

### `bsp.display_blit(buf=None)`

Shows a [`pax.Buffer`](pax.md) on the whole screen. On boards that show
the REPL on the display (see the [main README](../README.md#supported-boards))
this also hides the on-screen REPL, which stops drawing so that your image stays on
the screen; typing at the `>>>` prompt (or a soft reset) shows the REPL
again.

Without a buffer, it
shows the framebuffer that `pax` draws on by default. The buffer must have
exactly the display's size, pixel type and byte order;
`pax.display_buffer()` creates one that does. Otherwise it raises
`ValueError`.

The transfer can still be running when this returns. Call
`display_wait()` before drawing into the same buffer again if you need the
screen to show exactly what you blitted.

```python
import bsp, pax

pax.background(0xFF000000)
pax.draw_text(0xFFFFFFFF, pax.FONT_SAIRA_REGULAR, 24, 10, 10, "Hello")
bsp.display_blit()
```

### `bsp.display_wait(timeout_ms)`

Waits until the transfer started by the last `display_blit()` has
finished. A negative `timeout_ms` waits forever. Raises `OSError` with
`ESP_ERR_TIMEOUT` if it takes longer, and with `ESP_ERR_INVALID_STATE` if
`display_interrupt()` woke it up first.

```python
import bsp, pax

back = pax.display_buffer()
back.background(0xFF202060)
bsp.display_blit(back)
bsp.display_wait(1000)
print("transfer done")
```

### `bsp.display_get_busy()`

Returns `True` while a display transfer is running.

```python
import bsp

bsp.display_blit()
print("busy:", bsp.display_get_busy())
bsp.display_wait(1000)
print("busy:", bsp.display_get_busy())
```

### `bsp.display_interrupt()`

Wakes up code that is waiting in `display_wait()`. It is meant for code
running in another task or a callback, to stop a wait early.

```python
import bsp

bsp.display_interrupt()
print("woke up any display_wait()")
```

### `bsp.display_get_backlight_brightness()` and `bsp.display_set_backlight_brightness(percentage)`

Returns or sets the display backlight brightness, 0–100%. Other values
raise `ValueError`. Tanmatsu only.

```python
import bsp, time

old = bsp.display_get_backlight_brightness()
bsp.display_set_backlight_brightness(30)
time.sleep_ms(500)
bsp.display_set_backlight_brightness(old)
print("backlight back at", bsp.display_get_backlight_brightness(), "%")
```

## Device

Information about the device, and restarting to the launcher.
`bsp_device_initialize()` and `bsp_device_get_initialized_without_coprocessor()`
from `bsp/device.h` aren't available in Python: the firmware initializes
the device at boot, before Python starts.

### `bsp.device_get_name()`

Returns the device's name, for example `"Tanmatsu"` or `"MCH2022 badge"`.

```python
import bsp

print("Running on a", bsp.device_get_name())
```

### `bsp.device_get_manufacturer()`

Returns the name of the device's manufacturer.

```python
import bsp

print(bsp.device_get_name(), "made by", bsp.device_get_manufacturer())
```

### `bsp.device_restart_to_launcher()`

Restarts the device into the launcher. It doesn't return.

The example restarts the device.

<!-- not run in tests: restarts the device -->
```python
import bsp

bsp.device_restart_to_launcher()
```
