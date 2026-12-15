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
