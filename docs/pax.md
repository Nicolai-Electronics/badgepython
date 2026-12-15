# `pax`: graphics

The `pax` module is the [PAX graphics library](https://github.com/robotman2412/pax-graphics)
(version 2.2.2) for Python. You draw into a buffer (an image in memory) and
then show it on the screen with [`bsp.display_blit()`](bsp.md#display).

Names are PAX's C names without the `pax_` prefix: `pax_draw_rect()` in C
is `pax.draw_rect()` in Python, and the constant `PAX_BUF_16_565RGB` is
`pax.BUF_16_565RGB`. So the
[PAX documentation](https://github.com/robotman2412/pax-graphics/tree/main/docs)
applies too.

```python
import bsp, pax

pax.background(0xFF000000)                                   # black
pax.draw_rect(0xFFFF0000, 10, 10, 100, 60)                   # red rectangle
pax.draw_text(0xFFFFFFFF, pax.FONT_SAIRA_REGULAR, 24, 10, 80, "Hello, PAX")
bsp.display_blit()                                           # show it
```

## Contents

- [Basics](#basics): the target buffer, colors, coordinates, errors
- [Buffers](#buffers)
- [Pixels and filling](#pixels-and-filling)
- [Shapes](#shapes)
- [Text and fonts](#text-and-fonts)
- [Images and blits](#images-and-blits)
- [Shaders](#shaders)
- [Transformations](#transformations)
- [Clipping](#clipping)
- [Dirty area](#dirty-area)
- [Orientation](#orientation)
- [Colors](#colors)
- [Geometry helpers](#geometry-helpers)
- [Errors and other functions](#errors-and-other-functions)
- [Constants](#constants)

## Basics

### The target buffer

Every function that draws on, or reads from, a buffer works on the
display's framebuffer unless you give it another buffer. There are three
ways to choose a buffer:

```python
import pax

b = pax.Buffer(100, 100)

pax.draw_rect(0xFF00FF00, 0, 0, 10, 10)          # 1. the display framebuffer
pax.draw_rect(b, 0xFF00FF00, 0, 0, 10, 10)       # 2. a pax.Buffer as the first argument
pax.draw_rect(0xFF00FF00, 0, 0, 10, 10, buf=b)   # 3. the buf= keyword
b.draw_rect(0xFF00FF00, 0, 0, 10, 10)            # 4. as a method of the buffer
print(hex(b.get_pixel(5, 5)))
```

Functions whose own first argument is an image buffer (`blit()`,
`draw_sprite()`, `draw_image()`, `scaled_image()` and their variants) only
treat a leading buffer as the target when it's followed by a second
buffer: `pax.blit(image, x, y)` draws on the framebuffer and
`pax.blit(target, image, x, y)` draws on `target`.

### Colors

Colors are 32-bit ARGB integers: `0xAARRGGBB`. The alpha byte (`AA`)
matters: `0xFF0000FF` is opaque blue, `0x800000FF` is half-transparent
blue, and `0x000000FF` is fully transparent, so it draws nothing. See
[Colors](#colors) for helpers.

### Coordinates and values

- Coordinates and sizes are numbers in pixels; most can be floats. (0, 0)
  is the top-left corner.
- Angles are in radians.
- PAX's C structs are tuples: a vector is `(x, y)`, a rectangle is
  `(x, y, width, height)` and a 2D matrix is `(a0, a1, a2, b0, b1, b2)`.
  Lists of points are sequences of `(x, y)` tuples.

### Errors

PAX errors raise exceptions: `MemoryError` when out of memory,
`ValueError` for bad parameters, and `pax.PaxError` for other errors.
Drawing or reading pixels outside the buffer is not an error: drawing is
clipped, and `get_pixel()` returns 0.

```python
import pax

b = pax.Buffer(10, 10)
try:
    b.pop_2d()   # nothing to pop
except pax.PaxError as e:
    print("PaxError:", e)
```

## Buffers

### `pax.Buffer(width, height, type=BUF_32_8888ARGB, *, palette=None, reversed=False, orientation=O_UPRIGHT)`

Creates a buffer of `width` by `height` pixels.

- `type` is one of the `BUF_*` [constants](#buffer-types).
- `palette` is a list of colors, for palette types (`BUF_*_PAL`); without
  it, palette buffers get a grey ramp.
- `reversed=True` swaps the byte order of each pixel, as some displays need.
- `orientation` is one of the `O_*` [constants](#orientations).

The pixel memory is allocated outside the Python heap (in PSRAM for large
buffers), so buffers can be much larger than the Python heap. It's freed
by `deinit()`, when the buffer is garbage collected, and on soft reset.

```python
import pax

full_color = pax.Buffer(64, 64)
small = pax.Buffer(64, 64, pax.BUF_16_565RGB)
paletted = pax.Buffer(32, 32, pax.BUF_2_PAL,
                      palette=[0xFF000000, 0xFFFF0000, 0xFF00FF00, 0xFFFFFFFF])
print(full_color, small, paletted)
```

### `Buffer.deinit()`

Frees the buffer's pixel memory straight away. Using the buffer afterwards
raises `ValueError`. Buffers also work as context managers, which call
`deinit()` at the end of the `with` block.

```python
import pax

b = pax.Buffer(320, 240)
b.background(0xFF0000FF)
b.deinit()
try:
    b.get_pixel(0, 0)
except ValueError as e:
    print(e)

with pax.Buffer(100, 100) as tmp:
    tmp.background(0xFFFFFFFF)
    print(hex(tmp.get_pixel(1, 1)))
```

### `pax.default_buffer()`

Returns the display framebuffer as a `Buffer`, the buffer that functions
use when you don't give one. Raises `OSError` on a board without a
display.

```python
import pax

fb = pax.default_buffer()
print(fb, fb.buf_get_width(), "x", fb.buf_get_height())
```

### `pax.display_buffer()`

Creates a new buffer with the same size, pixel type, byte order and
orientation as the display framebuffer, so `bsp.display_blit()` accepts it.
Use it for double buffering: draw the next frame in one buffer while the
other is on screen.

```python
import bsp, pax

frames = [pax.display_buffer(), pax.display_buffer()]
for i in range(4):
    b = frames[i % 2]
    b.background(0xFF000000)
    b.draw_circle(0xFFFFFF00, 40 + 40 * i, 60, 30)
    bsp.display_wait(1000)
    bsp.display_blit(b)
```

### `buf_get_width()`, `buf_get_height()` and `buf_get_dims()`

Return the buffer's width, height, or `(width, height)`, as seen when
drawing (after orientation).

```python
import pax

print(pax.buf_get_width(), pax.buf_get_height(), pax.buf_get_dims())
b = pax.Buffer(40, 30)
print(b.buf_get_dims())   # (40, 30)
```

### `buf_get_width_raw()`, `buf_get_height_raw()` and `buf_get_dims_raw()`

Return the size of the pixel memory, ignoring orientation. On Tanmatsu the
framebuffer is rotated: it's 800x480 for drawing but 480x800 in memory.

```python
import pax

print("drawing:", pax.buf_get_dims(), "memory:", pax.buf_get_dims_raw())
print(pax.buf_get_width_raw(), pax.buf_get_height_raw())
```

### `buf_get_type()`

Returns the buffer's type, one of the `BUF_*` constants.

```python
import pax

b = pax.Buffer(8, 8, pax.BUF_16_565RGB)
print(b.buf_get_type() == pax.BUF_16_565RGB)   # True
print("display type:", pax.buf_get_type())
```

### `buf_get_size()`

Returns the size of the pixel memory in bytes.

```python
import pax

print(pax.Buffer(100, 100).buf_get_size())                     # 40000
print(pax.Buffer(100, 100, pax.BUF_16_565RGB).buf_get_size())  # 20000
```

### `buf_set_orientation(orientation)` and `buf_get_orientation()`

Set or return how drawing is rotated or mirrored onto the pixel memory, as
an `O_*` [constant](#orientations).

```python
import pax

b = pax.Buffer(100, 50)
b.buf_set_orientation(pax.O_ROT_CW)
print(b.buf_get_orientation() == pax.O_ROT_CW, b.buf_get_dims())   # True (50, 100)
```

### `buf_reversed(reversed)` and `buf_get_reversed()`

Set or return whether the bytes of each pixel are stored in reverse order,
as some displays need.

```python
import pax

b = pax.Buffer(8, 8, pax.BUF_16_565RGB)
b.buf_reversed(True)
print(b.buf_get_reversed())        # True
print("display:", pax.buf_get_reversed())
```

### `buf_set_palette(colors)` and `buf_get_palette()`

Set or return the palette of a palette buffer (`BUF_*_PAL`). The palette
is copied. `buf_get_palette()` returns `None` for other buffer types.

```python
import pax

b = pax.Buffer(16, 16, pax.BUF_2_PAL)
b.buf_set_palette([0xFF000000, 0xFFFF0000, 0xFF00FF00, 0xFF0000FF])
b.set_pixel(1, 0, 0)      # in palette buffers, colors are palette indices
print([hex(c) for c in b.buf_get_palette()])
print(b.get_pixel(0, 0))  # 1
```

### `buf_get_pixels(offset=0, length=None)` and `buf_set_pixels(data, offset=0)`

Copy raw pixel memory out of, or into, the buffer, in the buffer's own
pixel format. `offset` and `length` are in bytes.

```python
import pax

b = pax.Buffer(4, 4, pax.BUF_16_565RGB)
b.background(0xFFFF0000)
raw = b.buf_get_pixels(0, 2)
print(raw)                               # one red pixel
b.buf_set_pixels(b"\x00\x00" * 4, 0)     # make the first row black
print(hex(b.get_pixel(0, 0)), hex(b.get_pixel(0, 1)))
```

### `pax.buf_type_info(type)`

Returns `(bpp, a, r, g, b, fmt_type)` for a buffer type: the bits per
pixel, the bits per alpha, red, green and blue channel, and the
`BUF_SUBTYPE_*` value.

```python
import pax

print(pax.buf_type_info(pax.BUF_16_565RGB))   # (16, 0, 5, 6, 5, ...)
```

### `pax.buf_calc_size_dynamic(width, height, type)`

Returns how many bytes a buffer of that size and type needs.

```python
import pax

print(pax.buf_calc_size_dynamic(320, 240, pax.BUF_16_565RGB))   # 153600
```

## Pixels and filling

### `background(color)`

Fills the whole buffer with `color`, ignoring clipping and
transformations.

```python
import bsp, pax

pax.background(0xFF102040)
bsp.display_blit()
```

### `set_pixel(color, x, y)` and `get_pixel(x, y)`

Set or return one pixel's color. Pixels outside the buffer are ignored
(`get_pixel()` returns 0). In palette buffers the color is a palette
index.

```python
import pax

b = pax.Buffer(10, 10)
b.set_pixel(0xFFFF8000, 3, 4)
print(hex(b.get_pixel(3, 4)))   # 0xffff8000
print(b.get_pixel(50, 50))      # 0
```

### `merge_pixel(color, x, y)`

Blends `color` onto the pixel according to the color's alpha.

```python
import pax

b = pax.Buffer(10, 10)
b.background(0xFF0000FF)
b.merge_pixel(0x80FF0000, 0, 0)   # half-transparent red over blue
print(hex(b.get_pixel(0, 0)))
```

### `set_pixel_raw(value, x, y)` and `get_pixel_raw(x, y)`

Set or return a pixel's raw value in the buffer's own format, with no color
conversion.

```python
import pax

b = pax.Buffer(4, 4, pax.BUF_16_565RGB)
b.set_pixel_raw(0xF800, 0, 0)          # red in RGB565
print(hex(b.get_pixel_raw(0, 0)))      # 0xf800
print(hex(b.get_pixel(0, 0)))          # 0xffff0000
```

### `buf_scroll(placeholder, x, y)`

Moves the buffer's contents by `x`, `y` pixels and fills the uncovered
area with `placeholder`.

```python
import pax

b = pax.Buffer(20, 20)
b.set_pixel(0xFFFFFFFF, 0, 0)
b.buf_scroll(0xFF000000, 5, 5)
print(hex(b.get_pixel(5, 5)), hex(b.get_pixel(0, 0)))
```

## Shapes

Most shapes come in three variants:

- `draw_*` fills the shape, using the current [transformation](#transformations).
- `outline_*` draws only the outline.
- `simple_*` fills the shape without the transformation, which is faster.

All of them take the color first.

### Rectangles

- `draw_rect(color, x, y, width, height)`
- `simple_rect(color, x, y, width, height)`
- `outline_rect(color, x, y, width, height)`
- `draw_round_rect(color, x, y, width, height, radius)`
- `outline_round_rect(color, x, y, width, height, radius)`
- `draw_round_rect4(color, x, y, width, height, r0, r1, r2, r3)`: a
  different radius per corner, starting top-left and going clockwise
- `outline_round_rect4(color, x, y, width, height, r0, r1, r2, r3)`

```python
import bsp, pax

pax.background(0xFF000000)
pax.draw_rect(0xFFFF0000, 10, 10, 60, 40)
pax.simple_rect(0xFF00FF00, 80, 10, 60, 40)
pax.outline_rect(0xFFFFFFFF, 150, 10, 60, 40)
pax.draw_round_rect(0xFF0080FF, 10, 60, 60, 40, 10)
pax.outline_round_rect(0xFFFFFF00, 80, 60, 60, 40, 10)
pax.draw_round_rect4(0xFFFF00FF, 150, 60, 60, 40, 0, 5, 10, 20)
pax.outline_round_rect4(0xFF00FFFF, 220, 60, 60, 40, 20, 10, 5, 0)
bsp.display_blit()
```

### Triangles

- `draw_tri(color, x0, y0, x1, y1, x2, y2)`
- `simple_tri(color, x0, y0, x1, y1, x2, y2)`
- `outline_tri(color, x0, y0, x1, y1, x2, y2)`

```python
import bsp, pax

pax.background(0xFF000000)
pax.draw_tri(0xFFFF0000, 10, 100, 60, 10, 110, 100)
pax.simple_tri(0xFF00FF00, 120, 100, 170, 10, 220, 100)
pax.outline_tri(0xFFFFFFFF, 230, 100, 280, 10, 310, 100)
bsp.display_blit()
```

### Circles

- `draw_circle(color, x, y, radius)`
- `simple_circle(color, x, y, radius)`
- `outline_circle(color, x, y, radius)`
- `draw_hollow_circle(color, x, y, radius0, radius1)`: a ring between two
  radii
- `outline_hollow_circle(color, x, y, radius0, radius1)`

```python
import bsp, pax

pax.background(0xFF000000)
pax.draw_circle(0xFFFF0000, 50, 50, 40)
pax.simple_circle(0xFF00FF00, 140, 50, 40)
pax.outline_circle(0xFFFFFFFF, 230, 50, 40)
pax.draw_hollow_circle(0xFF0080FF, 50, 150, 25, 40)
pax.outline_hollow_circle(0xFFFFFF00, 140, 150, 25, 40)
bsp.display_blit()
```

### Arcs

Arcs are pie slices from angle `a0` to `a1`, in radians.

- `draw_arc(color, x, y, radius, a0, a1)`
- `simple_arc(color, x, y, radius, a0, a1)`
- `outline_arc(color, x, y, radius, a0, a1)`
- `draw_hollow_arc(color, x, y, radius0, radius1, a0, a1)`: part of a ring
- `outline_hollow_arc(color, x, y, radius0, radius1, a0, a1)`
- `draw_round_hollow_arc(color, x, y, radius0, radius1, a0, a1)`: with
  rounded ends
- `outline_round_hollow_arc(color, x, y, radius0, radius1, a0, a1)`

```python
import bsp, math, pax

pax.background(0xFF000000)
pax.draw_arc(0xFFFF0000, 50, 50, 40, 0, math.pi / 2)
pax.simple_arc(0xFF00FF00, 140, 50, 40, 0, math.pi)
pax.outline_arc(0xFFFFFFFF, 230, 50, 40, 0, 1.5 * math.pi)
pax.draw_hollow_arc(0xFF0080FF, 50, 150, 25, 40, 0, math.pi)
pax.outline_hollow_arc(0xFFFFFF00, 140, 150, 25, 40, 0, math.pi)
pax.draw_round_hollow_arc(0xFFFF00FF, 230, 150, 25, 40, 0, math.pi)
pax.outline_round_hollow_arc(0xFF00FFFF, 300, 150, 25, 40, 0, math.pi)
bsp.display_blit()
```

### Lines

- `draw_line(color, x0, y0, x1, y1)`
- `simple_line(color, x0, y0, x1, y1)`
- `draw_thick_line(color, x0, y0, x1, y1, thickness)`: drawn as a
  rectangle, so it looks different from `draw_line()` even with thickness 1

```python
import bsp, pax

pax.background(0xFF000000)
pax.draw_line(0xFFFFFFFF, 10, 10, 200, 100)
pax.simple_line(0xFF00FF00, 10, 100, 200, 10)
pax.draw_thick_line(0xFFFF0000, 10, 150, 200, 150, 8)
bsp.display_blit()
```

### Bézier curves

- `draw_bezier(color, x0, y0, x1, y1, x2, y2, x3, y3)`: a cubic Bézier
  curve from (x0, y0) to (x3, y3), with control points (x1, y1) and
  (x2, y2)
- `draw_bezier_part(color, x0, y0, x1, y1, x2, y2, x3, y3, from, to)`: only
  the part from `from` to `to`, where 0 is the start and 1 the end

```python
import bsp, pax

pax.background(0xFF000000)
pax.draw_bezier(0xFFFFFFFF, 10, 150, 60, 10, 150, 10, 200, 150)
pax.draw_bezier_part(0xFFFF0000, 10, 200, 60, 60, 150, 60, 200, 200, 0.25, 0.75)
bsp.display_blit()
```

### Polygons

`points` is a list of `(x, y)` tuples.

- `draw_shape(color, points)`: fills a polygon, which may be concave but
  must not cross itself
- `draw_shape_triang(color, points, triangles)`: fills a polygon already
  split into triangles; `triangles` is a list of `(i0, i1, i2)` indices
  into `points` (see `triang_concave()`)
- `outline_shape(color, points)`: draws lines between the points, without
  closing the shape
- `outline_shape_cl(color, points, close)`: like `outline_shape()`, and
  connects the last point to the first if `close` is `True`
- `outline_shape_part(color, points, from, to)`: only the part from `from`
  to `to` (0 to 1) of the outline
- `outline_shape_part_cl(color, points, close, from, to)`

```python
import bsp, pax

star = [(50, 0), (61, 35), (98, 35), (68, 57), (79, 91),
        (50, 70), (21, 91), (32, 57), (2, 35), (39, 35)]
moved = [(x + 110, y) for x, y in star]

pax.background(0xFF000000)
pax.draw_shape(0xFFFFFF00, star)
pax.draw_shape_triang(0xFFFF8000, moved, pax.triang_concave(moved))
low = [(x, y + 110) for x, y in star]
pax.outline_shape(0xFFFFFFFF, low)
pax.outline_shape_cl(0xFF00FF00, [(x + 110, y) for x, y in low], True)
pax.outline_shape_part(0xFFFF0000, [(x + 220, y) for x, y in low], 0, 0.5)
pax.outline_shape_part_cl(0xFF00FFFF, [(x + 220, y) for x, y in star], True, 0.5, 1)
bsp.display_blit()
```

## Text and fonts

### Fonts

The built-in fonts are `pax.Font` objects: `FONT_SKY`, `FONT_SKY_MONO`,
`FONT_MARKER`, `FONT_SAIRA_CONDENSED` and `FONT_SAIRA_REGULAR`.
`FONT_DEFAULT` is the default font, and `FONTS` is a tuple of all
built-in fonts. Wherever a font is expected, `None` means the default
font.

A font has three attributes: `name`, `default_size` (the size it was
designed for, which looks best) and `recommend_aa` (whether it looks
better with anti-aliasing).

```python
import pax

for font in pax.FONTS:
    print(font.name, font.default_size, font.recommend_aa)
```

### `draw_text(color, font, size, x, y, text)`

Draws `text` with its top-left corner at (x, y), `size` pixels high.
`\n` starts a new line. Returns the size of the drawn text as
`(width, height)`.

```python
import bsp, pax

pax.background(0xFF000000)
w, h = pax.draw_text(0xFFFFFFFF, pax.FONT_SAIRA_REGULAR, 24, 10, 10, "Hello\nworld")
print("text is", w, "x", h)
bsp.display_blit()
```

### `center_text(color, font, size, x, y, text)` and `right_text(color, font, size, x, y, text)`

Like `draw_text()`, but `x` is the center or the right edge of the text.

```python
import bsp, pax

width = pax.buf_get_width()
pax.background(0xFF000000)
pax.center_text(0xFFFFFFFF, pax.FONT_SKY, 18, width / 2, 10, "centered")
pax.right_text(0xFFFFFF00, pax.FONT_SKY, 18, width - 5, 40, "right-aligned")
bsp.display_blit()
```

### `draw_text_adv(color, font, size, x, y, text, halign=ALIGN_BEGIN, valign=ALIGN_BEGIN, cursorpos=-1)`

Draws text with both horizontal and vertical alignment (`ALIGN_BEGIN`,
`ALIGN_CENTER` or `ALIGN_END`). If `cursorpos` is a character index, the
cursor position at that character is returned too. Returns
`(width, height, cursor_x, cursor_y)`.

```python
import bsp, pax

w, h = pax.buf_get_dims()
pax.background(0xFF000000)
print(pax.draw_text_adv(0xFFFFFFFF, pax.FONT_SAIRA_REGULAR, 24, w / 2, h / 2,
                        "middle", pax.ALIGN_CENTER, pax.ALIGN_CENTER, 3))
bsp.display_blit()
```

### `pax.text_size(font, size, text)` and `pax.text_size_adv(font, size, text, halign=ALIGN_BEGIN, valign=ALIGN_BEGIN, cursorpos=-1)`

Return the size the text would have, without drawing it: `(width, height)`
for `text_size()` and `(width, height, cursor_x, cursor_y)` for
`text_size_adv()`.

```python
import pax

print(pax.text_size(pax.FONT_SKY_MONO, 18, "Hello"))
print(pax.text_size_adv(pax.FONT_SKY_MONO, 18, "Hello", pax.ALIGN_BEGIN, pax.ALIGN_BEGIN, 2))
```

### `pax.get_font(name)`

Returns the built-in font with that name (not case-sensitive), or `None`.

```python
import pax

font = pax.get_font("permanent marker")
print(font)
```

### `pax.store_font(path, font)` and `pax.load_font(path)`

`store_font()` saves a font to a `.pax_font` file. `load_font()` loads one
and returns a `pax.Font`. Only load font files you trust: PAX only
partly checks the file contents.

```python
import pax

pax.store_font("/int/marker.pax_font", pax.FONT_MARKER)
font = pax.load_font("/int/marker.pax_font")
print(font.name)
b = pax.Buffer(200, 40)
b.draw_text(0xFFFFFFFF, font, 30, 0, 0, "Loaded")
```

## Images and blits

Copy one buffer (the image) into another. The image's pixel type is
converted when it differs.

- **blit** copies pixels as they are, including their alpha.
- **draw_sprite** blends the image's pixels onto the target according to
  their alpha.
- **draw_image** and **scaled_image** draw the image using the current
  transformation, so they can be scaled or rotated.

The `rot` arguments are `O_*` [orientations](#orientations). The `_sized`
variants copy only the part of the image starting at
(`top_x`, `top_y`) and `top_w` by `top_h` pixels in size; a part outside
the image raises `ValueError`.

### `blit(image, x, y)`, `blit_rot(image, x, y, rot)`, `blit_sized(image, x, y, top_x, top_y, top_w, top_h)` and `blit_rot_sized(image, x, y, rot, top_x, top_y, top_w, top_h)`

Copy the image to (x, y), without blending.

```python
import bsp, pax

image = pax.Buffer(40, 20)
image.background(0xFFFF0000)
image.draw_rect(0xFF0000FF, 0, 0, 10, 10)

pax.background(0xFF000000)
pax.blit(image, 10, 10)
pax.blit_rot(image, 60, 10, pax.O_ROT_CW)
pax.blit_sized(image, 10, 60, 0, 0, 20, 20)
pax.blit_rot_sized(image, 60, 60, pax.O_ROT_HALF, 0, 0, 20, 20)
bsp.display_blit()
```

### `draw_sprite(image, x, y)`, `draw_sprite_rot(image, x, y, rot)`, `draw_sprite_sized(image, x, y, top_x, top_y, top_w, top_h)` and `draw_sprite_rot_sized(image, x, y, rot, top_x, top_y, top_w, top_h)`

Like the blits, but blending: transparent parts of the image let the
target show through.

```python
import bsp, pax

sprite = pax.Buffer(30, 30)
sprite.background(0x00000000)            # fully transparent
sprite.draw_circle(0xFFFFFF00, 15, 15, 14)

pax.background(0xFF0000FF)
pax.draw_sprite(sprite, 10, 10)
pax.draw_sprite_rot(sprite, 50, 10, pax.O_ROT_CCW)
pax.draw_sprite_sized(sprite, 90, 10, 0, 0, 15, 30)
pax.draw_sprite_rot_sized(sprite, 130, 10, pax.O_FLIP_H, 0, 0, 15, 30)
bsp.display_blit()
```

### `blit_raw(data, width, height, x, y)`, `blit_raw_rot(data, width, height, x, y, rot)`, `blit_raw_sized(data, width, height, x, y, top_x, top_y, top_w, top_h)` and `blit_raw_rot_sized(data, width, height, x, y, rot, top_x, top_y, top_w, top_h)`

Copy raw pixel data (bytes, a bytearray or anything with the buffer
protocol) of `width` by `height` pixels. The data must be in the target
buffer's own pixel format.

```python
import pax

target = pax.Buffer(20, 20, pax.BUF_16_565RGB)
red_565 = b"\x00\xf8" * (4 * 4)          # 4x4 pixels of red, little-endian RGB565
target.blit_raw(red_565, 4, 4, 2, 2)
target.blit_raw_rot(red_565, 4, 4, 8, 2, pax.O_ROT_CW)
target.blit_raw_sized(red_565, 4, 4, 2, 8, 0, 0, 2, 2)
target.blit_raw_rot_sized(red_565, 4, 4, 8, 8, pax.O_ROT_HALF, 0, 0, 2, 2)
print(hex(target.get_pixel(3, 3)))      # 0xffff0000
```

### `draw_image(image, x, y)`, `draw_image_sized(image, x, y, width, height)`, `draw_image_op(image, x, y)` and `draw_image_sized_op(image, x, y, width, height)`

Draw the image using the current transformation; the `_sized` variants
scale it to `width` by `height`. The `_op` variants assume the image is
fully opaque, which is faster.

```python
import bsp, pax

image = pax.Buffer(32, 32)
image.background(0xFF00FF00)
image.draw_circle(0xFFFF0000, 16, 16, 12)

pax.background(0xFF000000)
pax.draw_image(image, 10, 10)
pax.draw_image_sized(image, 50, 10, 64, 64)
pax.draw_image_op(image, 130, 10)
pax.draw_image_sized_op(image, 170, 10, 16, 48)
bsp.display_blit()
```

### `scaled_image(image, x, y, width, height)`, `scaled_image_rot(image, x, y, width, height, rot)`, `scaled_image_op(image, x, y, width, height)` and `scaled_image_rot_op(image, x, y, width, height, rot)`

Draw the image scaled to `width` by `height`, aligned with the axes. The
`_rot` variants rotate it first, and the `_op` variants assume it is
opaque.

```python
import bsp, pax

image = pax.Buffer(16, 8)
image.background(0xFFFF8000)
image.draw_rect(0xFF000000, 0, 0, 8, 8)

pax.background(0xFF000000)
pax.scaled_image(image, 10, 10, 64, 32)
pax.scaled_image_rot(image, 90, 10, 32, 64, pax.O_ROT_CW)
pax.scaled_image_op(image, 140, 10, 64, 32)
pax.scaled_image_rot_op(image, 220, 10, 32, 64, pax.O_ROT_CCW)
bsp.display_blit()
```

## Shaders

The `shade_*` functions draw a shape filled by a shader instead of a plain
color. Only the built-in texture shaders are available: they fill the
shape with an image. Writing shaders in Python isn't supported.

### `pax.shader_texture(image, interpolate=True)` and `pax.shader_texture_op(image, interpolate=True)`

Return a `pax.Shader` that fills a shape with `image`. With
`interpolate=False`, pixels aren't smoothed when scaled. The `_op`
version assumes the image is opaque, which is faster. Wherever a shader is
expected, you can also pass a `pax.Buffer`, which means
`shader_texture(buffer)`.

```python
import pax

checker = pax.Buffer(8, 8)
for y in range(8):
    for x in range(8):
        checker.set_pixel(0xFFFFFFFF if (x + y) % 2 else 0xFF000000, x, y)
smooth = pax.shader_texture(checker)
blocky = pax.shader_texture_op(checker, False)
print(smooth, blocky)
```

### Shading functions

The arguments are the color (which tints the texture; use `0xFFFFFFFF` for
none), the shader, the UV coordinates, and then the same values as the
matching `draw_*` function. UV coordinates say which part of the image goes
on which corner of the shape, from (0, 0) at the image's top-left to (1, 1)
at its bottom-right. Pass `None` to use the whole image, or a flat list of
numbers: four (u, v) pairs for rectangles, circles and arcs, three for
triangles, and two for lines.

- `shade_rect(color, shader, uvs, x, y, width, height)`
- `shade_outline_rect(color, shader, uvs, x, y, width, height)`
- `shade_tri(color, shader, uvs, x0, y0, x1, y1, x2, y2)`
- `shade_outline_tri(color, shader, uvs, x0, y0, x1, y1, x2, y2)`
- `shade_circle(color, shader, uvs, x, y, radius)`
- `shade_outline_circle(color, shader, uvs, x, y, radius)`
- `shade_arc(color, shader, uvs, x, y, radius, a0, a1)`
- `shade_outline_arc(color, shader, uvs, x, y, radius, a0, a1)`
- `shade_line(color, shader, uvs, x0, y0, x1, y1)`

```python
import bsp, math, pax

texture = pax.Buffer(16, 16)
texture.background(0xFF0000FF)
texture.draw_circle(0xFFFFFF00, 8, 8, 6)
shader = pax.shader_texture(texture)
white = 0xFFFFFFFF

pax.background(0xFF000000)
pax.shade_rect(white, shader, None, 10, 10, 64, 64)
pax.shade_rect(white, shader, [0, 0, 0.5, 0, 0.5, 0.5, 0, 0.5], 80, 10, 64, 64)  # top-left quarter
pax.shade_outline_rect(white, shader, None, 150, 10, 64, 64)
pax.shade_tri(white, texture, None, 10, 150, 50, 80, 90, 150)
pax.shade_outline_tri(white, texture, [0, 0, 1, 0, 0, 1], 100, 150, 140, 80, 180, 150)
pax.shade_circle(0xFFFF8080, shader, None, 230, 115, 35)
pax.shade_outline_circle(white, shader, None, 300, 115, 35)
pax.shade_arc(white, shader, None, 50, 200, 40, 0, math.pi)
pax.shade_outline_arc(white, shader, None, 150, 200, 40, 0, math.pi)
pax.shade_line(white, shader, [0, 0, 1, 1], 200, 180, 300, 230)
bsp.display_blit()
```

## Transformations

Each buffer has a 2D transformation matrix that `draw_*`, `outline_*`,
`shade_*`, `draw_image*` and text functions apply to coordinates. Matrices
are `(a0, a1, a2, b0, b1, b2)` tuples: a point (x, y) becomes
(a0·x + a1·y + a2, b0·x + b1·y + b2). Each buffer also keeps a stack of
matrices, so you can save and restore the current one.

### `apply_2d(matrix)`

Multiplies the buffer's current transformation by `matrix`, so it is
applied before the existing transformation.

```python
import bsp, math, pax

pax.background(0xFF000000)
pax.push_2d()
pax.apply_2d(pax.matrix_2d_translate(150, 100))
pax.apply_2d(pax.matrix_2d_rotate(math.pi / 6))
pax.draw_rect(0xFFFF0000, -40, -20, 80, 40)   # a rotated rectangle around (150, 100)
pax.pop_2d()
bsp.display_blit()
```

### `push_2d()` and `pop_2d()`

`push_2d()` saves the current transformation; `pop_2d()` restores the last
saved one. Popping more than was pushed raises `pax.PaxError`.

```python
import pax

b = pax.Buffer(50, 50)
b.push_2d()
b.apply_2d(pax.matrix_2d_translate(10, 10))
b.set_pixel(0xFFFFFFFF, 0, 0)          # set_pixel ignores the matrix
b.draw_rect(0xFFFF0000, 0, 0, 5, 5)    # drawn at (10, 10)
b.pop_2d()
print(hex(b.get_pixel(12, 12)), b.get_2d())
```

### `reset_2d(full=False)`

Resets the transformation to the identity matrix. With `RESET_ALL`
(`True`), the saved matrices on the stack are thrown away too;
`RESET_TOP` (`False`) only resets the current one.

```python
import pax

b = pax.Buffer(10, 10)
b.push_2d()
b.apply_2d(pax.matrix_2d_scale(2, 2))
b.reset_2d(pax.RESET_ALL)
print(b.get_2d())   # (1.0, 0.0, 0.0, 0.0, 1.0, 0.0)
```

### `get_2d()`

Returns the current transformation matrix. This isn't in PAX's C API.

```python
import pax

b = pax.Buffer(10, 10)
b.apply_2d(pax.matrix_2d_translate(3, 4))
print(b.get_2d())   # (1.0, 0.0, 3.0, 0.0, 1.0, 4.0)
```

### Matrix functions

These return new matrices:

- `pax.matrix_2d_identity()`: no transformation
- `pax.matrix_2d_translate(x, y)`: move by (x, y)
- `pax.matrix_2d_scale(x, y)`: scale by x horizontally and y vertically
- `pax.matrix_2d_rotate(angle)`: rotate by `angle` radians
- `pax.matrix_2d_shear(x, y)`: shear
- `pax.matrix_2d_multiply(a, b)`: the matrix that applies `b` first and
  then `a`

```python
import math, pax

move = pax.matrix_2d_translate(10, 0)
turn = pax.matrix_2d_rotate(math.pi / 2)
both = pax.matrix_2d_multiply(move, turn)
print(pax.matrix_2d_identity())
print(pax.matrix_2d_scale(2, 3))
print(pax.matrix_2d_shear(0.5, 0))
print(both)
```

### `pax.matrix_2d_transform(matrix, x, y)` and `pax.matrix_2d_transform_alt(matrix, point)`

Return where a point ends up after applying `matrix`, as `(x, y)`. The
`_alt` version takes the point as one `(x, y)` tuple.

```python
import math, pax

m = pax.matrix_2d_rotate(math.pi / 2)
print(pax.matrix_2d_transform(m, 1, 0))        # about (0, 1)
print(pax.matrix_2d_transform_alt(m, (0, 1)))  # about (-1, 0)
```

### `pax.matrix_2d_is_identity(matrix)`, `pax.matrix_2d_is_identity1(matrix)` and `pax.matrix_2d_is_identity2(matrix)`

`is_identity()` checks whether the matrix changes nothing;
`is_identity1()` whether it does no more than move; `is_identity2()`
whether it does no more than move and scale.

```python
import pax

m = pax.matrix_2d_multiply(pax.matrix_2d_translate(5, 5), pax.matrix_2d_scale(2, 2))
print(pax.matrix_2d_is_identity(pax.matrix_2d_identity()))   # True
print(pax.matrix_2d_is_identity1(m))                         # False
print(pax.matrix_2d_is_identity2(m))                         # True
```

## Clipping

Drawing only changes pixels inside the clip rectangle. Clipping is in
drawing coordinates, without transformations.

### `clip(x, y, width, height)`, `set_clip(rect)`, `get_clip()` and `noclip()`

`clip()` and `set_clip()` set the clip rectangle (`set_clip()` takes an
`(x, y, width, height)` tuple). `get_clip()` returns it, and `noclip()`
turns clipping off.

```python
import pax

b = pax.Buffer(20, 20)
b.clip(0, 0, 10, 20)
b.background(0xFF000000)
b.draw_rect(0xFFFFFFFF, 0, 0, 20, 20)            # only the left half is drawn
print(hex(b.get_pixel(5, 5)), hex(b.get_pixel(15, 5)))
print(b.get_clip())                              # (0, 0, 10, 20)
b.set_clip((10, 0, 10, 20))
b.noclip()
print(b.get_clip())                              # (0, 0, 20, 20)
```

## Dirty area

Each buffer tracks the rectangle that changed since it was last marked
clean, so you can redraw only that part.

### `is_dirty()`, `get_dirty()`, `mark_clean()`, `mark_dirty0()`, `mark_dirty1(x, y)` and `mark_dirty2(x, y, width, height)`

`is_dirty()` returns whether anything changed, and `get_dirty()` returns
the changed area as `(x, y, width, height)`. `mark_clean()` forgets the
changes. `mark_dirty0()` marks the whole buffer as changed,
`mark_dirty1()` one pixel, and `mark_dirty2()` a rectangle.

```python
import pax

b = pax.Buffer(50, 50)
b.mark_clean()
print(b.is_dirty())                 # False
b.draw_rect(0xFFFFFFFF, 10, 10, 5, 5)
print(b.is_dirty(), b.get_dirty())  # True (10, 10, 5, 5)
b.mark_clean()
b.mark_dirty1(1, 1)
b.mark_dirty2(20, 20, 4, 4)
print(b.get_dirty())
b.mark_dirty0()
print(b.get_dirty())                # (0, 0, 50, 50)
```

## Orientation

A buffer's orientation rotates and/or mirrors everything drawn into it, so
that you can draw "upright" on a display that is mounted rotated.

### `orient_det_vec2f(point)`, `unorient_det_vec2f(point)`, `orient_det_rectf(rect)`, `unorient_det_rectf(rect)`, `orient_det_vec2i(point)`, `unorient_det_vec2i(point)`, `orient_det_recti(rect)` and `unorient_det_recti(rect)`

`orient_det_*` converts a point or rectangle from drawing coordinates to
pixel-memory coordinates, using the buffer's orientation; `unorient_det_*`
converts back. The `f` versions work with floats and the `i` versions with
integers.

```python
import pax

b = pax.Buffer(100, 50, orientation=pax.O_ROT_CW)
p = b.orient_det_vec2i((10, 20))
print(p, b.unorient_det_vec2i(p))          # back to (10, 20)
print(b.orient_det_vec2f((1.5, 2.5)), b.unorient_det_vec2f((1.5, 2.5)))
r = b.orient_det_recti((0, 0, 10, 5))
print(r, b.unorient_det_recti(r))
print(b.orient_det_rectf((0, 0, 10, 5)), b.unorient_det_rectf((0, 0, 10, 5)))
```

### `pax.orient_rot_cw(o)`, `pax.orient_rot_ccw(o)`, `pax.orient_rot_half(o)`, `pax.orient_flip_h(o)`, `pax.orient_flip_v(o)` and `pax.orient_inverse(o)`

Return orientation `o` rotated, flipped, or inverted (the orientation that
undoes `o`).

```python
import pax

o = pax.O_UPRIGHT
print(pax.orient_rot_cw(o) == pax.O_ROT_CW)        # True
print(pax.orient_rot_ccw(o) == pax.O_ROT_CCW)      # True
print(pax.orient_rot_half(o) == pax.O_ROT_HALF)    # True
print(pax.orient_flip_h(o) == pax.O_FLIP_H)        # True
print(pax.orient_flip_v(o) == pax.O_FLIP_V)        # True
print(pax.orient_inverse(pax.O_ROT_CW) == pax.O_ROT_CCW)   # True
```

## Colors

### `pax.col_rgb(r, g, b)` and `pax.col_argb(a, r, g, b)`

Build a color from channels of 0–255. `col_rgb()` makes an opaque color.

```python
import pax

print(hex(pax.col_rgb(255, 128, 0)))        # 0xffff8000
print(hex(pax.col_argb(128, 0, 0, 255)))    # 0x800000ff
```

### `pax.col_hsv(h, s, v)` and `pax.col_ahsv(a, h, s, v)`

Build a color from hue, saturation and value. All values range from 0 to
255.

```python
import pax

print(hex(pax.col_hsv(0, 255, 255)))          # red
print(hex(pax.col_ahsv(128, 85, 255, 255)))   # half-transparent green
```

### `pax.col_hsv_alt(h, s, v)` and `pax.col_ahsv_alt(a, h, s, v)`

Like `col_hsv()`, with the hue in degrees (0–359) and saturation and
value from 0 to 99. Alpha is 0–255.

```python
import pax

print(hex(pax.col_hsv_alt(120, 99, 99)))       # green
print(hex(pax.col_ahsv_alt(255, 240, 99, 99))) # blue
```

### `pax.undo_hsv(color)`, `pax.undo_ahsv(color)`, `pax.undo_hsv_alt(color)` and `pax.undo_ahsv_alt(color)`

Convert a color back into `(h, s, v)` or `(a, h, s, v)`, in the ranges of
the matching `col_*` function. In PAX 2.2.2 the `_alt` versions don't give
back exactly the saturation and value you put in.

```python
import pax

c = pax.col_hsv(100, 200, 250)
print(pax.undo_hsv(c), pax.undo_ahsv(c))
print(pax.undo_hsv_alt(c), pax.undo_ahsv_alt(c))
```

### `pax.col_lerp(part, from_color, to_color)`

Mixes two colors: `part` 0 gives `from_color`, 255 gives `to_color`.

```python
import pax

print(hex(pax.col_lerp(128, 0xFF000000, 0xFFFFFFFF)))   # mid grey
```

### `pax.col_merge(base, top)`

Blends `top` over `base` according to `top`'s alpha.

```python
import pax

print(hex(pax.col_merge(0xFF0000FF, 0x80FF0000)))   # half red over blue
```

### `pax.col_tint(color, tint)`

Multiplies each channel of `color` by `tint`, as the shaders do with
textures.

```python
import pax

print(hex(pax.col_tint(0xFFFFFFFF, 0xFF808080)))   # grey
```

### `pax.col_reduce_alpha(color, coeff)`

Multiplies the color's alpha by `coeff` (0.0–1.0).

```python
import pax

print(hex(pax.col_reduce_alpha(0xFFFF0000, 0.5)))   # 0x7fff0000
```

### `pax.closest_in_palette(palette, color)`

Returns the index of the palette color closest to `color`.

```python
import pax

palette = [0xFF000000, 0xFFFF0000, 0xFF00FF00, 0xFFFFFFFF]
print(pax.closest_in_palette(palette, 0xFFF01010))   # 1 (red)
```

## Geometry helpers

### `pax.recti_abs(rect)` and `pax.rectf_abs(rect)`

Return the same rectangle with a positive width and height; a negative
width or height means the rectangle extends left or up.

```python
import pax

print(pax.recti_abs((10, 10, -5, -5)))      # (5, 5, 5, 5)
print(pax.rectf_abs((1.0, 1.0, -0.5, 2.0)))
```

### `pax.recti_intersect(a, b)` and `pax.rectf_intersect(a, b)`

Return the overlap of two rectangles.

```python
import pax

print(pax.recti_intersect((0, 0, 10, 10), (5, 5, 10, 10)))   # (5, 5, 5, 5)
print(pax.rectf_intersect((0, 0, 1, 1), (0.5, 0, 1, 1)))
```

### `pax.vec2f_unify(vector)`

Returns the vector scaled to length 1. It doesn't work for `(0, 0)`.

```python
import pax

print(pax.vec2f_unify((3, 4)))   # (0.6, 0.8)
```

### `pax.vectorise_circle(num_points, x, y, r)` and `pax.vectorise_arc(num_points, x, y, r, a0, a1)`

Return `num_points` points on a circle, or on an arc from angle `a0` to
`a1`, as a list of `(x, y)` tuples.

```python
import math, pax

circle = pax.vectorise_circle(8, 50, 50, 20)
arc = pax.vectorise_arc(5, 50, 50, 20, 0, math.pi)
b = pax.Buffer(100, 100)
b.outline_shape_cl(0xFFFFFFFF, circle, True)
print(len(circle), arc[0])
```

### `pax.vectorise_bezier(num_points, control_points)` and `pax.vectorise_bezier_part(num_points, control_points, from, to)`

Return `num_points` points along a cubic Bézier curve. `control_points` is
4 `(x, y)` pairs or 8 numbers. The `_part` version covers only `from` to
`to` (0 to 1).

```python
import pax

ctl = [(0, 100), (30, 0), (70, 0), (100, 100)]
points = pax.vectorise_bezier(10, ctl)
half = pax.vectorise_bezier_part(5, [0, 100, 30, 0, 70, 0, 100, 100], 0, 0.5)
b = pax.Buffer(101, 101)
b.outline_shape(0xFFFFFFFF, points)
print(points[0], points[-1], half[-1])
```

### `pax.transform_shape(points, matrix)`

Returns a new list of points with `matrix` applied to each.

```python
import pax

square = [(0, 0), (10, 0), (10, 10), (0, 10)]
print(pax.transform_shape(square, pax.matrix_2d_translate(5, 5)))
```

### `pax.triang_concave(points)`

Splits a polygon (which may be concave) into triangles. Returns a list of
`(i0, i1, i2)` index triples into `points`, for `draw_shape_triang()`, or
an empty list if it fails.

```python
import pax

arrow = [(0, 10), (20, 0), (20, 6), (40, 6), (40, 14), (20, 14), (20, 20)]
tris = pax.triang_concave(arrow)
print(tris)
b = pax.Buffer(50, 30)
b.draw_shape_triang(0xFFFF8000, arrow, tris)
```

## Errors and other functions

### `pax.get_err()` and `pax.desc_err(error)`

`get_err()` returns the error code of the last PAX call (`pax.OK` when
there was none). `desc_err()` returns a description of an error code.
Errors already raise exceptions, so you'll rarely need these, except to
see that a pixel access was out of bounds.

```python
import pax

b = pax.Buffer(10, 10)
b.get_pixel(100, 100)
print(pax.get_err() == pax.ERR_BOUNDS, pax.desc_err(pax.get_err()))
```

### `pax.join()`

Waits until all queued drawing is done. Drawing is always finished when a
function returns in this firmware, so this does nothing; it exists for
code written for other PAX setups.

```python
import pax

pax.draw_rect(0xFFFFFFFF, 0, 0, 10, 10)
pax.join()
```

### `pax.PaxError`

The exception raised for PAX errors other than out-of-memory and bad
parameters. Its message includes the error code and description.

```python
import pax

try:
    pax.Buffer(10, 10).pop_2d()
except pax.PaxError as e:
    print(e)   # PAX error -7 (Matrix stack underflow)
```

## Constants

### Buffer types

| Constant | Pixel format |
| --- | --- |
| `BUF_1_PAL`, `BUF_2_PAL`, `BUF_4_PAL`, `BUF_8_PAL`, `BUF_16_PAL` | Palette index of 1, 2, 4, 8 or 16 bits |
| `BUF_1_GREY`, `BUF_2_GREY`, `BUF_4_GREY`, `BUF_8_GREY` | Greyscale of 1, 2, 4 or 8 bits |
| `BUF_8_332RGB` | 8-bit RGB (3, 3 and 2 bits) |
| `BUF_16_565RGB` | 16-bit RGB (5, 6 and 5 bits), used by the MCH2022 display |
| `BUF_24_888RGB` | 24-bit RGB, used by the Tanmatsu display |
| `BUF_4_1111ARGB`, `BUF_8_2222ARGB`, `BUF_16_4444ARGB` | ARGB with 1, 2 or 4 bits per channel |
| `BUF_32_8888ARGB` | 32-bit ARGB (the default for `pax.Buffer`) |

`BUF_SUBTYPE_PALETTE`, `BUF_SUBTYPE_GREY` and `BUF_SUBTYPE_COLOR` are the
format categories returned by `buf_type_info()`.

### Orientations

`O_UPRIGHT`, `O_ROT_CCW`, `O_ROT_HALF`, `O_ROT_CW`, `O_FLIP_H`,
`O_ROT_CCW_FLIP_H`, `O_ROT_HALF_FLIP_H`, `O_ROT_CW_FLIP_H`, and the
aliases `O_FLIP_V`, `O_ROT_CCW_FLIP_V`, `O_ROT_HALF_FLIP_V`,
`O_ROT_CW_FLIP_V`, `O_FLIP_H_ROT_CCW`, `O_FLIP_H_ROT_HALF`,
`O_FLIP_H_ROT_CW`, `O_FLIP_V_ROT_CCW`, `O_FLIP_V_ROT_HALF`,
`O_FLIP_V_ROT_CW`.

### Other constants

| Constants | Use |
| --- | --- |
| `ALIGN_BEGIN`, `ALIGN_CENTER`, `ALIGN_END` | Text alignment |
| `RESET_TOP`, `RESET_ALL` | `reset_2d()` argument |
| `OK`, `ERR_UNKNOWN`, `ERR_NOBUF`, `ERR_NOMEM`, `ERR_PARAM`, `ERR_INF`, `ERR_BOUNDS`, `ERR_UNDERFLOW`, `ERR_NODATA`, `ERR_DECODE`, `ERR_UNSUPPORTED`, `ERR_CORRUPT`, `ERR_ENCODE` | PAX error codes |
| `VERSION_MAJOR`, `VERSION_MINOR`, `VERSION_PATCH` | PAX version |
| `FONT_SKY`, `FONT_SKY_MONO`, `FONT_MARKER`, `FONT_SAIRA_CONDENSED`, `FONT_SAIRA_REGULAR`, `FONT_DEFAULT`, `FONTS` | Fonts |

```python
import pax

print("PAX %d.%d.%d" % (pax.VERSION_MAJOR, pax.VERSION_MINOR, pax.VERSION_PATCH))
print(pax.BUF_24_888RGB, pax.O_ROT_CW, pax.ALIGN_CENTER, pax.ERR_PARAM)
```

## Not available from Python

- Shaders written in Python: calling Python for every pixel would be far
  too slow, and unsafe inside the renderer. Use the texture shaders.
- The multi-threaded renderer (`pax_set_renderer_async()` and similar).
- Direct pointers to pixel memory (`pax_buf_get_pixels()` in C); use the
  copying `buf_get_pixels()` and `buf_set_pixels()`.
- PAX's UTF-8 helpers (`pax_utf8_*`): Python strings handle this.
- The `pax_gui` widget library.
