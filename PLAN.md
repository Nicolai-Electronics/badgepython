# MicroPython integration plan

Working plan for turning the template app into a MicroPython firmware for
Tanmatsu (ESP32-P4 + ESP32-C6 radio over esp-hosted) and MCH2022 (ESP32).
Targets are built with `make build DEVICE=<tanmatsu|mch2022>`; see AGENTS.md
for flashing and serial ports.

## Goals

1. **REPL parity with upstream MicroPython.** Behave exactly like the REPL
   in a normal MicroPython port: readline line editing and history, tab
   completion, auto-indent, paste mode (Ctrl-E), raw REPL (Ctrl-A) and
   raw-paste mode (so `mpremote` works), Ctrl-B friendly REPL, Ctrl-C
   KeyboardInterrupt (also while code is running), Ctrl-D soft reset, and
   the same banner and prompts.
2. **`radio` module (WiFi management)**:
   - `radio_available()` returns `wifi_remote_get_initialized()`
   - `wifi_connect_try_all()` calls `wifi_connect_try_all()`
   - `wifi_connection_connect(index, max_retries)`,
     `wifi_connection_disconnect()`, `wifi_connection_await(max_delay_ms)`,
     `wifi_connection_is_connected()`, `wifi_get_ip_info()` from
     `wifi_connection.h`
3. **Sockets API** (`socket`, plus `select` and `errno`) so Python code can
   use the WiFi connection: TCP/UDP client and server, `getaddrinfo` (DNS),
   timeouts and non-blocking sockets, and `makefile`/stream reads.
4. **`bsp` power bindings**: every function in `bsp/power.h`.
5. **`bsp` input bindings**: every function in `bsp/input.h`, including a way
   for Python to receive input events.
6. **`bsp` orientation bindings**: every function in `bsp/orientation.h`.

Each goal is done when it builds for both targets, has been tested on real
hardware on both targets, and returns errors cleanly where a target lacks the
feature (an `OSError` carrying the ESP-IDF error name, never a crash).

## Shared infrastructure (done first, before the parallel work)

- [x] **Qstr and module registration for project sources.** Before this
  change, modules were registered at runtime with `qstr_from_str()` because
  `components/python/*` isn't part of MicroPython's qstr scan. That ruled out
  `MP_QSTR_xxx`, ROM tables, `MP_REGISTER_MODULE` and `MP_REGISTER_ROOT_POINTER`,
  which every upstream module we want to port depends on, and runtime-built
  modules would also be lost on a soft reset. `build_python.sh` now:
  - collects all `MP_QSTR_*` tokens and `MP_REGISTER_*` declarations from
    `components/python/{modules,repl,port,include}` into a generated stub
    that joins the qstr/moduledefs/root-pointer extraction;
  - has an `EXTRA_UPSTREAM_SRCS` list of upstream files (such as
    `shared/readline/readline.c` and `extmod/modselect.c`) that are copied
    into the package and qstr-scanned.
- [x] `bsp` and `time` converted to static modules with `MP_REGISTER_MODULE`.
- [x] `components/python/CMakeLists.txt` globs `modules/*.c` and
  `micropython/shared/*/*.c`, so a new module is just a new file.
- [x] `open()` accepts keyword arguments now that qstrs are available.
- [x] Fixed a stray `#endif* /` in `main/main.c` that broke both builds.

Rules for all workstreams:
- Never edit `components/python/micropython/` (it is generated) or the
  `micropython/` submodule. Add upstream files through `EXTRA_UPSTREAM_SRCS`
  and re-run `./build_python.sh` after changing qstrs or `mpconfigport.h`.
- Keep `mpconfigport.h` changes in a section labelled with the workstream,
  to make merging easy.

## Workstreams (run in parallel)

### A. REPL parity (done; in the main tree)
- [x] The REPL is upstream `shared/runtime/pyexec.c` plus
  `shared/readline/readline.c`, run in a soft-reset loop like
  `ports/esp32/main.c` (`repl/mp_repl.c`). Each loop runs `/int/boot.py`,
  then `/int/main.py`. `sys.path` is `['', '/int', '/int/lib']`.
- [x] Console HAL (`port/mphal_console.c`): the console drivers are installed
  (`usb_serial_jtag` on Tanmatsu, UART0 on MCH2022), and the VFS switches
  to them, so ESP_LOG still works. A stdin reader task feeds a stream
  buffer and raises KeyboardInterrupt on Ctrl-C. `mp_hal_stdio_poll` is
  provided.
- [x] Fixed the stuck-prompt bug. Without a driver, the USB Serial/JTAG VFS
  only flushes on `\n`, a full FIFO, or `fsync()`, so a prompt with no
  trailing newline could stay stuck.
- [x] Banner, line editing (emacs keys, history 8, auto-indent, tab
  completion), paste mode, raw REPL and raw-paste, Ctrl-C (while running,
  during sleep and during `input()`), Ctrl-D soft reset and `sys.exit()`,
  `help()`, `micropython`, `sys.std*`, and `MICROPY_STACK_CHECK`.
  `pyboard.py` and `mpremote` both work.
- [x] Fixed `extmod/vfs_posix_file.c`'s `mp_sys_std*` symbols shadowing
  `sys_stdio_mphal.c`'s, which made `sys.stdin` steal console bytes. The
  fix renames them in CMake.
- [x] REPL task stack raised from 8192 to 16384 (Kconfig default, and
  `CONFIG_MICROPYTHON_TASK_STACK_SIZE` in `sdkconfigs/general`).
  `CONFIG_ESP_HOSTED_CLI_ENABLED=n` in `sdkconfigs/tanmatsu`.
- Limitations:
  - The ESP-IDF console drivers have no RX flow control, so a very large
    paste in friendly mode can overflow (the stdin buffer is 32 KB in
    PSRAM). Raw-paste mode (used by mpremote) has no size limit.
  - There is no `os` module yet.

### B. `radio` module and sockets (done; in the main tree)
- [x] `modules/modradio.c`. Functions that query or wait return False/None;
  actions raise `OSError("radio error N (ESP_ERR_...)")`.
  `wifi_connection_await` and `wifi_connect_try_all` are reimplemented so
  Ctrl-C can interrupt them.
- [x] Worked around two wifi-manager bugs. `wifi_connection_await()` loops
  forever on a timeout (`else if (WIFI_STARTED_BIT)` tests a constant). The
  "connected" bit is never cleared on disconnect, so `is_connected`, `await`
  and `get_ip_info` also check the netif's IP. Both are worth fixing
  upstream in wifi-manager.
- [x] `socket` (`modules/modsocket.c`, ported from `ports/esp32/modsocket.c`
  without mDNS or socket events), plus `select` (poll and select) and
  `errno`.
- [x] Tested on both boards: connect, disconnect and reconnect, DNS, HTTP
  GET, UDP DNS query, timeouts, non-blocking sockets, poll/select, and a
  local TCP server. Integration testing confirmed Ctrl-C interrupts
  `wifi_connection_await` and a blocking `recv()`.
- Limitations:
  - `getaddrinfo` can't be interrupted.
  - After a disconnect, DNS returns lwIP's cached results.
  - No `getsockname` and no IPv6 addresses.

### C. `bsp` power, input and orientation (done; in the main tree)
- [x] Power: every function in `bsp/power.h`
  (`modules/modbsp_power.c`). Battery information comes back as a dict.
  `POWER_RADIO_STATE_*` and `POWER_CHARGING_FAULT_*` constants are included.
- [x] Input: every function in `bsp/input.h` (`modules/modbsp_input.c`).
  Events reach Python through a `bsp_input_hook_register()` hook that copies
  them into a private 32-entry FreeRTOS queue, so `app_main()` still gets
  them. Python API: `input_get_event(timeout_ms)`, `input_set_callback(fn)`
  (delivered via `mp_sched_schedule`), `input_set_consume(bool)`,
  `input_clear_events()` and `input_dropped_events()`. The
  `INPUT_*` constants are generated from `input.h` by
  `components/python/tools/gen_modbsp_input_consts.py`.
- [x] Orientation: enable or disable the gyroscope and accelerometer.
  `orientation_get()` returns `(gyro_ready, accel_ready, gyro_xyz | None,
  accel_xyz | None)`, in deg/s and m/s² (`modules/modbsp_orientation.c`).
- [x] `MICROPY_BEGIN/END_ATOMIC_SECTION` are now a real FreeRTOS spinlock
  (`port/mpatomic_esp.c`), so scheduling from other tasks is safe.
  `MICROPY_PORT_INIT/DEINIT_FUNC` reset the input state on every VM start.
- [x] Tested on both targets. On MCH2022, charger, USB boost, radio state,
  backlight, scancodes, touch and orientation calls all raise
  `OSError: bsp error 262 (ESP_ERR_NOT_SUPPORTED)`.
- [x] The soft reset behaviour was tested after A landed, as part of E. Real
  key presses still haven't been tested. (E replaced the hook delivery and
  `input_set_consume()` described above; see section E.)
- BSP-side findings (not fixed here):
  - badge-bsp 2.0.3 on Tanmatsu sends keyboard text events straight to the
    main queue, so they skip hooks. Python therefore doesn't see
    `INPUT_EVENT_TYPE_KEYBOARD` on Tanmatsu, while it does see navigation,
    scancode and action events. The fix is to route
    `handle_keyboard_text_entry()` through `send_keyboard_event()`.
  - The orientation ready flags stay True after the sensors are disabled.
  - hackaday2025 doesn't implement `bsp_input_inject_event()` (the weak
    stub uses its own, always NULL, queue, so it returns
    `ESP_ERR_INVALID_ARG`).
  - Something prints a stray `CURRENT: 0` on `power_configure_charging()`.

### D. `bsp` display section and PAX graphics (done; in the main tree)
- [x] `bsp` display functions (`modules/modbsp_display.c`): only
  `display_get_backlight_brightness`, `display_set_backlight_brightness`,
  `display_wait`, `display_get_busy` and `display_interrupt`.
  `display_blit(buf=None)` runs `bsp_display_blit(0, 0, h_res, v_res,
  pax_buf_get_pixels(buf))` after checking the buffer's raw size, pixel type
  and byte order against the panel.
- [x] `pax` module (`modules/modpax.c`). It uses the C names without the
  `pax_` prefix; constants drop `PAX_`.
  - Every function that draws on a buffer takes it optionally, as a leading
    `pax.Buffer` or `buf=`, and defaults to `fb`. The same functions are also
    `Buffer` methods.
  - `pax.Buffer(w, h, type, ...)` keeps its pixels outside the GC heap. They
    are freed by `deinit()`, finalisers and soft reset.
  - `default_buffer()` wraps `fb`; `display_buffer()` gives a buffer that can
    be blitted to the display (for double buffering).
  - Covered: drawing, text and fonts (including load/store), colours,
    matrices, clipping, dirty tracking, orientation, blits/sprites/images and
    texture shaders.
- [x] `main/main.c` registers `fb` with `mp_pax_set_default_buffer(&fb)`
  (`include/mp_pax.h`) before starting the REPL.
- [x] Tested on both boards. Integration testing ran 10 soft resets that
  each leaked 4 display-sized buffers, about 46 MB on Tanmatsu (more than its
  PSRAM). Cleanup works.
- Not bound:
  - Per-pixel Python shaders (too slow and unsafe).
  - Async renderer selection.
  - Raw pixel pointers and the buffer protocol (copying
    `buf_get_pixels`/`buf_set_pixels` instead).
  - `pax_utf8_*` and the `pax_gui` widgets.
- PAX 2.2.2 bugs:
  - `pax_load_font()` doesn't set `font->name` (worked around).
  - `col_ahsv_alt`/`undo_ahsv_alt` don't round-trip.
- Size: MCH2022 has 12% of its 1.6 MB app partition left (Tanmatsu 33%).

### E. Python owns the display and input (done; in the main tree)
- [x] `main/main.c`: everything after `// Main section of the app` is
  removed (the input-event demo loop), along with the now-unused
  `input_event_queue`. `app_main()` returns after `mp_repl_start()`.
- [x] `bsp` input (`modules/modbsp_input.c`): a dedicated `bsp_input` task
  runs the `xQueueReceive(queue, &event, portMAX_DELAY)` loop that used to
  be in `main.c`.
  - It starts once at the first VM init and survives soft resets. Its
    priority is REPL + 1 and its stack 4096.
  - It always empties the BSP queue. On MCH2022 this matters: the RP2040
    button handler blocks forever on a full queue.
- [x] Listeners: `input_add_listener(type | None, fn)` and
  `input_remove_listener(type | None, fn=None)`, with several listeners per
  type allowed and `None` meaning catch-all. They run in the MicroPython task
  through `mp_sched_schedule`, including at the idle prompt. An exception in
  one listener is printed and the others still run. A soft reset clears
  them.
- [x] Events whose type has no listener go to `input_get_event(timeout_ms)`,
  so each event is delivered once. `input_set_callback(fn)` remains as an
  alias for a single catch-all listener. The hook and `input_set_consume()`
  are removed.
- [x] Tanmatsu keyboard text events and `input_inject_event()` now reach
  Python. Checked with injected events only; physical keys were not pressed.
- Notes:
  - A listener that injects an event inline is called again in the same
    dispatch; use `micropython.schedule` to defer.
  - Don't let listeners keep every event dict, or the 64 KB heap fills up.

## Integration and test
- [x] Merged A, B, C and D into the main tree. The integration tree passed
  on both boards: the REPL suite (19 checks), the `bsp` check, the network
  suite, Ctrl-C on blocking network calls, and the pax soft-reset leak test.
- [x] Merged E and re-tested everything on both boards:
  - REPL suite 19/19, `bsp` check, E's listener tests, and pax runs 3/3.
  - Network suite: passes on Tanmatsu. On MCH2022 one step was a harness
    false alarm (an ESP_LOG line split the echoed command; the device's
    answer was correct).
  - The README examples run as written.
- [x] `./build_python.sh && make build` for tanmatsu and mch2022. App
  partition free space: Tanmatsu 33%, MCH2022 11%.
- [x] Flashed both devices and ran the combined serial test scripts.
- [x] Updated README.md (MicroPython section) and AGENTS.md.

## Follow-ups (after the original goals)
- [x] `docs/`: one document per module, with an example for every function.
  The examples are run on both boards by a test script that also checks
  every public name is documented.
- [x] `requests` (micropython-lib) frozen into the firmware through
  `components/python/manifest.py`, plus `json` and `binascii`. Only
  `http://`, since there's no TLS yet.
- [x] `os` module (`modules/modos.c`) on top of the POSIX calls:
  `listdir`, `ilistdir`, `mkdir`, `rmdir`, `chdir`, `getcwd`, `remove`,
  `rename`, `stat`, `statvfs` (FAT only), `sync`, `uname`, `urandom`, `sep`.
  The port keeps the current directory itself (`port/port_path.c`); `open()`
  and `import` resolve relative paths against it. Missing: `mount` and the
  `Vfs*` classes (no VFS layer), and `dupterm`.
- [x] `bsp` device functions (`modules/modbsp_device.c`): `device_get_name`,
  `device_get_manufacturer` and `device_restart_to_launcher`.
  `bsp_device_initialize()` and
  `bsp_device_get_initialized_without_coprocessor()` are deliberately not
  bound: device initialisation is the firmware's job.
- [x] `mp_repl_start_module(paths, n, module)`: start a Python app (a
  package's `__init__.py`) instead of the REPL. `main.c` has an uncalled
  example, `start_python_app_example()`.
- [x] Fixed `radio`: after one failed connection attempt, every later attempt
  failed immediately. The cause is in wifi-manager: `m_retry_count` isn't
  reset on a new connect, and stale disconnect events land after the bits
  are cleared. The binding now tracks attempts with its own event handler.

- [x] On-screen REPL on Tanmatsu (`port/display_console.c`, Kconfig
  `MICROPYTHON_DISPLAY_CONSOLE`, which depends on `BSP_TARGET_TANMATSU` and
  is set in `sdkconfigs/tanmatsu`).
  - Output: stdout is mirrored into a VT100-subset character grid (57x26
    with Sky Mono at 2x). A render task draws it into the console's own
    display-sized buffer, at most about 30 frames per second, only while the
    console owns the display.
  - Display: `bsp.display_blit()` takes the display from the console. Typing
    at the prompt or a soft reset gives it back.
  - Input: the bsp input task offers every event to the console first. While
    the REPL waits for input (interrupt char -1, or blocked in
    `mp_hal_stdin_rx_chr()`), keyboard and navigation keys become stdin
    (`mp_hal_stdin_inject()`, which serialises with the serial reader through
    a lock), and their scancodes are dropped. Otherwise events go to Python,
    except Ctrl-C, which raises KeyboardInterrupt.
  - Tested with injected key events: typing at the prompt, keys reaching
    Python while code runs, keyboard Ctrl-C in a running loop, and the
    display handover in both directions. The serial REPL suite passes on
    both boards (19/19).

- [x] `tls` module: upstream `extmod/modtls_mbedtls.c` (it already
  supports mbedTLS 4, which ESP-IDF 6 ships) on top of ESP-IDF's `mbedtls`
  component. micropython-lib's `ssl` wrapper is frozen too, so
  `requests.get("https://...")` works.
  - `build_python.sh` gets its qstrs through the regex stub, because the
    host qstr pass can't preprocess mbedTLS headers
    (`EXTRA_UPSTREAM_SRCS_NO_PP`).
  - `lib/mbedtls_errors/esp32_mbedtls_errors.c` is only built on IDF 5.x.
  - `CONFIG_MBEDTLS_SSL_KEEP_PEER_CERTIFICATE=y` (in `sdkconfigs/general`)
    for `getpeercert()`.
  - Size: Tanmatsu +200 KB (23% free), MCH2022 +16 KB (10% free).
- [x] GC heap in PSRAM (`MICROPYTHON_GC_HEAP_IN_PSRAM`, falling back to
  64 KB of internal RAM): 4 MB on Tanmatsu and 1 MB on MCH2022, set in
  `sdkconfigs/<board>`. The old 64 KB heap couldn't hold an HTTPS
  response such as Google's 95 KB front page.

- [x] hackaday2025 (ESP32-S3) builds with everything above (35% of the app
  partition free). `sdkconfigs/hackaday2025` now sets:
  - USB Serial/JTAG as the primary console (the default was UART0, which
    put the REPL on the UART pins instead of the badge's USB port);
  - octal PSRAM, with `CONFIG_SPIRAM_IGNORE_NOTFOUND` so a different
    module still boots (with the 64 KB internal heap);
  - a 2 MB GC heap in PSRAM.
  The PSRAM mode is inferred from the pin map (GPIO 33-37 unused) and not
  tested on hardware.
- [x] On-screen REPL on hackaday2025 too: the Kconfig option depends on
  `BSP_TARGET_TANMATSU || BSP_TARGET_HACKADAY2025`, and
  `sdkconfigs/hackaday2025` enables it. Its BSP sends Tab, Backspace and
  Space only as navigation events, so on boards other than Tanmatsu the
  console maps those to text. Its 428x142 display uses the font at 1x
  (2x would give about 30x7 characters).
- [x] Tested on a Hackaday 2025 board (`/dev/ttyACM4`: ESP32-S3R8, 8 MB
  octal PSRAM, so the PSRAM guess was right).
  - Boots with PSRAM, a 2 MB heap and the on-screen console (61x15).
  - REPL suite 19/19 over USB Serial/JTAG.
  - All doc examples pass except the 6 that use `bsp.input_inject_event()`.
    That's a BSP issue: hackaday2025's input driver doesn't implement
    `bsp_input_inject_event()`, and the weak stub fallback checks its own
    (always NULL) queue, so keyboard input to the on-screen console can't be
    tested by injecting events there.
  - Keyboard input to the on-screen REPL confirmed with real key presses
    (by the user), and the 1x font is readable on the 428x142 display.

- [x] Startup banner `BadgePython <app version> for <board>` (from
  `esp_app_get_description()`, no build date), through a scripted patch of
  the package's copy of `pyexec.c` in `build_python.sh`. `os.uname()`
  reports `sysname='BadgePython'` and the same version as `release`, with
  MicroPython and ESP-IDF in `version`. `sys.version` and
  `sys.implementation` still report MicroPython.
- [x] On-screen REPL also on WHY2025 (keyboard; Tab, Backspace and Space
  arrive as navigation events, like on Hackaday 2025), and output-only on
  MCH2022 and the ESP32-P4 Function EV Board. Whether keyboard input is used
  comes from `bsp_input_needs_on_screen_keyboard()`. Not on Kami (e-paper).
  MCH2022 tested on hardware (45x26 characters, buttons go to Python, REPL
  suite 19/19).
- [x] Builds for all six CI targets (tanmatsu, mch2022, hackaday2025, kami,
  esp32-p4-function-ev-board, why2025). The P4 boards get a 4 MB heap, and
  Kami and MCH2022 1 MB.
- [x] README rewritten for BadgePython (MIT license; copyrights Nicolai
  Electronics and, for MicroPython, Damien P. George).

- [x] Global event handler (`main/global_event_handler.c`, using
  `nicolaielectronics/tanmatsu-settings` 1.2.0): SD card mount at `/sd`,
  audio jack, volume keys. Its BSP hook consumes those events, so Python
  doesn't see them.
- [x] Radio co-processor clients moved to `components/radio_protocol` (so
  that both `main` and `python` can use them; the IR client got
  ESP_ERR_NOT_SUPPORTED stubs for targets without esp-hosted) and
  initialised in `main.c`. Bindings in `radio` (`modules/modradio_protocol.c`):
  `system_get_information`, `system_set_configuration`, `system_nvs_list`,
  `system_nvs_read`, `system_nvs_write`, `system_nvs_delete`,
  `ir_get_supported`, `ir_set_config`, `ir_send_nec`, and the
  `SYSTEM_NVS_TYPE_*` constants. Tested on Tanmatsu (radio firmware
  tanmatsu-radio v3.4.0): information, NVS round trips for ints, strings and
  blobs, `ir_set_config`, `ir_send_nec`.
  - The radio sizes NVS string/blob writes as the whole fixed value struct
    plus the data length; it rejects `SYSTEM_NVS_TYPE_ANY` for read and
    delete.
  - `ir_protocol_client_get_supported()` fails with `ESP_ERR_INVALID_SIZE`:
    its response buffer only fits a header, but the radio's answer is
    longer (needs the protocol details to fix).

## Open items
- Fix in wifi-manager itself: reset `m_retry_count` in
  `wifi_connection_connect()`, and fix `wifi_connection_await()`'s
  `else if (WIFI_STARTED_BIT)`.
- The Tanmatsu C6 radio stops responding after many P4 resets (see the
  hardware notes below).
- Upstream fixes found along the way:
  - wifi-manager: `wifi_connection_await()` loops forever on a timeout, and
    the "connected" bit is never cleared on disconnect.
  - badge-bsp: keyboard text events skip input hooks, the orientation ready
    flags stay set after the sensors are disabled, and there's a stray
    `CURRENT: 0` print.
  - PAX 2.2.2: `pax_load_font()` doesn't set `font->name`, and the `*_alt`
    HSV functions don't round-trip.
- MCH2022 has 11% of its app partition left; the PAX fonts are the easiest
  saving if it runs short.
- No unicode `str` (the CORE_FEATURES ROM level), and no trusted root
  certificates for TLS verification (ESP-IDF's certificate bundle could be
  exposed for that).
- Intermittent DNS failures (`OSError: -202`) were seen twice on a freshly
  connected MCH2022 and couldn't be reproduced; keep an eye on it.

## Hardware and test notes
- Tanmatsu P4: `/dev/ttyACM2` (USB Serial/JTAG console). `/dev/ttyACM3` is
  the C6 radio; don't touch it.
- MCH2022: `/dev/ttyACM0` (UART through the RP2040 bridge).
- Flashing over serial resets the board. Only one flash or test session can
  use a device at a time; parallel work serialises on a lock file.
- WiFi networks are stored in NVS on both devices, and flashing keeps NVS.
- Open issue: the Tanmatsu's ESP32-C6 radio stops responding after many P4
  resets (from flashing and from opening the serial port) and needs a power
  cycle to recover. It has happened twice so far. Signs at boot:
  `Not able to connect with ESP-Hosted slave device`, then
  `sdmmc_send_cmd returned 0x107`, then a SW_CPU_RESET loop; or
  `assert failed: sdio_rx_get_buffer sdio_drv.c:896 (*buf)` (an allocation
  for a garbage RX length). Check whether esp-hosted's
  `hosted_reset_slave_callback` (which power-cycles the radio through the
  coprocessor) runs on every P4 boot. If it doesn't, a firmware soft reset
  or watchdog reboot could also leave the radio stuck.
