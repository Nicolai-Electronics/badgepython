/*
 * Console I/O HAL for MicroPython (py/mphal.h): mp_hal_stdin_rx_chr(),
 * mp_hal_stdout_tx_strn(), mp_hal_stdio_poll() and the interrupt-char
 * (Ctrl-C) handling, on top of the ESP-IDF console peripheral drivers.
 *
 * Why the drivers are installed here instead of just using stdio:
 *
 * - Output: without a driver, ESP-IDF's USB Serial/JTAG VFS writes straight
 *   into the 64-byte TX FIFO and only "flushes" it (marks the USB IN packet
 *   as ready to send) on '\n', when the FIFO is full, or on fsync(). fflush()
 *   doesn't call fsync(), so any output not ending in a newline - like the
 *   REPL's ">>> " prompt or echoed keystrokes - sat in the FIFO until some
 *   later output (often an unrelated ESP_LOG line) pushed it out. With the
 *   driver installed, its TX ISR flushes every packet it queues, so all
 *   output is sent immediately.
 * - Input: the driver gives us blocking reads, so a dedicated reader task
 *   can sleep until data arrives (no polling), and can see Ctrl-C while
 *   Python code is running and raise KeyboardInterrupt.
 *
 * The VFS layer is switched to the driver too (usb_serial_jtag_vfs_use_driver()
 * / uart_vfs_dev_use_driver()), so ESP_LOG and printf() output from other
 * tasks keep working and go through the same driver queue instead of writing
 * to the FIFO behind the driver's back.
 */

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "py/mphal.h"
#include "py/runtime.h"
#include "py/stream.h"

#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "display_console.h"

#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#define MP_CONSOLE_USJ (1)
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#elif CONFIG_ESP_CONSOLE_UART
#define MP_CONSOLE_UART (1)
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#endif

static const char *TAG = "mp_console";

// Driver ring buffer sizes. The RX side is generous so that pasting a large
// block of code (paste mode, or pyboard.py's raw REPL which doesn't use
// flow control) doesn't overflow while the REPL task is busy.
#define MP_CONSOLE_DRIVER_RX_BUF_SIZE (2048)
#define MP_CONSOLE_DRIVER_TX_BUF_SIZE (2048)

// Size of the stdin buffer between the reader task and the MicroPython task.
// The ESP-IDF console drivers have no RX flow control (their RX ISR drops
// data when the driver's buffer is full), and the REPL consumes pasted text
// slower than USB delivers it (it echoes every character), so this buffer
// bounds how much text can be pasted in one go in paste mode (Ctrl-E). It
// lives in PSRAM when available; the raw-paste protocol used by mpremote and
// pyboard.py has its own flow control and isn't limited by it.
#define MP_CONSOLE_STDIN_BUF_SIZE       (32 * 1024)
#define MP_CONSOLE_STDIN_BUF_SIZE_SMALL (2 * 1024)  // without PSRAM

// Output is handed to the driver in chunks of at most this size (the driver
// can't queue a write larger than its TX buffer in one go).
#define MP_CONSOLE_TX_CHUNK (512)

// How long a write may wait for room in the TX buffer before we decide the
// host isn't reading (e.g. USB connected but no terminal open) and start
// dropping output, like ESP-IDF's own console VFS does.
#define MP_CONSOLE_TX_TIMEOUT_MS (50)

// While waiting for input, wake up at least this often to run scheduled
// callbacks (micropython.schedule(), e.g. from input hooks). Input and
// Ctrl-C wake the waiting task immediately.
#define MP_CONSOLE_STDIN_POLL_MS (10)

#define MP_CONSOLE_READER_STACK_SIZE (3072)

static StreamBufferHandle_t stdin_buf     = NULL;
static SemaphoreHandle_t    stdin_event   = NULL;  // given on new input or Ctrl-C
static SemaphoreHandle_t    stdin_wr_lock = NULL;  // stdin_buf has more than one writer
static volatile bool        stdin_waiting = false; // in mp_hal_stdin_rx_chr(), waiting for input
static bool                 driver_ok     = false;

/* ------------------------------------------------------------------------ */
/* The interrupt char                                                        */
/* ------------------------------------------------------------------------ */

// Provided here instead of by shared/runtime/interrupt_char.c so that
// setting the char and the reader task's check-and-raise are atomic with
// respect to each other: pyexec.c does mp_hal_set_interrupt_char(-1)
// followed by mp_handle_pending() to discard a KeyboardInterrupt that
// arrived just as the code finished. Without the lock, the reader task
// (possibly on the other core) could see the old char, get preempted, and
// schedule the exception after that cleanup, leaving a stray pending
// KeyboardInterrupt that would be raised outside of any handler.
int mp_interrupt_char = -1;

void mp_hal_set_interrupt_char(int c) {
    mp_uint_t state = MICROPY_BEGIN_ATOMIC_SECTION();
    mp_interrupt_char = c;
    MICROPY_END_ATOMIC_SECTION(state);
}

/* ------------------------------------------------------------------------ */
/* Low-level console driver access                                           */
/* ------------------------------------------------------------------------ */

static void console_driver_init(void) {
    // Push out anything buffered by stdio before switching the VFS over.
    fflush(stdout);
    fsync(fileno(stdout));

#if MP_CONSOLE_USJ
    esp_err_t err = ESP_OK;
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t config = {
            .tx_buffer_size = MP_CONSOLE_DRIVER_TX_BUF_SIZE,
            .rx_buffer_size = MP_CONSOLE_DRIVER_RX_BUF_SIZE,
        };
        err = usb_serial_jtag_driver_install(&config);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to install USB Serial/JTAG driver: %s", esp_err_to_name(err));
        return;
    }
    usb_serial_jtag_vfs_use_driver();
    driver_ok = true;
#elif MP_CONSOLE_UART
    esp_err_t err = ESP_OK;
    if (!uart_is_driver_installed(CONFIG_ESP_CONSOLE_UART_NUM)) {
        err = uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, MP_CONSOLE_DRIVER_RX_BUF_SIZE,
                                  MP_CONSOLE_DRIVER_TX_BUF_SIZE, 0, NULL, 0);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to install UART driver: %s", esp_err_to_name(err));
        return;
    }
    uart_vfs_dev_use_driver(CONFIG_ESP_CONSOLE_UART_NUM);
    driver_ok = true;
#endif
}

// Blocks until at least one byte is available, then returns as many as are
// available (up to len).
static size_t console_read(uint8_t *buf, size_t len) {
#if MP_CONSOLE_USJ
    if (driver_ok) {
        int n = usb_serial_jtag_read_bytes(buf, len, portMAX_DELAY);
        return n > 0 ? (size_t)n : 0;
    }
#elif MP_CONSOLE_UART
    if (driver_ok) {
        int n = uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, buf, 1, portMAX_DELAY);
        if (n <= 0) {
            return 0;
        }
        size_t available = 0;
        uart_get_buffered_data_len(CONFIG_ESP_CONSOLE_UART_NUM, &available);
        if (available > len - 1) {
            available = len - 1;
        }
        if (available > 0) {
            int m = uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, buf + 1, available, 0);
            if (m > 0) {
                n += m;
            }
        }
        return (size_t)n;
    }
#endif
    // Fallback for other console types (or if the driver failed to
    // install): poll the non-blocking stdio console.
    for (;;) {
        int c = fgetc(stdin);
        if (c != EOF) {
            buf[0] = (uint8_t)c;
            return 1;
        }
        clearerr(stdin);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static void console_write(const char *str, size_t len) {
#if MP_CONSOLE_USJ
    if (driver_ok) {
        static bool tx_stalled = false;
        while (len > 0) {
            if (!usb_serial_jtag_is_connected()) {
                // No USB host: nobody to send to, drop the output.
                return;
            }
            size_t     n    = len < MP_CONSOLE_TX_CHUNK ? len : MP_CONSOLE_TX_CHUNK;
            TickType_t wait = tx_stalled ? 0 : pdMS_TO_TICKS(MP_CONSOLE_TX_TIMEOUT_MS);
            if (usb_serial_jtag_write_bytes(str, n, wait) <= 0) {
                // The host isn't picking up data (no terminal open). Drop
                // output without waiting until it starts reading again.
                tx_stalled = true;
                return;
            }
            tx_stalled = false;
            str += n;
            len -= n;
        }
        return;
    }
#elif MP_CONSOLE_UART
    if (driver_ok) {
        // A UART always drains at the baud rate, so blocking is bounded.
        uart_write_bytes(CONFIG_ESP_CONSOLE_UART_NUM, str, len);
        return;
    }
#endif
    fwrite(str, 1, len, stdout);
    fflush(stdout);
    fsync(fileno(stdout));
}

/* ------------------------------------------------------------------------ */
/* stdin reader task                                                         */
/* ------------------------------------------------------------------------ */

// Moves console input into stdin_buf. Runs at a higher priority than the
// MicroPython task so that it sees Ctrl-C even while Python code is busy,
// in which case it raises KeyboardInterrupt instead of queueing the byte
// (same as upstream ports do from their UART/USB RX interrupt handlers).
// Adds console input to stdin_buf, raising KeyboardInterrupt instead of
// queueing the interrupt char (Ctrl-C) while it's enabled. stdin_buf is
// written by both the reader task and (through mp_hal_stdin_inject()) the
// display console's keyboard input, and FreeRTOS stream buffers only support
// one writer at a time, hence the lock.
static void stdin_add(const uint8_t *buf, size_t n) {
    xSemaphoreTake(stdin_wr_lock, portMAX_DELAY);
    size_t start = 0;
    for (size_t i = 0; i < n; i++) {
        mp_uint_t state        = MICROPY_BEGIN_ATOMIC_SECTION();
        bool      is_interrupt = (buf[i] == mp_interrupt_char);
        if (is_interrupt) {
            mp_sched_keyboard_interrupt();
        }
        MICROPY_END_ATOMIC_SECTION(state);
        if (is_interrupt) {
            if (i > start) {
                xStreamBufferSend(stdin_buf, &buf[start], i - start, portMAX_DELAY);
            }
            start = i + 1;
            // Wake the MicroPython task if it's waiting for input, so
            // it raises the exception right away.
            xSemaphoreGive(stdin_event);
        }
    }
    if (n > start) {
        // Blocks (applying back-pressure on the driver's RX buffer) if
        // the MicroPython task isn't consuming input.
        xStreamBufferSend(stdin_buf, &buf[start], n - start, portMAX_DELAY);
        xSemaphoreGive(stdin_event);
    }
    xSemaphoreGive(stdin_wr_lock);
}

// Moves console input into stdin_buf. Runs at a higher priority than the
// MicroPython task so that it sees Ctrl-C even while Python code is busy,
// in which case it raises KeyboardInterrupt instead of queueing the byte
// (same as upstream ports do from their UART/USB RX interrupt handlers).
static void console_reader_task(void *arg) {
    (void)arg;
    uint8_t buf[64];
    for (;;) {
        size_t n = console_read(buf, sizeof(buf));
        stdin_add(buf, n);
    }
}

void mp_hal_stdin_inject(const char *data, size_t len) {
    if (stdin_buf != NULL) {
        stdin_add((const uint8_t *)data, len);
    }
}

bool mp_hal_stdin_waiting(void) {
    return stdin_waiting;
}

void mp_hal_console_init(void) {
    if (stdin_buf != NULL) {
        return;
    }
    static StaticStreamBuffer_t stdin_buf_struct;
    size_t                      size    = MP_CONSOLE_STDIN_BUF_SIZE;
    uint8_t                    *storage = heap_caps_malloc(size + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (storage == NULL) {
        size    = MP_CONSOLE_STDIN_BUF_SIZE_SMALL;
        storage = heap_caps_malloc(size + 1, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (storage != NULL) {
        // A stream buffer holds one byte less than its storage size.
        stdin_buf = xStreamBufferCreateStatic(size + 1, 1, storage, &stdin_buf_struct);
    }
    stdin_event   = xSemaphoreCreateBinary();
    stdin_wr_lock = xSemaphoreCreateMutex();
    if (stdin_buf == NULL || stdin_event == NULL || stdin_wr_lock == NULL) {
        ESP_LOGE(TAG, "Failed to allocate stdin buffer");
        abort();
    }
    console_driver_init();
    BaseType_t res = xTaskCreate(console_reader_task, "mp_stdin", MP_CONSOLE_READER_STACK_SIZE, NULL,
                                 CONFIG_MICROPYTHON_TASK_PRIORITY + 1, NULL);
    if (res != pdPASS) {
        ESP_LOGE(TAG, "Failed to create stdin reader task");
        abort();
    }
}

/* ------------------------------------------------------------------------ */
/* MicroPython HAL                                                           */
/* ------------------------------------------------------------------------ */

int mp_hal_stdin_rx_chr(void) {
    for (;;) {
        uint8_t c;
        if (xStreamBufferReceive(stdin_buf, &c, 1, 0) == 1) {
            return c;
        }
        // Nothing buffered: run scheduled callbacks and raise any pending
        // exception (KeyboardInterrupt from the reader task), as upstream's
        // MICROPY_EVENT_POLL_HOOK does. Only raise if there is a handler to
        // catch it: pyexec's REPL loop reads input outside of any nlr
        // context (where a pending exception can only be a stale one), and
        // raising there would end in nlr_jump_fail().
        mp_handle_pending(MP_STATE_THREAD(nlr_top) != NULL ? MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS
                                                           : MP_HANDLE_PENDING_CALLBACKS_AND_CLEAR_EXCEPTIONS);
        // Sleep until input arrives (or Ctrl-C), or the poll interval passes.
        // (Only flagged as waiting around the wait itself: mp_handle_pending()
        // above may raise and leave this function.)
        stdin_waiting = true;
        xSemaphoreTake(stdin_event, pdMS_TO_TICKS(MP_CONSOLE_STDIN_POLL_MS));
        stdin_waiting = false;
    }
}

mp_uint_t mp_hal_stdout_tx_strn(const char *str, size_t len) {
    if (len > 0) {
        console_write(str, len);
#if CONFIG_MICROPYTHON_DISPLAY_CONSOLE
        mp_display_console_write(str, len);
#endif
    }
    return len;
}

uintptr_t mp_hal_stdio_poll(uintptr_t poll_flags) {
    uintptr_t ret = 0;
    if ((poll_flags & MP_STREAM_POLL_RD) && stdin_buf != NULL && !xStreamBufferIsEmpty(stdin_buf)) {
        ret |= MP_STREAM_POLL_RD;
    }
    if (poll_flags & MP_STREAM_POLL_WR) {
        ret |= MP_STREAM_POLL_WR;
    }
    return ret;
}
