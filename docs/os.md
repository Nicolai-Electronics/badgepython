# `os`: files, directories and system information

The `os` module works with files and directories, and gives information
about the system. It has the same functions as MicroPython's standard
`os` module, except those that need MicroPython's VFS layer, which this
firmware doesn't use (see [Not available](#not-available)).

## File systems

The firmware mounts the internal flash file system (FAT) at `/int`. The
root directory `/` only contains mount points, so files can't be created
there. Paths can be absolute (`/int/data.txt`) or relative to the current
directory (see `chdir()`). Relative paths work the same in `open()` and
`import`.

```python
import os

print(os.listdir("/"))       # ['int']
print(os.listdir("/int"))
```

## Directories

### `os.listdir([path])`

Returns a list with the names of the files and directories in `path`, or
in the current directory.

```python
import os

for name in os.listdir("/int"):
    print(name)
```

### `os.ilistdir([path])`

Returns an iterator of `(name, type, inode, size)` tuples, one per entry.
`type` is `0x4000` for a directory and `0x8000` for a file; `inode` is
always 0; `size` is the file size in bytes (0 for directories). It uses
less memory than `listdir()` for large directories.

```python
import os

for name, kind, inode, size in os.ilistdir("/int"):
    if kind == 0x4000:
        print(name + "/")
    else:
        print(name, size, "bytes")
```

### `os.mkdir(path)`

Creates a directory. Raises `OSError` with `errno.EEXIST` if it already
exists.

```python
import errno, os

try:
    os.mkdir("/int/example_dir")
except OSError as e:
    if e.errno != errno.EEXIST:
        raise
print("example_dir" in os.listdir("/int"))   # True
os.rmdir("/int/example_dir")
```

### `os.rmdir(path)`

Removes an empty directory.

```python
import os

os.mkdir("/int/empty_dir")
os.rmdir("/int/empty_dir")
print("empty_dir" in os.listdir("/int"))   # False
```

### `os.chdir(path)` and `os.getcwd()`

`chdir()` changes the current directory; `getcwd()` returns it. Relative
paths in `os` functions, `open()` and `import` are relative to the current
directory. A soft reset returns to `/`.

```python
import os

os.chdir("/int")
print(os.getcwd())             # /int
with open("cwd_test.txt", "w") as f:
    f.write("hello")
print(open("/int/cwd_test.txt").read())
os.remove("cwd_test.txt")
os.chdir("/")
```

## Files

### `os.remove(path)`

Deletes a file.

```python
import os

with open("/int/temp.txt", "w") as f:
    f.write("temporary")
os.remove("/int/temp.txt")
print("temp.txt" in os.listdir("/int"))   # False
```

### `os.rename(old_path, new_path)`

Renames or moves a file or directory.

```python
import os

with open("/int/old_name.txt", "w") as f:
    f.write("data")
os.rename("/int/old_name.txt", "/int/new_name.txt")
print(open("/int/new_name.txt").read())   # data
os.remove("/int/new_name.txt")
```

### `os.stat(path)`

Returns a tuple with information about a file or directory:
`(mode, inode, device, nlink, uid, gid, size, atime, mtime, ctime)`.
`mode` is `0x4000` for a directory and `0x8000` for a file; `size` is in
bytes; the times are in seconds. The other values are 0.

```python
import os

with open("/int/stat_test.txt", "w") as f:
    f.write("12345")
st = os.stat("/int/stat_test.txt")
print("size:", st[6], "is a directory:", st[0] == 0x4000)
print("/int is a directory:", os.stat("/int")[0] == 0x4000)
os.remove("/int/stat_test.txt")
```

### `os.statvfs(path)`

Returns information about the file system that contains `path`:
`(bsize, frsize, blocks, bfree, bavail, files, ffree, favail, flag, namemax)`.
Multiply a block count by `frsize` to get bytes. Only works for FAT file
systems such as `/int`.

```python
import os

st = os.statvfs("/int")
total = st[1] * st[2]
free = st[1] * st[3]
print("total %d KiB, free %d KiB" % (total // 1024, free // 1024))
```

### `os.sync()`

Writes all pending data to storage. Files are written through when they
are flushed or closed, so this does nothing; it exists for compatibility.

```python
import os

with open("/int/log.txt", "a") as f:
    f.write("entry\n")
os.sync()
os.remove("/int/log.txt")
```

## System

### `os.uname()`

Returns information about the system as a tuple with named fields:

| Field | Value |
| --- | --- |
| `sysname` | `"BadgePython"` |
| `nodename` | The board name, for example `"Tanmatsu"` |
| `release` | The BadgePython version, for example `"v1.2.3"` (the same as in the REPL's startup banner) |
| `version` | What it is built on, for example `"MicroPython v1.30.0; ESP-IDF v6.0.2"` |
| `machine` | Board and chip, for example `"Tanmatsu with ESP32-P4"` |

For the MicroPython version itself, use `sys.implementation.version` or
`sys.version`.

```python
import os, sys

u = os.uname()
print(u.sysname, u.release, "on", u.machine)   # BadgePython v1.2.3 on Tanmatsu with ESP32-P4
print(u.version)
print("MicroPython", sys.implementation.version)
```

### `os.urandom(n)`

Returns `n` random bytes from the hardware random number generator.

```python
import os

key = os.urandom(16)
print(len(key), key.hex())
```

### `os.sep`

The path separator, `"/"`.

```python
import os

print(os.sep.join(["", "int", "data.txt"]))   # /int/data.txt
```

## Not available

- `mount()`, `umount()` and the `VfsFat`, `VfsLfs2` and `VfsPosix`
  classes: the firmware mounts the file systems itself and doesn't use
  MicroPython's VFS layer.
- `dupterm()`: the console can't be redirected to another stream.
- `statvfs()` for file systems other than FAT.
