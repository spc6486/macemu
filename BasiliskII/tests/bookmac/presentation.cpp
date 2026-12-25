// Exercise both emulators' SDL2 texture upload without a window or guest disk.
// Build with function sections so only the presentation path is linked.
#ifndef DATADIR
#define DATADIR "."
#endif
#include "../../src/SDL/video_sdl2.cpp"
#include <cassert>
#include <cstdio>
#undef main

// The direct indexed path must never use the 16-bit conversion helper.
void (*Screen_blit)(uint8 *, const uint8 *, uint32) = nullptr;

int main()
{
	const unsigned w = 640, h = 480;
	static uint8 live[w*h], shadow[w*h];
	VIDEO_MODE mode = {};
	VIDEO_MODE_X = w;
	VIDEO_MODE_Y = h;
	VIDEO_MODE_ROW_BYTES = w;
	using Depth = decltype(VIDEO_MODE_DEPTH);
	VIDEO_MODE_DEPTH = Depth(VIDEO_DEPTH_8BIT);
	the_buffer = live;
	the_buffer_copy = shadow;
	assert(SDL_Init(0) == 0);
	auto *out = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	assert(out);
	sdl_renderer = SDL_CreateSoftwareRenderer(out);
	sdl_renderer_thread_id = SDL_ThreadID();
	sdl_texture = SDL_CreateTexture(sdl_renderer, SDL_PIXELFORMAT_ARGB8888,
		SDL_TEXTUREACCESS_STREAMING, w, h);
	host_surface = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	guest_surface = SDL_CreateRGBSurfaceFrom(live, w, h, 8, w, 0, 0, 0, 0);
	assert(sdl_renderer && sdl_texture && host_surface && guest_surface);
	SDL_Color palette[256] = {};
	for (unsigned i = 0; i < 256; ++i)
		palette[i] = {uint8(i), 0, 0, 255};
	assert(SDL_SetPaletteColors(guest_surface->format->palette, palette, 0, 256) == 0);
	sdl_palette_lock = SDL_CreateMutex();
	sdl_update_video_mutex = SDL_CreateMutex();
	assert(sdl_palette_lock && sdl_update_video_mutex);
	unsetenv("MACEMU_VBL_SCAN");
#ifdef BOOKMAC_VBL_SCAN
	assert(vbl_scan_requested());
#else
	assert(!vbl_scan_requested());
#endif
#ifdef MACEMU_IDLE_HINT
	unsetenv("MACEMU_IDLE_PACING");
	assert(!idle_scan_enabled());
#endif
	for (auto value : {"0", "10", "yes", ""}) {
		setenv("MACEMU_VBL_SCAN", value, 1);
		assert(!vbl_scan_requested());
	}
	setenv("MACEMU_VBL_SCAN", "1", 1);
	assert(vbl_scan_requested());
	frame_skip = 1;
	assert(can_scan_at_vbl(mode, guest_surface));
	assert(!can_scan_at_vbl(mode, host_surface));
	assert(!can_scan_at_vbl(mode, nullptr));
	the_buffer_copy = nullptr;
	assert(!can_scan_at_vbl(mode, guest_surface));
	the_buffer_copy = shadow;
	VIDEO_MODE_DEPTH = Depth(VIDEO_DEPTH_16BIT);
	assert(!can_scan_at_vbl(mode, guest_surface));
	VIDEO_MODE_DEPTH = Depth(VIDEO_DEPTH_8BIT);
	frame_skip = 2;
	assert(!can_scan_at_vbl(mode, guest_surface));
	frame_skip = 0;
	assert(can_scan_at_vbl(mode, guest_surface));

	update_sdl_video(guest_surface, 0, 0, w, h);
	assert(present_sdl_video() == 0);
	const unsigned late = 300*w + 250;
	auto red = [&](unsigned index) {
		const auto *row = (const uint8 *)out->pixels + (index/w)*out->pitch;
		return (reinterpret_cast<const uint32 *>(row)[index%w] >> 16) & 255;
	};

	for (bool synchronized : {false, true}) {
		for (unsigned n = 0; n < 240; ++n) {
			// Separate tiles. A live write outside the queued rectangle
			// used to miss this interrupt even though the pixels were ready.
			live[8]++;
			if (!synchronized)
				update_display_static_bbox(mode, guest_surface);
			live[late]++;
			assert(present_sdl_video(synchronized ? &mode : nullptr) == 0);
			assert(red(8) == live[8]);
			assert((red(late) == live[late]) == synchronized);
			assert(SDL_RectEmpty(&sdl_update_video_rect));
			update_display_static_bbox(mode, guest_surface);
			assert(bool(SDL_RectEmpty(&sdl_update_video_rect)) == synchronized);
			assert(present_sdl_video() == 0);
			assert(red(late) == live[late]);
			update_display_static_bbox(mode, guest_surface);
			assert(SDL_RectEmpty(&sdl_update_video_rect));
		}
	}

	// Palette and exposure updates must still be delivered on a clean scan.
	SDL_Color changed = {123, 0, 0, 255};
	assert(SDL_SetPaletteColors(guest_surface->format->palette, &changed, 0, 1) == 0);
	update_sdl_video(guest_surface, 0, 0, w, h);
	assert(present_sdl_video(&mode) == 0 && red(w*h-1) == 123);
	SDL_DestroyMutex(sdl_update_video_mutex);
	SDL_DestroyMutex(sdl_palette_lock);
	SDL_FreeSurface(host_surface);
	SDL_FreeSurface(guest_surface);
	SDL_DestroyTexture(sdl_texture);
	SDL_DestroyRenderer(sdl_renderer);
	SDL_FreeSurface(out);
	SDL_Quit();
	puts("PASS SDL2 late writes, clean scans, palette damage and mode eligibility");
}
