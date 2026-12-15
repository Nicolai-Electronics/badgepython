# `tls`: encrypted connections (TLS)

The `tls` module adds TLS (the encryption used by HTTPS) to
[`socket`](socket.md) connections. It is MicroPython's standard `tls`
module, on top of ESP-IDF's mbedTLS library. [`requests`](requests.md)
uses it for `https://` URLs, and [`ssl`](ssl.md) offers the same features
with a CPython-style API.

Connect to WiFi first with the [`radio`](radio.md) module. Every example
below connects first if needed, so it runs on its own.

## Certificates

A client context (`PROTOCOL_TLS_CLIENT`) requires a valid server
certificate by default (`verify_mode` is `CERT_REQUIRED`, as in CPython),
so it needs trusted certificates: load the certificate of the authority
that signed the server's certificate with `load_verify_locations()`.
Otherwise the handshake fails with
`OSError: (-30336, 'SSL - No CA Chain is set, but required to operate')`.

Set `verify_mode` to `CERT_NONE` to skip the check: the connection is then
encrypted, but there is no proof that the server is who it claims to be.
The [`requests`](requests.md) and [`ssl`](ssl.md) modules do this by
default. The examples below do it too, except where they show
verification.

The firmware has no built-in set of trusted root certificates, and the
device clock isn't set, so certificate dates can't be checked either.

## `tls.SSLContext(protocol)`

Creates a context, which holds the settings for TLS connections.
`protocol` is `tls.PROTOCOL_TLS_CLIENT` to connect to a server, or
`tls.PROTOCOL_TLS_SERVER` to accept connections.

```python
import tls

client = tls.SSLContext(tls.PROTOCOL_TLS_CLIENT)
server = tls.SSLContext(tls.PROTOCOL_TLS_SERVER)
print(client, server)
```

### `SSLContext.wrap_socket(sock, *, server_side=False, do_handshake_on_connect=True, server_hostname=None)`

Turns a connected socket into a TLS socket and, unless
`do_handshake_on_connect` is `False`, performs the TLS handshake. Pass the
server's name as `server_hostname`: servers that host several sites need
it, and it is checked against the certificate when verification is on.

```python
import radio, socket, tls

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 443)[0][-1])
ctx = tls.SSLContext(tls.PROTOCOL_TLS_CLIENT)
ctx.verify_mode = tls.CERT_NONE
ss = ctx.wrap_socket(s, server_hostname="example.com")
ss.write(b"GET / HTTP/1.0\r\nHost: example.com\r\n\r\n")
print(ss.readline())   # b'HTTP/1.1 200 OK\r\n'
ss.close()
```

### `SSLContext.verify_mode`

Whether to check the other side's certificate: `tls.CERT_NONE` (don't
check), `tls.CERT_OPTIONAL` (check it if there is one) or
`tls.CERT_REQUIRED` (it must be present and valid). Client contexts start
with `CERT_REQUIRED`, server contexts with `CERT_NONE`. The example
requires a valid certificate without having loaded any trusted
certificates, so the handshake fails.

```python
import radio, socket, tls

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
ctx = tls.SSLContext(tls.PROTOCOL_TLS_CLIENT)
ctx.verify_mode = tls.CERT_REQUIRED
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 443)[0][-1])
try:
    ctx.wrap_socket(s, server_hostname="example.com")
except OSError as e:
    print("certificate not trusted:", e)
s.close()
```

### `SSLContext.load_verify_locations(cadata)`

Loads trusted certificates, as bytes in PEM or DER format. With
`verify_mode` set to `CERT_REQUIRED`, only servers whose certificate is
signed by one of them are accepted. The example loads a self-signed
certificate.

```python
import tls

CA = b"""-----BEGIN CERTIFICATE-----
MIIBZjCCAQygAwIBAgIUL8CU80zEBRyNAFg/oL4PbRIHPjAwCgYIKoZIzj0EAwIw
GDEWMBQGA1UEAwwNYmFkZ2UuZXhhbXBsZTAgFw0yNjEyMTUyMDU5MDdaGA8yMTI2
MTEyMTIwNTkwN1owGDEWMBQGA1UEAwwNYmFkZ2UuZXhhbXBsZTBZMBMGByqGSM49
AgEGCCqGSM49AwEHA0IABF9FvG4LlYgPVw566TGOt0eF7s0h6hxGMygY0R1gmE7o
Iv49xlmF0UAFRpn7xOR/l8JPtDTp2Z6iopJwh5jNYfyjMjAwMB0GA1UdDgQWBBRw
7qT9RSg5UUMgCjnzSMGNppzg0TAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMC
A0gAMEUCIQDuSYqW9/6GtCJvU9PVO1ZVxmWK6fD9ggvV2B0h91DTSAIgMuUxWQAn
eDPwImQB+foI2DnQ+WzM1o9sw2KeFmtFZp4=
-----END CERTIFICATE-----
"""

ctx = tls.SSLContext(tls.PROTOCOL_TLS_CLIENT)
ctx.load_verify_locations(CA)
ctx.verify_mode = tls.CERT_REQUIRED
print("trusted certificate loaded")
```

### `SSLContext.load_cert_chain(certfile, keyfile)`

Loads this side's own certificate and private key (as bytes, PEM or DER):
needed for a server, and for clients that must identify themselves.

```python
import tls

CERT = b"""-----BEGIN CERTIFICATE-----
MIIBZjCCAQygAwIBAgIUL8CU80zEBRyNAFg/oL4PbRIHPjAwCgYIKoZIzj0EAwIw
GDEWMBQGA1UEAwwNYmFkZ2UuZXhhbXBsZTAgFw0yNjEyMTUyMDU5MDdaGA8yMTI2
MTEyMTIwNTkwN1owGDEWMBQGA1UEAwwNYmFkZ2UuZXhhbXBsZTBZMBMGByqGSM49
AgEGCCqGSM49AwEHA0IABF9FvG4LlYgPVw566TGOt0eF7s0h6hxGMygY0R1gmE7o
Iv49xlmF0UAFRpn7xOR/l8JPtDTp2Z6iopJwh5jNYfyjMjAwMB0GA1UdDgQWBBRw
7qT9RSg5UUMgCjnzSMGNppzg0TAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMC
A0gAMEUCIQDuSYqW9/6GtCJvU9PVO1ZVxmWK6fD9ggvV2B0h91DTSAIgMuUxWQAn
eDPwImQB+foI2DnQ+WzM1o9sw2KeFmtFZp4=
-----END CERTIFICATE-----
"""
KEY = b"""-----BEGIN PRIVATE KEY-----
MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgCkgDfj2fQou49+R1
Jre9fARZJcqjuO6btAi32v7lyi+hRANCAARfRbxuC5WID1cOeukxjrdHhe7NIeoc
RjMoGNEdYJhO6CL+PcZZhdFABUaZ+8Tkf5fCT7Q06dmeoqKScIeYzWH8
-----END PRIVATE KEY-----
"""

server = tls.SSLContext(tls.PROTOCOL_TLS_SERVER)
server.load_cert_chain(CERT, KEY)
print("server certificate loaded")
```

### `SSLContext.get_ciphers()` and `SSLContext.set_ciphers(ciphers)`

`get_ciphers()` returns the names of the cipher suites the context can use.
`set_ciphers()` limits it to the given list of names.

```python
import tls

ctx = tls.SSLContext(tls.PROTOCOL_TLS_CLIENT)
ciphers = ctx.get_ciphers()
print(len(ciphers), "cipher suites, for example", ciphers[0])
ctx.set_ciphers(ciphers[:4])
```

## TLS sockets

`wrap_socket()` returns a TLS socket. It works like a normal socket for
sending and receiving.

### `read(n)`, `readinto(buf)`, `readline()` and `write(data)`

Read and write data through the encrypted connection, like the
[stream methods of sockets](socket.md#socket-methods).
(TLS sockets have no `send()`/`recv()`; those exist for DTLS only, which
this firmware doesn't include.)

```python
import radio, socket, tls

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 443)[0][-1])
ctx = tls.SSLContext(tls.PROTOCOL_TLS_CLIENT)
ctx.verify_mode = tls.CERT_NONE
ss = ctx.wrap_socket(s, server_hostname="example.com")
ss.write(b"GET / HTTP/1.0\r\nHost: example.com\r\n\r\n")
print(ss.readline())
buf = bytearray(16)
print(ss.readinto(buf), bytes(buf))
print(len(ss.read(100)))
ss.close()
```

### `setblocking(flag)`

Makes the TLS socket non-blocking (`False`) or blocking (`True`), like
`socket.setblocking()`. A non-blocking read when no data has arrived yet
raises `OSError`.

```python
import radio, socket, tls

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 443)[0][-1])
ctx = tls.SSLContext(tls.PROTOCOL_TLS_CLIENT)
ctx.verify_mode = tls.CERT_NONE
ss = ctx.wrap_socket(s, server_hostname="example.com")
ss.setblocking(False)
try:
    ss.read(10)
except OSError as e:
    print("no data yet:", e)   # nothing was requested, so nothing arrived
ss.close()
```

### `getpeercert(binary_form=False)` and `cipher()`

`getpeercert(True)` returns the other side's certificate in DER format
(bytes). `cipher()` returns the name of the cipher suite and the TLS
version in use.

```python
import radio, socket, tls

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 443)[0][-1])
ctx = tls.SSLContext(tls.PROTOCOL_TLS_CLIENT)
ctx.verify_mode = tls.CERT_NONE
ss = ctx.wrap_socket(s, server_hostname="example.com")
print("certificate:", len(ss.getpeercert(True)), "bytes")
print("cipher:", ss.cipher())
ss.close()
```

### `close()`

Closes the TLS connection and the socket under it.

```python
import radio, socket, tls

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 443)[0][-1])
ctx = tls.SSLContext(tls.PROTOCOL_TLS_CLIENT)
ctx.verify_mode = tls.CERT_NONE
ss = ctx.wrap_socket(s, server_hostname="example.com")
ss.close()
print("closed")
```

## Constants

| Name | Use |
| --- | --- |
| `PROTOCOL_TLS_CLIENT`, `PROTOCOL_TLS_SERVER` | `SSLContext()` protocol |
| `CERT_NONE`, `CERT_OPTIONAL`, `CERT_REQUIRED` | `SSLContext.verify_mode` |
| `MBEDTLS_VERSION` | The mbedTLS library version, as a string |

```python
import tls

print(tls.MBEDTLS_VERSION)
print(tls.PROTOCOL_TLS_CLIENT, tls.PROTOCOL_TLS_SERVER)
print(tls.CERT_NONE, tls.CERT_OPTIONAL, tls.CERT_REQUIRED)
```

## Limitations

- No built-in trusted root certificates; load your own with
  `load_verify_locations()`, or set `verify_mode` to `CERT_NONE`.
- Certificate dates aren't checked (the device clock isn't set).
- No DTLS (TLS over UDP).
- A TLS handshake takes a few seconds on MCH2022 (about 3 s to
  example.com).
