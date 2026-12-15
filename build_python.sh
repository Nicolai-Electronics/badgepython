#!/usr/bin/env bash
#
# Builds the MicroPython "embed" port and places the generated,
# self-contained source package into components/python/micropython so it
# can be compiled as part of the ESP-IDF "python" component.
#
# Usage:
#   ./build_python.sh [clean]
#
# Run this script whenever the micropython submodule is updated, or
# whenever components/python/port/mpconfigport.h is changed.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MICROPYTHON_TOP="${SCRIPT_DIR}/micropython"
COMPONENT_DIR="${SCRIPT_DIR}/components/python"
PORT_CONFIG_DIR="${COMPONENT_DIR}/port"
PACKAGE_DIR="${COMPONENT_DIR}/micropython"
BUILD_DIR="${SCRIPT_DIR}/build/micropython-embed"

if [ ! -f "${MICROPYTHON_TOP}/ports/embed/embed.mk" ]; then
    echo "error: micropython submodule not found at '${MICROPYTHON_TOP}'." >&2
    echo "       Run 'git submodule update --init --recursive' first." >&2
    exit 1
fi

echo "Cleaning previous embed build output..."
rm -rf "${PACKAGE_DIR}" "${BUILD_DIR}"

if [ "${1:-}" = "clean" ]; then
    echo "Clean complete."
    exit 0
fi

# Extra upstream MicroPython sources (paths relative to the micropython
# submodule) that the embed port's packaging step doesn't copy by itself
# (it is "py core only" by design), but that this project needs. Each file
# is copied into the package at the same relative path, and every .c file
# in this list is also fed through MicroPython's qstr/module/root-pointer
# extraction, so it can use MP_QSTR_xxx, MP_REGISTER_MODULE() etc. as usual.
#
# Note that extmod/vfs_posix.c (the mountable "filesystem" object, with
# mount/umount/chdir/stat/... methods) is deliberately *not* included: we
# bypass the VFS mount-table layer entirely (see port/mpconfigport.h), and
# only need the self-contained file-object types/open() helper that live in
# vfs_posix_file.c.
EXTRA_UPSTREAM_SRCS=(
    extmod/vfs.h
    extmod/vfs_posix.h
    extmod/vfs_posix_file.c
    # Workstream A (REPL): the standard MicroPython REPL (friendly/raw/paste/
    # raw-paste modes, soft reset) and line editor, exactly as used by the
    # esp32/rp2/stm32 ports, plus sys.stdin/stdout/stderr on top of the
    # mp_hal_stdio functions (port/mphal_console.c). shared/runtime/
    # interrupt_char.c is deliberately *not* used: the port provides its own
    # mp_hal_set_interrupt_char() (see port/mphal_console.c for why), so only
    # the header is copied. stdout_helpers.c provides mp_hal_stdout_tx_str()
    # and mp_hal_stdout_tx_strn_cooked() on top of our mp_hal_stdout_tx_strn()
    # (the embed port's own printf()-based mphalport.c is excluded in
    # components/python/CMakeLists.txt).
    shared/readline/readline.h
    shared/readline/readline.c
    shared/runtime/pyexec.h
    shared/runtime/pyexec.c
    shared/runtime/interrupt_char.h
    shared/runtime/stdout_helpers.c
    shared/runtime/sys_stdio_mphal.c
    # json and binascii, needed by the frozen "requests" package (see
    # components/python/manifest.py) for JSON bodies and basic auth.
    extmod/modjson.c
    extmod/modbinascii.c
    # Workstream B: select module, and the inet address helpers used by
    # components/python/modules/modsocket.c.
    extmod/modselect.c
    shared/netutils/netutils.h
    shared/netutils/netutils.c
)

# Extra upstream sources that can't go through the qstr extraction pass:
# that pass preprocesses with the host compiler, which doesn't have the
# ESP-IDF headers these include (e.g. mbedTLS). They are copied into the
# package like the files above, but their qstrs and module registrations are
# collected by the regex scan below instead (like our own sources).
#  - extmod/modtls_mbedtls.c: the "tls" module (TLS/SSL on top of ESP-IDF's
#    mbedTLS), used by the frozen "ssl" and "requests" packages.
#  - lib/mbedtls_errors/esp32_mbedtls_errors.c: mbedTLS error messages,
#    only built for ESP-IDF 5.x (see components/python/CMakeLists.txt).
EXTRA_UPSTREAM_SRCS_NO_PP=(
    extmod/modtls_mbedtls.c
    lib/mbedtls_errors/esp32_mbedtls_errors.c
)

# Our own sources in components/python (outside the generated package) are
# compiled by ESP-IDF, not by embed.mk, and include ESP-IDF headers that the
# host-side qstr extraction pass can't preprocess. So instead of scanning
# them directly, collect every MP_QSTR_xxx token and every
# MP_REGISTER_MODULE()/MP_REGISTER_EXTENSIBLE_MODULE()/
# MP_REGISTER_MODULE_DELEGATION()/MP_REGISTER_ROOT_POINTER() declaration from
# them into a generated stub C file, and scan that instead. This lets code
# in components/python/{modules,repl,port,include} use the normal static
# MicroPython idioms (MP_QSTR_xxx, MP_ROM_QSTR(), const module tables,
# MP_REGISTER_MODULE(), ...) just like upstream ports do.
PROJECT_QSTR_SCAN_DIRS=(
    "${COMPONENT_DIR}/modules"
    "${COMPONENT_DIR}/repl"
    "${COMPONENT_DIR}/port"
    "${COMPONENT_DIR}/include"
)
PROJECT_QSTR_STUB="${BUILD_DIR}/project_qstr_stub.c"

echo "Generating qstr stub for project sources..."
mkdir -p "${BUILD_DIR}"
python3 - "${PROJECT_QSTR_STUB}" "${PROJECT_QSTR_SCAN_DIRS[@]}" \
    $(for f in "${EXTRA_UPSTREAM_SRCS_NO_PP[@]}"; do echo "${MICROPYTHON_TOP}/${f}"; done) <<'PYEOF'
import pathlib
import re
import sys

out_path = pathlib.Path(sys.argv[1])
# Directories to scan recursively, and single files.
scan_paths = [pathlib.Path(d) for d in sys.argv[2:]]

re_comment = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
re_qstr = re.compile(r"\bMP_QSTR_[A-Za-z0-9_]+")
re_register = re.compile(
    r"\bMP_REGISTER_(?:MODULE|EXTENSIBLE_MODULE|MODULE_DELEGATION|ROOT_POINTER)\s*\([^;]*?\)\s*;", re.S
)

qstrs = set()
registrations = []
def source_files(scan_path):
    if scan_path.is_file():
        return [scan_path]
    return sorted(scan_path.rglob("*"))

for scan_path in scan_paths:
    for path in source_files(scan_path):
        if path.suffix not in (".c", ".h") or not path.is_file():
            continue
        text = re_comment.sub("", path.read_text())
        qstrs.update(re_qstr.findall(text))
        for m in re_register.finditer(text):
            registrations.append(" ".join(m.group(0).split()))

lines = ["// Generated by build_python.sh, do not edit."]
lines += sorted(qstrs)
lines += registrations
out_path.write_text("\n".join(lines) + "\n")
print("  {} qstrs, {} registrations".format(len(qstrs), len(registrations)))
PYEOF

EXTRA_SRC_QSTR="${PROJECT_QSTR_STUB}"
for f in "${EXTRA_UPSTREAM_SRCS[@]}"; do
    case "${f}" in
        *.c) EXTRA_SRC_QSTR="${EXTRA_SRC_QSTR} ${f}" ;;
    esac
done

# Frozen Python modules (components/python/manifest.py) need the
# micropython-lib submodule (nested inside the micropython submodule) and the
# mpy-cross compiler. mpy-cross is built into BUILD_DIR, so the submodule's
# source tree stays clean.
FROZEN_MANIFEST="${COMPONENT_DIR}/manifest.py"
MPY_LIB_DIR="${MICROPYTHON_TOP}/lib/micropython-lib"
if [ ! -f "${MPY_LIB_DIR}/README.md" ]; then
    echo "Initialising the micropython-lib submodule..."
    git -C "${MICROPYTHON_TOP}" submodule update --init lib/micropython-lib
fi
echo "Building mpy-cross..."
make -C "${MICROPYTHON_TOP}/mpy-cross" BUILD="${BUILD_DIR}/mpy-cross" > "${BUILD_DIR}/mpy-cross.log" 2>&1 \
    || { cat "${BUILD_DIR}/mpy-cross.log"; exit 1; }

# embed.mk doesn't provide a hook for extra qstr-scanned sources or frozen
# modules, so wrap it: SRC_QSTR must be extended *before* py.mk/mkrules.mk
# are included (their rules expand it immediately), and the package must
# also depend on the frozen module content.
WRAPPER_MK="${BUILD_DIR}/embed_wrapper.mk"
cat > "${WRAPPER_MK}" <<'MKEOF'
SRC_QSTR += $(EXTRA_SRC_QSTR)
include $(MICROPYTHON_TOP)/ports/embed/embed.mk
micropython-embed-package: $(BUILD)/frozen_content.c
MKEOF

echo "Building MicroPython embed port..."
echo "  MICROPYTHON_TOP = ${MICROPYTHON_TOP}"
echo "  PACKAGE_DIR     = ${PACKAGE_DIR}"

# The embed port's makefile (embed.mk) locates "mpconfigport.h" via a plain
# "-I." include path, so it must be invoked with the directory containing
# our mpconfigport.h as the current working directory.
(
    cd "${PORT_CONFIG_DIR}"
    make -f "${WRAPPER_MK}" \
        MICROPYTHON_TOP="${MICROPYTHON_TOP}" \
        BUILD="${BUILD_DIR}" \
        PACKAGE_DIR="${PACKAGE_DIR}" \
        QSTR_DEFS="qstrdefsport.h" \
        EXTRA_SRC_QSTR="${EXTRA_SRC_QSTR}" \
        FROZEN_MANIFEST="${FROZEN_MANIFEST}" \
        MPY_LIB_DIR="${MPY_LIB_DIR}" \
        MICROPY_MPYCROSS="${BUILD_DIR}/mpy-cross/mpy-cross"
)

echo "Copying frozen modules..."
cp "${BUILD_DIR}/frozen_content.c" "${PACKAGE_DIR}/port/frozen_content.c"

echo "Copying extra upstream sources..."
for f in "${EXTRA_UPSTREAM_SRCS[@]}" "${EXTRA_UPSTREAM_SRCS_NO_PP[@]}"; do
    mkdir -p "${PACKAGE_DIR}/$(dirname "${f}")"
    cp "${MICROPYTHON_TOP}/${f}" "${PACKAGE_DIR}/${f}"
done

# The REPL's startup banner: pyexec.c prints "MicroPython <version> on
# <date>; <board> with <MCU>" from compile-time string macros, which can't
# hold the application version (esp_app_get_description()) and are also used
# for sys.version and sys.implementation (which must keep reporting the real
# MicroPython version). So in the package's copy of pyexec.c, the banner line
# is replaced by a call to mp_port_print_banner() (repl/mp_repl.c), which
# prints "BadgePython <app version> for <board>". Fails if upstream changes
# these lines, so a changed pyexec.c is noticed rather than left unpatched.
echo "Patching the REPL banner in pyexec.c..."
python3 - "${PACKAGE_DIR}/shared/runtime/pyexec.c" <<'PYEOF'
import re
import sys

path = sys.argv[1]
src = open(path).read()
banner = re.compile(
    r'^([ \t]*)mp_hal_stdout_tx_str\(MICROPY_BANNER_NAME_AND_VERSION\);\n'
    r'[ \t]*mp_hal_stdout_tx_str\("; " MICROPY_BANNER_MACHINE\);\n'
    r'[ \t]*mp_hal_stdout_tx_str\("\\r\\n"\);\n',
    re.M,
)
src, count = banner.subn(r"\1mp_port_print_banner();\n", src)
if count != 2:
    sys.exit("error: expected 2 banner blocks in pyexec.c, found %d; update build_python.sh" % count)
open(path, "w").write(src)
PYEOF

echo "MicroPython embed port generated in ${PACKAGE_DIR}"
