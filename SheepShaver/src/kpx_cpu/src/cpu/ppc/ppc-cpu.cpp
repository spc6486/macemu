/*
 *  ppc-cpu.cpp - PowerPC CPU definition
 *
 *  Kheperix (C) 2003-2005 Gwenole Beauchesne
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include "sysdeps.h"
#include <stdlib.h>
#include <assert.h>
#include "vm_alloc.h"
#include "cpu/vm.hpp"
#include "cpu/ppc/ppc-cpu.hpp"
#ifdef SHEEPSHAVER
#include "tick_wait.h"
#ifdef MACEMU_HAVE_TICK_WAIT
#include "main.h"
unsigned long via_retries;
static bool retry_via_enabled()
{
	const char *s = getenv("MACEMU_RETRY_VIA");
	return s && s[0] == '1' && !s[1];
}
#endif
#include "arm64_leaf.h"
#ifdef MACEMU_ARM64_LEAF
#include "video.h"
#include "packed_display.h"
// Conservative page set. Never clear a bit while a decoded block can exist.
thread_local uint32 decoded_pages[32768];
#endif
#ifdef MACEMU_FIXED_WORK
#include "fixed_work.h"
#endif
#ifdef MACEMU_COUNT_GUEST
// Single emulation thread. Read externally at sample boundaries.
unsigned long guest_executed;
#endif
#ifdef MACEMU_PROFILE_OPS
// Snapshot deltas only during gameplay. PPC keys are primary and extended
// opcodes, 68K keys are the original instruction word.
unsigned long guest_hist[65536], guest_pairs[65536];
static void profile_guest(unsigned key, unsigned family)
{
	static unsigned last;
	++guest_hist[key];
	++guest_pairs[(last << 8) | family];
	last = family;
}
#endif
#ifdef MACEMU_ARM64_LEAF
extern uint32 RAMBase, RAMSize;
extern uint8 *RAMBaseHost;
unsigned long block_ops, block_errors, block_loads, linked_blocks;
unsigned long range_indexed, range_requests;
unsigned long texture_laps, texture_checks, texture_skips;
unsigned long packed_native, span_loops, more_loops, pixel_candidates, pixel_loops, paired_blocks, trace_extensions, branch_fast, forwarded, fast_hits;
unsigned long fp_transfers, prologue_ops, epilogue_ops, render_ops;
unsigned long indexed_stores, conditional_ops, float_ops;
unsigned long adaptive_trials, adaptive_pauses, chained_ops;
unsigned long leaf_ops, leaf_errors, leaf_extended;
#endif
#include "xlowmem.h"
#endif
#ifndef SHEEPSHAVER
#include "basic-kernel.hpp"
#endif

#if PPC_ENABLE_JIT
#include "cpu/jit/dyngen-exec.h"
#endif

#if ENABLE_MON
#include "mon.h"
#include "mon_disass.h"
#endif

#define DEBUG 0
#include "debug.h"

#if PPC_PROFILE_GENERIC_CALLS
uint32 powerpc_cpu::generic_calls_count[PPC_I(MAX)];
static int generic_calls_ids[PPC_I(MAX)];
const int generic_calls_top_ten = 20;

int generic_calls_compare(const void *e1, const void *e2)
{
	const int id1 = *(const int *)e1;
	const int id2 = *(const int *)e2;
	return powerpc_cpu::generic_calls_count[id2] - powerpc_cpu::generic_calls_count[id1];
}
#endif

#if PPC_PROFILE_REGS_USE
int register_info_compare(const void *e1, const void *e2)
{
	const powerpc_cpu::register_info *ri1 = (powerpc_cpu::register_info *)e1;
	const powerpc_cpu::register_info *ri2 = (powerpc_cpu::register_info *)e2;
	return ri2->count - ri1->count;
}
#endif

static int ppc_refcount = 0;

#ifdef DO_CONVENTION_CALL_STATICS
template<> bool nv_mem_fun1_t<void, powerpc_cpu, uint32>::do_convention_call_init_done = false;
template<> int nv_mem_fun1_t<void, powerpc_cpu, uint32>::do_convention_call_code_len = 0;
template<> int nv_mem_fun1_t<void, powerpc_cpu, uint32>::do_convention_call_pf_offset = 0;
#endif

void powerpc_cpu::set_register(int id, any_register const & value)
{
	if (id >= powerpc_registers::GPR(0) && id <= powerpc_registers::GPR(31)) {
		gpr(id - powerpc_registers::GPR_BASE) = value.i;
		return;
	}
	if (id >= powerpc_registers::FPR(0) && id <= powerpc_registers::FPR(31)) {
		fpr(id - powerpc_registers::FPR_BASE) = value.d;
		return;
	}
	switch (id) {
	case powerpc_registers::CR:			cr().set(value.i);		break;
	case powerpc_registers::FPSCR:		fpscr() = value.i;		break;
	case powerpc_registers::XER:		xer().set(value.i);		break;
	case powerpc_registers::LR:			lr() = value.i;			break;
	case powerpc_registers::CTR:		ctr() = value.i;		break;
	case basic_registers::PC:
	case powerpc_registers::PC:			pc() = value.i;			break;
	case basic_registers::SP:
	case powerpc_registers::SP:			gpr(1)= value.i;		break;
	default:							abort();				break;
	}
}

any_register powerpc_cpu::get_register(int id)
{
	any_register value;
	if (id >= powerpc_registers::GPR(0) && id <= powerpc_registers::GPR(31)) {
		value.i = gpr(id - powerpc_registers::GPR_BASE);
		return value;
	}
	if (id >= powerpc_registers::FPR(0) && id <= powerpc_registers::FPR(31)) {
		value.d = fpr(id - powerpc_registers::FPR_BASE);
		return value;
	}
	switch (id) {
	case powerpc_registers::CR:			value.i = cr().get();	break;
	case powerpc_registers::FPSCR:		value.i = fpscr();		break;
	case powerpc_registers::XER:		value.i = xer().get();	break;
	case powerpc_registers::LR:			value.i = lr();			break;
	case powerpc_registers::CTR:		value.i = ctr();		break;
	case basic_registers::PC:
	case powerpc_registers::PC:			value.i = pc();			break;
	case basic_registers::SP:
	case powerpc_registers::SP:			value.i = gpr(1);		break;
	default:							abort();				break;
	}
	return value;
}

#if KPX_MAX_CPUS != 1
uint32 powerpc_registers::reserve_valid = 0;
uint32 powerpc_registers::reserve_addr = 0;
uint32 powerpc_registers::reserve_data = 0;
#endif

void powerpc_cpu::init_registers()
{
	assert((((uintptr)&vr(0)) % 16) == 0);
	for (int i = 0; i < 32; i++) {
		gpr(i) = 0;
		fpr(i) = 0;
	}
	cr().set(0);
	fpscr() = 0;
	xer().set(0);
	lr() = 0;
	ctr() = 0;
	pc() = 0;
}

void powerpc_cpu::init_flight_recorder()
{
#if PPC_FLIGHT_RECORDER
	log_ptr = 0;
	log_ptr_wrapped = false;
#endif
}

void powerpc_cpu::do_record_step(uint32 pc, uint32 opcode)
{
#if PPC_FLIGHT_RECORDER
	log[log_ptr].pc = pc;
	log[log_ptr].opcode = opcode;
#ifdef SHEEPSHAVER
	log[log_ptr].sp = gpr(1);
	log[log_ptr].r24 = gpr(24);
#endif
#if PPC_FLIGHT_RECORDER >= 2
	for (int i = 0; i < 32; i++) {
		log[log_ptr].r[i] = gpr(i);
		log[log_ptr].fr[i] = fpr(i);
	}
	log[log_ptr].lr = lr();
	log[log_ptr].ctr = ctr();
	log[log_ptr].cr = cr().get();
	log[log_ptr].xer = xer().get();
	log[log_ptr].fpscr = fpscr();
#endif
	log_ptr++;
	if (log_ptr == LOG_SIZE) {
		log_ptr = 0;
		log_ptr_wrapped = true;
	}
#endif
}

#if PPC_FLIGHT_RECORDER
void powerpc_cpu::start_log()
{
	logging = true;
	invalidate_cache();
}

void powerpc_cpu::stop_log()
{
	logging = false;
	invalidate_cache();
}

void powerpc_cpu::dump_log(const char *filename)
{
	if (filename == NULL)
		filename = "ppc.log";

	FILE *f = fopen(filename, "w");
	if (f == NULL)
		return;

	int start_ptr = 0;
	int log_size = log_ptr;
	if (log_ptr_wrapped) {
		start_ptr = log_ptr;
		log_size = LOG_SIZE;
	}

	for (int i = 0; i < log_size; i++) {
		int j = (i + start_ptr) % LOG_SIZE;
#if PPC_FLIGHT_RECORDER >= 2
		fprintf(f, " pc %08x  lr %08x ctr %08x  cr %08x xer %08x ", log[j].pc, log[j].lr, log[j].ctr, log[j].cr, log[j].xer);
		fprintf(f, " r0 %08x  r1 %08x  r2 %08x  r3 %08x ", log[j].r[0], log[j].r[1], log[j].r[2], log[j].r[3]);
		fprintf(f, " r4 %08x  r5 %08x  r6 %08x  r7 %08x ", log[j].r[4], log[j].r[5], log[j].r[6], log[j].r[7]);
		fprintf(f, " r8 %08x  r9 %08x r10 %08x r11 %08x ", log[j].r[8], log[j].r[9], log[j].r[10], log[j].r[11]);
		fprintf(f, "r12 %08x r13 %08x r14 %08x r15 %08x ", log[j].r[12], log[j].r[13], log[j].r[14], log[j].r[15]);
		fprintf(f, "r16 %08x r17 %08x r18 %08x r19 %08x ", log[j].r[16], log[j].r[17], log[j].r[18], log[j].r[19]);
		fprintf(f, "r20 %08x r21 %08x r22 %08x r23 %08x ", log[j].r[20], log[j].r[21], log[j].r[22], log[j].r[23]);
		fprintf(f, "r24 %08x r25 %08x r26 %08x r27 %08x ", log[j].r[24], log[j].r[25], log[j].r[26], log[j].r[27]);
		fprintf(f, "r28 %08x r29 %08x r30 %08x r31 %08x\n", log[j].r[28], log[j].r[29], log[j].r[30], log[j].r[31]);
		fprintf(f, "opcode %08x\n", log[j].opcode);
#else
		fprintf(f, " pc %08x opc %08x", log[j].pc, log[j].opcode);
#ifdef SHEEPSHAVER
		fprintf(f, " sp %08x r24 %08x", log[j].sp, log[j].r24);
#endif
		fprintf(f, "| ");
#if !ENABLE_MON
		fprintf(f, "\n");
#endif
#endif
#if ENABLE_MON
		disass_ppc(f, log[j].pc, log[j].opcode);
#endif
	}
	fclose(f);
}
#endif

#if ENABLE_MON
static uint32 mon_read_byte_ppc(uintptr addr)
{
	return *((uint8 *)addr);
}

static void mon_write_byte_ppc(uintptr addr, uint32 b)
{
	uint8 *m = (uint8 *)addr;
	*m = b;
}
#endif

void powerpc_cpu::initialize()
{
#ifdef SHEEPSHAVER
	printf("PowerPC CPU emulator by Gwenole Beauchesne\n");
#endif

#if PPC_PROFILE_REGS_USE
	reginfo = new register_info[32];
	for (int i = 0; i < 32; i++) {
		reginfo[i].id = i;
		reginfo[i].count = 0;
	}
#endif

	init_flight_recorder();
	init_decoder();
	init_registers();
	init_decode_cache();
	execute_depth = 0;

	// Initialize block lookup table
#if PPC_DECODE_CACHE || PPC_ENABLE_JIT
	my_block_cache.initialize();
#endif

	// Init cache range invalidate recorder
	cache_range.start = cache_range.end = 0;

	// Init syscalls handler
	execute_do_syscall = NULL;

	// Init field2mask
	for (int i = 0; i < 256; i++) {
		uint32 mask = 0;
		if (i & 0x01) mask |= 0x0000000f;
		if (i & 0x02) mask |= 0x000000f0;
		if (i & 0x04) mask |= 0x00000f00;
		if (i & 0x08) mask |= 0x0000f000;
		if (i & 0x10) mask |= 0x000f0000;
		if (i & 0x20) mask |= 0x00f00000;
		if (i & 0x40) mask |= 0x0f000000;
		if (i & 0x80) mask |= 0xf0000000;
		field2mask[i] = mask;
	}

#if ENABLE_MON
	mon_init();
	mon_read_byte = mon_read_byte_ppc;
	mon_write_byte = mon_write_byte_ppc;
#endif

#if PPC_PROFILE_COMPILE_TIME
	compile_count = 0;
	compile_time = 0;
	emul_start_time = clock();
#endif
}

#if PPC_ENABLE_JIT
void powerpc_cpu::enable_jit(uint32 cache_size)
{
	use_jit = true;
	if (cache_size)
		codegen.set_cache_size(cache_size);
	codegen.initialize();
}
#endif

// Memory allocator returning powerpc_cpu objects aligned on 16-byte boundaries
// FORMAT: [ alignment ] magic identifier, offset to malloc'ed data, powerpc_cpu data
void *powerpc_cpu::operator new(size_t size)
{
	const int ALIGN = 16;

	// Allocate enough space for powerpc_cpu data + signature + align pad
	uint8 *ptr = (uint8 *)malloc(size + ALIGN * 2);
	if (ptr == NULL)
		throw std::bad_alloc();

	// Align memory
	int ofs = 0;
	while ((((uintptr)ptr) % ALIGN) != 0)
		ofs++, ptr++;

	// Insert signature and offset
	struct aligned_block_t {
		uint32 pad[(ALIGN - 8) / 4];
		uint32 signature;
		uint32 offset;
		uint8  data[sizeof(powerpc_cpu)];
	};
	aligned_block_t *blk = (aligned_block_t *)ptr;
	blk->signature = 0x53435055;		/* 'SCPU' */
	blk->offset = ofs + (&blk->data[0] - (uint8 *)blk);
	assert((((uintptr)&blk->data) % ALIGN) == 0);
	return &blk->data[0];
}

void powerpc_cpu::operator delete(void *p)
{
	uint32 *blk = (uint32 *)p;
	assert(blk[-2] == 0x53435055);		/* 'SCPU' */
	void *ptr = (void *)(((uintptr)p) - blk[-1]);
	free(ptr);
}

#ifdef SHEEPSHAVER
powerpc_cpu::powerpc_cpu()
#if PPC_ENABLE_JIT
	: codegen(this)
#endif
#else
powerpc_cpu::powerpc_cpu(task_struct *parent_task)
	: basic_cpu(parent_task)
#if PPC_ENABLE_JIT
	, codegen(this)
#endif
#endif
{
#if PPC_ENABLE_JIT
	use_jit = false;
#endif
	spcflags().init();
	++ppc_refcount;
	initialize();
}

powerpc_cpu::~powerpc_cpu()
{
	--ppc_refcount;
#if PPC_PROFILE_COMPILE_TIME
	clock_t emul_end_time = clock();

	const char *type = NULL;
#if PPC_ENABLE_JIT
	if (use_jit)
		type = "compile";
#endif
#if PPC_DECODE_CACHE
	if (!type)
		type = "predecode";
#endif
	if (type) {
		printf("### Statistics for block %s\n", type);
		printf("Total block %s count : %d\n", type, compile_count);
		uint32 emul_time = emul_end_time - emul_start_time;
		printf("Total emulation time : %.1f sec\n",
			   double(emul_time) / double(CLOCKS_PER_SEC));
		printf("Total %s time : %.1f sec (%.1f%%)\n", type,
			   double(compile_time) / double(CLOCKS_PER_SEC),
			   100.0 * double(compile_time) / double(emul_time));
		printf("\n");
	}
#endif

#if PPC_PROFILE_GENERIC_CALLS
	if (use_jit && ppc_refcount == 0) {
		uint64 total_generic_calls_count = 0;
		for (int i = 0; i < PPC_I(MAX); i++) {
			generic_calls_ids[i] = i;
			total_generic_calls_count += generic_calls_count[i];
		}
		qsort(generic_calls_ids, PPC_I(MAX), sizeof(int), generic_calls_compare);
		printf("Rank      Count Ratio Name\n");
		for (int i = 0; i < generic_calls_top_ten; i++) {
			uint32 mnemo = generic_calls_ids[i];
			uint32 count = generic_calls_count[mnemo];
			const instr_info_t *ii = powerpc_ii_table;
			while (ii->mnemo != mnemo)
				ii++;
			printf("%03d: %10lu %2.1f%% %s\n", i, count, 100.0*double(count)/double(total_generic_calls_count), ii->name);
		}
	}
#endif

#if PPC_PROFILE_REGS_USE
	printf("\n### Statistics for register usage\n");
	uint64 tot_reg_count = 0;
	for (int i = 0; i < 32; i++)
		tot_reg_count += reginfo[i].count;
	qsort(reginfo, 32, sizeof(register_info), register_info_compare);
	uint64 cum_reg_count = 0;
	for (int i = 0; i < 32; i++) {
		cum_reg_count += reginfo[i].count;
	    printf("r%-2d : %16llu %2.1f%% [%3.1f%%]\n",
			   reginfo[i].id, reginfo[i].count,
			   100.0*double(reginfo[i].count)/double(tot_reg_count),
			   100.0*double(cum_reg_count)/double(tot_reg_count));
	}
	delete[] reginfo;
#endif

	kill_decode_cache();

#if ENABLE_MON
	mon_exit();
#endif
}

void powerpc_cpu::dump_registers()
{
	fprintf(stderr, " r0 %08x   r1 %08x   r2 %08x   r3 %08x\n", gpr(0), gpr(1), gpr(2), gpr(3));
	fprintf(stderr, " r4 %08x   r5 %08x   r6 %08x   r7 %08x\n", gpr(4), gpr(5), gpr(6), gpr(7));
	fprintf(stderr, " r8 %08x   r9 %08x  r10 %08x  r11 %08x\n", gpr(8), gpr(9), gpr(10), gpr(11));
	fprintf(stderr, "r12 %08x  r13 %08x  r14 %08x  r15 %08x\n", gpr(12), gpr(13), gpr(14), gpr(15));
	fprintf(stderr, "r16 %08x  r17 %08x  r18 %08x  r19 %08x\n", gpr(16), gpr(17), gpr(18), gpr(19));
	fprintf(stderr, "r20 %08x  r21 %08x  r22 %08x  r23 %08x\n", gpr(20), gpr(21), gpr(22), gpr(23));
	fprintf(stderr, "r24 %08x  r25 %08x  r26 %08x  r27 %08x\n", gpr(24), gpr(25), gpr(26), gpr(27));
	fprintf(stderr, "r28 %08x  r29 %08x  r30 %08x  r31 %08x\n", gpr(28), gpr(29), gpr(30), gpr(31));
	fprintf(stderr, " f0 %02.5f   f1 %02.5f   f2 %02.5f   f3 %02.5f\n", fpr(0), fpr(1), fpr(2), fpr(3));
	fprintf(stderr, " f4 %02.5f   f5 %02.5f   f6 %02.5f   f7 %02.5f\n", fpr(4), fpr(5), fpr(6), fpr(7));
	fprintf(stderr, " f8 %02.5f   f9 %02.5f  f10 %02.5f  f11 %02.5f\n", fpr(8), fpr(9), fpr(10), fpr(11));
	fprintf(stderr, "f12 %02.5f  f13 %02.5f  f14 %02.5f  f15 %02.5f\n", fpr(12), fpr(13), fpr(14), fpr(15));
	fprintf(stderr, "f16 %02.5f  f17 %02.5f  f18 %02.5f  f19 %02.5f\n", fpr(16), fpr(17), fpr(18), fpr(19));
	fprintf(stderr, "f20 %02.5f  f21 %02.5f  f22 %02.5f  f23 %02.5f\n", fpr(20), fpr(21), fpr(22), fpr(23));
	fprintf(stderr, "f24 %02.5f  f25 %02.5f  f26 %02.5f  f27 %02.5f\n", fpr(24), fpr(25), fpr(26), fpr(27));
	fprintf(stderr, "f28 %02.5f  f29 %02.5f  f30 %02.5f  f31 %02.5f\n", fpr(28), fpr(29), fpr(30), fpr(31));
	fprintf(stderr, " lr %08x  ctr %08x   cr %08x  xer %08x\n", lr(), ctr(), cr().get(), xer().get());
	fprintf(stderr, " pc %08x fpscr %08x\n", pc(), fpscr());
	fflush(stderr);
}

void powerpc_cpu::dump_instruction(uint32 opcode)
{
	fprintf(stderr, "[%08x]-> %08x\n", pc(), opcode);
}

void powerpc_cpu::fake_dump_registers(uint32)
{
	dump_registers();
}

void powerpc_registers::interrupt_copy(powerpc_registers &oregs, powerpc_registers const &iregs)
{
	for (int i = 0; i < 32; i++) {
		oregs.gpr[i] = iregs.gpr[i];
		oregs.fpr[i] = iregs.fpr[i];
	}
	oregs.cr	= iregs.cr;
	oregs.fpscr	= iregs.fpscr;
	oregs.xer	= iregs.xer;
	oregs.lr	= iregs.lr;
	oregs.ctr	= iregs.ctr;
	oregs.pc	= iregs.pc;

	uint32 vrsave = iregs.vrsave;
	oregs.vrsave  = vrsave;
	if (vrsave) {
		for (int i = 31; i >= 0; i--) {
			if (vrsave & 1)
				oregs.vr[i] = iregs.vr[i];
			vrsave >>= 1;
		}
	}
}

bool powerpc_cpu::check_spcflags()
{
	if (spcflags().test(SPCFLAG_CPU_EXEC_RETURN)) {
		spcflags().clear(SPCFLAG_CPU_EXEC_RETURN);
		return false;
	}
#ifdef SHEEPSHAVER
	if (spcflags().test(SPCFLAG_CPU_HANDLE_INTERRUPT)) {
		spcflags().clear(SPCFLAG_CPU_HANDLE_INTERRUPT);
		static bool processing_interrupt = false;
#ifdef MACEMU_HAVE_TICK_WAIT
		// Nested execution can consume HANDLE while the outer callback
		// still owns the register snapshot. Do not re-enter that callback.
		static const bool retry = retry_via_enabled();
		static thread_local bool deferred_via = false;
		if (retry && processing_interrupt &&
			(__atomic_load_n(&InterruptFlags, __ATOMIC_ACQUIRE) & INTFLAG_VIA))
			deferred_via = true;
#endif
		if (!processing_interrupt) {
			processing_interrupt = true;
			powerpc_registers r;
			powerpc_registers::interrupt_copy(r, regs());
			HandleInterrupt(&r);
			powerpc_registers::interrupt_copy(regs(), r);
			processing_interrupt = false;
#ifdef MACEMU_HAVE_TICK_WAIT
			// Coalesce nested requests. If the outer handler serviced the
			// tick already, there is nothing to deliver at the next boundary.
			if (deferred_via) {
				deferred_via = false;
				if (__atomic_load_n(&InterruptFlags, __ATOMIC_ACQUIRE) & INTFLAG_VIA) {
					++via_retries;
					spcflags().set(SPCFLAG_CPU_HANDLE_INTERRUPT);
				}
			}
#endif
		}
	}
	if (spcflags().test(SPCFLAG_CPU_TRIGGER_INTERRUPT)) {
		spcflags().clear(SPCFLAG_CPU_TRIGGER_INTERRUPT);
		spcflags().set(SPCFLAG_CPU_HANDLE_INTERRUPT);
	}
#endif
	if (spcflags().test(SPCFLAG_CPU_ENTER_MON)) {
		spcflags().clear(SPCFLAG_CPU_ENTER_MON);
#if ENABLE_MON
		// Start up mon in real-mode
		const char *arg[] = {
			"mon",
#ifdef SHEEPSHAVER
			"-m",
#endif
			"-r",
			NULL
		};
		mon(sizeof(arg)/sizeof(arg[0]) - 1, arg);
#endif
	}
	return true;
}

#if DYNGEN_DIRECT_BLOCK_CHAINING
void * powerpc_cpu::call_compile_chain_block(powerpc_cpu * the_cpu, block_info *sbi)
{
	return the_cpu->compile_chain_block(sbi);
}

void * PF_CONVENTION powerpc_cpu::compile_chain_block(block_info *sbi)
{
	// Block index is stuffed into the source basic block pointer,
	// which is aligned at least on 4-byte boundaries
	const int n = ((uintptr)sbi) & 3;
	sbi = (block_info *)(((uintptr)sbi) & ~3L);

	const uint32 tpc = sbi->li[n].jmp_pc;
	block_info *tbi = my_block_cache.find(tpc);
	if (tbi == NULL)
		tbi = compile_block(tpc);
	assert(tbi && tbi->pc == tpc);

	dg_set_jmp_target(sbi->li[n].jmp_addr, tbi->entry_point);
	return tbi->entry_point;
}
#endif

void powerpc_cpu::execute(uint32 entry)
{
#if defined(MACEMU_HAVE_TICK_WAIT) && PPC_DECODE_CACHE
	static const bool allow_poll = tick_wait_enabled();
#if defined(MACEMU_ARM64_LEAF) && !PPC_EXECUTE_DUMP_STATE && !PPC_PROFILE_REGS_USE
	static const bool adaptive_poll = adaptive_pacing_enabled();
#endif
	TickPoll poll;
	uint32 tick_return = 0;
#endif
	bool invalidated_cache = false;
#if defined(MACEMU_ARM64_LEAF) && PPC_DECODE_CACHE && !PPC_EXECUTE_DUMP_STATE && !PPC_PROFILE_REGS_USE
	static thread_local auto mode = a64leaf::mode();
	const bool general_blocks = mode != a64leaf::Off;
#endif
#ifdef MACEMU_FIXED_WORK
	FixedWork bench(RAMBaseHost,RAMBase,RAMSize);
	// lwzx / add / xor / mullw / addi / b start
	const uint32 loop[]={0x7c64282e,0x7cc61a14,0x7cc63a78,0x7cc641d6,0x38c60001,0x4bffffec};
    // lwzx / add / neg / extsb / mullw / b start. EXTSB writes a scratch GPR.
    const uint32 unary[]={0x7c64282e,0x7cc61a14,0x7cc600d0,0x7c690774,0x7cc641d6,0x4bffffec};
    // lwzx / add / b +8 / trap / lwzx / xor / mullw / addi / b start
    const uint32 multi[]={0x7c64282e,0x7cc61a14,0x48000008,0x7fe00008,
                          0x7c64282e,0x7cc63a78,0x7cc641d6,0x38c60001,0x4bffffe0};
    const uint32 trace[]={0x7c64282e,0x7cc61a14,0x48000008,0x7fe00008,
                          0x7c64282e,0x7cc63a78,0x7cc641d6,0x38c60001,0x48000008,0x7fe00008,
                          0x7c64282e,0x38c60000,0x4bffffd0};
    const uint32 store[]={0x7cc63a14,0x38c60001,0x7cc641d6,0x38c60001,0x7cc4292e,0x4200ffec};
    const uint32 floating[]={0xfcc6082a,0xfce03050,0xfd003a10,0xfcc04090,0xfca03110,0x4bffffec};
    // srw r0,r6,r10 / lbzx r0,r7,r0 / add r6,r6,r0 / b start.
    // Shifts by 32 yield zero, so the lookup reads the first input byte.
    const uint32 raster_loop[]={0x7cc05430,0x7c0700ae,0x7cc60214,0x4bfffff4};
    if (bench.store) ctr()=bench.warm+bench.rounds+1;
    if (bench.floating) { fpr(6)=0; fpr(1)=1; fpscr()=0; }
	for (unsigned i=0;i<(bench.trace?13u:bench.multi?9u:bench.long_raster?16u:bench.long_fp?14u:bench.raster?4u:6u);i++) {
		// LWZX, two RLWINM / RLWIMI pairs, B
        const uint32 pack[]={0x7c64282e,0x54c6402e,0x5066063e,0x54c6402e,0x5066063e,0x4bffffec};
        const uint32 *program=bench.trace?trace:bench.multi?multi:bench.unary?unary:bench.raster?raster_loop:bench.store?store:bench.floating?floating:bench.rotate?pack:loop;
        // Repeat the four unary operations, preserving a single FPSCR update.
        uint32 op=bench.long_fp ? (i==13?0x4bffffccu:i?floating[1+(i-1)%4]:floating[0]) : program[i];
        if (!i && bench.word) op=0xa0640004; // lhz r3,4(r4)
        if (bench.long_raster) op=i==15?0x4bffffc4u:raster_loop[i%3];
        uint32 be=__builtin_bswap32(op);
		memcpy(RAMBaseHost+65536+i*4,&be,4);
	}
	regs().gpr[4]=RAMBase+8188;
	regs().gpr[5]=4;
	regs().gpr[6]=0;
	regs().gpr[7]=bench.raster?RAMBase+8192:4;
    if (bench.raster) regs().gpr[10]=32;
	regs().gpr[8]=3;
	entry=bench.start_pc;
#endif
	pc() = entry;
#if PPC_EXECUTE_DUMP_STATE
	const bool dump_state = true;
#endif
	execute_depth++;
#if PPC_DECODE_CACHE || PPC_ENABLE_JIT
	if (execute_depth == 1 || (PPC_ENABLE_JIT && PPC_REENTRANT_JIT)) {
#if PPC_ENABLE_JIT
		if (use_jit) {
			block_info *bi = my_block_cache.find(pc());
			if (bi == NULL)
				bi = compile_block(pc());
			for (;;) {
				// Execute all cached blocks
				for (;;) {
					codegen.execute(bi->entry_point);

					if (!spcflags().empty()) {
						if (!check_spcflags())
							goto return_site;

						// Force redecoding if cache was invalidated
						if (spcflags().test(SPCFLAG_JIT_EXEC_RETURN)) {
							spcflags().clear(SPCFLAG_JIT_EXEC_RETURN);
							invalidated_cache = true;
							break;
						}
					}

					// Don't check for backward branches here as this
					// is now done by generated code. Besides, we will
					// get here if the fast cache lookup failed too.
					if ((bi = my_block_cache.find(pc())) == NULL)
						break;
				}

				// Compile new block
				bi = compile_block(pc());
			}
		}
#endif
#if PPC_DECODE_CACHE
		block_info *bi = my_block_cache.find(pc());
		if (bi != NULL)
			goto pdi_execute;
		for (;;) {
#if PPC_PROFILE_COMPILE_TIME
			compile_count++;
			clock_t start_time;
			start_time = clock();
#endif
			bi = my_block_cache.new_blockinfo();
			bi->init(pc());

			// Predecode a new block
			block_info::decode_info *di;
			const instr_info_t *ii;
			uint32 dpc;
			di = bi->di = decode_cache_p;
			dpc = pc() - 4;
			do {
				uint32 opcode = vm_read_memory_4(dpc += 4);
#ifdef MACEMU_ARM64_LEAF
				decoded_pages[dpc>>17]|=uint32(1)<<((dpc>>12)&31);
#endif
				ii = decode(opcode);
#if PPC_EXECUTE_DUMP_STATE
				if (dump_state) {
					di->opcode = opcode;
					di->execute = nv_mem_fun(&powerpc_cpu::dump_instruction);
					di++;
				}
#endif
#if PPC_FLIGHT_RECORDER
				if (is_logging()) {
					di->opcode = opcode;
					di->execute = nv_mem_fun(&powerpc_cpu::record_step);
					di++;
				}
#endif
				di->opcode = opcode;
				di->execute = ii->execute;
				di++;
#if PPC_EXECUTE_DUMP_STATE
				if (dump_state) {
					di->opcode = 0;
					di->execute = nv_mem_fun(&powerpc_cpu::fake_dump_registers);
					di++;
				}
#endif
				if (di >= decode_cache_end_p) {
					// Invalidate cache and move current code to start
					invalidate_cache();
					const int blocklen = di - bi->di;
					memmove(decode_cache_p, bi->di, blocklen * sizeof(*di));
					bi->di = decode_cache_p;
					di = bi->di + blocklen;
				}
			} while ((ii->cflow & CFLOW_END_BLOCK) == 0);
			bi->end_pc = dpc;
			bi->min_pc = bi->pc;
			bi->max_pc = dpc;
			bi->size = di - bi->di;
#if defined(MACEMU_ARM64_LEAF) && !PPC_ENABLE_JIT
			// Count actual guest words, independent of tracing entries.
			// Never shrink this bound until all descriptors are retired.
			if ((bi->pc & 3) || dpc < bi->pc)
				max_decoded_words = 0;
			else if (max_decoded_words) {
				uintptr words = (dpc - bi->pc) / 4 + 1;
				if (words > max_decoded_words) max_decoded_words = words;
			}
#endif
#if defined(MACEMU_ARM64_LEAF) && !PPC_EXECUTE_DUMP_STATE && !PPC_PROFILE_REGS_USE
			// A new lifetime even if both descriptor and instruction storage
			// were reused. The native slots are local to this same thread.
			static thread_local uint64 serial;
			bi->decode_id=++serial;
			bi->probes=0;
			if (bi->size>2 && bi->end_pc-bi->pc==4*(bi->size-1)) {
				uint32 op=bi->di[0].opcode, next=bi->di[1].opcode;
				if (a64leaf::TransferBlock::entry(op,next)) bi->probes|=1;
				if (bi->size>=4 && a64leaf::PBlock::raster_entry(op,next)) bi->probes|=2;
				if ((op>>26==32 && (next>>26==32 || a64leaf::PBlock::rotate(next))) ||
					a64leaf::PBlock::indexed(op) ||
					(bi->size>=5 && (op>>26==34 || op>>26==40 || op>>26==42)) ||
					(bi->size>=6 && a64leaf::PBlock::arithmetic_entry(op))) bi->probes|=4;
				if (a64leaf::multi_enabled() && a64leaf::pixel_mode()!=a64leaf::PixelMode::Off) {
					auto spans=a64leaf::indexed_spans();
					unsigned kind=spans==a64leaf::SpanMode::Only?0:
						a64leaf::PPixel::classify(bi->di,bi->size);
					if (bi->size==3 && a64leaf::PSample::entry(op,next,bi->di[2].opcode) &&
						a64leaf::pixel_mode()==a64leaf::PixelMode::All && spans!=a64leaf::SpanMode::Off)
						kind=a64leaf::PPixel::Kinds; // guarded multi-block sample
					if (bi->size==4 && a64leaf::PMasked::entry(op,next,bi->di[2].opcode,
						bi->di[3].opcode) && a64leaf::texture_dispatch())
						kind=a64leaf::PPixel::Kinds+1;
					bool extra=kind==a64leaf::PPixel::Advance || kind==a64leaf::PPixel::Pair;
					if (!extra || a64leaf::pixel_mode()!=a64leaf::PixelMode::Standard)
						bi->probes|=kind<<5;
				}
				if (a64leaf::multi_candidates()) {
					unsigned k=op>>26, xo=op&2047;
					if (a64leaf::PBlock::load_op(op) || k==14 || k==15 || k==24 || k==25 ||
						a64leaf::PBlock::unary_integer(op) ||
						(k==31 && (xo==888 || xo==80 || xo==632 || xo==56 || xo==48 || xo==1072)))
						bi->probes|=4;
				}
				if (op>>26==63) bi->probes|=8;
				// Adaptive execution needs enough repeated work to amortize
				// dispatch. Decide once per decoded block, never per opcode.
				if ((bi->probes&12) &&
					a64leaf::PBlock::direct_loop(bi->di[bi->size-1].opcode,bi->size))
					bi->probes|=16;
			}
#endif
			my_block_cache.add_to_cl_list(bi);
			my_block_cache.add_to_active_list(bi);
			decode_cache_p += bi->size;
#if PPC_PROFILE_COMPILE_TIME
			compile_time += (clock() - start_time);
#endif

			// Execute all cached blocks
		  pdi_execute:
			for (;;) {
#ifdef MACEMU_COUNT_GUEST
				guest_executed+=bi->size;
#endif
#ifdef MACEMU_PROFILE_OPS
				if (!is_logging()) {
					for (unsigned i=0; i<bi->size; ++i) {
						uint32 op=bi->di[i].opcode, k=op>>26;
						profile_guest((k<<10) | ((k==31 || k==19) ? (op>>1)&1023 : 0), k);
					}
				}
#endif
				unsigned prefix = 0;
#ifdef MACEMU_ARM64_LEAF
				uint32 changed_code=0;
#endif
#if defined(MACEMU_ARM64_LEAF) && !PPC_EXECUTE_DUMP_STATE && !PPC_PROFILE_REGS_USE
				// The high bits identify a matched rendering loop. When only
				// those loops are enabled, other blocks go straight to their
				// decoded handlers. Retain the common interrupt and tick path.
			  if (general_blocks || (bi->probes >> 5)) {
				static thread_local a64leaf::PBlock integer_blocks[512];
				a64leaf::PBlock *source=nullptr;
				const uint8 *first_data=nullptr;
				const bool expanded=mode==a64leaf::Verify || mode==a64leaf::Transfers ||
					mode==a64leaf::Combined;
				const bool raster=expanded && (bi->probes&2);
				unsigned kind=bi->probes>>5;
				if (kind) ++pixel_candidates;
				if (kind && a64leaf::pixel_mode()!=a64leaf::PixelMode::Control &&
					(a64leaf::pixels_only() || mode==a64leaf::Native || mode==a64leaf::Verify) &&
					!is_logging() && spcflags().empty()) {
					if (kind==a64leaf::PPixel::Kinds+1) {
						using Masked=a64leaf::PMasked;
						static thread_local Masked column;
						const uint32 start=pc()-(bi->di[3].opcode==0x4082ffe0?36:0);
						const bool verify=mode==a64leaf::Verify;
						if (Masked::matches(RAMBaseHost,RAMBase,RAMSize,start)) {
							uint32 shadow[32], *file=regs().gpr;
							if (verify) { memcpy(shadow,file,sizeof shadow); file=shadow; }
							Masked::State state{};
							state.cr=cr().get(); state.ctr=ctr();
							for (unsigned lap=0;lap<8;lap++) {
								unsigned count=column.run(file,RAMBaseHost,RAMBase,RAMSize,
									start,decoded_pages,state,xer().get_so()!=0);
								if (!count) break;
								prefix=bi->size;
								if (verify) {
									unsigned executed=0;
									while (executed<8 && pc()-start<64 && pc()!=start+32) {
										uint32 at=pc(), word=vm_read_memory_4(at);
										decode(word)->execute(this,word);
										++executed;
										if (at==start+28 || at==start+60) break;
									}
									++texture_checks;
									if (executed!=count || pc()!=state.next || ctr()!=state.ctr ||
										cr().get()!=state.cr || memcmp(file,regs().gpr,sizeof shadow) ||
										(!state.skip && RAMBaseHost[state.addr-RAMBase]!=file[0])) {
										++block_errors;
										mode=a64leaf::Off;
										break;
									}
								} else {
									if (!state.skip) RAMBaseHost[state.addr-RAMBase]=uint8_t(file[0]);
									ctr()=state.ctr; cr().set(state.cr); pc()=state.next;
								}
								++texture_laps; ++pixel_loops;
								texture_skips+=state.skip;
								block_ops+=count; render_ops+=count;
								chained_ops+=count-(lap?0:prefix);
								conditional_ops+=2;
#ifdef MACEMU_COUNT_GUEST
								guest_executed+=count-(lap?0:prefix);
#endif
								if (!state.ctr || !spcflags().empty()) break;
							}
						}
					} else if (kind==a64leaf::PPixel::Kinds) {
						static thread_local a64leaf::PSample sample;
						const uint32 start=pc();
						const bool verify=mode==a64leaf::Verify;
						if (sample.matches(RAMBaseHost,RAMBase,RAMSize,start)) {
							uint32 shadow[32], *file=regs().gpr;
							if (verify) { memcpy(shadow,file,sizeof shadow); file=shadow; }
							a64leaf::PSample::State state{};
							state.cr=cr().get(); state.ctr=ctr();
							// No pending interrupt may cross a completed lap.
							for (unsigned lap=0;lap<8;lap++) {
								unsigned count=sample.run(file,RAMBaseHost,RAMBase,RAMSize,
									start,decoded_pages,state,xer().get_so()!=0);
								if (!count) break;
								prefix=bi->size;
								uint32 out=start+(state.ctr?0:88);
								if (verify) {
									// Follow the real branch decisions with the decoder.
									// Stop at the final BDNZ even on a length mismatch.
									unsigned executed=0;
									while (executed<20 && pc()-start<88) {
										uint32 at=pc(), word=vm_read_memory_4(at);
										decode(word)->execute(this,word);
										++executed;
										if (at==start+84) break;
									}
									if (executed!=count || pc()!=out || ctr()!=state.ctr ||
										cr().get()!=state.cr || uint32(xer().get_ca())!=state.carry ||
										memcmp(file,regs().gpr,sizeof shadow) ||
										RAMBaseHost[state.addr-RAMBase]!=state.value) {
										++block_errors;
										mode=a64leaf::Off;
										break;
									}
								} else {
									RAMBaseHost[state.addr-RAMBase]=uint8_t(state.value);
									ctr()=state.ctr; cr().set(state.cr);
									xer().set_ca(state.carry); pc()=out;
								}
								++span_loops; ++pixel_loops;
								if (lap) ++pixel_candidates;
								render_ops+=count; block_ops+=count;
								chained_ops+=count-(lap?0:prefix);
								conditional_ops+=2;
#ifdef MACEMU_COUNT_GUEST
								guest_executed+=count-(lap?0:prefix);
#endif
								if (!state.ctr || !spcflags().empty()) break;
							}
						}
					} else {
						static thread_local a64leaf::PPixel kernels[a64leaf::PPixel::Kinds];
						bool verify=mode==a64leaf::Verify, advance=kind==a64leaf::PPixel::Advance;
						uint32 shadow[32], *file=regs().gpr;
						if (verify) { memcpy(shadow,file,sizeof shadow); file=shadow; }
						a64leaf::PPixel::State state;
						state.cr=cr().get(); state.ctr=ctr(); state.carry=xer().get_ca();
						if (kind==a64leaf::PPixel::Pack) {
							memcpy(&state.previous,regs().fpr,8);
							if (screen_base && cur_mode>=0) {
								const auto &v=VModes[cur_mode];
								if (v.viYsize && v.viRowBytes<=(~uint32(0)-screen_base)/v.viYsize) {
									state.frame=screen_base;
									state.length=v.viRowBytes*v.viYsize;
									state.display=vm_do_get_real_address(screen_base);
								}
							}
						}
						bool column=kind==a64leaf::PPixel::Column || kind==a64leaf::PPixel::Eight;
						// Only repeat complete self-edges. Each iteration validates
						// new addresses and commits before polling for interrupts.
						// Only the complete packed-row self-edge may take the
						// longer path. Test pending interrupts after every row.
						static const unsigned pack_limit=[] {
							const char *s=getenv("MACEMU_PACK_BATCH");
							return s && !strcmp(s,"16") ? 16u : 8u;
						}();
						const unsigned limit=kind==a64leaf::PPixel::Pack ? pack_limit : 8;
						unsigned laps=0;
						if (kind==a64leaf::PPixel::Pack && state.display) {
							static const bool native=[] {
								const char *s=getenv("MACEMU_PACK_NATIVE");
								return s && !strcmp(s,"1");
							}();
							if (native) {
								static thread_local a64leaf::PPackedBatch pack;
								a64leaf::PPackedBatch::Scratch check;
								laps=pack.run(file,RAMBaseHost,RAMBase,RAMSize,decoded_pages,
									state,spcflags().pending_address(),limit,verify?&check:nullptr);
								if (laps) {
									prefix=bi->size;
									uint32 out=pc()+(state.ctr?0:4*prefix);
									if (verify) {
										for (unsigned n=0;n<laps;n++)
											for (unsigned i=0;i<prefix;i++)
												bi->di[i].execute(this,bi->di[i].opcode);
										if (pc()!=out || ctr()!=state.ctr || cr().get()!=state.cr ||
											uint32(xer().get_ca())!=state.carry ||
											memcmp(file,regs().gpr,sizeof shadow) ||
											memcmp(&state.result,regs().fpr,8) ||
											!pack.matches(RAMBaseHost,RAMBase,state,check,laps)) {
											++block_errors;
											mode=a64leaf::Off;
										}
									} else {
										memcpy(regs().fpr,&state.result,8);
										ctr()=state.ctr;
										pc()=out;
									}
									packed_native+=laps;
									more_loops+=laps;
									pixel_loops+=laps;
									pixel_candidates+=laps-1;
									render_ops+=prefix*laps;
									block_ops+=prefix*laps;
									conditional_ops+=laps;
									chained_ops+=prefix*(laps-1);
#ifdef MACEMU_COUNT_GUEST
									guest_executed+=prefix*(laps-1);
#endif
								}
							}
						}
						if (!laps) while (kernels[kind].run(kind,file,RAMBaseHost,RAMBase,RAMSize,
								decoded_pages,state,xer().get_so()!=0)) {
							prefix=bi->size;
							bool again=advance?file[0]!=0:state.ctr!=0;
							uint32 out=column?pc()-4:pc()+(again?0:4*prefix);
							if (verify) {
								for (unsigned i=0;i<prefix;i++)
									bi->di[i].execute(this,bi->di[i].opcode);
								if (pc()!=out || ctr()!=state.ctr || cr().get()!=state.cr ||
									uint32(xer().get_ca())!=state.carry ||
									memcmp(file,regs().gpr,sizeof shadow) ||
									(state.packed && memcmp(&state.result,regs().fpr,8)) ||
									!state.matches(RAMBaseHost,RAMBase,advance)) {
									++block_errors;
									mode=a64leaf::Off;
								}
							} else {
								state.commit(RAMBaseHost,RAMBase,advance);
								if (state.packed) memcpy(regs().fpr,&state.result,8);
								ctr()=state.ctr;
								cr().set(state.cr);
								xer().set_ca(state.carry);
								pc()=out;
							}
							more_loops+=state.packed;
							++pixel_loops;
							render_ops+=prefix;
							block_ops+=prefix;
							++conditional_ops;
							if (laps) {
								++pixel_candidates;
								chained_ops+=prefix;
#ifdef MACEMU_COUNT_GUEST
								guest_executed+=prefix;
#endif
							}
							if (++laps==limit || column || !again || !spcflags().empty() ||
								(verify && mode==a64leaf::Off)) break;
							if (state.packed) state.previous=state.result;
						}
					}
				} else if (expanded && (bi->probes&1) && !is_logging()) {
					static thread_local a64leaf::TransferBlock transfers[256];
					auto &tx=transfers[((pc()>>2)^(pc()>>10))&255];
					a64leaf::TransferBlock::Args args;
					if (tx.ready(bi->di,bi->size,bi->decode_id)) {
						bool checking=mode==a64leaf::Verify;
						if (tx.prepare(args,regs().gpr,RAMBaseHost,RAMBase,RAMSize,decoded_pages,checking)) {
							uint32 shadow[32];
							uint64_t floats[32];
							if (checking) {
								memcpy(shadow,regs().gpr,sizeof shadow);
								memcpy(floats,regs().fpr,sizeof floats);
							}
							tx.execute(checking?shadow:regs().gpr,
								checking?(void*)floats:(void*)regs().fpr,args,lr(),cr().get());
							prefix=tx.n;
							block_ops+=prefix;
							block_loads+=tx.loads;
							fp_transfers+=tx.fp_count;
							if (tx.prologue) prologue_ops+=prefix;
							if (tx.epilogue) epilogue_ops+=prefix;
							if (tx.packing) render_ops+=prefix;
							if (checking) {
								for (unsigned i=0;i<prefix;i++)
									bi->di[i].execute(this,bi->di[i].opcode);
								if ((tx.epilogue && (lr()!=shadow[0] ||
										(tx.add_carry && xer().get_ca()!=int(shadow[1]<tx.frame)))) ||
									pc()!=bi->pc+4*prefix || memcmp(shadow,regs().gpr,sizeof shadow) ||
									memcmp(floats,regs().fpr,sizeof floats) || !tx.matches(args)) {
									++block_errors;
									mode=a64leaf::Off;
								}
							} else {
								if (tx.epilogue) {
									lr()=gpr(0);
									if (tx.add_carry) xer().set_ca(gpr(1)<tx.frame);
								}
								pc()+=4*prefix;
							}
						}
					}
				} else if ((bi->probes&8) && (mode!=a64leaf::Adaptive || (bi->probes&16)) && mode!=a64leaf::Off && mode!=a64leaf::Transfers && !is_logging()) {
					static_assert(sizeof(regs().fpr)==256,"PowerPC FPR layout");
					static thread_local a64leaf::FBlock floating[64];
					auto &fp=floating[(pc()>>2)&63];
					if ((mode!=a64leaf::Adaptive ||
                         (a64leaf::Cost::fp_candidate(bi->size) && fp.cost.allowed())) &&
                        fp.ready(bi->di,bi->size)) {
						bool sample=mode==a64leaf::Adaptive && fp.cost.trial();
						bool checking=sample || mode==a64leaf::Verify;
						uint64_t copy[32];
						void *file=regs().fpr;
						uint32 status=fpscr();
						if (checking) {
							memcpy(copy,file,sizeof copy);
							file=copy;
						}
						uint64_t t0=sample?a64leaf::Cost::now():0;
						if (fp.run(file,status)) {
							prefix=fp.n;
							block_ops+=prefix;
							float_ops+=prefix;
							if (checking) {
								uint64_t t1=sample?a64leaf::Cost::now():0;
								for (unsigned i=0;i<prefix;i++)
									bi->di[i].execute(this,bi->di[i].opcode);
								if (sample) {
									++adaptive_trials;
									adaptive_pauses+=fp.cost.record(t1-t0,a64leaf::Cost::now()-t1);
								}
								if (pc()!=bi->pc+prefix*4 || fpscr()!=status ||
									memcmp(copy,regs().fpr,sizeof copy)) {
									++block_errors;
									mode=a64leaf::Off;
								}
							} else {
								// A final relative B back to this prefix has no
								// side effects. Recheck arithmetic inputs each lap.
								unsigned extra=0;
								if (prefix+1==bi->size && bi->di[prefix].opcode==
									(0x48000000u|((0u-prefix*4)&0x03fffffc))) {
									while (extra<31 && spcflags().empty()) {
#ifdef MACEMU_FIXED_WORK
										if (bench.completed+extra+1==(bench.completed<bench.warm?
											bench.warm:bench.warm+bench.rounds)) break;
#endif
										if (!fp.run(file,status)) break;
										++extra;
									}
								}
								block_ops+=extra*prefix;
								float_ops+=extra*prefix;
								chained_ops+=extra*prefix;
#ifdef MACEMU_COUNT_GUEST
								guest_executed+=extra*bi->size;
#endif
#ifdef MACEMU_FIXED_WORK
								bench.completed+=extra;
#endif
								pc()+=prefix*4;
								fpscr()=status;
							}
						}
					}
				} else if ((raster || (mode!=a64leaf::Transfers && (bi->probes&4) &&
					(mode!=a64leaf::Adaptive || (bi->probes&16)))) &&
					mode!=a64leaf::Off && !is_logging()) {
					// Keep raster prefixes out of the legacy cache so verifier and
					// isolated runs see the same raster collisions.
					unsigned slot=((pc()>>2)^(pc()>>10))&255;
					auto &block=integer_blocks[slot+(raster?256:0)];
					if (block.ready(bi->di,bi->size,raster,bi->decode_id) && (mode!=a64leaf::Adaptive || block.cost.allowed())) {
						bool sample=mode==a64leaf::Adaptive && block.cost.trial();
						bool checking=sample || mode==a64leaf::Verify;
						uint32 shadow[32], *file=regs().gpr, link=lr(), count=ctr();
						if (checking) {
							memcpy(shadow,file,sizeof(shadow));
							file=shadow;
						}
						bool ok;
						const uint8 *validated=nullptr;
						a64leaf::PBlock::Store store{};
						uint64_t t0=sample?a64leaf::Cost::now():0;
						uint32 carry=0;
						uint32 next=block.run(pc(),file,link,RAMBaseHost,RAMBase,RAMSize,ok,&validated,&store,&count,block.conditional?cr().get():0,&carry);
						if (ok) {
							prefix=block.n;
							source=&block;
							first_data=validated;
							if (raster) render_ops+=prefix;
							block_ops+=prefix;
							block_loads+=block.loads;
							indexed_stores+=bool(block.store_width);
							conditional_ops+=block.conditional;
							if (checking) {
								uint64_t t1=sample?a64leaf::Cost::now():0;
								for (unsigned i=0;i<prefix;i++)
									bi->di[i].execute(this,bi->di[i].opcode);
								if (sample) {
									++adaptive_trials;
									// The shadow sample measures one lap. Do not charge its
									// full dispatch cost to each lap of a chained self-loop.
									// Continue checking register, store and flag parity.
									if (!(block.chain && block.branch && next==bi->pc &&
										(block.stable_address || (block.counted_store && count>31))))
										adaptive_pauses+=block.cost.record(t1-t0,a64leaf::Cost::now()-t1);
								}
								if ((block.writes_carry && carry!=uint32(xer().get_ca())) ||
									pc()!=next || count!=ctr() || link!=lr() || memcmp(shadow,regs().gpr,sizeof(shadow)) ||
									(block.store_width && !store.matches(RAMBaseHost,block.store_width))) {
									++block_errors;
									mode=a64leaf::Off;
								}
							} else {
								if (block.writes_carry) xer().set_ca(carry);
								if (block.store_width) store.commit(RAMBaseHost,block.store_width);
								pc()=next;
								lr()=link;
								if (block.conditional) ctr()=count;
								// Only re-enter complete self-loops. Read RAM anew and
								// yield to pending interrupts and invalidation.
								if (raster && block.branch && next==bi->pc) {
									// No stores. Each lap checks all RAM accesses before
									// committing. A failed guard resumes at that lap's PC.
									for (unsigned lap=1;lap<8 && pc()==bi->pc &&
										 spcflags().empty();++lap) {
#ifdef MACEMU_FIXED_WORK
										if (bench.completed+1==(bench.completed<bench.warm?
											bench.warm:bench.warm+bench.rounds)) break;
#endif
										next=block.run(pc(),file,link,RAMBaseHost,RAMBase,RAMSize,
											ok,nullptr,nullptr,&count,0,&carry);
										if (!ok) break;
										if (block.writes_carry) xer().set_ca(carry);
										if (block.conditional) ctr()=count;
										pc()=next;
										block_ops+=prefix;
										render_ops+=prefix;
										chained_ops+=prefix;
										block_loads+=block.loads;
										conditional_ops+=block.conditional;
#ifdef MACEMU_COUNT_GUEST
										guest_executed+=prefix;
#endif
#ifdef MACEMU_FIXED_WORK
										++bench.completed;
#endif
									}
								} else if (block.branch && next==bi->pc && block.stable_address) {
									unsigned extra=0;
#ifdef MACEMU_FIXED_WORK
									if (bench.completed+32<=(bench.completed<bench.warm?bench.warm:bench.warm+bench.rounds))
#endif
										extra=block.repeat(file,validated,spcflags().pending_address());
#ifdef MACEMU_FIXED_WORK
									bench.completed+=extra;
#endif
#ifdef MACEMU_COUNT_GUEST
									guest_executed+=extra*prefix;
#endif
									block_ops+=extra*prefix;
									chained_ops+=extra*prefix;
									block_loads+=extra*block.loads;
								}
							}
							if (block.store_width) {
								// Reuse only the translation. Recompute effective
								// addresses and test page ownership on every pass.
								for (unsigned lap=1;;lap++) {
									uint32 addr=RAMBase+store.offset;
									if (decoded_pages[addr>>17] & (uint32(1)<<((addr>>12)&31))) {
										changed_code=addr&~uint32(3);
										break;
									}
									if (checking || !block.branch || pc()!=bi->pc ||
										lap>=32 || !spcflags().empty()) break;
									if (block.counted_store) {
#ifdef MACEMU_FIXED_WORK
										if (bench.completed+32>(bench.completed<bench.warm?
											bench.warm:bench.warm+bench.rounds)) break;
#endif
										unsigned extra=block.repeat_store(file,RAMBaseHost+store.offset,
											spcflags().pending_address(),ctr());
										block_ops+=extra*prefix;
										chained_ops+=extra*prefix;
										indexed_stores+=extra;
										conditional_ops+=extra;
#ifdef MACEMU_COUNT_GUEST
										guest_executed+=extra*prefix;
#endif
#ifdef MACEMU_FIXED_WORK
										bench.completed+=extra;
#endif
										break;
									}
#ifdef MACEMU_FIXED_WORK
									if (bench.completed+1==(bench.completed<bench.warm?
										bench.warm:bench.warm+bench.rounds)) break;
#endif
									next=block.run(pc(),file,link,RAMBaseHost,RAMBase,RAMSize,
										ok,nullptr,&store,&count,block.conditional?cr().get():0);
									if (!ok) break;
									store.commit(RAMBaseHost,block.store_width);
									pc()=next;
									lr()=link;
									if (block.conditional) ctr()=count;
									block_ops+=prefix;
									chained_ops+=prefix;
									block_loads+=block.loads;
									++indexed_stores;
									conditional_ops+=block.conditional;
#ifdef MACEMU_COUNT_GUEST
									guest_executed+=prefix;
#endif
#ifdef MACEMU_FIXED_WORK
									++bench.completed;
#endif
								}
							}
						}
					}
				}
				// Preserve the decoder's condition and branch semantics when
				// an integer prefix ends immediately before a compare/BC.
				// No guest memory access or callback can occur in this tail.
				if (a64leaf::multi_enabled() && source && prefix &&
					prefix+2==bi->size && (bi->di[prefix+1].opcode>>26)==16) {
					uint32 cmp=bi->di[prefix].opcode, k=cmp>>26;
					if ((k==10 || k==11 || (k==31 && ((cmp&2047)==0 || (cmp&2047)==64))) &&
						!(cmp&0x00600000)) {
						uint32 bc=bi->di[prefix+1].opcode;
						uint32 a=regs().gpr[(cmp>>16)&31];
						uint32 b=k==31?regs().gpr[(cmp>>11)&31]:
							(k==10?cmp&65535:uint32(int16_t(cmp)));
						bool logical=k==10 || (k==31 && (cmp&64));
						bool lt=logical?a<b:int32(a)<int32(b);
						unsigned shift=28-4*((cmp>>23)&7);
						uint32 field=(a==b?2u:lt?8u:4u)|(xer().get_so()?1u:0u);
						uint32 flags=(cr().get()&~(15u<<shift))|(field<<shift);
						uint32 count=ctr(), link=lr();
						uint32 out=a64leaf::PBlock::branch_target(pc()+4,bc,count,flags,link);
						if (mode==a64leaf::Verify) {
							bi->di[prefix].execute(this,cmp);
							bi->di[prefix+1].execute(this,bc);
							if (flags!=cr().get() || out!=pc() || count!=ctr() || link!=lr()) {
								++block_errors;
								mode=a64leaf::Off;
							}
						} else {
							cr().set(flags);
							ctr()=count;
							lr()=link;
							pc()=out;
						}
						++branch_fast;
						prefix+=2;
					}
				}
				// Only link complete decoded integer blocks. Resolve the
				// successor through the live guest cache on every transition.
				const uint32 trace_head=bi->pc;
				auto *head=source;
				const uint8 *head_data=first_data;
				for (unsigned depth=0;depth<7 && a64leaf::multi_enabled() &&
					(mode==a64leaf::Native || mode==a64leaf::Verify) && pc()!=trace_head
					&& prefix==bi->size && pc()!=bi->pc && !changed_code &&
					!is_logging() && spcflags().empty()
#ifdef MACEMU_FIXED_WORK
					&& (!bench.multi || pc()!=bench.start_pc)
#endif
					;++depth) {
					// A cold edge falls back to ordinary dispatch. Avoid walking
					// the collision list twice or holding a stale code pointer.
					block_info *dest=my_block_cache.fast_find(pc());
					if (dest && (dest->probes&4)) {
						++fast_hits;
						auto &next=integer_blocks[((pc()>>2)^(pc()>>10))&255];
						if (&next!=source && next.ready(dest->di,dest->size,false,dest->decode_id) &&
							!next.guarded && !next.store_width) {
							bool verify=mode==a64leaf::Verify, ok;
							uint32 shadow[32], link=lr(), count=ctr();
							if (verify) memcpy(shadow,regs().gpr,sizeof shadow);
							const uint8 *second_data=nullptr;
							uint32 out=next.run(pc(),verify?shadow:regs().gpr,link,RAMBaseHost,
								RAMBase,RAMSize,ok,&second_data,nullptr,&count,cr().get());
							if (ok) {
								if (verify) {
									for (unsigned i=0;i<next.n;i++)
										dest->di[i].execute(this,dest->di[i].opcode);
									if (pc()!=out || lr()!=link || ctr()!=count ||
										memcmp(shadow,regs().gpr,sizeof shadow)) {
										++block_errors;
										mode=a64leaf::Off;
									}
								} else {
									pc()=out;
									lr()=link;
									if (next.conditional) ctr()=count;
								}
								bool triple=depth==1 && head && head!=&next && head!=source && out==trace_head;
								if (!verify && source && (triple || out==bi->pc) && source!=&next
#ifdef MACEMU_FIXED_WORK
									&& bench.completed+9<(bench.completed<bench.warm?bench.warm:bench.warm+bench.rounds)
#endif
								) {
									static thread_local a64leaf::PPair pairs[64];
									auto &pair=pairs[(out>>2)&63];
									auto &first=triple?*head:*source;
									auto &second=triple?*source:next;
									uint32 middle=triple?bi->pc:dest->pc;
									if (pair.ready(first,second,out,middle,triple?&next:nullptr,dest->pc)) {
										uint32 edges=pair.run(regs().gpr,spcflags().pending_address(),
											triple?head_data:first_data,triple?first_data:second_data,second_data);
										unsigned width=triple?3:2, rem=edges%width;
										unsigned a=edges/width+(rem>=1), b=edges/width+(rem>=2);
										unsigned c=triple?edges/width:0;
										if (rem) pc()=rem==1?middle:dest->pc;
										paired_blocks+=edges;
										forwarded+=pair.saved[edges];
										block_ops+=a*first.n+b*second.n+c*next.n;
										block_loads+=a*first.loads+b*second.loads+c*next.loads;
										linked_blocks+=b+c;
										trace_extensions+=c;
#ifdef MACEMU_COUNT_GUEST
										guest_executed+=a*first.n+b*second.n+c*next.n;
#endif
#ifdef MACEMU_FIXED_WORK
										bench.completed+=a;
#endif
									}
								}
								if (depth) ++trace_extensions;
								source=&next;
								first_data=second_data;
								bi=dest;
								prefix=next.n;
								++linked_blocks;
								block_ops+=prefix;
								block_loads+=next.loads;
#ifdef MACEMU_COUNT_GUEST
								guest_executed+=dest->size;
#endif
								continue;
							}
						}
					}
					break;
				}
			  }
#endif
				const int r = (bi->size-prefix) % 4;
				di = bi->di + prefix + r;
				int n = (bi->size - prefix + 3) / 4;
				if (n) switch (r) {
				case 0: do {
						di += 4;
						di[-4].execute(this, di[-4].opcode);
				case 3: di[-3].execute(this, di[-3].opcode);
				case 2: di[-2].execute(this, di[-2].opcode);
				case 1: di[-1].execute(this, di[-1].opcode);
					} while (--n > 0);
				}

#if defined(MACEMU_ARM64_LEAF) && !PPC_EXECUTE_DUMP_STATE && !PPC_PROFILE_REGS_USE
				if (bi->size==7 && bi->di[0].opcode==0xdc050008 && !gpr(7) &&
					spcflags().empty() && !is_logging()) {
					bool complete=a64leaf::packed_display().finish(bi->di,bi->size,regs().gpr);
#ifdef MACEMU_HAVE_TICK_WAIT
					if (complete && blit_pacing_enabled() && spcflags().empty() &&
						vm_read_memory_4(XLM_IRQ_NEST)==0) pace_blit();
#else
					(void)complete;
#endif
				}
#ifdef MACEMU_HAVE_TICK_WAIT
				// LWZ Rx,disp(r2) / LWZ r3,0(Rx) / BLR. Observe the
				// completed load without reading guest data a second time.
				if (adaptive_poll && bi->size==3 && bi->di[2].opcode==0x4e800020 &&
					(bi->di[0].opcode&0xfc1f0000)==0x80020000) {
					unsigned r=(bi->di[0].opcode>>21)&31;
					if (r>3 && bi->di[1].opcode==(0x80600000|(r<<16)) &&
						RAMSize>=4100 && !(gpr(r)&3) && gpr(r)-RAMBase>=4096 &&
						gpr(r)-RAMBase<=RAMSize-4 && spcflags().empty() &&
						!is_logging() && vm_read_memory_4(XLM_IRQ_NEST)==0)
						pace_counter(bi->pc,gpr(r),gpr(3));
				}
#endif
#endif
#ifdef MACEMU_FIXED_WORK
				if (bench.store && (ctr()!=bench.warm+bench.rounds-bench.completed ||
                    vm_read_memory_4(RAMBase+8192)!=regs().gpr[6])) _Exit(6);
                if (bench.floating && (fpr(5)!=-fpr(6) || (fpscr()&0x1f000)!=0x4000)) _Exit(7);
                if (bench.multi && (pc()==bench.start_pc+16 || (bench.trace && pc()==bench.start_pc+40))) {
                    bi=my_block_cache.find_for_dispatch(pc());
                    if (!bi) break;
                    continue;
                }
                bench.step(pc(),bench.floating?uint32(fpr(6)):regs().gpr[6],block_ops,block_errors);
                if (bench.multi) {
                    // Diskless tests have no guest interrupt handler. Consume
                    // pending notifications only at a complete lap boundary.
                    spcflags().clear(SPCFLAG_CPU_TRIGGER_INTERRUPT | SPCFLAG_CPU_HANDLE_INTERRUPT);
                    bi=my_block_cache.find_for_dispatch(pc());
                    if (!bi) break;
                }
				continue;
#endif
#ifdef MACEMU_HAVE_TICK_WAIT
				// Track the executed TickCount prologue (mflr r0, lwz r3,
				// 0x16a(0)). Only consider its own return site, and only a
				// taken loop that restores the TOC, loads a deadline, compares
				// unsigned and branches back to the call. Never skip code.
				if (allow_poll) {
					const auto *ops = bi->di;
					if (bi->size >= 2 && ops[0].opcode == 0x7c0802a6 &&
						ops[1].opcode == 0x8060016a)
						tick_return = lr();
					else if (tick_return && bi->pc == tick_return) {
						tick_return = 0;
						if (bi->size == 4 && pc() + 4 == bi->pc &&
							ops[0].opcode == 0x80410014 && ops[1].opcode == 0x801c0000 &&
							ops[2].opcode == 0x7c030040 && ops[3].opcode == 0x4180fff0) {
							if (poll.observe(pc(), gpr(3), gpr(0), spcflags().empty() &&
								vm_read_memory_4(XLM_IRQ_NEST) == 0 &&
								gpr(3) == vm_read_memory_4(0x16a), 256)) {
								// Require a fresh run of polls between PPC waits.
								poll.repeats = 0;
								tick_wait_once();
							}
						} else poll.repeats = 0;
					}
				}
#endif
#ifdef MACEMU_ARM64_LEAF
				// Only retire decoded blocks once the current descriptor
				// is no longer used. All native slots recheck their words.
				if (changed_code) invalidate_cache_range(changed_code,changed_code+4);
#endif
				if (!spcflags().empty()) {
					if (!check_spcflags())
						goto return_site;

					// Force redecoding if cache was invalidated
					if (spcflags().test(SPCFLAG_JIT_EXEC_RETURN)) {
						spcflags().clear(SPCFLAG_JIT_EXEC_RETURN);
						invalidated_cache = true;
						break;
					}
				}

				if (bi->pc != pc()) {
#ifdef MACEMU_ARM64_LEAF
					bi = my_block_cache.find_for_dispatch(pc());
#else
					bi = my_block_cache.find(pc());
#endif
					if (!bi) break;
				}
			}
		}
#else
		goto do_interpret;
#endif
	}
#endif
  do_interpret:
	for (;;) {
		uint32 opcode = vm_read_memory_4(pc());
		const instr_info_t *ii = decode(opcode);
#if PPC_EXECUTE_DUMP_STATE
		if (dump_state)
			dump_instruction(opcode);
#endif
#if PPC_FLIGHT_RECORDER
		if (is_logging())
			record_step(opcode);
#endif
#ifdef __MINGW32__
		assert(ii->execute.default_call_conv_ptr() != 0);
#else
		assert(ii->execute.ptr() != 0);
#endif
		ii->execute(this, opcode);
#if PPC_EXECUTE_DUMP_STATE
		if (dump_state)
			dump_registers();
#endif
		if (!spcflags().empty() && !check_spcflags())
			goto return_site;
	}
  return_site:
	// Tell upper level we invalidated cache?
	if (invalidated_cache)
		spcflags().set(SPCFLAG_JIT_EXEC_RETURN);
	--execute_depth;
}

void powerpc_cpu::execute()
{
	execute(pc());
}

void powerpc_cpu::init_decode_cache()
{
#if PPC_DECODE_CACHE
	decode_cache = (block_info::decode_info *)vm_acquire(DECODE_CACHE_SIZE);
	if (decode_cache == VM_MAP_FAILED) {
		fprintf(stderr, "powerpc_cpu: Could not allocate decode cache\n");
		abort();
	}

	D(bug("powerpc_cpu: Allocated decode cache: %d KB at %p\n", DECODE_CACHE_SIZE / 1024, decode_cache));
	decode_cache_p = decode_cache;
	decode_cache_end_p = decode_cache + DECODE_CACHE_MAX_ENTRIES;
#if defined(MACEMU_ARM64_LEAF) && !PPC_ENABLE_JIT
	max_decoded_words = 1;
#endif
#if FLIGHT_RECORDER
	// Leave enough room to last call to record_step()
	decode_cache_end_p -= 2;
#endif
#if PPC_EXECUTE_DUMP_STATE
	// Leave enough room to last calls to dump state functions
	decode_cache_end_p -= 2;
#endif
#endif
}

void powerpc_cpu::kill_decode_cache()
{
#if PPC_DECODE_CACHE
	vm_release(decode_cache, DECODE_CACHE_SIZE);
#endif
}

void powerpc_cpu::invalidate_cache()
{
	D(bug("Invalidate all cache blocks\n"));
#if PPC_DECODE_CACHE || PPC_ENABLE_JIT
	my_block_cache.clear();
	my_block_cache.initialize();
	spcflags().set(SPCFLAG_JIT_EXEC_RETURN);
#endif
#if PPC_ENABLE_JIT
	codegen.invalidate_cache();
#endif
#if PPC_DECODE_CACHE
	decode_cache_p = decode_cache;
#if defined(MACEMU_ARM64_LEAF) && !PPC_ENABLE_JIT
	max_decoded_words = 1;
#endif
#endif
}

void powerpc_block_info::invalidate()
{
#if PPC_DECODE_CACHE
	// Don't do anything if this is a predecoded block
	if (di)
		return;
#endif
#if DYNGEN_DIRECT_BLOCK_CHAINING
	for (int i = 0; i < MAX_TARGETS; i++) {
		link_info * const tli = &li[i];
		uint32 tpc = tli->jmp_pc;
		// For any jump within page boundaries, reset the jump address
		// to the target block resolver (trampoline)
		if (tpc != INVALID_PC && ((tpc ^ pc) >> 12) == 0)
			dg_set_jmp_target(tli->jmp_addr, tli->jmp_resolve_addr);
	}
#endif
}

void powerpc_cpu::invalidate_cache_range(uintptr start, uintptr end)
{
	D(bug("Invalidate cache block [%08x - %08x]\n", start, end));
#if PPC_DECODE_CACHE || PPC_ENABLE_JIT
#if DYNGEN_DIRECT_BLOCK_CHAINING
	if (use_jit) {
		// Invalidate on page boundaries
		start &= -4096;
		end = (end + 4095) & -4096;
		D(bug("    at page boundaries [%08x - %08x]\n", start, end));
	}
#endif
	spcflags().set(SPCFLAG_JIT_EXEC_RETURN);
#if defined(MACEMU_ARM64_LEAF) && PPC_DECODE_CACHE && !PPC_ENABLE_JIT
	++range_requests;
	range_indexed += my_block_cache.clear_decoded_range(start, end, max_decoded_words);
#else
	my_block_cache.clear_range(start, end);
#endif
#endif
}
