# Agent notes

- This is a template app for several ESP-IDF based devices.
- Build for a specific target with: `make build DEVICE=<devicename>`.
- The two most important targets are `tanmatsu` and `mch2022`.
- Other available device targets can be found as subfolders of `sdkconfigs/` (e.g. `esp32-p4-function-ev-board`, `esp32-s31-korvo-1`, `general`, `hackaday2025`, `hackerhotel-2024`, `heltecv3`, `kami`, `why2025`).
- MicroPython is embedded via the `micropython/` git submodule + the `components/python` ESP-IDF component. Run `./build_python.sh` from the repo root (regenerates `components/python/micropython`) before building firmware, and again after changing `components/python/port/mpconfigport.h` or updating the submodule. See `README.md` for details.
- Flash MCH2022 target using "make flash DEVICE=mch2022 PORT=/dev/ttyACM0"
- Flash Tanmatsu target using "make flash DEVICE=tanmatsu PORT=/dev/ttyACM2"
- Flash Hackaday 2025 target using "make flash DEVICE=hackaday2025 PORT=/dev/ttyACM4" (ESP32-S3 with 8 MB octal PSRAM; console on its USB Serial/JTAG)
- You can read the log output by creating custom scripts that listen to /dev/ttyACM0 for MCH2022 and to /dev/ttyACM2 for Tanmatsu target (and /dev/ttyACM4 for Hackaday 2025)
- Python modules live in `components/python/modules/` (one `.c` per module, registered with `MP_REGISTER_MODULE`). `build_python.sh` scans `components/python/**` for `MP_QSTR_xxx` names and `MP_REGISTER_*` declarations, so re-run it after adding any. Upstream MicroPython files are added through `EXTRA_UPSTREAM_SRCS` in `build_python.sh`. Never edit `components/python/micropython/` (generated) or the `micropython/` submodule.
- The REPL supports the raw REPL, so scripts can be run on a device with `python3 micropython/tools/pyboard.py -d <port> script.py`. Opening the Tanmatsu port (/dev/ttyACM2) can reset the device.
- The Tanmatsu's ESP32-C6 radio sometimes stops responding after many resets of the P4. Signs: `Not able to connect with ESP-Hosted slave device`, or `assert failed: sdio_rx_get_buffer` at boot. Ask the user to power-cycle the device.
- Python packages frozen into the firmware are listed in `components/python/manifest.py` (e.g. `require("requests")` from micropython-lib). Re-run `./build_python.sh` after changing it.
- Module documentation lives in `docs/` (one file per module, with an example for every function). Keep it in sync when changing a module's API.
