/*
 * ESP-IDF's newlib only provides <sys/poll.h> (not <poll.h>), but
 * extmod/vfs_posix_file.c unconditionally does "#include <poll.h>" on
 * non-Windows builds. Forward to the real header so that compiles.
 */
#pragma once

#include <sys/poll.h>
