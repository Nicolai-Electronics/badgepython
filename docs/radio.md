# `radio`: WiFi connections

The `radio` module connects the device to WiFi networks. It doesn't store
networks itself: it uses the networks saved on the device (in NVS, in
numbered slots) by the launcher. Once connected, use the
[`socket`](socket.md) module to talk to the network.

The firmware starts the radio and the WiFi stack at boot, but doesn't
connect to a network. Call `radio.wifi_connect_try_all()` first.

On Tanmatsu, WiFi runs on the separate ESP32-C6 radio chip. On MCH2022,
WiFi is built into the ESP32.

## Errors

- Functions that ask a question or wait for an outcome return `False` or
  `None` when the answer is "no".
- Functions that perform an action raise `OSError` when they can't, for
  example `OSError: radio error 4354 (ESP_ERR_NVS_NOT_FOUND)` for an empty
  slot.
- All waits can be interrupted with Ctrl-C.

## Functions

### `radio.radio_available()`

Returns `True` if the radio was started at boot. On Tanmatsu this only
means that the link to the ESP32-C6 was set up, not that the chip
answered.

```python
import radio

if radio.radio_available():
    print("Radio is available")
else:
    print("This device has no working radio")
```

### `radio.wifi_connect_try_all()`

Tries every stored network in slot order, up to three rounds, and returns
`True` as soon as one connects. Returns `False` if none of them connected.
Each attempt takes up to 15 seconds, so this can take a while. Raises
`OSError` if there is no radio at all.

```python
import radio

if radio.wifi_connect_try_all():
    print("Connected:", radio.wifi_get_ip_info())
else:
    print("Could not connect to any stored network")
```

### `radio.wifi_connection_connect(index, max_retries)`

Starts connecting to the network stored in slot `index`
(0 to `WIFI_SETTINGS_MAX - 1`) and returns immediately. `max_retries` is
how often to reconnect after the connection drops, from 0 to 255;
`WIFI_INFINITE_RETRIES` (255) means "keep trying forever". Use
`wifi_connection_await()` to wait for the result.

Raises `OSError` with `ESP_ERR_NVS_NOT_FOUND` if the slot is empty, and
`ValueError` if a value is out of range.

```python
import radio

for slot in range(8):
    try:
        radio.wifi_connection_connect(slot, 3)
    except OSError:
        continue   # empty slot
    if radio.wifi_connection_await(20000):
        print("Connected using slot", slot)
        break
    print("Slot", slot, "did not connect")
```

### `radio.wifi_connection_disconnect()`

Disconnects from the network, or cancels a connection attempt in progress.

The example disconnects WiFi and then reconnects.

```python
import radio

radio.wifi_connection_disconnect()
print("connected:", radio.wifi_connection_is_connected())   # False
radio.wifi_connect_try_all()
print("connected:", radio.wifi_connection_is_connected())   # True
```

### `radio.wifi_connection_await(max_delay_ms)`

Waits until the attempt started by `wifi_connection_connect()` succeeds
(`True`) or fails (`False`), for at most `max_delay_ms` milliseconds.
Returns `False` on a timeout. `0` means wait without a time limit. Returns
`False` straight away when no attempt is in progress.

```python
import radio

radio.wifi_connect_try_all()
if radio.wifi_connection_await(5000):
    print("Connection is up")
```

### `radio.wifi_connection_is_connected()`

Returns `True` if the device is connected to a network and has an IP
address.

```python
import radio

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
print("connected:", radio.wifi_connection_is_connected())
```

### `radio.wifi_get_ip_info()`

Returns `(ip, netmask, gateway)` as strings, or `None` when not
connected.

```python
import radio

radio.wifi_connect_try_all()
info = radio.wifi_get_ip_info()
if info:
    ip, netmask, gateway = info
    print("IP address:", ip)
    print("Netmask:   ", netmask)
    print("Gateway:   ", gateway)
```

## Constants

| Name | Value | Meaning |
| --- | --- | --- |
| `WIFI_INFINITE_RETRIES` | 255 | Pass as `max_retries` to keep reconnecting forever. |
| `WIFI_SETTINGS_MAX` | 255 | Number of network slots. |

```python
import radio

print(radio.WIFI_SETTINGS_MAX, "slots")
try:
    radio.wifi_connection_connect(0, radio.WIFI_INFINITE_RETRIES)
except OSError as e:
    print("slot 0:", e)
```

## The radio co-processor

On boards whose radio is a separate chip reached through esp-hosted (the
ESP32-C6 on Tanmatsu), the radio firmware also offers a system service
(information, configuration and the radio's own NVS storage) and an
infrared transmitter. On other boards these functions raise
`OSError: radio error 262 (ESP_ERR_NOT_SUPPORTED)`. Each call waits up to 2
seconds for the radio's answer and raises `ESP_ERR_TIMEOUT` if there is
none; when the radio rejects a request, they raise `ESP_FAIL`.

### `radio.system_get_information()`

Returns a dict with information about the radio firmware: `firmware_name`,
`firmware_version`, `firmware_build_date`, `firmware_build_time`,
`firmware_idf_version` (all str), `firmware_sha256` (bytes),
`board_revision` (int) and `country_code` (a 2-letter str, or `""` if it
isn't set).

```python
import radio

info = radio.system_get_information()
print(info["firmware_name"], info["firmware_version"], "board revision", info["board_revision"])
```

### `radio.system_set_configuration(board_revision, country_code)`

Sets the board revision (0–255) and the 2-letter country code that the
radio firmware uses.

The example changes the radio's stored configuration.

<!-- not run in tests: changes the radio's configuration -->
```python
import radio

info = radio.system_get_information()
radio.system_set_configuration(info["board_revision"], "NL")
```

### `radio.system_nvs_list(namespace, key_filter="", type=SYSTEM_NVS_TYPE_ANY, offset=0)`

Lists the keys stored in a namespace of the radio's NVS, as `(key, type)`
tuples. `key_filter` and `type` limit the list. One call returns at most 25
entries; pass `offset` to get the next ones.

```python
import radio

for key, kind in radio.system_nvs_list("phy"):
    print(key, kind)
```

### `radio.system_nvs_read(namespace, key, type)`

Reads a value from the radio's NVS: an int for the integer types, a str for
`SYSTEM_NVS_TYPE_STRING` and bytes for `SYSTEM_NVS_TYPE_BLOB`. `type` must
be the value's actual type; the radio rejects `SYSTEM_NVS_TYPE_ANY` here.

```python
import radio

mac = radio.system_nvs_read("phy", "cal_mac", radio.SYSTEM_NVS_TYPE_BLOB)
print("calibration MAC:", ":".join("%02x" % b for b in mac))
```

### `radio.system_nvs_write(namespace, key, type, value)`

Stores a value in the radio's NVS. `value` is an int for the integer types,
a str for `SYSTEM_NVS_TYPE_STRING`, and bytes for `SYSTEM_NVS_TYPE_BLOB`.
Namespaces and keys are at most 15 characters long.

```python
import radio

radio.system_nvs_write("example", "count", radio.SYSTEM_NVS_TYPE_UINT32, 42)
radio.system_nvs_write("example", "name", radio.SYSTEM_NVS_TYPE_STRING, "badge")
print(radio.system_nvs_read("example", "count", radio.SYSTEM_NVS_TYPE_UINT32))
print(radio.system_nvs_read("example", "name", radio.SYSTEM_NVS_TYPE_STRING))
radio.system_nvs_delete("example", "count", radio.SYSTEM_NVS_TYPE_UINT32)
radio.system_nvs_delete("example", "name", radio.SYSTEM_NVS_TYPE_STRING)
```

### `radio.system_nvs_delete(namespace, key, type)`

Deletes a value from the radio's NVS. `type` must be the value's actual
type.

```python
import radio

radio.system_nvs_write("example", "temp", radio.SYSTEM_NVS_TYPE_BLOB, b"\x01\x02")
radio.system_nvs_delete("example", "temp", radio.SYSTEM_NVS_TYPE_BLOB)
print(radio.system_nvs_list("example"))   # []
```

### NVS value types

`SYSTEM_NVS_TYPE_UINT8`, `SYSTEM_NVS_TYPE_INT8`, `SYSTEM_NVS_TYPE_UINT16`,
`SYSTEM_NVS_TYPE_INT16`, `SYSTEM_NVS_TYPE_UINT32`, `SYSTEM_NVS_TYPE_INT32`,
`SYSTEM_NVS_TYPE_UINT64`, `SYSTEM_NVS_TYPE_INT64`, `SYSTEM_NVS_TYPE_STRING`,
`SYSTEM_NVS_TYPE_BLOB`, and `SYSTEM_NVS_TYPE_ANY` (only for
`system_nvs_list()`).

```python
import radio

print(radio.SYSTEM_NVS_TYPE_UINT8, radio.SYSTEM_NVS_TYPE_INT8, radio.SYSTEM_NVS_TYPE_UINT16,
      radio.SYSTEM_NVS_TYPE_INT16, radio.SYSTEM_NVS_TYPE_UINT32, radio.SYSTEM_NVS_TYPE_INT32,
      radio.SYSTEM_NVS_TYPE_UINT64, radio.SYSTEM_NVS_TYPE_INT64, radio.SYSTEM_NVS_TYPE_STRING,
      radio.SYSTEM_NVS_TYPE_BLOB, radio.SYSTEM_NVS_TYPE_ANY)
```

### `radio.ir_get_supported()`

Returns `True` if the radio firmware has the infrared service, `False` if it
rejects the request. With radio firmware 3.4.0 this currently raises
`OSError` with `ESP_ERR_INVALID_SIZE`: the radio's answer is larger than the
client expects.

```python
import radio

try:
    print("IR supported:", radio.ir_get_supported())
except OSError as e:
    print("could not ask:", e)
```

### `radio.ir_set_config(frequency_hz, duty_cycle)`

Sets the infrared carrier frequency in Hz and its duty cycle in percent
(0–100). Most remote controls use 38000 Hz and about 33%.

```python
import radio

radio.ir_set_config(38000, 33)
```

### `radio.ir_send_nec(address, command)`

Sends a code with the NEC infrared protocol, used by many remote controls.
`address` and `command` are 16-bit values.

```python
import radio

radio.ir_set_config(38000, 33)
radio.ir_send_nec(0x00FF, 0x0045)
```
