#include "../../src/SDL/framebuffer_scan.h"
#include "../../src/include/idle_scan.h"
#include <vector>
#include <cassert>
#include <algorithm>
#include <cstdio>
struct Box { unsigned x,y,w,h; };

int main()
{
	IdleScan idle;
	for (unsigned i = 0; i < 60; ++i) {
		assert(!idle.defer(true));
		idle.observed(false);
	}
	assert(!idle.defer(false));
	for (unsigned i = 0; i < 3600; ++i) {
		assert(idle.defer(true));
		assert(!idle.defer(true));
		idle.observed(false);
	}
	idle.observed(true);
	assert(!idle.defer(true));
	for (unsigned i = 0; i < 60; ++i) idle.observed(false);
	idle.reset();
	assert(!idle.defer(true));
	puts("PASS idle hint, bounded deferral, input and damage resets");
	for (bool merge : {false,true})
	for (unsigned bpp : {1,2,4}) for (unsigned w : {1,63,64,65,137,640})
	for (unsigned h : {1,64,70,480}) for (unsigned padding : {0,7}) {
		unsigned pitch = w*bpp + padding, cols = (w+63)/64;
		std::vector<unsigned char> src(pitch*h, 42), copy(src), dirty(cols);
		std::vector<Box> boxes(cols*((h+63)/64));
		for (unsigned trial = 0; trial < 6; ++trial) {
			if (trial == 1) src[(h-1)*pitch+w*bpp-1]++;
			if (trial == 2) for (unsigned i = 0; i < src.size(); i += 331) src[i]++;
			if (trial == 3) std::fill(src.begin(),src.end(),0);
			if (trial == 4 && padding) src[w*bpp]++;
			std::vector<unsigned char> before(copy), converted(src.size()), expected(src.size());
			std::vector<bool> hits(boxes.size());
			for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w*bpp; ++x) {
				unsigned p = y*pitch+x;
				if (src[p] == copy[p]) continue;
				hits[y/64*cols+x/(64*bpp)] = true;
				unsigned start = x/(64*bpp)*64*bpp;
				for (unsigned k = start; k < std::min(start+64*bpp,w*bpp); ++k)
					expected[y*pitch+k] = 1;
			}
			unsigned n = scan_framebuffer(src.data(),copy.data(),w,h,pitch,bpp,
				boxes.data(),dirty.data(),[&](unsigned y,unsigned x,unsigned len){
					for (unsigned k = 0; k < len; ++k) {
						unsigned p = y*pitch+x+k;
						assert(src[p] == copy[p]);
						converted[p]++;
					}
				}, merge);
			assert(converted == expected);
			for (unsigned i = 0; i < copy.size(); ++i)
				assert(copy[i] == (i%pitch < w*bpp ? src[i] : before[i]));
			unsigned j = 0;
			for (unsigned i = 0; i < hits.size(); ++i) if (hits[i]) {
				assert(j < n);
				Box b = boxes[j++];
				assert(b.x == i%cols*64 && b.y == i/cols*64);
				assert(b.w == std::min(64u,w-b.x) && b.h == std::min(64u,h-b.y));
			}
			assert(j == n);
		}
	}
	puts("PASS framebuffer spans, shadow, damage, padding and edges");
}
