# `socket`: TCP and UDP networking

The `socket` module is MicroPython's standard socket API, on top of the
ESP-IDF network stack (lwIP). It supports IPv4 TCP and UDP. It is a port of
the socket module from MicroPython's ESP32 port.

Connect to WiFi first with the [`radio`](radio.md) module:

```python
import radio

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
print(radio.wifi_get_ip_info())
```

Every example below connects first if needed, so it runs on its own.

Blocking calls (`connect`, `accept`, `recv`, `send` and so on) can be
interrupted with Ctrl-C. A name lookup in progress (`getaddrinfo`) can't
be interrupted.

## Module functions

### `socket.socket(af=AF_INET, type=SOCK_STREAM, proto=0)`

Creates a new socket. Use `SOCK_STREAM` for TCP and `SOCK_DGRAM` for UDP.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
tcp = socket.socket()                                   # TCP
udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)  # UDP
print(tcp, udp)
tcp.close()
udp.close()
```

### `socket.getaddrinfo(host, port, af=0, type=0, proto=0, flags=0)`

Looks up a host name. Returns a list of
`(family, type, proto, canonname, (ip, port))` tuples; pass the last item
straight to `connect()` or `sendto()`. A failed lookup raises `OSError`
(for example `OSError: -202`).

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
info = socket.getaddrinfo("example.com", 80)
print(info)
addr = info[0][-1]
print("example.com is at", addr[0])
```

## Socket methods

### `socket.connect(address)`

Connects to `address`, an `(ip, port)` tuple.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 80)[0][-1])
print("connected")
s.close()
```

### `socket.send(bytes)`

Sends data and returns the number of bytes sent, which can be less than
`len(bytes)`.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 80)[0][-1])
n = s.send(b"GET / HTTP/1.0\r\nHost: example.com\r\n\r\n")
print("sent", n, "bytes")
s.close()
```

### `socket.sendall(bytes)`

Sends all of the data, retrying until everything is sent.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 80)[0][-1])
s.sendall(b"GET / HTTP/1.0\r\nHost: example.com\r\n\r\n")
print(s.recv(15))   # b'HTTP/1.1 200 OK'
s.close()
```

### `socket.recv(bufsize)`

Receives up to `bufsize` bytes. Returns `b""` when the other side has closed
the connection.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.settimeout(10)
s.connect(socket.getaddrinfo("example.com", 80)[0][-1])
s.sendall(b"GET / HTTP/1.0\r\nHost: example.com\r\n\r\n")
total = 0
while True:
    data = s.recv(512)
    if not data:
        break
    total += len(data)
print("received", total, "bytes")
s.close()
```

### `socket.sendto(bytes, address)` and `socket.recvfrom(bufsize)`

UDP: `sendto()` sends one datagram to `address`. `recvfrom()` returns
`(data, address)` for one received datagram.

The example sends a DNS query for `example.com` to 8.8.8.8 and reads the
reply.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
query = (b"\x12\x34\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00"
         b"\x07example\x03com\x00\x00\x01\x00\x01")
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.settimeout(5)
s.sendto(query, ("8.8.8.8", 53))
reply, sender = s.recvfrom(512)
print("reply from", sender, "-", len(reply), "bytes, id ok:", reply[:2] == b"\x12\x34")
s.close()
```

### `socket.bind(address)`, `socket.listen([backlog])` and `socket.accept()`

A server binds to a local `(ip, port)`, listens, and then accepts
connections. `accept()` returns `(client_socket, client_address)`.

The example connects to its own server on the same device.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
ip = radio.wifi_get_ip_info()[0]

server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(("0.0.0.0", 8080))
server.listen(1)

client = socket.socket()
client.connect((ip, 8080))
conn, addr = server.accept()
print("accepted connection from", addr)

client.send(b"hello")
print("server got", conn.recv(16))

conn.close()
client.close()
server.close()
```

### `socket.setsockopt(level, option, value)`

Sets a socket option, for example `SO_REUSEADDR` so a server can be
restarted on the same port straight away, or `TCP_NODELAY` to send small
packets without delay.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
s.close()

u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
u.close()
```

### `socket.settimeout(seconds)`

Sets a timeout for blocking calls. A call that takes longer raises
`OSError` with `errno.ETIMEDOUT`. `None` means block forever and `0` means
non-blocking.

```python
import errno, radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("0.0.0.0", 5006))
s.settimeout(1.5)
try:
    s.recv(10)
except OSError as e:
    print("timed out:", e.errno == errno.ETIMEDOUT)
s.close()
```

### `socket.setblocking(flag)`

`setblocking(False)` makes calls return straight away; they raise `OSError`
with `errno.EAGAIN` when there's no data yet. `setblocking(True)` restores
normal blocking.

```python
import errno, radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("0.0.0.0", 5007))
s.setblocking(False)
try:
    s.recv(10)
except OSError as e:
    print("no data yet:", e.errno == errno.EAGAIN)
s.close()
```

### `socket.makefile(mode="rb")`

Returns a file-like object for the socket. In MicroPython that is the socket
itself, so `read()`, `readline()` and `write()` work on it.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 80)[0][-1])
f = s.makefile("rwb")
f.write(b"GET / HTTP/1.0\r\nHost: example.com\r\n\r\n")
print("status:", f.readline())
s.close()
```

### `socket.read([size])`, `socket.readinto(buf[, nbytes])`, `socket.readline()` and `socket.write(buf)`

Stream methods. `read()` without a size reads until the connection closes;
`readinto()` reads into an existing buffer and returns the number of bytes
read; `readline()` reads up to and including a newline; `write()` sends data
and returns the number of bytes sent.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.settimeout(10)
s.connect(socket.getaddrinfo("example.com", 80)[0][-1])
s.write(b"GET / HTTP/1.0\r\nHost: example.com\r\n\r\n")
print("status:", s.readline())
buf = bytearray(32)
n = s.readinto(buf)
print("next", n, "bytes:", bytes(buf[:n]))
rest = s.read()
print("rest:", len(rest), "bytes")
s.close()
```

### `socket.fileno()`

Returns the socket's file descriptor number.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
print("fd", s.fileno())
s.close()
```

### `socket.close()`

Closes the socket. Sockets are also closed when they are garbage
collected, but close them yourself to free the connection right away.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.close()
try:
    s.send(b"x")
except OSError as e:
    print("closed socket:", e)
```

## Constants

| Name | Use |
| --- | --- |
| `AF_INET`, `AF_INET6` | Address family. Only `AF_INET` addresses can be used. |
| `SOCK_STREAM`, `SOCK_DGRAM`, `SOCK_RAW` | Socket type: TCP, UDP or raw IP. |
| `IPPROTO_IP`, `IPPROTO_TCP`, `IPPROTO_UDP` | Protocol numbers and `setsockopt()` levels. |
| `SOL_SOCKET` | `setsockopt()` level for socket options. |
| `SO_REUSEADDR`, `SO_BROADCAST`, `SO_BINDTODEVICE` | Socket options. |
| `TCP_NODELAY` | TCP option: send small packets straight away. |
| `IP_ADD_MEMBERSHIP` | IP option: join a multicast group. |
| `MSG_PEEK`, `MSG_DONTWAIT` | Flags for receiving. |

The example joins a multicast group. The option value is the group address
followed by the local interface address, 4 bytes each.

```python
import radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u.bind(("0.0.0.0", 5353))
group = bytes([224, 0, 0, 251]) + bytes([0, 0, 0, 0])
u.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, group)
print("joined 224.0.0.251")
u.close()
```

## Limitations

- No `getsockname()`, `getpeername()`, `inet_ntop()` or IPv6 addresses.
- `getaddrinfo()` can't be interrupted with Ctrl-C.
- After WiFi disconnects, `getaddrinfo()` can still return a cached result.
- No TLS (`ssl`) yet.
