# `time`: delays and tick counters

The `time` module provides delays and counters for measuring elapsed time.
It has no wall-clock time: the device clock isn't set from any time source.

Ctrl-C interrupts `sleep()` and `sleep_ms()`.

## Delays

### `time.sleep(seconds)`

Waits for `seconds`, which can be a float. Other tasks keep running.

```python
import time

print("Waiting half a second...")
time.sleep(0.5)
print("Done")
```

### `time.sleep_ms(ms)`

Waits for `ms` milliseconds.

```python
import time

for i in range(3):
    print("tick", i)
    time.sleep_ms(200)
```

### `time.sleep_us(us)`

Waits for `us` microseconds. Delays of 10 ms or more give the CPU to other
tasks while waiting; shorter delays busy-wait, for accurate timing.

```python
import time

start = time.ticks_us()
time.sleep_us(500)
print("slept", time.ticks_diff(time.ticks_us(), start), "us")
```

## Tick counters

The tick counters count up from boot and wrap around after a while. Always
compare tick values with `ticks_diff()` and `ticks_add()`, never with `-`,
`+` or `<`, so that the wrap-around is handled.

### `time.ticks_ms()`

Returns a millisecond counter.

```python
import time

start = time.ticks_ms()
time.sleep_ms(100)
print("elapsed:", time.ticks_diff(time.ticks_ms(), start), "ms")
```

### `time.ticks_us()`

Returns a microsecond counter.

```python
import time

start = time.ticks_us()
total = sum(range(1000))
print("sum took", time.ticks_diff(time.ticks_us(), start), "us")
```

### `time.ticks_cpu()`

Returns the CPU cycle counter, for measuring very short code sections. It
wraps around quickly.

```python
import time

start = time.ticks_cpu()
x = 1 + 1
print("cycles:", time.ticks_diff(time.ticks_cpu(), start))
```

### `time.ticks_diff(end, start)`

Returns `end - start` for two values from the same tick counter, taking
wrap-around into account. The result is negative if `end` is before
`start`.

```python
import time

a = time.ticks_ms()
time.sleep_ms(50)
b = time.ticks_ms()
print(time.ticks_diff(b, a))   # about 50
print(time.ticks_diff(a, b))   # about -50
```

### `time.ticks_add(ticks, delta)`

Returns `ticks + delta`, wrapped around the same way as the counter. Use
it to compute a deadline.

```python
import time

deadline = time.ticks_add(time.ticks_ms(), 300)
count = 0
while time.ticks_diff(deadline, time.ticks_ms()) > 0:
    count += 1
    time.sleep_ms(10)
print("looped", count, "times in 300 ms")
```
