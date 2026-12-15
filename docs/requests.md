# `requests`: HTTP client

The `requests` module makes HTTP requests. It is the `requests` package
from [micropython-lib](https://github.com/micropython/micropython-lib/tree/master/python-ecosys/requests),
built into the firmware, and works like a small subset of the CPython
`requests` package.

Connect to WiFi first with the [`radio`](radio.md) module. Both `http://`
and `https://` URLs work. For `https://`, the connection is encrypted with
[`tls`](tls.md), but the server's certificate isn't checked.

Every example below connects first if needed, so it runs on its own.

## Functions

### `requests.get(url, **kwargs)`

Sends a GET request and returns a `Response`. The second request in the
example uses HTTPS.

```python
import radio, requests

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
r = requests.get("http://example.com/")
print(r.status_code, r.reason)
print(r.text[:60])
r = requests.get("https://example.com/")
print(r.status_code, len(r.content), "bytes over HTTPS")
```

### `requests.post(url, **kwargs)`

Sends a POST request. Pass the body as `data` (str or bytes) or as `json`
(any value that can be converted to JSON).

```python
import radio, requests

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
r = requests.post("http://httpbin.org/post", json={"badge": "hello"})
print(r.status_code)
print(r.json()["json"])   # {'badge': 'hello'}
r.close()
```

### `requests.put(url, **kwargs)`, `requests.patch(url, **kwargs)`, `requests.delete(url, **kwargs)` and `requests.head(url, **kwargs)`

Send a request with that HTTP method.

```python
import radio, requests

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
for method, func in (("PUT", requests.put), ("PATCH", requests.patch), ("DELETE", requests.delete)):
    r = func("http://httpbin.org/" + method.lower(), data="x")
    print(method, r.status_code)
    r.close()
r = requests.head("http://example.com/")
print("HEAD", r.status_code)
r.close()
```

### `requests.request(method, url, data=None, json=None, headers=None, stream=None, auth=None, timeout=None, parse_headers=True)`

Sends a request with any method. All the functions above call this one,
and accept the same keyword arguments:

- `data`: the request body, as str or bytes.
- `json`: a value to send as a JSON body.
- `headers`: a dict of extra request headers.
- `auth`: a `(user, password)` tuple for HTTP basic authentication.
- `timeout`: the socket timeout in seconds.
- `stream`: not used; responses are always read on demand.
- `parse_headers`: `False` skips storing the response headers, which saves
  memory. A function `f(line, headers)` parses each header line itself.

Redirects (status 301, 302, 303, 307 and 308) are followed automatically.

```python
import radio, requests

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
r = requests.request("GET", "http://httpbin.org/basic-auth/user/secret",
                     headers={"Accept": "application/json"},
                     auth=("user", "secret"), timeout=10)
print(r.status_code, r.json())
r.close()
```

## `Response`

### `Response.status_code` and `Response.reason`

The HTTP status code as an int, and the reason phrase as bytes.

```python
import radio, requests

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
r = requests.get("http://httpbin.org/status/404")
print(r.status_code, r.reason)   # 404 b'NOT FOUND'
r.close()
```

### `Response.headers`

A dict with the response headers.

```python
import radio, requests

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
r = requests.get("http://example.com/")
print(r.headers.get("Content-Type"))
r.close()
```

### `Response.content`, `Response.text` and `Response.json()`

The response body as bytes, as str (decoded with `Response.encoding`,
`"utf-8"` by default), or parsed from JSON. The body is read
the first time you use one of these, and then the connection is closed.

```python
import radio, requests

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
r = requests.get("http://httpbin.org/json")
data = r.json()
print(data["slideshow"]["title"])

r = requests.get("http://example.com/")
print(len(r.content), "bytes")
print(r.text.split("<title>")[1].split("</title>")[0])
```

### `Response.raw` and `Response.close()`

`raw` is a stream with a `read(n)` method (a `BodyStream` wrapping the
connection's socket) for reading the body in parts
instead of all at once, which uses less memory for large responses.
`close()` closes the connection; call it when you don't read the body.
A `Response` can also be used in a `with` statement, which closes it at
the end.

```python
import radio, requests

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
r = requests.get("http://example.com/")
total = 0
while True:
    chunk = r.raw.read(256)
    if not chunk:
        break
    total += len(chunk)
r.close()
print("read", total, "bytes in parts")

with requests.get("http://example.com/") as r:
    print(r.status_code)
```

## Limitations

- No cookies or sessions.
- The whole body is kept in memory when you use `content`, `text` or
  `json()`. The Python heap is 4 MB on Tanmatsu and 1 MB on MCH2022, so
  read very large responses through `raw`.
