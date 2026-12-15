# `ssl`: CPython-style TLS

The `ssl` module is a thin wrapper around [`tls`](tls.md), with the
function names and arguments of CPython's `ssl` module, for code written
for CPython or other MicroPython ports. It is the `ssl` package from
micropython-lib, built into the firmware. It re-exports everything from
`tls` (the `tls` module itself is available as `ssl.tls`), including the
constants `PROTOCOL_TLS_CLIENT`, `PROTOCOL_TLS_SERVER`, `CERT_NONE`,
`CERT_OPTIONAL`, `CERT_REQUIRED` and `MBEDTLS_VERSION`.

Connect to WiFi first with the [`radio`](radio.md) module. Every example
below connects first if needed, so it runs on its own.

## `ssl.wrap_socket(sock, server_side=False, key=None, cert=None, cert_reqs=CERT_NONE, cadata=None, server_hostname=None, do_handshake=True)`

Turns a connected socket into a TLS socket in one call. `key` and `cert`
are this side's own key and certificate (bytes), `cert_reqs` is the
`verify_mode`, and `cadata` holds trusted certificates (see
[`tls`](tls.md#certificates)).

```python
import radio, socket, ssl

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 443)[0][-1])
ss = ssl.wrap_socket(s, server_hostname="example.com")
ss.write(b"HEAD / HTTP/1.0\r\nHost: example.com\r\n\r\n")
print(ss.readline())
ss.close()
```

## `ssl.SSLContext(protocol)`

Like [`tls.SSLContext`](tls.md#tlssslcontextprotocol), and
`load_cert_chain()` and `load_verify_locations()` also accept file names
(`certfile`, `keyfile`, `cafile`). `verify_mode` starts as `CERT_NONE`.

```python
import radio, socket, ssl

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
print("verify mode:", ctx.verify_mode == ssl.CERT_NONE)
s = socket.socket()
s.connect(socket.getaddrinfo("example.com", 443)[0][-1])
ss = ctx.wrap_socket(s, server_hostname="example.com")
ss.write(b"HEAD / HTTP/1.0\r\nHost: example.com\r\n\r\n")
print(ss.readline())
ss.close()
print(ssl.tls.MBEDTLS_VERSION, ssl.MBEDTLS_VERSION, ssl.PROTOCOL_TLS_SERVER,
      ssl.CERT_OPTIONAL, ssl.CERT_REQUIRED)
```

The example loads a certificate and key from files.

```python
import ssl

with open("/int/cert.pem", "w") as f:
    f.write("""-----BEGIN CERTIFICATE-----
MIIBZjCCAQygAwIBAgIUL8CU80zEBRyNAFg/oL4PbRIHPjAwCgYIKoZIzj0EAwIw
GDEWMBQGA1UEAwwNYmFkZ2UuZXhhbXBsZTAgFw0yNjEyMTUyMDU5MDdaGA8yMTI2
MTEyMTIwNTkwN1owGDEWMBQGA1UEAwwNYmFkZ2UuZXhhbXBsZTBZMBMGByqGSM49
AgEGCCqGSM49AwEHA0IABF9FvG4LlYgPVw566TGOt0eF7s0h6hxGMygY0R1gmE7o
Iv49xlmF0UAFRpn7xOR/l8JPtDTp2Z6iopJwh5jNYfyjMjAwMB0GA1UdDgQWBBRw
7qT9RSg5UUMgCjnzSMGNppzg0TAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMC
A0gAMEUCIQDuSYqW9/6GtCJvU9PVO1ZVxmWK6fD9ggvV2B0h91DTSAIgMuUxWQAn
eDPwImQB+foI2DnQ+WzM1o9sw2KeFmtFZp4=
-----END CERTIFICATE-----
""")
with open("/int/key.pem", "w") as f:
    f.write("""-----BEGIN PRIVATE KEY-----
MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgCkgDfj2fQou49+R1
Jre9fARZJcqjuO6btAi32v7lyi+hRANCAARfRbxuC5WID1cOeukxjrdHhe7NIeoc
RjMoGNEdYJhO6CL+PcZZhdFABUaZ+8Tkf5fCT7Q06dmeoqKScIeYzWH8
-----END PRIVATE KEY-----
""")
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain("/int/cert.pem", "/int/key.pem")
ctx.load_verify_locations(cafile="/int/cert.pem")
print("loaded from files")
```
