# `errno`: error numbers

Network and file errors raise `OSError`. The error number is in the
exception's `errno` attribute (the same as `e.args[0]`). The `errno` module
has names for these numbers, so you can check which error happened.

```python
import errno

try:
    open("/int/does-not-exist.txt")
except OSError as e:
    if e.errno == errno.ENOENT:
        print("No such file")
```

## Constants

The values are the ones ESP-IDF (newlib and lwIP) uses.

| Name | Meaning |
| --- | --- |
| `EPERM` | Operation not permitted |
| `ENOENT` | No such file or directory |
| `EIO` | Input/output error |
| `EBADF` | Bad file descriptor (for example, a closed socket) |
| `EAGAIN` | Try again: a non-blocking operation has no data yet |
| `ENOMEM` | Out of memory |
| `EACCES` | Permission denied |
| `EBUSY` | Device or resource busy |
| `EEXIST` | File exists |
| `ENODEV` | No such device |
| `EISDIR` | Is a directory |
| `EINVAL` | Invalid argument |
| `EOPNOTSUPP` | Operation not supported |
| `EADDRINUSE` | Address already in use |
| `ECONNABORTED` | Connection aborted |
| `ECONNRESET` | Connection reset by the other side |
| `ENOBUFS` | No buffer space available |
| `ENOTCONN` | Socket is not connected |
| `ETIMEDOUT` | Timed out (for example, a socket with `settimeout()`) |
| `EHOSTUNREACH` | Host unreachable |
| `EALREADY` | Operation already in progress |
| `EINPROGRESS` | Operation in progress (for example, a non-blocking `connect()`) |

```python
import errno

print("ETIMEDOUT =", errno.ETIMEDOUT)
print("EAGAIN =", errno.EAGAIN)
```

## `errno.errorcode`

A dictionary that maps error numbers to their names.

```python
import errno

print(errno.errorcode[errno.ETIMEDOUT])   # ETIMEDOUT
try:
    open("/int/does-not-exist.txt")
except OSError as e:
    print("error:", errno.errorcode.get(e.errno, e.errno))
```

## Example: a socket timeout

```python
import errno, radio, socket

if not radio.wifi_connection_is_connected():
    radio.wifi_connect_try_all()
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("0.0.0.0", 5005))
s.settimeout(0.5)
try:
    s.recv(64)
except OSError as e:
    if e.errno == errno.ETIMEDOUT:
        print("Nothing received within 0.5 s")
finally:
    s.close()
```
