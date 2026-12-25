/*
 * newcpu.cpp - CPU emulation
 *
 * Copyright (c) 2010 ARAnyM dev team (see AUTHORS)
 * 
 *
 * Inspired by Christian Bauer's Basilisk II
 *
 * This file is part of the ARAnyM project which builds a new and powerful
 * TOS/FreeMiNT compatible virtual machine running on almost any hardware.
 *
 * ARAnyM is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * ARAnyM is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with ARAnyM; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */
 /*
  * UAE - The Un*x Amiga Emulator
  *
  * MC68000 emulation
  *
  * (c) 1995 Bernd Schmidt
  */

#include "sysdeps.h"
#include <cassert>

#include "cpu_emulation.h"
#include "tick_wait.h"
#include "arm64_leaf.h"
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
#include "video.h"
unsigned long span_repeats, span_loops, more_loops, pixel_candidates, pixel_loops, trace_extensions, branch_fast, forwarded, fast_hits;
unsigned long texture_laps, texture_checks;
unsigned long block_ops, block_errors, block_loads, linked_blocks;
unsigned long adaptive_trials, adaptive_pauses, chained_ops, dbra_ops, byte_reads, post_reads;
unsigned long leaf_ops, leaf_errors, leaf_extended;
#endif
#include "main.h"
#include "emul_op.h"
#include "m68k.h"
#include "memory.h"
#include "readcpu.h"
#include "newcpu.h"
#ifdef USE_JIT
# include "compiler/compemu.h"
#endif
#include "fpu/fpu.h"
#include "cpummu.h"
#if 0
#include "natfeats.h"
#include "disasm-glue.h"
#endif
#if USE_JIT
extern bool UseJIT;
#endif

#include <cstdlib>

#define DEBUG 0
#include "debug.h"

#define SANITY_CHECK_ATC 1

struct fixup fixup = {0, 0, 0};

int quit_program = 0;
int exit_val = 0;

// For instruction $7139
bool cpu_debugging = false;

struct flag_struct regflags;

/* LongJump buffers */
#ifdef EXCEPTIONS_VIA_LONGJMP
JMP_BUF excep_env;
#endif
/* Opcode of faulting instruction */
uae_u16 last_op_for_exception_3;
/* PC at fault time */
uaecptr last_addr_for_exception_3;
/* Address that generated the exception */
uaecptr last_fault_for_exception_3;

int areg_byteinc[] = { 1,1,1,1,1,1,1,2 };
int imm8_table[] = { 8,1,2,3,4,5,6,7 };

int movem_index1[256];
int movem_index2[256];
int movem_next[256];

#ifdef FLIGHT_RECORDER

// feel free to edit the following defines to customize the dump
#define FRLOG_HOTKEY	1	/* 1 = dump only when hotkey is held down */
#define FRLOG_ALL	1	/* 1 = dump continuously to ever growing log */
#define FRLOG_IRQ	0	/* 1 = dump also CPU in interrupts */
#define FRLOG_REGS	0	/* 1 = dump also all data/address registers */
#define FRLOG_SIZE	8192	/* this many instructions in single dump */

struct rec_step {
	uae_u32 d[8];
	uae_u32 a[8];
	uae_u32 pc;
	uae_u16 sr;
	uae_u32 usp;
	uae_u32 msp;
	uae_u32 isp;
	uae_u16 instr;
};

bool cpu_flight_recorder_active = false;

#if FRLOG_ALL
const int LOG_SIZE = 10;
#else
const int LOG_SIZE = FRLOG_SIZE;
#endif
static rec_step frlog[LOG_SIZE];
static int log_ptr = -1; // First time initialization

static const char *log_filename(void)
{
	const char *name = getenv("M68K_LOG_FILE");
	return name ? name : "log.68k";
}

void dump_flight_recorder(void)
{
#if FRLOG_ALL
	FILE *f = fopen(log_filename(), "a");
#else
	FILE *f = fopen(log_filename(), "w");
#endif
	if (f == NULL)
		return;
	for (int i = 0; i < LOG_SIZE; i++) {
		int j = (i + log_ptr) % LOG_SIZE;
		fprintf(f, "pc %08x  instr %04x  sr %04x  usp %08x  msp %08x  isp %08x\n", frlog[j].pc, frlog[j].instr, frlog[j].sr, frlog[j].usp, frlog[j].msp, frlog[j].isp);
	// adding a simple opcode -> assembler conversion table would help
#if FRLOG_REGS
		fprintf(f, "d0 %08x d1 %08x d2 %08x d3 %08x\n", frlog[j].d[0], frlog[j].d[1], frlog[j].d[2], frlog[j].d[3]);
		fprintf(f, "d4 %08x d5 %08x d6 %08x d7 %08x\n", frlog[j].d[4], frlog[j].d[5], frlog[j].d[6], frlog[j].d[7]);
		fprintf(f, "a0 %08x a1 %08x a2 %08x a3 %08x\n", frlog[j].a[0], frlog[j].a[1], frlog[j].a[2], frlog[j].a[3]);
		fprintf(f, "a4 %08x a5 %08x a6 %08x a7 %08x\n", frlog[j].a[4], frlog[j].a[5], frlog[j].a[6], frlog[j].a[7]);
#endif
		m68k_disasm(f, frlog[j].pc, NULL, 1);
	}
	fclose(f);
}

void m68k_record_step(uaecptr pc, int opcode)
{
	static bool last_state = false;

#if FRLOG_HOTKEY
	if (! cpu_flight_recorder_active) {
		if (last_state) {
			// dump log out
		    	dump_flight_recorder();

			// remember last state
			last_state = false;
		}
		return;
	}
#endif

	if (! last_state) {
		// reset old log
		log_ptr = 0;
		memset(frlog, 0, sizeof(frlog));
		// remember last state
		last_state = true;
	}

#if FRLOG_REGS
	for (int i = 0; i < 8; i++) {
		frlog[log_ptr].d[i] = m68k_dreg(regs, i);
		frlog[log_ptr].a[i] = m68k_areg(regs, i);
	}
#endif
	frlog[log_ptr].pc = pc;

	MakeSR();
#if ! FRLOG_IRQ
	// is CPU in interrupt handler? Quit if should not be logged.
	if (regs.s && !regs.m) return;
#endif
	frlog[log_ptr].sr = regs.sr;
	frlog[log_ptr].usp = regs.usp;
	frlog[log_ptr].msp = regs.msp;
	frlog[log_ptr].isp = regs.isp;
	frlog[log_ptr].instr = opcode;

	log_ptr = (log_ptr + 1) % LOG_SIZE;
#if FRLOG_ALL
	if (log_ptr == 0) dump_flight_recorder();
#endif
}
#endif /* FLIGHT_RECORDER */

int broken_in;

static inline unsigned int cft_map (unsigned int f)
{
#if !defined(HAVE_GET_WORD_UNSWAPPED) || defined(FULLMMU)
    return f;
#else
    return do_byteswap_16(f);
#endif
}

void REGPARAM2 op_illg_1 (uae_u32 opcode)
{
    op_illg (cft_map (opcode));
}

#if defined(MACEMU_ARM64_LEAF) && DIRECT_ADDRESSING && !defined(FULLMMU) && !defined(DEBUGGER) && !defined(FLIGHT_RECORDER)
#define ARM64_UAE_DISPATCH 1
unsigned long register_moves, register_words, register_checks;
static cpuop_func *movem_saved[2];
static a64leaf::Mode movem_mode;

#ifdef MACEMU_HAVE_TICK_WAIT
static cpuop_func *absolute_saved;
static void REGPARAM2 observe_counter_read(uae_u32 opcode)
{
	const uint32 pc=m68k_getpc();
	absolute_saved(opcode);
	// LINK A6,#0 / MOVE.L (abs).L,D0 / UNLK A6 / RTS.
	// Inspect the actual result only after the normal handler succeeds.
	if (RAMSize<14 || pc-4-RAMBaseMac>RAMSize-14 || pc+6!=m68k_getpc() ||
		regs.spcflags || regs.t0 || regs.t1 || regs.intmask ||
		ReadMacInt32(pc-4)!=0x4e560000 || ReadMacInt32(pc+6)!=0x4e5e4e75)
		return;
	uint32 addr=ReadMacInt32(pc+2);
	if (!(addr&1) && addr-RAMBaseMac>=4096 && addr-RAMBaseMac<=RAMSize-4)
		pace_counter(pc,addr,regs.regs[0]);
}
#endif

template<bool Load>
static void REGPARAM2 movem_stack(uae_u32 opcode)
{
	using Moves=a64leaf::RegisterMoves;
	auto original=movem_saved[Load];
	uint32 pc=m68k_getpc();
	if (movem_mode==a64leaf::Off || !RAMBaseHost || RAMSize<4 || (pc&1) ||
		pc-RAMBaseMac>RAMSize-4 || regs.spcflags || regs.t0 || regs.t1)
		return original(opcode);
	uint32 mask=ReadMacInt16(pc+2);
	if (!Load) mask=Moves::reverse16(mask);
	// Keep A7-in-list semantics and odd or exceptional accesses in UAE.
	const unsigned count=__builtin_popcount(mask), bytes=4*count;
	const uint32 sp=regs.regs[15], addr=Load ? sp : sp-bytes;
	if ((mask&0x8000) || !Moves::valid(RAMBaseMac,RAMSize,addr,bytes) ||
		sp<RAMBaseMac || sp-RAMBaseMac>RAMSize || addr>~uint32(0)-bytes ||
		(!Load && addr<pc+4 && pc<addr+bytes))
		return original(opcode);
	static thread_local Moves moves;
	auto fn=moves.get(mask,Load);
	if (!fn) return original(opcode);
	uint8 *mem=RAMBaseHost+(addr-RAMBaseMac);
	uint32 next=Load ? sp+bytes : addr;
	if (movem_mode==a64leaf::Verify) {
		uint32 shadow[16]; uint8 copy[64];
		memcpy(shadow,regs.regs,sizeof shadow);
		fn(shadow,Load?mem:copy);
		shadow[15]=next;
		original(opcode);
		++register_checks;
		if (m68k_getpc()!=pc+4 || memcmp(shadow,regs.regs,sizeof shadow) ||
			(!Load && memcmp(copy,mem,bytes))) {
			++block_errors;
			movem_mode=a64leaf::Off;
		}
	} else {
		fn(regs.regs,mem);
		regs.regs[15]=next;
		m68k_incpc(4);
	}
	++register_moves;
	register_words+=count;
}
#endif

void init_m68k (void)
{
    int i;
#ifdef ARM64_UAE_DISPATCH
#ifdef MACEMU_HAVE_TICK_WAIT
    if (adaptive_pacing_enabled() && !absolute_saved) {
        absolute_saved=cpufunctbl[cft_map(0x2039)];
        cpufunctbl[cft_map(0x2039)]=observe_counter_read;
    }
#endif
    movem_mode=a64leaf::RegisterMoves::select();
    if (movem_mode!=a64leaf::Off && !movem_saved[0]) {
        movem_saved[0]=cpufunctbl[cft_map(0x48e7)];
        movem_saved[1]=cpufunctbl[cft_map(0x4cdf)];
        cpufunctbl[cft_map(0x48e7)]=movem_stack<false>;
        cpufunctbl[cft_map(0x4cdf)]=movem_stack<true>;
    }
#endif

    for (i = 0 ; i < 256 ; i++) {
	int j;
	for (j = 0 ; j < 8 ; j++) {
		if (i & (1 << j)) break;
	}
	movem_index1[i] = j;
	movem_index2[i] = 7-j;
	movem_next[i] = i & (~(1 << j));
    }
    fpu_init (CPUType == 4);
}

void exit_m68k (void)
{
#ifdef ARM64_UAE_DISPATCH
#ifdef MACEMU_HAVE_TICK_WAIT
    if (absolute_saved) {
        cpufunctbl[cft_map(0x2039)]=absolute_saved;
        absolute_saved=nullptr;
    }
#endif
    if (movem_saved[0]) {
        cpufunctbl[cft_map(0x48e7)]=movem_saved[0];
        cpufunctbl[cft_map(0x4cdf)]=movem_saved[1];
        movem_saved[0]=movem_saved[1]=nullptr;
    }
#endif
	fpu_exit ();
}

struct regstruct regs;
// MJ static struct regstruct regs_backup[16];
// MJ static int backup_pointer = 0;


#ifdef FULLMMU
static inline uae_u8 get_ibyte_1(uae_u32 o)
{
    return get_ibyte(o);
}
static inline uae_u16 get_iword_1(uae_u32 o)
{
    return get_iword(o);
}
static inline uae_u32 get_ilong_1(uae_u32 o)
{
    return get_ilong(o);
}
#else
# define get_ibyte_1(o) get_byte(m68k_getpc() + (o) + 1)
# define get_iword_1(o) get_word(m68k_getpc() + (o))
# define get_ilong_1(o) get_long(m68k_getpc() + (o))
#endif

/*
 * extract bitfield data from memory and return it in the MSBs
 * bdata caches the unmodified data for put_bitfield()
 */
uae_u32 get_bitfield(uae_u32 src, uae_u32 bdata[2], uae_s32 offset, int width)
{
	uae_u32 tmp, res, mask;

	offset &= 7;
	mask = 0xffffffffu << (32 - width);
	switch ((offset + width + 7) >> 3) {
	case 1:
		tmp = get_byte(src);
		res = tmp << (24 + offset);
		bdata[0] = tmp & ~(mask >> (24 + offset));
		break;
	case 2:
		tmp = get_word(src);
		res = tmp << (16 + offset);
		bdata[0] = tmp & ~(mask >> (16 + offset));
		break;
	case 3:
		tmp = get_word(src);
		res = tmp << (16 + offset);
		bdata[0] = tmp & ~(mask >> (16 + offset));
		tmp = get_byte(src + 2);
		res |= tmp << (8 + offset);
		bdata[1] = tmp & ~(mask >> (8 + offset));
		break;
	case 4:
		tmp = get_long(src);
		res = tmp << offset;
		bdata[0] = tmp & ~(mask >> offset);
		break;
	case 5:
		tmp = get_long(src);
		res = tmp << offset;
		bdata[0] = tmp & ~(mask >> offset);
		tmp = get_byte(src + 4);
		res |= tmp >> (8 - offset);
		bdata[1] = tmp & ~(mask << (8 - offset));
		break;
	default:
		/* Panic? */
		res = 0;
		break;
	}
	return res;
}

/*
 * write bitfield data (in the LSBs) back to memory, upper bits
 * must be cleared already.
 */
void put_bitfield(uae_u32 dst, uae_u32 bdata[2], uae_u32 val, uae_s32 offset, int width)
{
	offset = (offset & 7) + width;
	switch ((offset + 7) >> 3) {
	case 1:
		put_byte(dst, bdata[0] | (val << (8 - offset)));
		break;
	case 2:
		put_word(dst, bdata[0] | (val << (16 - offset)));
		break;
	case 3:
		put_word(dst, bdata[0] | (val >> (offset - 16)));
		put_byte(dst + 2, bdata[1] | (val << (24 - offset)));
		break;
	case 4:
		put_long(dst, bdata[0] | (val << (32 - offset)));
		break;
	case 5:
		put_long(dst, bdata[0] | (val >> (offset - 32)));
		put_byte(dst + 4, bdata[1] | (val << (40 - offset)));
		break;
	}
}

uae_u32 get_disp_ea_020 (uae_u32 base, uae_u32 dp)
{
    int reg = (dp >> 12) & 15;
    uae_s32 regd = regs.regs[reg];
    if ((dp & 0x800) == 0)
	regd = (uae_s32)(uae_s16)regd;
    regd <<= (dp >> 9) & 3;
    if (dp & 0x100) {
	uae_s32 outer = 0;
	if (dp & 0x80) base = 0;
	if (dp & 0x40) regd = 0;

	if ((dp & 0x30) == 0x20) base += (uae_s32)(uae_s16)next_iword();
	if ((dp & 0x30) == 0x30) base += next_ilong();

	if ((dp & 0x3) == 0x2) outer = (uae_s32)(uae_s16)next_iword();
	if ((dp & 0x3) == 0x3) outer = next_ilong();

	if ((dp & 0x4) == 0) base += regd;
	if (dp & 0x3) base = get_long (base);
	if (dp & 0x4) base += regd;

	return base + outer;
    } else {
	return base + (uae_s32)((uae_s8)dp) + regd;
    }
}

uae_u32 get_disp_ea_000 (uae_u32 base, uae_u32 dp)
{
    int reg = (dp >> 12) & 15;
    uae_s32 regd = regs.regs[reg];
#if 1
    if ((dp & 0x800) == 0)
	regd = (uae_s32)(uae_s16)regd;
    return base + (uae_s8)dp + regd;
#else
    /* Branch-free code... benchmark this again now that
     * things are no longer inline.  */
    uae_s32 regd16;
    uae_u32 mask;
    mask = ((dp & 0x800) >> 11) - 1;
    regd16 = (uae_s32)(uae_s16)regd;
    regd16 &= mask;
    mask = ~mask;
    base += (uae_s8)dp;
    regd &= mask;
    regd |= regd16;
    return base + regd;
#endif
}

void MakeSR (void)
{
#if 0
    assert((regs.t1 & 1) == regs.t1);
    assert((regs.t0 & 1) == regs.t0);
    assert((regs.s & 1) == regs.s);
    assert((regs.m & 1) == regs.m);
    assert((XFLG & 1) == XFLG);
    assert((NFLG & 1) == NFLG);
    assert((ZFLG & 1) == ZFLG);
    assert((VFLG & 1) == VFLG);
    assert((CFLG & 1) == CFLG);
#endif
    regs.sr = ((regs.t1 << 15) | (regs.t0 << 14)
	       | (regs.s << 13) | (regs.m << 12) | (regs.intmask << 8)
	       | (GET_XFLG() << 4) | (GET_NFLG() << 3) | (GET_ZFLG() << 2) | (GET_VFLG() << 1)
	       | GET_CFLG());
}

void MakeFromSR (void)
{
    int oldm = regs.m;
    int olds = regs.s;

    regs.t1 = (regs.sr >> 15) & 1;
    regs.t0 = (regs.sr >> 14) & 1;
    regs.s = (regs.sr >> 13) & 1;
    mmu_set_super(regs.s);
    regs.m = (regs.sr >> 12) & 1;
    regs.intmask = (regs.sr >> 8) & 7;
    SET_XFLG ((regs.sr >> 4) & 1);
    SET_NFLG ((regs.sr >> 3) & 1);
    SET_ZFLG ((regs.sr >> 2) & 1);
    SET_VFLG ((regs.sr >> 1) & 1);
    SET_CFLG (regs.sr & 1);
	if (olds != regs.s) {
	    if (olds) {
		if (oldm)
		    regs.msp = m68k_areg(regs, 7);
		else
		    regs.isp = m68k_areg(regs, 7);
		m68k_areg(regs, 7) = regs.usp;
	    } else {
		regs.usp = m68k_areg(regs, 7);
		m68k_areg(regs, 7) = regs.m ? regs.msp : regs.isp;
	    }
	} else if (olds && oldm != regs.m) {
	    if (oldm) {
		regs.msp = m68k_areg(regs, 7);
		m68k_areg(regs, 7) = regs.isp;
	    } else {
		regs.isp = m68k_areg(regs, 7);
		m68k_areg(regs, 7) = regs.msp;
	    }
	}

    // SPCFLAGS_SET( SPCFLAG_INT );
    SPCFLAGS_SET( SPCFLAG_INT );
    if (regs.t1 || regs.t0)
	SPCFLAGS_SET( SPCFLAG_TRACE );
    else
	SPCFLAGS_CLEAR( SPCFLAG_TRACE );
}

/* for building exception frames */
static inline void exc_push_word(uae_u16 w)
{
    m68k_areg(regs, 7) -= 2;
    put_word(m68k_areg(regs, 7), w);
}
static inline void exc_push_long(uae_u32 l)
{
    m68k_areg(regs, 7) -= 4;
    put_long (m68k_areg(regs, 7), l);
}

static inline void exc_make_frame(
		int format,
		uae_u16	sr,
		uae_u32 currpc,
		int nr,
		uae_u32 x0,
		uae_u32 x1
)
{
    switch(format) {
     case 4:
	exc_push_long(x1);
	exc_push_long(x0);
	break;
     case 3:
     case 2:
	exc_push_long(x0);
	break;
    }

    exc_push_word((format << 12) + (nr * 4));	/* format | vector */
    exc_push_long(currpc);
    exc_push_word(sr);
#if 0 /* debugging helpers; activate as needed */
	if (/* nr != 0x45  && */ /* Timer-C */
		nr != 0x1c && /* VBL */
		nr != 0x46)   /* ACIA */
	{
		memptr sp = m68k_areg(regs, 7);
		uae_u16 sr = get_word(sp);
		fprintf(stderr, "Exc:%02x  SP: %08x  USP: %08x  SR: %04x  PC: %08x  Format: %04x", nr, sp, regs.usp, sr, get_long(sp + 2), get_word(sp + 6));
		if (nr >= 32 && nr < 48)
		{
			fprintf(stderr, "  Opcode: $%04x", sr & 0x2000 ? get_word(sp + 8) : get_word(regs.usp));
		}
		fprintf(stderr, "\n");
	}
#endif
}


void ex_rte(void)
{
	uae_u16 newsr;
	uae_u32 newpc;
	uae_s16 format;

	for (;;)
	{
		newsr = get_word(m68k_areg(regs, 7));
		m68k_areg(regs, 7) += 2;
		newpc = get_long(m68k_areg(regs, 7));
		m68k_areg(regs, 7) += 4;
		format = get_word(m68k_areg(regs, 7));
		m68k_areg(regs, 7) += 2;
		if ((format & 0xF000) == 0x0000) break;
		else if ((format & 0xF000) == 0x1000) { ; }
		else if ((format & 0xF000) == 0x2000) { m68k_areg(regs, 7) += 4; break; }
//		else if ((format & 0xF000) == 0x3000) { m68k_areg(regs, 7) += 4; break; }
		else if ((format & 0xF000) == 0x7000) { m68k_areg(regs, 7) += 52; break; }
		else if ((format & 0xF000) == 0x8000) { m68k_areg(regs, 7) += 50; break; }
		else if ((format & 0xF000) == 0x9000) { m68k_areg(regs, 7) += 12; break; }
		else if ((format & 0xF000) == 0xa000) { m68k_areg(regs, 7) += 24; break; }
		else if ((format & 0xF000) == 0xb000) { m68k_areg(regs, 7) += 84; break; }
		else { Exception(14,0); return; }
		regs.sr = newsr;
		MakeFromSR();
	}
#if 0 /* debugging helpers; activate as needed */
	{
		memptr sp = m68k_areg(regs, 7) - 8;
		int nr = (format & 0xfff) >> 2;
		if (/* nr != 0x45 && */ /* Timer-C */
			nr != 0x1c && /* VBL */
			nr != 0x46)   /* ACIA */
			fprintf(stderr, "RTE     SP: %08x  USP: %08x  SR: %04x  PC: %08x  Format: %04x olds=%d nr=%02x -> %08x\n", sp, regs.usp, newsr, m68k_getpc(), format, regs.s, nr, newpc);
	}
#endif
	regs.sr = newsr;
	MakeFromSR();
	m68k_setpc_rte(newpc);
	fill_prefetch_0();
}

#ifdef EXCEPTIONS_VIA_LONGJMP
static int building_bus_fault_stack_frame=0;
#endif

void Exception(int nr, uaecptr oldpc)
{
    uae_u32 currpc = m68k_getpc ();
    MakeSR();

    if (fixup.flag)
    {
        m68k_areg(regs, fixup.reg) = fixup.value;
        fixup.flag = 0;
    }

    if (!regs.s) {
	regs.usp = m68k_areg(regs, 7);
	m68k_areg(regs, 7) = regs.m ? regs.msp : regs.isp;
	regs.s = 1;
	mmu_set_super(1);
    }

    if (nr == 2) {
    	/* BUS ERROR handler begins */
#ifdef ENABLE_EPSLIMITER
        check_eps_limit(currpc);
#endif
        // panicbug("Exception Nr. %d CPC: %08x NPC: %08x SP=%08x Addr: %08x", nr, currpc, get_long (regs.vbr + 4*nr), m68k_areg(regs, 7), regs.mmu_fault_addr);
#ifdef EXCEPTIONS_VIA_LONGJMP
	if (!building_bus_fault_stack_frame)
#else
	try
#endif
	{
#ifdef EXCEPTIONS_VIA_LONGJMP
            building_bus_fault_stack_frame= 1;
#endif
	    /* 68040 */
	    exc_push_long(0);	/* PD3 */
	    exc_push_long(0);	/* PD2 */
	    exc_push_long(0);	/* PD1 */
	    exc_push_long(0);	/* PD0/WB1D */
	    exc_push_long(0);	/* WB1A */
	    exc_push_long(0);	/* WB2D */
	    exc_push_long(0);	/* WB2A */
	    exc_push_long(regs.wb3_data);	/* WB3D */
	    exc_push_long(regs.mmu_fault_addr);	/* WB3A */
	    exc_push_long(regs.mmu_fault_addr);
	    exc_push_word(0);	/* WB1S */
	    exc_push_word(0);	/* WB2S */
	    exc_push_word(regs.wb3_status);	/* WB3S */
	    regs.wb3_status = 0;
	    exc_push_word(regs.mmu_ssw);
	    exc_push_long(regs.mmu_fault_addr); /* EA */
	    exc_make_frame(7, regs.sr, regs.fault_pc, 2, 0, 0);

	}
#ifdef EXCEPTIONS_VIA_LONGJMP
	else
#else
	catch (m68k_exception)
#endif
	{
            report_double_bus_error();
#ifdef EXCEPTIONS_VIA_LONGJMP
            building_bus_fault_stack_frame= 0;
#endif
	    return;
        }

#ifdef EXCEPTIONS_VIA_LONGJMP
	building_bus_fault_stack_frame= 0;
#endif
        /* end of BUS ERROR handler */
    } else if (nr == 3) {
	exc_make_frame(2, regs.sr, last_addr_for_exception_3, nr,
			last_fault_for_exception_3 & 0xfffffffe, 0);
    } else if (nr == 5 || nr == 6 || nr == 7 || nr == 9) {
	/* div by zero, CHK, TRAP or TRACE */
	exc_make_frame(2, regs.sr, currpc, nr, oldpc, 0);
    } else if (regs.m && nr >= 24 && nr < 32) {
	/* interrupts! */
	exc_make_frame(0, regs.sr, currpc, nr, 0, 0);
	regs.sr |= (1 << 13);
	regs.msp = m68k_areg(regs, 7);
	m68k_areg(regs, 7) = regs.isp;

	exc_make_frame(1,	/* throwaway */
			regs.sr, currpc, nr, 0, 0);
    } else {
	exc_make_frame(0, regs.sr, currpc, nr, 0, 0);
    }
    m68k_setpc (get_long (regs.vbr + 4*nr));
    SPCFLAGS_SET( SPCFLAG_JIT_END_COMPILE );
    fill_prefetch_0 ();
    regs.t1 = regs.t0 = regs.m = 0;
    SPCFLAGS_CLEAR(SPCFLAG_TRACE | SPCFLAG_DOTRACE);
}

static void Interrupt(int nr)
{
    assert(nr < 8 && nr >= 0);
    Exception(nr+24, 0);

    regs.intmask = nr;
    // why the hell the SPCFLAG_INT is to be set??? (joy)
    // regs.spcflags |= SPCFLAG_INT; (disabled by joy)
    SPCFLAGS_SET( SPCFLAG_INT );
}

#if 0
static void SCCInterrupt(int nr)
{
    // fprintf(stderr, "CPU: in SCCInterrupt\n");
    Exception(nr, 0);

    regs.intmask = 5;// ex 5
}

static void MFPInterrupt(int nr)
{
    // fprintf(stderr, "CPU: in MFPInterrupt\n");
    Exception(nr, 0);

    regs.intmask = 6;
}
#endif

int m68k_move2c (int regno, uae_u32 *regp)
{
	switch (regno) {
	 case 0: regs.sfc = *regp & 7; break;
	 case 1: regs.dfc = *regp & 7; break;
	 case 2: regs.cacr = *regp & 0x80008000;
#ifdef USE_JIT
		 set_cache_state(regs.cacr & 0x8000);
		 if (*regp & 0x08) {	/* Just to be on the safe side */
			flush_icache();
		 }
#endif
		 break;
	 case 3: mmu_set_tc(*regp & 0xc000); break;
	 case 4:
	 case 5:
	 case 6:
	 case 7: mmu_set_ttr(regno, *regp & 0xffffe364); break;
	 case 0x800: regs.usp = *regp; break;
	 case 0x801: regs.vbr = *regp; break;
	 case 0x802: regs.caar = *regp & 0xfc; break;
	 case 0x803: regs.msp = *regp; if (regs.m == 1) m68k_areg(regs, 7) = regs.msp; break;
	 case 0x804: regs.isp = *regp; if (regs.m == 0) m68k_areg(regs, 7) = regs.isp; break;
	 case 0x805: mmu_set_mmusr(*regp); break;
	 case 0x806: regs.urp = *regp & MMU_ROOT_PTR_ADDR_MASK; break;
	 case 0x807: regs.srp = *regp & MMU_ROOT_PTR_ADDR_MASK; break;
	 default:
	    op_illg (0x4E7B);
	    return 0;
	}
    return 1;
}

int m68k_movec2 (int regno, uae_u32 *regp)
{
	switch (regno) {
	 case 0: *regp = regs.sfc; break;
	 case 1: *regp = regs.dfc; break;
	 case 2: *regp = regs.cacr; break;
	 case 3: *regp = regs.tc; break;
	 case 4: *regp = regs.itt0; break;
	 case 5: *regp = regs.itt1; break;
	 case 6: *regp = regs.dtt0; break;
	 case 7: *regp = regs.dtt1; break;
	 case 0x800: *regp = regs.usp; break;
	 case 0x801: *regp = regs.vbr; break;
	 case 0x802: *regp = regs.caar; break;
	 case 0x803: *regp = regs.m == 1 ? m68k_areg(regs, 7) : regs.msp; break;
	 case 0x804: *regp = regs.m == 0 ? m68k_areg(regs, 7) : regs.isp; break;
	 case 0x805: *regp = regs.mmusr; break;
	 case 0x806: *regp = regs.urp; break;
	 case 0x807: *regp = regs.srp; break;
	 default:
	    op_illg (0x4E7A);
	    return 0;
	}
    return 1;
}

#if !defined(uae_s64)
static inline int
div_unsigned(uae_u32 src_hi, uae_u32 src_lo, uae_u32 div, uae_u32 *quot, uae_u32 *rem)
{
	uae_u32 q = 0, cbit = 0;
	int i;

	if (div <= src_hi) {
	    return 1;
	}
	for (i = 0 ; i < 32 ; i++) {
		cbit = src_hi & 0x80000000ul;
		src_hi <<= 1;
		if (src_lo & 0x80000000ul) src_hi++;
		src_lo <<= 1;
		q = q << 1;
		if (cbit || div <= src_hi) {
			q |= 1;
			src_hi -= div;
		}
	}
	*quot = q;
	*rem = src_hi;
	return 0;
}
#endif

void m68k_divl (uae_u32 /*opcode*/, uae_u32 src, uae_u16 extra, uaecptr oldpc)
{
#if defined(uae_s64)
    if (src == 0) {
	Exception (5, oldpc);
	return;
    }
    if (extra & 0x800) {
	/* signed variant */
	uae_s64 a = (uae_s64)(uae_s32)m68k_dreg(regs, (extra >> 12) & 7);
	uae_s64 quot, rem;

	if (extra & 0x400) {
	    a &= 0xffffffffu;
	    a |= (uae_s64)m68k_dreg(regs, extra & 7) << 32;
	}
	rem = a % (uae_s64)(uae_s32)src;
	quot = a / (uae_s64)(uae_s32)src;
	if ((quot & UVAL64(0xffffffff80000000)) != 0
	    && (quot & UVAL64(0xffffffff80000000)) != UVAL64(0xffffffff80000000))
	{
	    SET_VFLG (1);
	    SET_NFLG (1);
	    SET_CFLG (0);
	} else {
	    if (((uae_s32)rem < 0) != ((uae_s64)a < 0)) rem = -rem;
	    SET_VFLG (0);
	    SET_CFLG (0);
	    SET_ZFLG (((uae_s32)quot) == 0);
	    SET_NFLG (((uae_s32)quot) < 0);
	    m68k_dreg(regs, extra & 7) = rem;
	    m68k_dreg(regs, (extra >> 12) & 7) = quot;
	}
    } else {
	/* unsigned */
	uae_u64 a = (uae_u64)(uae_u32)m68k_dreg(regs, (extra >> 12) & 7);
	uae_u64 quot, rem;

	if (extra & 0x400) {
	    a &= 0xffffffffu;
	    a |= (uae_u64)m68k_dreg(regs, extra & 7) << 32;
	}
	rem = a % (uae_u64)src;
	quot = a / (uae_u64)src;
	if (quot > 0xffffffffu) {
	    SET_VFLG (1);
	    SET_NFLG (1);
	    SET_CFLG (0);
	} else {
	    SET_VFLG (0);
	    SET_CFLG (0);
	    SET_ZFLG (((uae_s32)quot) == 0);
	    SET_NFLG (((uae_s32)quot) < 0);
	    m68k_dreg(regs, extra & 7) = rem;
	    m68k_dreg(regs, (extra >> 12) & 7) = quot;
	}
    }
#else
    if (src == 0) {
	Exception (5, oldpc);
	return;
    }
    if (extra & 0x800) {
	/* signed variant */
	uae_s32 lo = (uae_s32)m68k_dreg(regs, (extra >> 12) & 7);
	uae_s32 hi = lo < 0 ? -1 : 0;
	uae_s32 save_high;
	uae_u32 quot, rem;
	uae_u32 sign;

	if (extra & 0x400) {
	    hi = (uae_s32)m68k_dreg(regs, extra & 7);
	}
	save_high = hi;
	sign = (hi ^ src);
	if (hi < 0) {
	    hi = ~hi;
	    lo = -lo;
	    if (lo == 0) hi++;
	}
	if ((uae_s32)src < 0) src = -src;
	if (div_unsigned(hi, lo, src, &quot, &rem) ||
	    (sign & 0x80000000) ? quot > 0x80000000 : quot > 0x7fffffff) {
	    SET_VFLG (1);
	    SET_NFLG (1);
	    SET_CFLG (0);
	} else {
	    if (sign & 0x80000000) quot = -quot;
	    if (((uae_s32)rem < 0) != (save_high < 0)) rem = -rem;
	    SET_VFLG (0);
	    SET_CFLG (0);
	    SET_ZFLG (((uae_s32)quot) == 0);
	    SET_NFLG (((uae_s32)quot) < 0);
	    m68k_dreg(regs, extra & 7) = rem;
	    m68k_dreg(regs, (extra >> 12) & 7) = quot;
	}
    } else {
	/* unsigned */
	uae_u32 lo = (uae_u32)m68k_dreg(regs, (extra >> 12) & 7);
	uae_u32 hi = 0;
	uae_u32 quot, rem;

	if (extra & 0x400) {
	    hi = (uae_u32)m68k_dreg(regs, extra & 7);
	}
	if (div_unsigned(hi, lo, src, &quot, &rem)) {
	    SET_VFLG (1);
	    SET_NFLG (1);
	    SET_CFLG (0);
	} else {
	    SET_VFLG (0);
	    SET_CFLG (0);
	    SET_ZFLG (((uae_s32)quot) == 0);
	    SET_NFLG (((uae_s32)quot) < 0);
	    m68k_dreg(regs, extra & 7) = rem;
	    m68k_dreg(regs, (extra >> 12) & 7) = quot;
	}
    }
#endif
}

#if !defined(uae_s64)
static inline void
mul_unsigned(uae_u32 src1, uae_u32 src2, uae_u32 *dst_hi, uae_u32 *dst_lo)
{
	uae_u32 r0 = (src1 & 0xffff) * (src2 & 0xffff);
	uae_u32 r1 = ((src1 >> 16) & 0xffff) * (src2 & 0xffff);
	uae_u32 r2 = (src1 & 0xffff) * ((src2 >> 16) & 0xffff);
	uae_u32 r3 = ((src1 >> 16) & 0xffff) * ((src2 >> 16) & 0xffff);
	uae_u32 lo;

	lo = r0 + ((r1 << 16) & 0xffff0000ul);
	if (lo < r0) r3++;
	r0 = lo;
	lo = r0 + ((r2 << 16) & 0xffff0000ul);
	if (lo < r0) r3++;
	r3 += ((r1 >> 16) & 0xffff) + ((r2 >> 16) & 0xffff);
	*dst_lo = lo;
	*dst_hi = r3;
}
#endif

void m68k_mull (uae_u32 /*opcode*/, uae_u32 src, uae_u16 extra)
{
#if defined(uae_s64)
    if (extra & 0x800) {
	/* signed variant */
	uae_s64 a = (uae_s64)(uae_s32)m68k_dreg(regs, (extra >> 12) & 7);

	a *= (uae_s64)(uae_s32)src;
	SET_VFLG (0);
	SET_CFLG (0);
	SET_ZFLG (a == 0);
	SET_NFLG (a < 0);
	if (extra & 0x400)
	    m68k_dreg(regs, extra & 7) = a >> 32;
	else if ((a & UVAL64(0xffffffff80000000)) != 0
		 && (a & UVAL64(0xffffffff80000000)) != UVAL64(0xffffffff80000000))
	{
	    SET_VFLG (1);
	}
	m68k_dreg(regs, (extra >> 12) & 7) = (uae_u32)a;
    } else {
	/* unsigned */
	uae_u64 a = (uae_u64)(uae_u32)m68k_dreg(regs, (extra >> 12) & 7);

	a *= (uae_u64)src;
	SET_VFLG (0);
	SET_CFLG (0);
	SET_ZFLG (a == 0);
	SET_NFLG (((uae_s64)a) < 0);
	if (extra & 0x400)
	    m68k_dreg(regs, extra & 7) = a >> 32;
	else if ((a & UVAL64(0xffffffff00000000)) != 0) {
	    SET_VFLG (1);
	}
	m68k_dreg(regs, (extra >> 12) & 7) = (uae_u32)a;
    }
#else
    if (extra & 0x800) {
	/* signed variant */
	uae_s32 src1,src2;
	uae_u32 dst_lo,dst_hi;
	uae_u32 sign;

	src1 = (uae_s32)src;
	src2 = (uae_s32)m68k_dreg(regs, (extra >> 12) & 7);
	sign = (src1 ^ src2);
	if (src1 < 0) src1 = -src1;
	if (src2 < 0) src2 = -src2;
	mul_unsigned((uae_u32)src1,(uae_u32)src2,&dst_hi,&dst_lo);
	if (sign & 0x80000000) {
		dst_hi = ~dst_hi;
		dst_lo = -dst_lo;
		if (dst_lo == 0) dst_hi++;
	}
	SET_VFLG (0);
	SET_CFLG (0);
	SET_ZFLG (dst_hi == 0 && dst_lo == 0);
	SET_NFLG (((uae_s32)dst_hi) < 0);
	if (extra & 0x400)
	    m68k_dreg(regs, extra & 7) = dst_hi;
	else if ((dst_hi != 0 || (dst_lo & 0x80000000) != 0)
		 && ((dst_hi & 0xffffffff) != 0xffffffff
		     || (dst_lo & 0x80000000) != 0x80000000))
	{
	    SET_VFLG (1);
	}
	m68k_dreg(regs, (extra >> 12) & 7) = dst_lo;
    } else {
	/* unsigned */
	uae_u32 dst_lo,dst_hi;

	mul_unsigned(src,(uae_u32)m68k_dreg(regs, (extra >> 12) & 7),&dst_hi,&dst_lo);

	SET_VFLG (0);
	SET_CFLG (0);
	SET_ZFLG (dst_hi == 0 && dst_lo == 0);
	SET_NFLG (((uae_s32)dst_hi) < 0);
	if (extra & 0x400)
	    m68k_dreg(regs, extra & 7) = dst_hi;
	else if (dst_hi != 0) {
	    SET_VFLG (1);
	}
	m68k_dreg(regs, (extra >> 12) & 7) = dst_lo;
    }
#endif
}

// If value is greater than zero, this means we are still processing an EmulOp
// because the counter is incremented only in m68k_execute(), i.e. interpretive
// execution only
#ifdef USE_JIT
static int m68k_execute_depth = 0;
#endif

void m68k_reset (void)
{
    regs.s = 1;
    regs.m = 0;
    regs.stopped = 0;
    regs.t1 = 0;
    regs.t0 = 0;
    SET_ZFLG (0);
    SET_XFLG (0);
    SET_CFLG (0);
    SET_VFLG (0);
    SET_NFLG (0);
    SPCFLAGS_INIT( 0 );
    regs.intmask = 7;
    regs.vbr = regs.sfc = regs.dfc = 0;

    // need to ensure the following order of initialization is correct
    // (it is definitely better than what it was before this commit
    //  since it was reading from 0x00000000 in User mode and with active MMU)
    mmu_set_tc(regs.tc & ~0x8000); /* disable mmu */
#if 0
    m68k_areg (regs, 7) = phys_get_long(0x00000000);
#else
    m68k_areg (regs, 7) = 0x2000;
#endif
#if 0
    m68k_setpc (phys_get_long(0x00000004));
#else
    m68k_setpc (ROMBaseMac + 0x2a);
#endif
    fill_prefetch_0 ();

    /* gb-- moved into {fpp,fpu_x86}.cpp::fpu_init()
    regs.fpcr = regs.fpsr = regs.fpiar = 0; */
    fpu_reset();
#if 0
    // MMU
    mmu_reset();
    mmu_set_super(1);
    // Cache
    regs.cacr = 0;
    regs.caar = 0;
#endif
#ifdef FLIGHT_RECORDER
	log_ptr = 0;
	memset(frlog, 0, sizeof(frlog));
#endif
}

void m68k_emulop_return(void)
{
	SPCFLAGS_SET( SPCFLAG_BRK );
	quit_program = 1;
}

#if 0
static void save_regs(struct M68kRegisters &r)
{
	int i;
	
	for (i=0; i<8; i++) {
		r.d[i] = m68k_dreg(regs, i);
		r.a[i] = m68k_areg(regs, i);
	}
	r.pc = m68k_getpc();
	MakeSR();
	r.sr = regs.sr;
	r.isp = regs.isp;
	r.usp = regs.usp;
	r.msp = regs.msp;
	if ((r.sr & 0x2000) == 0)
		r.usp = r.a[7];
	else if ((r.sr & 0x1000) != 0)
		r.msp = r.a[7];
	else
		r.isp = r.a[7];
}
#endif

#if 0
static void restore_regs(struct M68kRegisters &r)
{
	int i;
	
	for (i=0; i<8; i++) {
		m68k_dreg(regs, i) = r.d[i];
		m68k_areg(regs, i) = r.a[i];
	}
	regs.isp = r.isp;
	regs.usp = r.usp;
	regs.msp = r.msp;
	regs.sr = r.sr;
	MakeFromSR();
}
#endif

void m68k_emulop(uae_u32 opcode)
{
#if 0
	struct M68kRegisters r;
	save_regs(r);
	if (EmulOp(opcode, &r))
		restore_regs(r);
#else
	struct M68kRegisters r;
	int i;

	for (i=0; i<8; i++) {
		r.d[i] = m68k_dreg(regs, i);
		r.a[i] = m68k_areg(regs, i);
	}
	MakeSR();
	r.sr = regs.sr;
	EmulOp(opcode, &r);
	for (i=0; i<8; i++) {
		m68k_dreg(regs, i) = r.d[i];
		m68k_areg(regs, i) = r.a[i];
	}
	regs.sr = r.sr;
	MakeFromSR();
#endif
}

#if 0
void m68k_natfeat_id(void)
{
	struct M68kRegisters r;

	/* is it really necessary to save all registers? */
	save_regs(r);

	memptr stack = r.a[7] + 4;	/* skip return address */
	r.d[0] = nf_get_id(stack);

	restore_regs(r);
}

void m68k_natfeat_call(void)
{
	struct M68kRegisters r;

	/* is it really necessary to save all registers? */
	save_regs(r);

	memptr stack = r.a[7] + 4;	/* skip return address */
	bool isSupervisorMode = ((r.sr & 0x2000) == 0x2000);
	r.d[0] = nf_call(stack, isSupervisorMode);

	restore_regs(r);
}
#endif

#if 0
static int m68k_call(uae_u32 pc)
{
	VOLATILE int exc = 0;
	m68k_setpc(pc);
    TRY(prb) {
#ifdef USE_JIT
		if (UseJIT) {
			exec_nostats();
			//			m68k_do_compile_execute();
			// The above call to m68k_do_compile_execute fails with BadAccess in sigsegv_handler (MAC, if it is executed after the first compile_block)
			// (NULL pointer to addr_instr).
			// Call exec_nostats avoids calling compile_block, because stack modification is only temporary
			// which will fill up compile cache with BOGUS data.
			// we can call exec_nostats directly, do our code, and return back here.
		}
		else
#endif
			m68k_do_execute();
    }
    CATCH(prb) {
    	exc = int(prb);
    }
    return exc;
}

static uae_u32 m68k_alloca(int size)
{
	uae_u32 sp = (m68k_areg(regs, 7) - size) & ~1;
	m68k_areg(regs, 7) = sp;
	if ((regs.sr & 0x2000) == 0)
		regs.usp = sp;
	else if ((regs.sr & 0x1000) != 0)
		regs.msp = sp;
	else
		regs.isp = sp;
	return sp;
}
#endif

#if 0
uae_u32 linea68000(volatile uae_u16 opcode)
{
	sigjmp_buf jmp;
	struct M68kRegisters r;
	volatile uae_u32 abase = 0;
	
	SAVE_EXCEPTION;
	save_regs(r);

	const int sz = 8 + sizeof(void *);
	volatile uae_u32 sp = 0;
	uae_u32 backup[(sz + 3) / 4];

	if (sigsetjmp(jmp, 1) == 0)
	{
		void *p = jmp;
		uae_u8 *sp_p;
		int exc;
		
		sp = m68k_alloca(sz);
		memcpy(backup, phys_get_real_address(sp), sz);

		WriteHWMemInt16(sp, opcode);
		WriteHWMemInt16(sp + 2, 0xa0ff);
		WriteHWMemInt32(sp + 4, 13);
		sp_p = phys_get_real_address(sp + 8);
		*((void **)sp_p) = p;
		if ((exc = m68k_call(sp)) != 0)
		{
			panicbug("exception %d in LINEA", exc);
			m68k_dreg(regs, 0) = 0;
		}
	} else
	{
		abase = m68k_dreg(regs, 0);
	}

	if (sp)	{
		memcpy(phys_get_real_address(sp), backup, sz);
	}
	restore_regs(r);
	m68k_setpc(r.pc);
    RESTORE_EXCEPTION;
	return abase;
}
#endif

#if 0
static void rts68000()
{
	uae_u32 SP = m68k_getpc() + 6;
	sigjmp_buf *p;
	uae_u8 *sp_p = phys_get_real_address(SP);
	
	p = (sigjmp_buf *)(*((void **)sp_p));
	SP += sizeof(void *);
	m68k_areg(regs, 7) = SP;
	siglongjmp(*p, 1);
}
#endif

#if defined(MACEMU_HAVE_TICK_WAIT) && defined(DIRECT_ADDRESSING)
static void check_tick_poll()
{
	static const bool enabled = tick_wait_enabled();
	if (!enabled) return;
	static thread_local TickPoll poll;
	const uint32 pc = m68k_getpc();
	// SUBQ #4,SP / _TickCount / MOVE.L (SP)+,D0 / CMP.L d(A5),D0 /
	// BCS to SUBQ. The fall-through samples TickCount again and adds 2.
	const uint32 start = pc - 2;
	if (RAMSize < 20 || start - RAMBaseMac > RAMSize - 20 ||
		ReadMacInt16(start) != 0x594f || ReadMacInt16(pc+2) != 0x201f ||
		ReadMacInt16(pc+4) != 0xb0ad || ReadMacInt16(pc+8) != 0x65f4 ||
		ReadMacInt16(pc+10) != 0x594f || ReadMacInt16(pc+12) != 0xa975 ||
		ReadMacInt16(pc+14) != 0x201f || ReadMacInt16(pc+16) != 0x5480) {
		poll.repeats = 0;
		return;
	}
	const uint32 addr = m68k_areg(regs,5) + (int16)ReadMacInt16(pc+6);
	if (addr - RAMBaseMac > RAMSize - 4 || (addr & 1)) {
		poll.repeats = 0;
		return;
	}
	const uint32 now = ReadMacInt32(0x16a);
	if (poll.observe(pc, now, ReadMacInt32(addr),
		m68k_dreg(regs,0) == now && !regs.spcflags && !regs.intmask))
		tick_wait_once();
}
#endif

void REGPARAM2 op_illg (uae_u32 opcode)
{
	if ((opcode & 0xF000) == 0xA000) {
#if 0
		if (opcode == 0xa0ff)
		{
			uaecptr pc = m68k_getpc();
			uae_u32 call = ReadHWMemInt32(pc + 2);
			switch (call)
			{
			case 13:
				rts68000();
				return;
			}
			m68k_setpc(pc + 6);
		}
#endif
#if defined(MACEMU_HAVE_TICK_WAIT) && defined(DIRECT_ADDRESSING)
		if (opcode == 0xa975) check_tick_poll();
#endif
		Exception(0xA,0);
		return;
	}

	if ((opcode & 0xF000) == 0xF000) {
		Exception(0xB,0);
		return;
	}

	D(bug("Illegal instruction: %04x at %08x", opcode, m68k_getpc()));
#if defined(USE_JIT) && defined(JIT_DEBUG)
	compiler_dumpstate();
#endif

	Exception (4,0);
	return;
}

static uaecptr last_trace_ad = 0;

static void do_trace (void)
{
    if (regs.t0) {
       uae_u16 opcode;
       /* should also include TRAP, CHK, SR modification FPcc */
       /* probably never used so why bother */
       /* We can afford this to be inefficient... */
       m68k_setpc (m68k_getpc ());
       fill_prefetch_0 ();
       opcode = get_word(m68k_getpc());
       if (opcode == 0x4e72            /* RTE */
           || opcode == 0x4e74                 /* RTD */
           || opcode == 0x4e75                 /* RTS */
           || opcode == 0x4e77                 /* RTR */
           || opcode == 0x4e76                 /* TRAPV */
           || (opcode & 0xffc0) == 0x4e80      /* JSR */
           || (opcode & 0xffc0) == 0x4ec0      /* JMP */
           || (opcode & 0xff00) == 0x6100  /* BSR */
           || ((opcode & 0xf000) == 0x6000     /* Bcc */
               && cctrue((opcode >> 8) & 0xf))
           || ((opcode & 0xf0f0) == 0x5050 /* DBcc */
               && !cctrue((opcode >> 8) & 0xf)
               && (uae_s16)m68k_dreg(regs, opcode & 7) != 0))
      {
 	    last_trace_ad = m68k_getpc ();
	    SPCFLAGS_CLEAR( SPCFLAG_TRACE );
	    SPCFLAGS_SET( SPCFLAG_DOTRACE );
	}
    } else if (regs.t1) {
       last_trace_ad = m68k_getpc ();
       SPCFLAGS_CLEAR( SPCFLAG_TRACE );
       SPCFLAGS_SET( SPCFLAG_DOTRACE );
    }
}

#if 0
#define SERVE_VBL_MFP(resetStop)							\
{															\
	if (SPCFLAGS_TEST( SPCFLAG_INT3|SPCFLAG_VBL|SPCFLAG_INT5|SPCFLAG_SCC|SPCFLAG_MFP )) {		\
		if (SPCFLAGS_TEST( SPCFLAG_INT3 )) {					\
			if (3 > regs.intmask) {							\
				Interrupt(3);								\
				regs.stopped = 0;							\
				SPCFLAGS_CLEAR( SPCFLAG_INT3 );				\
				if (resetStop)								\
					SPCFLAGS_CLEAR( SPCFLAG_STOP );			\
			}												\
		}													\
		if (SPCFLAGS_TEST( SPCFLAG_VBL )) {					\
			if (4 > regs.intmask) {							\
				Interrupt(4);								\
				regs.stopped = 0;							\
				SPCFLAGS_CLEAR( SPCFLAG_VBL );				\
				if (resetStop)								\
					SPCFLAGS_CLEAR( SPCFLAG_STOP );			\
			}												\
		}													\
		if (SPCFLAGS_TEST( SPCFLAG_INT5 )) {					\
			if (5 > regs.intmask) {							\
				Interrupt(5);								\
				regs.stopped = 0;							\
				SPCFLAGS_CLEAR( SPCFLAG_INT5 );				\
				if (resetStop)								\
					SPCFLAGS_CLEAR( SPCFLAG_STOP );			\
			}												\
		}													\
		if (SPCFLAGS_TEST( SPCFLAG_SCC )) {					\
			if (5 > regs.intmask) {						\
				int vector_number=SCCdoInterrupt();			\
				if(vector_number){					\
					 SCCInterrupt(vector_number);	        	\
					regs.stopped = 0;				\
					SPCFLAGS_CLEAR( SPCFLAG_SCC);		\
					if (resetStop)					\
						SPCFLAGS_CLEAR( SPCFLAG_STOP );		\
				}							\
				else							\
					SPCFLAGS_CLEAR( SPCFLAG_SCC );		\
			}								\
		}									\
		if (SPCFLAGS_TEST( SPCFLAG_MFP )) {					\
			if (6 > regs.intmask) {							\
				int vector_number = MFPdoInterrupt();		\
				if (vector_number) {						\
					MFPInterrupt(vector_number);			\
					regs.stopped = 0;						\
					if (resetStop)							\
						SPCFLAGS_CLEAR( SPCFLAG_STOP );		\
				}											\
				else										\
					SPCFLAGS_CLEAR( SPCFLAG_MFP );			\
			}												\
		}													\
	}														\
}

#define SERVE_INTERNAL_IRQ()								\
{															\
	if (SPCFLAGS_TEST( SPCFLAG_INTERNAL_IRQ )) {			\
		SPCFLAGS_CLEAR( SPCFLAG_INTERNAL_IRQ );				\
		invoke200HzInterrupt();								\
	}														\
}
#endif

int m68k_do_specialties(void)
{
#if 0
	SERVE_INTERNAL_IRQ();
#endif
#ifdef USE_JIT
	// Block was compiled
	SPCFLAGS_CLEAR( SPCFLAG_JIT_END_COMPILE );

	// Retain the request to get out of compiled code until
	// we reached the toplevel execution, i.e. the one that
	// can compile then run compiled code. This also means
	// we processed all (nested) EmulOps
	if ((m68k_execute_depth == 0) && SPCFLAGS_TEST( SPCFLAG_JIT_EXEC_RETURN ))
		SPCFLAGS_CLEAR( SPCFLAG_JIT_EXEC_RETURN );
#endif
	/*n_spcinsns++;*/
	if (SPCFLAGS_TEST( SPCFLAG_DOTRACE )) {
		Exception (9,last_trace_ad);
	}
#if 0 /* not for ARAnyM; emulating 040 only */
	if ((regs.spcflags & SPCFLAG_STOP) && regs.s == 0 && currprefs.cpu_model <= 68010) {
		// 68000/68010 undocumented special case:
		// if STOP clears S-bit and T was not set:
		// cause privilege violation exception, PC pointing to following instruction.
		// If T was set before STOP: STOP works as documented.
		m68k_unset_stop();
		Exception(8, 0);
	}
#endif
	while (SPCFLAGS_TEST( SPCFLAG_STOP )) {
		//TODO: Check
#if 0
		if ((regs.sr & 0x700) == 0x700)
		{
			panicbug("STOPed with interrupts disabled, exiting; pc=$%08x", m68k_getpc());
			m68k_dumpstate (stderr, NULL);
			quit_program = 1;
#ifdef FULL_HISTORY
			ndebug::showHistory(20, false);
			m68k_dumpstate (stderr, NULL);
#endif
			return 1;
		}
#endif
#if 0
		// give unused time slices back to OS
		SleepAndWait();
#endif
		if (SPCFLAGS_TEST( SPCFLAG_INT | SPCFLAG_DOINT )){
			SPCFLAGS_CLEAR( SPCFLAG_INT | SPCFLAG_DOINT );
			int intr = intlev ();
			if (intr != -1 && intr > regs.intmask) {
				Interrupt (intr);
				regs.stopped = 0;
				SPCFLAGS_CLEAR( SPCFLAG_STOP );
			}
		}

#if 0
		SERVE_INTERNAL_IRQ();
		SERVE_VBL_MFP(true);
#endif
#if 0
		if (SPCFLAGS_TEST( SPCFLAG_BRK ))
			break;
#endif
	}
	if (SPCFLAGS_TEST( SPCFLAG_TRACE ))
		do_trace ();

#if 0
	SERVE_VBL_MFP(false);
#endif

/*
// do not understand the INT vs DOINT stuff so I disabled it (joy)
	if (regs.spcflags & SPCFLAG_INT) {
		regs.spcflags &= ~SPCFLAG_INT;
		regs.spcflags |= SPCFLAG_DOINT;
	}
*/
	if (SPCFLAGS_TEST( SPCFLAG_DOINT )) {
		SPCFLAGS_CLEAR( SPCFLAG_DOINT );
		int intr = intlev ();
		if (intr != -1 && intr > regs.intmask) {
			Interrupt (intr);
			regs.stopped = 0;
		}
	}

	if (SPCFLAGS_TEST( SPCFLAG_INT )) {
		SPCFLAGS_CLEAR( SPCFLAG_INT );
		SPCFLAGS_SET( SPCFLAG_DOINT );
	}

	if (SPCFLAGS_TEST( SPCFLAG_BRK /*| SPCFLAG_MODE_CHANGE*/ )) {
		SPCFLAGS_CLEAR( SPCFLAG_BRK /*| SPCFLAG_MODE_CHANGE*/ );
		return 1;
	}

	return 0;
}

#if defined(ARM64_UAE_DISPATCH) && !defined(USE_CPU_EMUL_SERVICES)
#define ARM64_SELECTIVE_DISPATCH 1
// Keep native code generation and the large verification frame out of
// the ordinary opcode loop. Only possible entry words call this helper.
static __attribute__((noinline)) bool try_arm64_block(uae_u32 pc, uae_u32 opcode
#ifdef MACEMU_FIXED_WORK
    , FixedWork &bench
#endif
)
{
    using Pixel = a64leaf::MPixelEntry;
    // Selective rendering has its own dispatch above the general block
    // cache. Avoid classifying every interpreted opcode in that mode.
    static thread_local auto mode = a64leaf::mode();
    const bool general_blocks = mode != a64leaf::Off && mode != a64leaf::Transfers;
	if (cft_map(opcode)==Pixel::Quad && a64leaf::texture_dispatch() && CPUType>=2) {
		using Quad=a64leaf::MQuad;
		static thread_local Quad kernel;
		static thread_local bool enabled=true;
		const bool verify=mode==a64leaf::Verify;
		if (enabled && (verify || a64leaf::pixels_only())) {
			uint32 shadow[16], *file=regs.regs;
			if (verify) { memcpy(shadow,file,sizeof shadow); file=shadow; }
			Quad::Result r;
			unsigned laps=0;
			while (!regs.spcflags && !regs.t0 && !regs.t1 &&
			       emulated_ticks<65536-Quad::Instructions &&
			       kernel.run(file,RAMBaseHost,RAMBaseMac,RAMSize,pc,r,laps!=0)) {
				if (verify) {
					for (unsigned i=0;i<Quad::Instructions;i++) {
						unsigned raw=cft_map(ReadMacInt16(m68k_getpc()));
						(*cpufunctbl[raw])(raw);
					}
					++texture_checks;
					if (memcmp(file,regs.regs,sizeof shadow) || m68k_getpc()!=pc+r.delta ||
						ReadMacInt32(r.addr)!=r.bits || GET_XFLG()!=r.x ||
						GET_NFLG()!=r.n || GET_ZFLG()!=r.z || GET_CFLG()!=r.c || GET_VFLG()!=r.v) {
						++block_errors;
						enabled=false;
					}
				} else {
					WriteMacInt32(r.addr,r.bits);
					SET_XFLG(r.x); SET_NFLG(r.n); SET_ZFLG(r.z);
					SET_CFLG(r.c); SET_VFLG(r.v);
					m68k_setpc(pc+r.delta);
				}
				++texture_laps; ++pixel_loops;
				block_ops+=Quad::Instructions;
				emulated_ticks+=Quad::Instructions-(laps==0);
#ifdef MACEMU_COUNT_GUEST
				guest_executed+=Quad::Instructions-(laps==0);
#endif
				if (++laps==8 || r.delta || !enabled) break;
			}
			if (laps) return true;
		}
	}
	if (cft_map(opcode)==Pixel::Span && a64leaf::indexed_spans()!=a64leaf::SpanMode::Off &&
		a64leaf::multi_enabled() &&
		a64leaf::pixel_mode()==a64leaf::PixelMode::All &&
		CPUType>=2 && !regs.spcflags && !regs.t0 && !regs.t1 && emulated_ticks<65512) {
		static thread_local auto spans=a64leaf::pixels_only()?a64leaf::Native:a64leaf::mode();
		static thread_local a64leaf::MSpan kernel;
		if (spans==a64leaf::Native || spans==a64leaf::Verify) {
			bool verify=spans==a64leaf::Verify;
			uint32 shadow[16], *file=regs.regs, x=GET_XFLG();
			if (verify) { memcpy(shadow,file,sizeof shadow); file=shadow; }
			uint32 frame=0, length=0;
			if (!VideoMonitors.empty()) {
				auto *display=VideoMonitors.front();
				const auto &v=display->get_current_mode();
				frame=display->get_mac_frame_base();
				if (v.y && v.bytes_per_row<=0xffffffffu/v.y) length=v.y*v.bytes_per_row;
			}
			a64leaf::MSpan::Result r;
			static const unsigned limit=[] {
				const char *s=getenv("MACEMU_SPAN_BATCH");
				return s && !strcmp(s,"1") ? 8u : 1u;
			}();
			unsigned laps=0;
			while (kernel.run(file,RAMBaseHost,RAMBaseMac,RAMSize,pc,frame,length,r,laps!=0)) {
				uint32 out=pc+(uint16_t(file[1])==0xffff?52:0);
				if (verify) {
					for (unsigned i=0;i<17;i++) {
						unsigned raw=cft_map(ReadMacInt16(m68k_getpc()));
						(*cpufunctbl[raw])(raw);
					}
					if (memcmp(file,regs.regs,sizeof shadow) || out!=m68k_getpc() ||
						GET_XFLG()!=x || GET_NFLG()!=(file[6]>>31) || GET_ZFLG()!=(!file[6]) ||
						GET_VFLG() || GET_CFLG() || memcmp(Mac2HostAddr(r.row),r.pixels,16) ||
						memcmp(Mac2HostAddr(r.other),r.pixels,16)) {
						++block_errors; spans=a64leaf::Off;
					}
				} else {
					memcpy(Mac2HostAddr(r.other),r.pixels,16);
					memcpy(Mac2HostAddr(r.row),r.pixels,16);
					SET_NFLG(file[6]>>31); SET_ZFLG(!file[6]); SET_VFLG(0); SET_CFLG(0);
					m68k_setpc(out);
				}
				++span_loops; ++pixel_loops;
				block_ops+=17;
				span_repeats+=laps!=0;
				emulated_ticks+=17-(laps==0);
#ifdef MACEMU_COUNT_GUEST
				guest_executed+=17-(laps==0);
#endif
				// Complete each row before checking for trace, interrupt or
				// tick delivery. A rejected later row resumes at this DBRA target.
#ifdef MACEMU_HAVE_TICK_WAIT
				if (out!=pc && frame && length>=32 && r.other-frame==length-16 &&
					!verify && !regs.spcflags && !regs.intmask && blit_pacing_enabled()) {
					const auto &v=VideoMonitors.front()->get_current_mode();
					if (v.y>=2 && v.bytes_per_row>=16 && r.other-r.row==v.bytes_per_row)
						pace_blit();
				}
#endif
				if (++laps==limit || out!=pc || regs.spcflags || regs.t0 || regs.t1 ||
					emulated_ticks>=65512 || spans==a64leaf::Off) break;
			}
			if (laps) return true;
		}
	}
	if ((cft_map(opcode)==Pixel::Rows || cft_map(opcode)==Pixel::Column || cft_map(opcode)==Pixel::Masked) &&
		a64leaf::multi_enabled() && a64leaf::indexed_spans()!=a64leaf::SpanMode::Only &&
		!regs.spcflags && !regs.t0 && !regs.t1 &&
		emulated_ticks<65512 && CPUType>=2 && a64leaf::pixel_mode()!=a64leaf::PixelMode::Off &&
		(cft_map(opcode)!=Pixel::Masked || a64leaf::pixel_mode()!=a64leaf::PixelMode::Standard)) {
		static thread_local auto pixels=a64leaf::pixels_only()?a64leaf::Native:a64leaf::mode();
		static thread_local a64leaf::MPixel kernels[3];
		bool masked=cft_map(opcode)==Pixel::Masked;
		bool texture=masked || cft_map(opcode)==Pixel::Column;
		if (pixels==a64leaf::Native || pixels==a64leaf::Verify) {
			bool verify=pixels==a64leaf::Verify;
			uint32 shadow[16], *file=regs.regs;
			if (verify) { memcpy(shadow,file,sizeof shadow); file=shadow; }
			uint32 row=regs.regs[9], dst=regs.regs[10];
			a64leaf::MPixel::Result r{};
			r.x=GET_XFLG();
			// Display modes may change between iterations. Never retain a
			// framebuffer pointer. Only permit writes to the live scanout.
			uint32 frame=0, length=0;
			if (!texture && !VideoMonitors.empty()) {
				auto *display=VideoMonitors.front();
				const auto &v=display->get_current_mode();
				frame=display->get_mac_frame_base();
				if (v.y && v.bytes_per_row<=0xffffffffu/v.y) length=v.y*v.bytes_per_row;
			}
			unsigned laps=0;
			while (kernels[masked?2:texture].run(texture,file,RAMBaseHost,RAMBaseMac,RAMSize,
					pc,r,frame,length,pixel_candidates,masked,laps!=0)) {
				unsigned count=masked?(r.skip?8:9):texture?7:24;
				more_loops+=masked;
				if (verify) {
					for (unsigned i=0;i<count;i++) {
						unsigned raw=cft_map(ReadMacInt16(m68k_getpc()));
						(*cpufunctbl[raw])(raw);
					}
					bool ok=true;
					if (texture) ok=r.skip || ReadMacInt8(dst)==r.data[0];
					else for (unsigned i=0;i<2;i++)
						ok &= ReadMacInt32(row+4*i)==r.data[i] && ReadMacInt32(dst+4*i)==r.data[i];
					if (!ok || memcmp(file,regs.regs,sizeof shadow) || pc+r.delta!=m68k_getpc() ||
						GET_XFLG()!=r.x || GET_NFLG()!=(r.nz>>31) || GET_ZFLG()!=(!r.nz) ||
						GET_CFLG()!=r.carry || GET_VFLG()!=r.overflow) { ++block_errors; pixels=a64leaf::Off; }
				} else {
					if (texture) { if (!r.skip) WriteMacInt8(dst,r.data[0]); }
					else r.store_rows(Mac2HostAddr(row),Mac2HostAddr(dst));
					SET_XFLG(r.x); SET_NFLG(r.nz>>31); SET_ZFLG(!r.nz);
					SET_VFLG(r.overflow); SET_CFLG(r.carry);
					m68k_setpc(pc+r.delta);
				}
				++pixel_loops;
				block_ops+=count;
				emulated_ticks+=count-(laps==0);
#ifdef MACEMU_COUNT_GUEST
				guest_executed+=count-(laps==0);
#endif
				// Retire each DBRA before polling again. Each iteration
				// checks its new operands. Earlier stores cannot alias the
				// matched instructions, and no callbacks run within a batch.
				if (++laps==8 || r.delta || regs.spcflags || regs.t0 || regs.t1 ||
					emulated_ticks>=65512 || pixels==a64leaf::Off) break;
				row=file[9];
				dst=file[10];
			}
			if (laps) return true;
		}
	}
	// Check the opcode class once before touching the block cache.
	if (general_blocks && a64leaf::MBlock::entry(cft_map(opcode))) {
		static thread_local a64leaf::LoopFilter filter;
		const unsigned op = cft_map(opcode);
		if (mode==a64leaf::Adaptive) {
			// CMP and TST are normally loop tails. Packed rotations alternate PCs.
			if ((op>>8)==0x4a || a64leaf::MBlock::cmp(op) ||
				(!a64leaf::MBlock::rotate(op) && !filter.revisit(pc)))
				return false;
			if (a64leaf::MBlock::post(op) && filter.repeated(pc,regs.regs[8+(op&7)]))
				return false;
		}
		// Never cross a tick check, a trace boundary or the end of mapped RAM.
		if (mode != a64leaf::Off && mode != a64leaf::Transfers && !regs.spcflags && !regs.t1 && !regs.t0 &&
			emulated_ticks < 65526 && a64leaf::MBlock::accepts(cft_map(opcode)) &&
			RAMSize >= 20 && pc-RAMBaseMac <= RAMSize-20) {
			static thread_local a64leaf::MBlock blocks[256];
			auto &b = blocks[((pc>>1)^(pc>>10))&255];
			auto fetch = [&](unsigned i) { return ReadMacInt16(pc+2*i); };
			const uint8 *data=nullptr;
			if ((mode!=a64leaf::Adaptive || b.cost.allowed()) &&
				(b.n ? b.matches(RAMBaseHost+(pc-RAMBaseMac),CPUType>=2) : b.ready(fetch,CPUType>=2)) && (b.base<0 ||
				(data=b.operand(RAMBaseHost,RAMBaseMac,RAMSize,regs.regs)))) {
				if (data) ++block_loads;
				bool sample=mode==a64leaf::Adaptive && b.cost.trial();
				bool checking=sample || mode==a64leaf::Verify;
				uint32 shadow[16], nz;
				uint32 *file=regs.regs;
				if (checking) {
					memcpy(shadow,file,sizeof(shadow));
					file=shadow;
				}
				uint32 x=GET_XFLG(), vc;
				uint64_t t0=sample?a64leaf::Cost::now():0;
				// Retain the slower cross-call ABI only in experimental builds.
#ifdef MACEMU_68K_CARRY
				a64leaf::MBlock::Carry state, *carry=&state;
#else
				a64leaf::MBlock::Carry *const carry=nullptr;
#endif
				uint32 target=pc+b.run(file,data,nz,&x,&vc,carry);
				block_ops+=b.count();
				branch_fast+=b.n==2 && (b.words[0]&0xfff8)==0x4a80 && (b.words[1]&0xfe00)!=0x6600;
				dbra_ops+=b.dbra;
				byte_reads+=data && b.words[0]>>12==1;
				post_reads+=b.post(b.words[0]);
				if (checking) {
					uint64_t t1=sample?a64leaf::Cost::now():0;
					for (unsigned i=0;i<b.n;i++) {
						unsigned raw=cft_map(b.words[i]);
						(*cpufunctbl[raw])(raw);
						if ((!i && b.extended) || (b.dbra && i==b.n-2)) ++i;
					}
					if (sample) {
						++adaptive_trials;
						adaptive_pauses+=b.cost.record(t1-t0,a64leaf::Cost::now()-t1);
					}
					if (memcmp(shadow,regs.regs,sizeof(shadow)) || target!=m68k_getpc() ||
						GET_NFLG()!=(nz>>31) || GET_ZFLG()!=(!nz) ||
						GET_XFLG()!=x || GET_VFLG()!=(vc>>1) || GET_CFLG()!=(vc&1)) {
						++block_errors;
						mode=a64leaf::Off;
					}
				} else {
					// The initial address was checked before execution. Reuse
					// its mapping only on an exact effective-address match.
					// Read guest data and recheck guest code on every lap.
					for (unsigned lap=1;lap<8 && target==pc && !regs.spcflags &&
						 emulated_ticks+2*b.count()<65536; ++lap) {
#ifdef MACEMU_FIXED_WORK
						// The postincrement harness rewinds A0 on every lap.
						if ((bench.post && !bench.stream) || bench.completed+1==
							(bench.completed<bench.warm?bench.warm:bench.warm+bench.rounds)) break;
#endif
						if (!b.matches(RAMBaseHost+(pc-RAMBaseMac),CPUType>=2)) break;
						if (data && b.address(file)!=RAMBaseMac+uint32(data-RAMBaseHost)) {
							data=b.operand(RAMBaseHost,RAMBaseMac,RAMSize,file);
							if (!data) break;
						}
						target=pc+b.run(file,data,nz,&x,&vc,carry);
						emulated_ticks+=b.count();
						chained_ops+=b.count();
						block_ops+=b.count();
						if (data) ++block_loads;
                        dbra_ops+=b.dbra;
                        byte_reads+=data && b.words[0]>>12==1;
                        post_reads+=b.post(b.words[0]);
#ifdef MACEMU_FIXED_WORK
						++bench.completed;
#endif
#ifdef MACEMU_COUNT_GUEST
						guest_executed+=b.count();
#endif
					}
					SET_XFLG(x);
					SET_NFLG(nz>>31);
					SET_ZFLG(!nz);
					SET_VFLG(vc>>1);
					SET_CFLG(vc&1);
					m68k_setpc(target);
				}
				// Follow a bounded native trace at the actual exit. The first
				// block has committed. A failed guard resumes at its successor.
				uint32 previous=pc;
				for (unsigned depth=0;depth<7 && a64leaf::multi_enabled() && (mode==a64leaf::Native || mode==a64leaf::Verify)
					&& target!=previous && target!=pc && !(target&1) && !regs.spcflags && !regs.t0 && !regs.t1
					&& emulated_ticks+b.count()+10<65536 && target-RAMBaseMac<=RAMSize-20
#ifdef MACEMU_FIXED_WORK
					&& (!bench.multi || target!=bench.start_pc)
#endif
					;++depth) {
					auto &next=blocks[((target>>1)^(target>>10))&255];
					const uint8 *operand=nullptr;
					if (&next!=&b && next.matches(RAMBaseHost+(target-RAMBaseMac),CPUType>=2) &&
						(next.base<0 || (operand=next.operand(RAMBaseHost,RAMBaseMac,RAMSize,regs.regs)))) {
						++fast_hits;
						regs.fault_pc=target;
						if (checking) memcpy(shadow,regs.regs,sizeof(shadow));
						x=GET_XFLG();
						if (carry && next.alternate && carry->guest==next.owner) ++forwarded;
						uint32 exit_pc=target+next.run(file,operand,nz,&x,&vc,carry);
						if (checking) {
							for (unsigned i=0;i<next.n;i++) {
								unsigned raw=cft_map(next.words[i]);
								(*cpufunctbl[raw])(raw);
								if ((!i && next.extended) || (next.dbra && i==next.n-2)) ++i;
							}
							if (memcmp(shadow,regs.regs,sizeof(shadow)) || exit_pc!=m68k_getpc() ||
								GET_NFLG()!=(nz>>31) || GET_ZFLG()!=(!nz) || GET_XFLG()!=x ||
								GET_VFLG()!=(vc>>1) || GET_CFLG()!=(vc&1)) {
								++block_errors;
								mode=a64leaf::Off;
							}
						} else {
							SET_XFLG(x); SET_NFLG(nz>>31); SET_ZFLG(!nz);
							SET_VFLG(vc>>1); SET_CFLG(vc&1);
							m68k_setpc(exit_pc);
						}
						previous=target;
						target=exit_pc;
						if (depth) ++trace_extensions;
						++linked_blocks;
						block_ops+=next.count();
						block_loads+=operand!=nullptr;
						emulated_ticks+=next.count();
#ifdef MACEMU_COUNT_GUEST
						guest_executed+=next.count();
#endif
					} else break;
				}
				emulated_ticks+=b.count()-1;
#ifdef MACEMU_COUNT_GUEST
				guest_executed+=b.count()-1;
#endif
				return true;
			}
		}
	}
	return false;
}

static inline uaecptr dispatch_pc()
{
	// In direct addressing m68k_setpc anchors pc_oldp at MEMBaseDiff+pc.
	// pc_p tracks every increment. Subtract the mapping bias and truncate
	// to the guest address width, including across a 32-bit wrap.
	return get_virtual_address(regs.pc_p);
}
unsigned long dispatch_pc_checks;
#else
static inline uaecptr dispatch_pc() { return m68k_getpc(); }
#endif

void m68k_do_execute (void)
{
    uae_u32 pc;
    uae_u32 opcode;
#ifdef ARM64_SELECTIVE_DISPATCH
    // Map the filter once to GET_OPCODE's byte order. A zero mask
    // leaves the general, adaptive and verification paths unchanged.
    using Pixel = a64leaf::MPixelEntry;
    const unsigned reject_mask = a64leaf::pixels_only() ? cft_map(Pixel::Reject) : 0;
    const bool verify_pc = a64leaf::mode()==a64leaf::Verify;
#endif
#ifdef MACEMU_FIXED_WORK
    FixedWork bench(RAMBaseHost,RAMBaseMac,RAMSize);
    // move.l -4(a0,d2.l),d0 / add.l d0,d1 / eor.l d2,d1 /
    // swap d1 twice / tst.l d0 / bne.s start
    const uint16 loop[]={0x2030,0x28fc,0xd280,0xb581,0x4841,0x4841,0x4a80,0x66f0};
    // Two ROL.L / MOVE.B pairs, TST.L D4, BNE.S
    const uint16 pack[]={0xe199,0x1204,0xe199,0x1204,0x4a84,0x66f4};
    regs.regs[4]=bench.input;
    // Move one byte, add to D1, test, DBRA D3. Reset D3 on fallthrough.
    const uint16 indexed[]={0x1030,0x28fc,0xd280,0x4a81,0x51cb,0xfff6,0x76ff,0x60f0};
    const uint16 post[]={0x1018,0xd280,0x4a81,0x51cb,0xfff8,0x76ff,0x60f2};
    // MOVE.W -16(A0,D2.L*4),D0 or -4(A0),D0 with identical work.
    const uint16 scaled[]={0x3030,0x2cf0,0xd280,0x4a81,0x51cb,0xfff6,0x76ff,0x60f0};
    const uint16 displaced[]={0x3028,0xfffc,0xd280,0x4a81,0x51cb,0xfff6,0x76ff,0x60f0};
    // Two taken branches. The skipped word is illegal if the link is wrong.
    const uint16 multi[]={0x2030,0x28fc,0xd280,0x4a80,0x6602,0x4afc,
                          0x4a80,0xb581,0x4841,0x4841,0x4a80,0x66e8};
    const uint16 trace[]={0x2030,0x28fc,0xd280,0x4a80,0x6602,0x4afc,
                          0x4a80,0xb581,0x4841,0x4841,0x4a80,0x6602,0x4afc,
                          0x4a80,0x4841,0x4841,0x4a80,0x66dc};
    const uint16 *program=bench.trace?trace:bench.multi?multi:bench.scaled?scaled:bench.displaced?displaced:
        (bench.indexed || bench.word)?indexed:bench.post?post:bench.rotate?pack:loop;
    for (unsigned i=0;i<(bench.trace?18u:bench.multi?12u:bench.post?7u:bench.rotate?6u:8u);i++)
        WriteMacInt16(bench.start_pc+2*i,bench.word && program==indexed && !i?0x3030:program[i]);
    regs.regs[0]=0;
    regs.regs[3]=0xffff;
    regs.regs[8]=RAMBaseMac+8192+(bench.displaced?4:0);
    if (bench.stream) {
        if (RAMSize<131072+bench.warm+bench.rounds) _Exit(2);
        regs.regs[8]=RAMBaseMac+131072;
        for (unsigned i=0;i<bench.warm+bench.rounds;i++)
            WriteMacInt8(regs.regs[8]+i,uint8(i));
    }
    regs.regs[1]=0;
    regs.regs[2]=4;
    m68k_setpc(bench.start_pc);
    regs.t0=regs.t1=0;
#endif
    for (;;) {
	regs.fault_pc = pc = dispatch_pc();
#ifdef FULL_HISTORY
#ifdef NEED_TO_DEBUG_BADLY
	history[lasthist] = regs;
	historyf[lasthist] =  regflags;
#else
	history[lasthist] = m68k_getpc();
#endif
	if (++lasthist == MAX_HIST) lasthist = 0;
	if (lasthist == firsthist) {
	    if (++firsthist == MAX_HIST) firsthist = 0;
	}
#endif

#ifndef FULLMMU
#ifdef ARAM_PAGE_CHECK
	if (((pc ^ pc_page) > ARAM_PAGE_MASK)) {
	    check_ram_boundary(pc, 2, false);
	    pc_page = pc;
	    pc_offset = (uintptr)get_real_address(pc, 0, sz_word) - pc;
	}
#else
	check_ram_boundary(pc, 2, false);
#endif
#endif
#if defined(ARM64_SELECTIVE_DISPATCH) && !defined(ARAM_PAGE_CHECK)
	if (__builtin_expect(verify_pc, 0)) {
		++dispatch_pc_checks;
		if (pc!=m68k_getpc()) {
			++block_errors;
			regs.fault_pc = pc = m68k_getpc();
		}
	}
	// Reuse the fault PC and preserve the dispatch table's byte order.
	auto *word = (uae_u16 *)get_real_address(pc, 0, sz_word);
#ifdef HAVE_GET_WORD_UNSWAPPED
	opcode = do_get_mem_word_unswapped(word);
#else
	opcode = do_get_mem_word(word);
#endif
#else
	opcode = GET_OPCODE;
#endif
#ifdef MACEMU_COUNT_GUEST
	++guest_executed;
#endif
#ifdef MACEMU_PROFILE_OPS
	profile_guest(cft_map(opcode), cft_map(opcode)>>8);
#endif
#ifdef FLIGHT_RECORDER
	m68k_record_step(m68k_getpc(), cft_map(opcode));
#endif
#ifdef ARM64_SELECTIVE_DISPATCH
	if (__builtin_expect((opcode & reject_mask) != 0, 1) ||
	    !try_arm64_block(pc, opcode
#ifdef MACEMU_FIXED_WORK
	        , bench
#endif
	    ))
#endif
		(*cpufunctbl[opcode])(opcode);
#ifdef MACEMU_FIXED_WORK
	if (m68k_getpc()==bench.start_pc) {
        if (bench.stream) {
            if (regs.regs[8]!=RAMBaseMac+131072+bench.completed+1) _Exit(6);
        } else if (bench.post) {
            if (regs.regs[8]!=RAMBaseMac+8193) _Exit(6);
            regs.regs[8]=RAMBaseMac+8192;
        }
		bench.step(m68k_getpc(),regs.regs[1],block_ops,block_errors);
    }
	else if (m68k_getpc()-bench.start_pc>(bench.trace?34:bench.multi?22:14)) _Exit(4);
	regs.spcflags=0;
	emulated_ticks=0;
	continue;
#endif
	cpu_check_ticks();
	regs.fault_pc = dispatch_pc();

	if (SPCFLAGS_TEST(SPCFLAG_ALL_BUT_EXEC_RETURN)) {
		if (m68k_do_specialties())
			return;
	}
    }
}

void m68k_execute (void)
{
#ifdef USE_JIT
    m68k_execute_depth++;
#endif
#ifdef DEBUGGER
    VOLATILE bool after_exception = false;
#endif

setjmpagain:
    TRY(prb) {
	for (;;) {
	    if (quit_program > 0) {
		if (quit_program == 1) {
#ifdef FLIGHT_RECORDER
		    dump_flight_recorder();
#endif
		    break;
		}
		quit_program = 0;
		m68k_reset ();
	    }
#ifdef DEBUGGER
	    if (debugging && !after_exception) debug();
	    after_exception = false;
#endif
	    m68k_do_execute();
	}
    }
    CATCH(prb) {
        Exception(prb, 0);
#ifdef DEBUGGER
	after_exception = true;
#endif
    	goto setjmpagain;
    }

#ifdef USE_JIT
    m68k_execute_depth--;
#endif
}

void m68k_disasm (FILE *f, uaecptr addr, uaecptr *nextpc, int cnt)
{
#ifdef HAVE_DISASM_M68K
	char buf[256];
	int size;

	disasm_info.memory_vma = addr;
    while (cnt-- > 0) {
		size = m68k_disasm_to_buf(&disasm_info, buf, 1);
    	fprintf(f, "%s\n", buf);
    	if (size < 0)
    		break;
	}
    if (nextpc)
		*nextpc = disasm_info.memory_vma;
#else
    if (nextpc)
		*nextpc = addr;
	(void) f;
	(void) cnt;
#endif
}

#ifdef DEBUGGER
void newm68k_disasm(FILE *f, uaecptr addr, uaecptr *nextpc, unsigned int cnt)
{
#ifdef HAVE_DISASM_M68K
	char buf[256];

	disasm_info.memory_vma = addr;
    if (cnt == 0) {
		m68k_disasm_to_buf(&disasm_info, buf, 1);
    } else {
	    while (cnt-- > 0) {
		m68k_disasm_to_buf(&disasm_info, buf, 1);
    	fprintf(f, "%s\n", buf);
    	}
    }
    if (nextpc)
		*nextpc = disasm_info.memory_vma;
#else
    if (nextpc)
		*nextpc = addr;
	(void) cnt;
#endif
}

#endif /* DEBUGGER */

#ifdef FULL_HISTORY
void showDisasm(uaecptr addr) {
#ifdef HAVE_DISASM_M68K
	char buf[256];

	disasm_info.memory_vma = addr;
	m68k_disasm_to_buf(&disasm_info, buf, 1);
	bug("%s", buf);
#else
	(void) addr;
#endif
}
#endif /* FULL_HISTORY */

void m68k_dumpstate (FILE *out, uaecptr *nextpc)
{
    int i;
    for (i = 0; i < 8; i++){
	fprintf (out, "D%d: %08lx ", i, (unsigned long)m68k_dreg(regs, i));
	if ((i & 3) == 3) fprintf (out, "\n");
    }
    for (i = 0; i < 8; i++){
	fprintf (out, "A%d: %08lx ", i, (unsigned long)m68k_areg(regs, i));
	if ((i & 3) == 3) fprintf (out, "\n");
    }
    if (regs.s == 0) regs.usp = m68k_areg(regs, 7);
    if (regs.s && regs.m) regs.msp = m68k_areg(regs, 7);
    if (regs.s && regs.m == 0) regs.isp = m68k_areg(regs, 7);
    fprintf (out, "USP=%08lx ISP=%08lx MSP=%08lx VBR=%08lx\n",
	    (unsigned long)regs.usp, (unsigned long)regs.isp,
	    (unsigned long)regs.msp, (unsigned long)regs.vbr);
    fprintf (out, "T=%d%d S=%d M=%d X=%d N=%d Z=%d V=%d C=%d IMASK=%d TCE=%d TCP=%d\n",
	    regs.t1, regs.t0, regs.s, regs.m,
	    (int)GET_XFLG(), (int)GET_NFLG(), (int)GET_ZFLG(), (int)GET_VFLG(), (int)GET_CFLG(), regs.intmask,
	    regs.mmu_enabled, regs.mmu_pagesize_8k);
    fprintf (out, "CACR=%08lx CAAR=%08lx  URP=%08lx  SRP=%08lx\n",
            (unsigned long)regs.cacr,
	    (unsigned long)regs.caar,
	    (unsigned long)regs.urp,
	    (unsigned long)regs.srp);
    fprintf (out, "DTT0=%08lx DTT1=%08lx ITT0=%08lx ITT1=%08lx\n",
            (unsigned long)regs.dtt0,
	    (unsigned long)regs.dtt1,
	    (unsigned long)regs.itt0,
	    (unsigned long)regs.itt1);
    for (i = 0; i < 8; i++){
	fprintf (out, "FP%d: %g ", i, (double)fpu.registers[i]);
	if ((i & 3) == 3) fprintf (out, "\n");
    }
#if 0
    fprintf (out, "N=%d Z=%d I=%d NAN=%d\n",
		(regs.fpsr & 0x8000000) != 0,
		(regs.fpsr & 0x4000000) != 0,
		(regs.fpsr & 0x2000000) != 0,
		(regs.fpsr & 0x1000000) != 0);
#endif
    m68k_disasm(out, m68k_getpc (), nextpc, 1);
    if (nextpc)
	fprintf (out, "next PC: %08lx\n", (unsigned long)*nextpc);
}
