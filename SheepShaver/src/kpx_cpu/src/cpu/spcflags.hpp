/*
 *  spcflags.hpp - CPU special flags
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

#ifndef SPCFLAGS_H
#define SPCFLAGS_H

/**
 *		Basic special flags
 **/

enum {
	SPCFLAG_CPU_EXEC_RETURN			= 1 << 0,	// Return from emulation loop
	SPCFLAG_CPU_TRIGGER_INTERRUPT	= 1 << 1,	// Trigger user interrupt
	SPCFLAG_CPU_HANDLE_INTERRUPT	= 1 << 2,	// Call user interrupt handler
	SPCFLAG_CPU_ENTER_MON			= 1 << 3,	// Enter cxmon
	SPCFLAG_JIT_EXEC_RETURN			= 1 << 4,	// Return from compiled code
};

class basic_spcflags
{
	uint32 mask;
	spinlock_t lock;

public:

	basic_spcflags()
		{ init(); }

	void init()
		{ mask = 0; lock = SPIN_LOCK_UNLOCKED; }

	const uint32 *pending_address() const { return &mask; }

#if defined(__linux__) && defined(__aarch64__)
	// Unix spin_lock is a no-op on AArch64. A concurrent interrupt
	// must never erase or resurrect the CPU thread's EXEC_RETURN.
	// Keep the raw word and layout for the register file and monitor.
	uint32 get() const
		{ return __atomic_load_n(&mask, __ATOMIC_ACQUIRE); }
	bool empty() const
		{ return get() == 0; }
	bool test(uint32 v) const
		{ return (get() & v) != 0; }
	void init(uint32 v)
		{ __atomic_store_n(&mask, v, __ATOMIC_RELEASE); }
	void set(uint32 v)
		{ __atomic_fetch_or(&mask, v, __ATOMIC_ACQ_REL); }
	void clear(uint32 v)
		{ __atomic_fetch_and(&mask, ~v, __ATOMIC_ACQ_REL); }
#else
	bool empty() const
		{ return (mask == 0); }

	bool test(uint32 v) const
		{ return (mask & v); }

	void init(uint32 v)
		{ spin_lock(&lock); mask = v; spin_unlock(&lock); }

	uint32 get() const
		{ return mask; }

	void set(uint32 v)
		{ spin_lock(&lock); mask |= v; spin_unlock(&lock); }

	void clear(uint32 v)
		{ spin_lock(&lock); mask &= ~v; spin_unlock(&lock); }
#endif
};

#endif /* SPCFLAGS_H */
