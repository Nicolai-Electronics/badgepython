# `nvs`: non-volatile storage

The `nvs` module stores small values (numbers, strings and blobs of bytes)
in the device's flash, using ESP-IDF's
[NVS library](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/storage/nvs_flash.html).
Values survive reboots and reflashing the firmware. It is available on all
boards.

This is the device's own NVS. The radio co-processor's NVS on Tanmatsu is a
separate thing, reached through [`radio`](radio.md#the-radio-co-processor).

Names are the C names without the `nvs_` prefix: `nvs_open()` is
`nvs.open()`, and the functions that take an `nvs_handle_t` are methods of
the `nvs.Handle` that `nvs.open()` returns: `nvs_set_u8(handle, key, value)`
is `handle.set_u8(key, value)`. Constants drop the `NVS_` prefix.

Values are stored by namespace and key. Namespace and key names are 1 to 15
characters long. The firmware and the launcher keep their own settings in
the same partition (for example the WiFi networks in namespace `"wifi"`), so
use your own namespace.

Errors raise `OSError` with the ESP-IDF error name, for example
`nvs error 4354 (ESP_ERR_NVS_NOT_FOUND)` for a key that doesn't exist.

```python
import nvs

with nvs.open("example", nvs.READWRITE) as h:
    try:
        count = h.get_u32("runs")
    except OSError:
        count = 0          # not stored yet
    h.set_u32("runs", count + 1)
    h.commit()
    print("this example ran", count + 1, "times")
```

## Opening a namespace

### `nvs.open(namespace, open_mode)`

Opens a namespace in the default NVS partition and returns an `nvs.Handle`.
`open_mode` is `nvs.READONLY` or `nvs.READWRITE`. A namespace that doesn't
exist yet is created when opened with `READWRITE`; opening it with
`READONLY` raises `ESP_ERR_NVS_NOT_FOUND`.

Close the handle when you're done, or use it in a `with` statement, which
closes it at the end. Handles are also closed when they're garbage
collected, and on soft reset.

```python
import nvs

h = nvs.open("example", nvs.READWRITE)
h.set_str("greeting", "hello")
h.commit()
h.close()

with nvs.open("example", nvs.READONLY) as h:
    print(h.get_str("greeting"))
```

### `nvs.open_from_partition(part_name, namespace, open_mode)`

Like `nvs.open()`, in the NVS partition named `part_name`. The default
partition is `nvs.DEFAULT_PART_NAME` (`"nvs"`).

```python
import nvs

with nvs.open_from_partition(nvs.DEFAULT_PART_NAME, "example", nvs.READWRITE) as h:
    h.set_u8("flag", 1)
    h.commit()
```

## Handle methods

### `set_i8(key, value)`, `set_u8(key, value)`, `set_i16(key, value)`, `set_u16(key, value)`, `set_i32(key, value)`, `set_u32(key, value)`, `set_i64(key, value)` and `set_u64(key, value)`

Store an integer as a signed (`i`) or unsigned (`u`) value of 8, 16, 32 or
64 bits. A value that doesn't fit is truncated. Call `commit()` to make sure
the change is written to flash.

```python
import nvs

with nvs.open("example", nvs.READWRITE) as h:
    h.set_i8("i8", -100)
    h.set_u8("u8", 200)
    h.set_i16("i16", -30000)
    h.set_u16("u16", 60000)
    h.set_i32("i32", -2000000000)
    h.set_u32("u32", 4000000000)
    h.set_i64("i64", -(2 ** 62))
    h.set_u64("u64", 2 ** 63)
    h.commit()
```

### `get_i8(key)`, `get_u8(key)`, `get_i16(key)`, `get_u16(key)`, `get_i32(key)`, `get_u32(key)`, `get_i64(key)` and `get_u64(key)`

Return a stored integer. The method must match the type the value was
stored with; otherwise, or if the key doesn't exist, they raise `OSError`
with `ESP_ERR_NVS_NOT_FOUND`.

```python
import nvs

with nvs.open("example", nvs.READWRITE) as h:
    h.set_u32("u32", 4000000000)
    h.set_i64("i64", -(2 ** 62))
    print(h.get_u32("u32"), h.get_i64("i64"))
    for get in (h.get_i8, h.get_u8, h.get_i16, h.get_u16, h.get_i32, h.get_u64):
        try:
            get("missing")
        except OSError as e:
            print(e)
            break
```

### `set_str(key, value)` and `get_str(key)`

Store and return a string.

```python
import nvs

with nvs.open("example", nvs.READWRITE) as h:
    h.set_str("name", "BadgePython")
    h.commit()
    print(h.get_str("name"))
```

### `set_blob(key, value)` and `get_blob(key)`

Store and return binary data. `set_blob()` accepts bytes, a bytearray or
anything else with the buffer protocol; `get_blob()` returns bytes.

```python
import nvs

with nvs.open("example", nvs.READWRITE) as h:
    h.set_blob("data", bytes([1, 2, 3, 4]))
    h.commit()
    print(h.get_blob("data"))
```

### `find_key(key)`

Returns the type of a stored value, as one of the `TYPE_*` constants.
Raises `ESP_ERR_NVS_NOT_FOUND` if the key doesn't exist.

```python
import nvs

with nvs.open("example", nvs.READWRITE) as h:
    h.set_u16("count", 7)
    print(h.find_key("count") == nvs.TYPE_U16)   # True
```

### `erase_key(key)`

Deletes one key.

```python
import nvs

with nvs.open("example", nvs.READWRITE) as h:
    h.set_u8("temporary", 1)
    h.erase_key("temporary")
    h.commit()
    try:
        h.find_key("temporary")
    except OSError as e:
        print("gone:", e)
```

### `erase_all()`

Deletes every key in the handle's namespace.

```python
import nvs

with nvs.open("scratch", nvs.READWRITE) as h:
    h.set_u8("a", 1)
    h.set_u8("b", 2)
    h.erase_all()
    h.commit()
    print(h.get_used_entry_count())   # 0
```

### `purge_all()`

Like `erase_all()`, and also wipes the erased data from flash, so it can't be
recovered. The handle must be opened with `nvs.READWRITE_PURGE`. Needs
ESP-IDF 6 or later; with ESP-IDF 5 it raises `ESP_ERR_NOT_SUPPORTED`.

```python
import nvs

with nvs.open("scratch", nvs.READWRITE_PURGE) as h:
    h.set_str("secret", "hunter2")
    h.purge_all()
    h.commit()
```

### `commit()`

Writes any pending changes to flash. ESP-IDF may write changes straight
away, but only `commit()` guarantees that they're stored.

```python
import nvs

with nvs.open("example", nvs.READWRITE) as h:
    h.set_u8("ready", 1)
    h.commit()
```

### `get_used_entry_count()`

Returns the number of storage entries used by the handle's namespace (long
strings and blobs take more than one entry).

```python
import nvs

with nvs.open("example", nvs.READWRITE) as h:
    print(h.get_used_entry_count(), "entries used in 'example'")
```

### `entry_find(type=TYPE_ANY)`

Returns the keys in the handle's namespace as a list of
`(namespace, key, type)` tuples, optionally only those of one type
(ESP-IDF's `nvs_entry_find_in_handle()`).

```python
import nvs

with nvs.open("example", nvs.READWRITE) as h:
    h.set_str("name", "BadgePython")
    for namespace, key, kind in h.entry_find():
        print(key, hex(kind))
    print(h.entry_find(nvs.TYPE_STR))
```

### `close()`

Closes the handle. Using it afterwards raises `ValueError`.

```python
import nvs

h = nvs.open("example", nvs.READWRITE)
h.close()
try:
    h.get_str("name")
except ValueError as e:
    print(e)
```

## Module functions

### `nvs.entry_find(part_name=None, namespace=None, type=TYPE_ANY)`

Returns the keys stored in an NVS partition (by default the default
partition) as a list of `(namespace, key, type)` tuples, optionally only
those in one namespace and/or of one type.

```python
import nvs

namespaces = sorted(set(ns for ns, key, kind in nvs.entry_find()))
print("namespaces:", namespaces)
print(nvs.entry_find(None, "example"))
```

### `nvs.get_stats(part_name=None)`

Returns how full an NVS partition is (by default the default partition), as
a dict with `used_entries`, `free_entries`, `available_entries`,
`total_entries` and `namespace_count`.

```python
import nvs

stats = nvs.get_stats()
print("%d of %d entries used, %d namespaces" % (
    stats["used_entries"], stats["total_entries"], stats["namespace_count"]))
```

## Constants

| Name | Use |
| --- | --- |
| `READONLY`, `READWRITE`, `READWRITE_PURGE` | `open()` modes (`READWRITE_PURGE` needs ESP-IDF 6) |
| `TYPE_U8`, `TYPE_I8`, `TYPE_U16`, `TYPE_I16`, `TYPE_U32`, `TYPE_I32`, `TYPE_U64`, `TYPE_I64`, `TYPE_STR`, `TYPE_BLOB`, `TYPE_ANY` | Value types, as returned by `find_key()` and `entry_find()` |
| `DEFAULT_PART_NAME` | The default NVS partition, `"nvs"` |
| `KEY_NAME_MAX_SIZE` | 16: the longest name is 15 characters plus the terminating NUL |

`nvs.Handle` is the type of the handles that `open()` returns.

```python
import nvs

print(nvs.READONLY, nvs.READWRITE, nvs.READWRITE_PURGE)
print(nvs.TYPE_U8, nvs.TYPE_I8, nvs.TYPE_U16, nvs.TYPE_I16, nvs.TYPE_U32, nvs.TYPE_I32,
      nvs.TYPE_U64, nvs.TYPE_I64, nvs.TYPE_STR, nvs.TYPE_BLOB, nvs.TYPE_ANY)
print(nvs.DEFAULT_PART_NAME, nvs.KEY_NAME_MAX_SIZE, nvs.Handle)
```

## Cleaning up

The examples above store keys in the namespaces `"example"` and
`"scratch"`. This removes them again:

```python
import nvs

for namespace in ("example", "scratch"):
    with nvs.open(namespace, nvs.READWRITE) as h:
        h.erase_all()
        h.commit()
print(nvs.entry_find(None, "example"))   # []
```
