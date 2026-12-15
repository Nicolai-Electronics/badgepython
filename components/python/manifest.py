# Python modules frozen into the firmware (compiled to bytecode at build time
# and stored in flash, so they can be imported without any files on the
# device). Processed by build_python.sh through MicroPython's manifest tool;
# see https://docs.micropython.org/en/latest/reference/manifest.html.
#
# require() takes packages from micropython-lib (the micropython/lib/
# micropython-lib submodule of the micropython submodule).

# HTTP client: requests.get(), requests.post(), ...
require("requests")

# CPython-style ssl module (ssl.wrap_socket(), ssl.SSLContext), a thin
# wrapper around the built-in "tls" module.
require("ssl")
