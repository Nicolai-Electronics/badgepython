# `select`: waiting for sockets and the console

The `select` module waits until one or more streams (sockets, or the
console through `sys.stdin`) are ready to read or write. It is MicroPython's
standard `select` module.

Ctrl-C interrupts a wait.

## `select.poll()`

Returns a new poll object. Register the streams you want to watch with it,
then call `poll()` or `ipoll()` to wait.

```python
import select, sys

p = select.poll()
p.register(sys.stdin, select.POLLIN)
print(p)
```

### `poll.register(obj, eventmask=POLLIN | POLLOUT)`

Starts watching `obj` for the events in `eventmask`. Registering the same
object again changes its event mask.

```python
import radio, select, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("0.0.0.0", 5010))
p = select.poll()
p.register(s, select.POLLIN)
print(p.poll(100))   # [] - nothing received within 100 ms
s.close()
```

### `poll.unregister(obj)`

Stops watching `obj`.

```python
import radio, select, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
p = select.poll()
p.register(s, select.POLLIN)
p.unregister(s)
print(p.poll(0))   # [] - nothing is watched
s.close()
```

### `poll.modify(obj, eventmask)`

Changes the events watched for an object that is already registered.

```python
import radio, select, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
p = select.poll()
p.register(s, select.POLLIN)
p.modify(s, select.POLLOUT)
print(p.poll(100))   # the socket can be written to straight away
s.close()
```

### `poll.poll(timeout=-1)`

Waits until at least one registered object is ready, or until `timeout`
milliseconds have passed (`-1` waits forever). Returns a list of
`(obj, event)` tuples. The events can include `POLLERR` and `POLLHUP` even
if you didn't register for them.

The example sends a UDP packet to its own socket, so the socket becomes
readable.

```python
import radio, select, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
ip = radio.wifi_get_ip_info()[0]
rx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
rx.bind(("0.0.0.0", 5011))
tx = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

p = select.poll()
p.register(rx, select.POLLIN)
print("before:", p.poll(200))
tx.sendto(b"ping", (ip, 5011))
for obj, event in p.poll(1000):
    if event & select.POLLIN:
        print("readable:", obj.recv(16))
rx.close()
tx.close()
```

### `poll.ipoll(timeout=-1, flags=0)`

Like `poll()`, but returns an iterator that reuses one tuple, so it doesn't
allocate memory. With `flags=1`, an object that becomes ready is reported
only once, until you `modify()` it again.

```python
import radio, select, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
p = select.poll()
p.register(s, select.POLLOUT)
for obj, event in p.ipoll(100):
    print("writable:", event & select.POLLOUT != 0)
s.close()
```

## `select.select(rlist, wlist, xlist[, timeout])`

The traditional interface. Waits until objects in `rlist` can be read,
objects in `wlist` can be written, or objects in `xlist` have an error.
`timeout` is in seconds; without it, the call waits forever. Returns three
lists with the ready objects.

```python
import radio, select, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("0.0.0.0", 5012))
r, w, x = select.select([s], [s], [], 0.5)
print("readable:", len(r), "writable:", len(w))
s.close()
```

## Polling the console

`sys.stdin` can be polled too. The example waits up to 2 seconds for a key
press on the serial console.

<!-- not run in tests: waits for a key press -->
```python
import select, sys

p = select.poll()
p.register(sys.stdin, select.POLLIN)
if p.poll(2000):
    print("you typed:", sys.stdin.read(1))
else:
    print("no key pressed")
```

## Constants

| Name | Meaning |
| --- | --- |
| `POLLIN` | Data can be read. |
| `POLLOUT` | Data can be written. |
| `POLLERR` | An error occurred (always reported). |
| `POLLHUP` | The connection was closed (always reported). |

```python
import select

print(select.POLLIN, select.POLLOUT, select.POLLERR, select.POLLHUP)
```
