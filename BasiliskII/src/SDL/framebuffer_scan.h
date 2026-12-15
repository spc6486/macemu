#ifndef MACEMU_FRAMEBUFFER_SCAN_H
#define MACEMU_FRAMEBUFFER_SCAN_H

#include <cstring>

// Traverse visible bytes in memory order. Keep the original 64x64 damage
// granularity and never include pitch padding in a comparison or conversion.
template<class Rect, class Convert>
static unsigned scan_framebuffer(const unsigned char *src, unsigned char *shadow,
	unsigned width, unsigned height, unsigned pitch, unsigned bpp,
	Rect *boxes, unsigned char *dirty, Convert convert, bool merge=false)
{
	const unsigned columns = (width + 63) / 64;
	const unsigned visible = width * bpp;
	unsigned count = 0;
	for (unsigned y = 0; y < height; y += 64) {
		const unsigned h = height - y < 64 ? height - y : 64;
		std::memset(dirty, 0, columns);
		for (unsigned j = y; j < y + h; ++j) {
			const unsigned char *row = src + j * pitch;
			unsigned char *copy = shadow + j * pitch;
			if (!std::memcmp(row, copy, visible))
				continue;
			for (unsigned col = 0; col < columns; ++col) {
				const unsigned x = col * 64 * bpp;
				const unsigned len = visible - x < 64 * bpp ? visible - x : 64 * bpp;
				if (!std::memcmp(row+x, copy+x, len)) continue;
				dirty[col] = 1;
				unsigned span = len;
				// Batch adjacent changed spans without touching padding or
				// converting clean pixels. Damage rectangles remain identical.
				while (merge && col+1 < columns) {
					const unsigned next = x+span;
					const unsigned step = visible-next < 64*bpp ? visible-next : 64*bpp;
					if (!std::memcmp(row+next,copy+next,step)) break;
					dirty[++col] = 1;
					span += step;
				}
				std::memcpy(copy+x,row+x,span);
				convert(j,x,span);
			}
		}
		for (unsigned col = 0; col < columns; ++col) {
			if (!dirty[col]) continue;
			Rect &r = boxes[count++];
			r.x = col * 64;
			r.y = y;
			r.w = width - r.x < 64 ? width - r.x : 64;
			r.h = h;
		}
	}
	return count;
}
#endif
