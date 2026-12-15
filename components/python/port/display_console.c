/*
 * On-screen REPL console (CONFIG_MICROPYTHON_DISPLAY_CONSOLE: Tanmatsu,
 * Hackaday 2025 and WHY2025, which have a keyboard, and MCH2022 and the
 * ESP32-P4 Function EV Board, which only show the console's output).
 *
 * Output: everything written to stdout (mp_hal_stdout_tx_strn(), so the
 * REPL and print()) also goes into a character grid here, which understands
 * the small VT100 subset that MicroPython's readline and REPL use (CR, LF,
 * backspace, tab, ESC [ n A/B/C/D cursor movement, ESC [ K / J erasing,
 * ESC [ H positioning; other sequences are ignored). A render task draws
 * the grid into the console's own display-sized pax buffer and sends that
 * to the display, at most every MP_DISPLAY_CONSOLE_FRAME_MS. Python's
 * drawing buffer (the pax module's default framebuffer) is never touched.
 *
 * Who owns the display: the console, until Python sends an image to the
 * display itself (bsp.display_blit(), which calls
 * mp_display_console_blit_begin()). From then on the console keeps
 * collecting output but doesn't draw it, so Python's graphics stay on the
 * screen, until mp_display_console_show(): when the user types at the REPL
 * prompt, and on every soft reset.
 *
 * Input: the bsp module's input task (modules/modbsp_input.c), which reads
 * the BSP's event queue, offers every event to
 * mp_display_console_input_event() first. While the REPL (or input(), or
 * sys.stdin.read()) waits for console input, keyboard events become console
 * input, exactly as if they were typed on the serial console, and the
 * scancode events of the same key presses are dropped. While Python code
 * runs, every event goes to Python (bsp.input_add_listener() and
 * bsp.input_get_event()), except Ctrl-C, which raises KeyboardInterrupt like
 * it does on the serial console.
 */

#include "display_console.h"

#if CONFIG_MICROPYTHON_DISPLAY_CONSOLE

#include <stdlib.h>
#include <string.h>

#include "py/misc.h"
#include "py/mphal.h"
#include "shared/readline/readline.h"
#include "shared/runtime/interrupt_char.h"

#include "bsp/display.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "pax_fonts.h"
#include "pax_gfx.h"
#include "pax_text.h"

static const char *TAG = "mp_display_console";

// Shortest time between two frames, so that a burst of output (e.g. a
// print() loop) doesn't spend all its time on display transfers.
#define MP_DISPLAY_CONSOLE_FRAME_MS (33)

// Use the font at twice its design size, unless that leaves fewer columns
// than this (small displays, e.g. Hackaday 2025's 428x142).
#define MP_DISPLAY_CONSOLE_MIN_COLS_2X (50)

// Tanmatsu's BSP sends Tab, Backspace and Space both as navigation and as
// keyboard (text) events, so the navigation events are ignored there. Other
// BSPs (Hackaday 2025's and WHY2025's) only send navigation events for these
// keys.
#if CONFIG_BSP_TARGET_TANMATSU
#define MP_DISPLAY_CONSOLE_NAV_TEXT_KEYS (0)
#else
#define MP_DISPLAY_CONSOLE_NAV_TEXT_KEYS (1)
#endif

#define MP_DISPLAY_CONSOLE_BG     (0xFF000000)
#define MP_DISPLAY_CONSOLE_FG     (0xFFE0E0E0)
#define MP_DISPLAY_CONSOLE_CURSOR (0xFF40C040)

// The character grid.
static int   cols, rows;          // grid size in characters
static float char_w, char_h;      // character cell size in pixels
static float font_size;           // pax text size
static char *cells       = NULL;  // rows x cols characters, ' ' when empty
static bool *row_dirty   = NULL;  // rows that changed since the last frame
static int   cursor_x    = 0;
static int   cursor_y    = 0;
static bool  full_redraw = true;

// Escape sequence parser state.
enum { ESC_NONE, ESC_START, ESC_CSI };
static int esc_state = ESC_NONE;
static int esc_params[4];
static int esc_num_params;

static SemaphoreHandle_t grid_lock    = NULL;  // the grid and parser state
static SemaphoreHandle_t display_lock = NULL;  // drawing and sending frames
static TaskHandle_t      render_task  = NULL;
static volatile bool     console_owns_display = true;
// Whether the board has a keyboard to type into the console with (boards
// without one, like MCH2022, only show the console's output).
static bool              console_has_keyboard = false;

static pax_buf_t term_buf;
static size_t    display_h_res, display_v_res;

/******************************************************************************/
// The character grid (call with grid_lock held)

static void grid_clear_row(int row, int from, int to) {
    if (from < to) {
        memset(cells + row * cols + from, ' ', to - from);
        row_dirty[row] = true;
    }
}

static void grid_line_feed(void) {
    if (cursor_y < rows - 1) {
        cursor_y++;
        return;
    }
    // Scroll everything up by one line.
    memmove(cells, cells + cols, (size_t)(rows - 1) * cols);
    memset(cells + (size_t)(rows - 1) * cols, ' ', cols);
    full_redraw = true;
}

static void grid_put(char c) {
    if (cursor_x >= cols) {
        // Wrap to the next line.
        cursor_x = 0;
        grid_line_feed();
    }
    cells[cursor_y * cols + cursor_x] = c;
    row_dirty[cursor_y]               = true;
    cursor_x++;
}

static int clamp(int value, int min, int max) {
    return value < min ? min : value > max ? max : value;
}

// Handles the final byte of an ESC [ ... sequence.
static void grid_csi(char final) {
    int n = (esc_num_params > 0 && esc_params[0] > 0) ? esc_params[0] : 1;
    switch (final) {
        case 'A':
            cursor_y = clamp(cursor_y - n, 0, rows - 1);
            break;
        case 'B':
            cursor_y = clamp(cursor_y + n, 0, rows - 1);
            break;
        case 'C':
            cursor_x = clamp(cursor_x + n, 0, cols - 1);
            break;
        case 'D':
            cursor_x = clamp(cursor_x - n, 0, cols - 1);
            break;
        case 'H':
        case 'f':
            cursor_y = clamp((esc_num_params > 0 && esc_params[0] > 0 ? esc_params[0] : 1) - 1, 0, rows - 1);
            cursor_x = clamp((esc_num_params > 1 && esc_params[1] > 0 ? esc_params[1] : 1) - 1, 0, cols - 1);
            break;
        case 'K': {
            int mode = esc_num_params > 0 ? esc_params[0] : 0;
            int x    = cursor_x < cols ? cursor_x : cols;
            if (mode == 0) {
                grid_clear_row(cursor_y, x, cols);
            } else if (mode == 1) {
                grid_clear_row(cursor_y, 0, x < cols ? x + 1 : cols);
            } else {
                grid_clear_row(cursor_y, 0, cols);
            }
            break;
        }
        case 'J': {
            int mode = esc_num_params > 0 ? esc_params[0] : 0;
            if (mode == 2 || mode == 3) {
                memset(cells, ' ', (size_t)rows * cols);
                full_redraw = true;
            } else if (mode == 0) {
                grid_clear_row(cursor_y, cursor_x < cols ? cursor_x : cols, cols);
                for (int row = cursor_y + 1; row < rows; row++) {
                    grid_clear_row(row, 0, cols);
                }
            }
            break;
        }
        default:
            // Colors (m) and anything else: ignored.
            break;
    }
}

static void grid_write_byte(char c) {
    unsigned char u = (unsigned char)c;
    if (esc_state == ESC_START) {
        if (c == '[') {
            esc_state      = ESC_CSI;
            esc_num_params = 0;
            memset(esc_params, 0, sizeof(esc_params));
        } else {
            esc_state = ESC_NONE;
        }
        return;
    }
    if (esc_state == ESC_CSI) {
        if (c >= '0' && c <= '9') {
            if (esc_num_params == 0) {
                esc_num_params = 1;
            }
            int *p = &esc_params[esc_num_params - 1];
            *p     = *p * 10 + (c - '0');
        } else if (c == ';') {
            if (esc_num_params == 0) {
                esc_num_params = 1;
            }
            if (esc_num_params < (int)MP_ARRAY_SIZE(esc_params)) {
                esc_num_params++;
            }
        } else if (u >= 0x40 && u <= 0x7e) {
            grid_csi(c);
            esc_state = ESC_NONE;
        } else if (c != '?') {
            esc_state = ESC_NONE;
        }
        return;
    }
    switch (c) {
        case '\x1b':
            esc_state = ESC_START;
            break;
        case '\r':
            cursor_x = 0;
            break;
        case '\n':
            grid_line_feed();
            break;
        case '\b':
            if (cursor_x > 0) {
                cursor_x = (cursor_x > cols ? cols : cursor_x) - 1;
            }
            break;
        case '\t':
            do {
                grid_put(' ');
            } while (cursor_x % 8 != 0 && cursor_x < cols);
            break;
        default:
            if (u >= 0x20 && u < 0x7f) {
                grid_put(c);
            } else if (u >= 0xc0) {
                // The first byte of a UTF-8 character: the font only covers
                // ASCII, so show a placeholder (and skip the other bytes).
                grid_put('?');
            }
            break;
    }
}

void mp_display_console_write(const char *str, size_t len) {
    if (cells == NULL) {
        return;
    }
    xSemaphoreTake(grid_lock, portMAX_DELAY);
    for (size_t i = 0; i < len; i++) {
        grid_write_byte(str[i]);
    }
    xSemaphoreGive(grid_lock);
    xTaskNotifyGive(render_task);
}

/******************************************************************************/
// Rendering

static void render_row(int row, char *line) {
    memcpy(line, cells + row * cols, cols);
    line[cols] = '\0';
    pax_simple_rect(&term_buf, MP_DISPLAY_CONSOLE_BG, 0, row * char_h, cols * char_w + char_w, char_h);
    pax_draw_text(&term_buf, MP_DISPLAY_CONSOLE_FG, pax_font_sky_mono, font_size, 0, row * char_h, line);
}

static void render_task_fn(void *arg) {
    (void)arg;
    char *line          = malloc(cols + 1);
    int   drawn_cursor_y = 0;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        // Let a burst of output collect before drawing it.
        vTaskDelay(pdMS_TO_TICKS(MP_DISPLAY_CONSOLE_FRAME_MS));
        xSemaphoreTake(display_lock, portMAX_DELAY);
        if (!console_owns_display) {
            xSemaphoreGive(display_lock);
            continue;
        }
        // Don't draw into the buffer while the previous frame is still
        // being sent to the display.
        bsp_display_wait(100);

        xSemaphoreTake(grid_lock, portMAX_DELAY);
        if (full_redraw) {
            pax_background(&term_buf, MP_DISPLAY_CONSOLE_BG);
            for (int row = 0; row < rows; row++) {
                row_dirty[row] = true;
            }
            full_redraw = false;
        }
        // The rows with the old and the new cursor.
        row_dirty[drawn_cursor_y] = true;
        row_dirty[cursor_y]       = true;
        for (int row = 0; row < rows; row++) {
            if (row_dirty[row]) {
                render_row(row, line);
                row_dirty[row] = false;
            }
        }
        int x = cursor_x < cols ? cursor_x : cols - 1;
        pax_simple_rect(&term_buf, MP_DISPLAY_CONSOLE_CURSOR, x * char_w, cursor_y * char_h, char_w, char_h);
        char under[2] = {cells[cursor_y * cols + x], '\0'};
        pax_draw_text(&term_buf, MP_DISPLAY_CONSOLE_BG, pax_font_sky_mono, font_size, x * char_w, cursor_y * char_h,
                      under);
        drawn_cursor_y = cursor_y;
        xSemaphoreGive(grid_lock);

        esp_err_t err = bsp_display_blit(0, 0, display_h_res, display_v_res, pax_buf_get_pixels(&term_buf));
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Failed to send frame: %s", esp_err_to_name(err));
        }
        xSemaphoreGive(display_lock);
    }
}

void mp_display_console_blit_begin(void) {
    if (cells == NULL) {
        return;
    }
    xSemaphoreTake(display_lock, portMAX_DELAY);
    console_owns_display = false;
}

void mp_display_console_blit_end(void) {
    if (cells == NULL) {
        return;
    }
    xSemaphoreGive(display_lock);
}

void mp_display_console_show(void) {
    if (cells == NULL || console_owns_display) {
        return;
    }
    xSemaphoreTake(display_lock, portMAX_DELAY);
    console_owns_display = true;
    xSemaphoreTake(grid_lock, portMAX_DELAY);
    full_redraw = true;
    xSemaphoreGive(grid_lock);
    xSemaphoreGive(display_lock);
    xTaskNotifyGive(render_task);
}

/******************************************************************************/
// Keyboard input

// Whether keyboard input should go to the console: while nothing runs that
// could use it (the REPL prompt, raw REPL: pyexec only enables the Ctrl-C
// interrupt char while it runs Python code), or while Python itself waits
// for console input (input(), sys.stdin.read()).
static bool console_wants_input(void) {
    return mp_interrupt_char == -1 || mp_hal_stdin_waiting();
}

static void console_type(const char *str, size_t len) {
    mp_display_console_show();
    mp_hal_stdin_inject(str, len);
}

bool mp_display_console_input_event(const bsp_input_event_t *event) {
    if (cells == NULL || !console_has_keyboard) {
        return false;
    }
    if (event->type == INPUT_EVENT_TYPE_KEYBOARD) {
        char     c         = event->args_keyboard.ascii;
        uint32_t modifiers = event->args_keyboard.modifiers;
        if ((modifiers & BSP_INPUT_MODIFIER_CTRL) && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
            c &= 0x1f;  // Ctrl-letter: the matching control character
        }
        if (!console_wants_input()) {
            // Python code is running: only Ctrl-C is taken, to interrupt it.
            if (c == CHAR_CTRL_C && mp_interrupt_char == CHAR_CTRL_C) {
                mp_hal_stdin_inject(&c, 1);
                return true;
            }
            return false;
        }
        if (c != '\0' && (unsigned char)c < 0x80) {
            console_type(&c, 1);
        }
        return true;
    }
    if (!console_wants_input()) {
        return false;
    }
    if (event->type == INPUT_EVENT_TYPE_SCANCODE) {
        // The same key presses arrive as keyboard or navigation events.
        return true;
    }
    if (event->type == INPUT_EVENT_TYPE_NAVIGATION) {
        char const *seq = NULL;
        switch (event->args_navigation.key) {
            case BSP_INPUT_NAVIGATION_KEY_RETURN: seq = "\r"; break;
            case BSP_INPUT_NAVIGATION_KEY_UP:     seq = "\x1b[A"; break;
            case BSP_INPUT_NAVIGATION_KEY_DOWN:   seq = "\x1b[B"; break;
            case BSP_INPUT_NAVIGATION_KEY_RIGHT:  seq = "\x1b[C"; break;
            case BSP_INPUT_NAVIGATION_KEY_LEFT:   seq = "\x1b[D"; break;
            case BSP_INPUT_NAVIGATION_KEY_HOME:   seq = "\x1b[H"; break;
            case BSP_INPUT_NAVIGATION_KEY_END:    seq = "\x1b[F"; break;
#if MP_DISPLAY_CONSOLE_NAV_TEXT_KEYS
            case BSP_INPUT_NAVIGATION_KEY_TAB:       seq = "\t"; break;
            case BSP_INPUT_NAVIGATION_KEY_BACKSPACE: seq = "\b"; break;
            case BSP_INPUT_NAVIGATION_KEY_SPACE_L:
            case BSP_INPUT_NAVIGATION_KEY_SPACE_M:
            case BSP_INPUT_NAVIGATION_KEY_SPACE_R:   seq = " "; break;
#else
            case BSP_INPUT_NAVIGATION_KEY_TAB:
            case BSP_INPUT_NAVIGATION_KEY_BACKSPACE:
            case BSP_INPUT_NAVIGATION_KEY_SPACE_L:
            case BSP_INPUT_NAVIGATION_KEY_SPACE_M:
            case BSP_INPUT_NAVIGATION_KEY_SPACE_R:
                // These keys also send keyboard events, which are used.
                return true;
#endif
            default:
                // Function keys etc.: left to Python.
                return false;
        }
        if (event->args_navigation.state) {
            console_type(seq, strlen(seq));
        }
        return true;
    }
    return false;
}

/******************************************************************************/
// Setup

void mp_display_console_init(void) {
    if (cells != NULL) {
        return;
    }
    bsp_display_color_format_t format;
    bsp_display_endianness_t   endian;
    if (bsp_display_get_parameters(&display_h_res, &display_v_res, &format, &endian) != ESP_OK) {
        ESP_LOGI(TAG, "No display, not starting the display console");
        return;
    }
    pax_buf_type_t type;
    switch (format) {
        case BSP_DISPLAY_COLOR_FORMAT_16_565RGB: type = PAX_BUF_16_565RGB; break;
        case BSP_DISPLAY_COLOR_FORMAT_24_888RGB: type = PAX_BUF_24_888RGB; break;
        case BSP_DISPLAY_COLOR_FORMAT_32_8888ARGB: type = PAX_BUF_32_8888ARGB; break;
        default:
            ESP_LOGW(TAG, "Display format %d not supported, not starting the display console", (int)format);
            return;
    }
    void *pixels = heap_caps_aligned_alloc(64, pax_buf_calc_size_dynamic(display_h_res, display_v_res, type),
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (pixels == NULL) {
        ESP_LOGE(TAG, "Out of memory, not starting the display console");
        return;
    }
    pax_buf_init(&term_buf, pixels, display_h_res, display_v_res, type);
    pax_buf_reversed(&term_buf, endian == BSP_DISPLAY_ENDIAN_BIG);
    pax_orientation_t orientation = PAX_O_UPRIGHT;
    switch (bsp_display_get_default_rotation()) {
        case BSP_DISPLAY_ROTATION_90: orientation = PAX_O_ROT_CCW; break;
        case BSP_DISPLAY_ROTATION_180: orientation = PAX_O_ROT_HALF; break;
        case BSP_DISPLAY_ROTATION_270: orientation = PAX_O_ROT_CW; break;
        default: break;
    }
    pax_buf_set_orientation(&term_buf, orientation);

    // The monospace font at twice its design size, or at its design size on
    // small displays (whole multiples keep the bitmap font sharp).
    for (int scale = 2; scale >= 1; scale--) {
        font_size     = pax_font_sky_mono->default_size * scale;
        pax_vec2f dim = pax_text_size(pax_font_sky_mono, font_size, "M");
        char_w        = dim.x;
        char_h        = dim.y;
        cols          = (int)(pax_buf_get_width(&term_buf) / char_w);
        rows          = (int)(pax_buf_get_height(&term_buf) / char_h);
        if (cols >= MP_DISPLAY_CONSOLE_MIN_COLS_2X) {
            break;
        }
    }

    char *grid  = malloc((size_t)rows * cols);
    row_dirty   = calloc(rows, sizeof(bool));
    grid_lock   = xSemaphoreCreateMutex();
    display_lock = xSemaphoreCreateMutex();
    if (grid == NULL || row_dirty == NULL || grid_lock == NULL || display_lock == NULL) {
        ESP_LOGE(TAG, "Out of memory, not starting the display console");
        return;
    }
    memset(grid, ' ', (size_t)rows * cols);
    if (xTaskCreate(render_task_fn, "mp_display_con", 4096, NULL, CONFIG_MICROPYTHON_TASK_PRIORITY, &render_task) !=
        pdPASS) {
        ESP_LOGE(TAG, "Failed to start the display console task");
        return;
    }
    console_has_keyboard = !bsp_input_needs_on_screen_keyboard();
    // Only now: a non-NULL grid tells everything else the console is up.
    cells = grid;
    ESP_LOGI(TAG, "Display console: %d x %d characters", cols, rows);
    xTaskNotifyGive(render_task);
}

#endif // CONFIG_MICROPYTHON_DISPLAY_CONSOLE
