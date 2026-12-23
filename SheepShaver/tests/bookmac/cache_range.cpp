// Exercise cache geometry without running the CPU or requiring its host ABI.
#include <initializer_list>
#include <cstdint>
#include <cstdio>
#include <random>
using int32 = int32_t;
using uint32 = uint32_t;
using uintptr = uintptr_t;
#define JIT_CONFIG_H
#define NVMEMFUN_H
#define PPC_DECODE_CACHE 1
template<class R, class T, class U> struct nv_mem_fun1_t {};
#include "cpu/block-cache.hpp"
#include "cpu/ppc/ppc-blockinfo.hpp"

void powerpc_block_info::invalidate() {}

int main()
{
	int failed = 0, total = 0;
	// Two colliding blocks, then the same test across the hash boundary.
	for (uintptr pc : {uintptr(4096), uintptr(131064)}) {
		for (int offset = -3; offset < 24; ++offset) {
			for (int len : {0, 1, 4, 8, 32, 131080}) {
				block_cache<powerpc_block_info, lazy_allocator> cache;
				for (uintptr x : {pc, pc+131072}) {
					auto b = cache.new_blockinfo();
					b->init(x);
					b->end_pc = x+16;
					b->min_pc = x;
					b->max_pc = b->end_pc;
					cache.add_to_cl_list(b);
					cache.add_to_active_list(b);
				}
				// Each collision must promote the matching live descriptor.
				for (uintptr x : {pc, pc+131072, pc}) {
					auto hit = cache.find_for_dispatch(x);
					if (!hit || hit->pc != x || hit != cache.fast_find(x)) ++failed;
					++total;
				}
				uintptr lo = pc+offset, hi = lo+len;
				cache.clear_range(lo, hi);
				for (uintptr x : {pc, pc+131072}) {
					bool overlap = len && hi>x && lo<x+20;
					auto hit = cache.find_for_dispatch(x);
					if (overlap != !hit || hit != cache.find(x)) ++failed;
					++total;
				}
				// Match the complete invalidation sequence in powerpc_cpu.
				cache.clear();
				cache.initialize();
				if (cache.find_for_dispatch(pc) || cache.find_for_dispatch(pc+131072)) ++failed;
				++total;
			}
		}
	}
	// Differential tests against the full list. Include a byte at the
	// end of a long block, hash collisions, guest address boundaries,
	// disabled indexing and ranges large enough to force fallback.
	std::mt19937 random(755);
	for (uintptr bound : {0, 1, 5, 80, 256, 257}) {
		for (unsigned trial=0;trial<100;trial++) {
			block_cache<powerpc_block_info, lazy_allocator> full, indexed;
			uintptr words=bound ? bound : 13;
			uintptr base=(trial%3==0 ? 0 : trial%3==1 ? 131064 : 0xfff00000);
			uintptr starts[48];
			for (unsigned i=0;i<48;i++) {
				uintptr pc=starts[i]=base+(i/16)*131072+(i%16)*12;
				uintptr len=i ? 1+random()%words : words;
				for (auto *cache : {&full,&indexed}) {
					auto b=cache->new_blockinfo();
					b->init(pc);
					b->min_pc=pc;
					b->max_pc=b->end_pc=pc+4*(len-1);
					cache->add_to_cl_list(b);
					cache->add_to_active_list(b);
				}
			}
			for (unsigned i=0;i<8;i++) {
				uintptr lo=i ? base+(random()%3)*131072+random()%(192+words*4) : base+4*words-1;
				uintptr hi=lo+(i==7 ? 131073 : i ? random()%80 : 1);
				full.clear_range(lo,hi);
				bool used=indexed.clear_decoded_range(lo,hi,bound);
				if (!i) {
					if (used!=(bound>0 && bound<=256)) ++failed;
					++total;
				}
				for (auto pc : starts) {
					if (!!full.find(pc)!=!!indexed.find_for_dispatch(pc)) ++failed;
					++total;
				}
			}
		}
	}
	printf("cache range mismatches %d/%d\n", failed, total);
	return failed != 0;
}
