# Shape check: rounded rectangles and pills must draw every pixel once.
# Pure Python, so the layout and the pixel check also run without enigma2.
from collections import Counter
from math import ceil, floor
from struct import calcsize, pack, unpack_from
from zlib import compress, crc32

HEADER = "<8sIIII"
# E2 colours are 0xAARRGGBB with AA as transparency (00 is opaque).
BACKGROUND = 0x00101928
# A translucent fill blends (source-over); an opaque one replaces the pixel.
MODES = (("blended", 0x80600000), ("replaced", 0x00600000))
# A pixel drawn twice ends at least 0x14 above the fill in stored red.
TOLERANCE = 8

# (id, width, height, radius, edges). Odd sides with a radius of at least half
# of them make the corner squares meet; even sides and small radii are controls.
SHAPES = (
	("rounded-333x211-r17", 333, 211, 17, 15),
	("rounded-287x133-r50", 287, 133, 50, 15),
	("rounded-201x99-r9", 201, 99, 9, 15),
	("rounded-101x61-r30", 101, 61, 30, 15),
	("pill-81x41", 81, 41, 40, 15),
	("pill-80x40", 80, 40, 40, 15),
	("pill-41x81", 41, 81, 40, 15),
	("circle-41", 41, 41, 30, 15),
	("circle-40", 40, 40, 20, 15),
	("half-pill-61x21", 61, 21, 15, 5),
)
# OSD size as a fraction of the logical size. Fractional mappings put shape
# edges between surface pixels.
SCALES = ((1, 1), (2, 3), (3, 4))


def layout(width, height, top, margin=48, gap=16):
	# Both modes side by side, each column filled row by row with every shape.
	columnWidth = (width - 3 * margin) // 2
	placed = []
	bottom = top
	for column, (mode, color) in enumerate(MODES):
		left = margin + column * (columnWidth + margin)
		x, y, rowHeight = left, top, 0
		for shapeId, w, h, radius, edges in SHAPES:
			if x > left and x + w > left + columnWidth:
				x, y, rowHeight = left, y + rowHeight + gap, 0
			if w > columnWidth:
				raise ValueError(f"{shapeId} does not fit a {columnWidth} pixel column")
			placed.append({"id": f"{mode}/{shapeId}", "mode": mode, "color": color, "x": x, "y": y, "w": w, "h": h, "radius": radius, "edges": edges})
			x += w + gap
			rowHeight = max(rowHeight, h)
		bottom = max(bottom, y + rowHeight)
	if bottom > height - margin:
		raise ValueError(f"shapes need {bottom + margin} of {height} lines")
	return placed


def parseCapture(data):
	# The /tmp/e2egl-osd.socket reply: magic, width, height, stride, format, then BGRA rows.
	if len(data) < calcsize(HEADER):
		raise ValueError(f"short capture header: {len(data)} bytes")
	magic, width, height, stride, pixelFormat = unpack_from(HEADER, data)
	if magic != b"E2EGL01\0" or pixelFormat != 1:
		raise ValueError(f"unexpected capture header {magic!r} format {pixelFormat}")
	offset = calcsize(HEADER)
	if len(data) < offset + stride * height:
		raise ValueError(f"short capture: {len(data)} bytes for {width}x{height}")
	return width, height, stride, memoryview(data)[offset:]


def captureRect(shape, captureSize, logicalSize, osdSize):
	# Where a shape lands in the capture, rounded outward. osdSize is the OSD
	# destination in logical units when the capture shows it scaled, else None.
	captureWidth, captureHeight = captureSize
	logicalWidth, logicalHeight = logicalSize
	scaleX, scaleY = captureWidth / logicalWidth, captureHeight / logicalHeight
	if osdSize:
		scaleX *= osdSize[0] / logicalWidth
		scaleY *= osdSize[1] / logicalHeight
	x0, y0 = floor(shape["x"] * scaleX), floor(shape["y"] * scaleY)
	x1 = min(captureWidth, ceil((shape["x"] + shape["w"]) * scaleX))
	y1 = min(captureHeight, ceil((shape["y"] + shape["h"]) * scaleY))
	return x0, y0, max(1, x1 - x0), max(1, y1 - y0)


def storedRed(pixels, stride, x, y):
	# The capture divides colour by alpha; red times alpha is what the
	# framebuffer held, and it doubles when a pixel is drawn twice.
	offset = y * stride + x * 4
	return pixels[offset + 2] * pixels[offset + 3] // 255


def checkShape(pixels, stride, rect, tolerance=TOLERANCE):
	x0, y0, w, h = rect
	background = (BACKGROUND >> 16) & 0xff
	reds = [(storedRed(pixels, stride, x, y), x, y) for y in range(y0, y0 + h) for x in range(x0, x0 + w)]
	# The fill is the most common value above the background. Not the centre:
	# on a pill the line drawn twice runs through it.
	counts = Counter(red for red, x, y in reds if red > background + tolerance)
	fill = counts.most_common(1)[0][0] if counts else background
	doubled = [(x, y) for red, x, y in reds if red > fill + tolerance]
	highest = max(red for red, x, y in reds)
	return {
		"rect": list(rect),
		"fill": fill,
		"highest": highest,
		"doubled": len(doubled),
		"firstDoubled": list(doubled[0]) if doubled else None,
		"visible": bool(counts),
	}


def crop(pixels, stride, x, y, w, h):
	rowBytes = w * 4
	out = bytearray(rowBytes * h)
	for row in range(h):
		start = (y + row) * stride + x * 4
		out[row * rowBytes:(row + 1) * rowBytes] = pixels[start:start + rowBytes]
	return bytes(out)


def _chunk(kind, data):
	return pack(">I", len(data)) + kind + data + pack(">I", crc32(kind + data) & 0xffffffff)


def encodePng(bgra, w, h):
	# 8-bit RGBA PNG without row filters.
	rgba = bytearray(bgra)
	rgba[0::4], rgba[2::4] = bgra[2::4], bgra[0::4]
	rowBytes = w * 4
	raw = b"".join(b"\0" + rgba[row * rowBytes:(row + 1) * rowBytes] for row in range(h))
	return b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + _chunk(b"IDAT", compress(raw, 6)) + _chunk(b"IEND", b"")
