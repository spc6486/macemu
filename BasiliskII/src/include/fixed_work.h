// Test builds only. Never boot these binaries with a disk attached.
#pragma once
#include "prefs.h"
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef MACEMU_ARM64_LEAF
#error "fixed work requires the experimental ARM64 interpreter"
#endif
extern unsigned long linked_blocks;
struct FixedWork {
    static constexpr unsigned rounds=2000000, warm=50000;
    static constexpr uint32_t input=0x13579bdf;
    const char *kind=getenv("MACEMU_BENCH_CASE");
    bool selected(const char *s) const { return kind && !strcmp(kind,s); }
    const bool rotate=selected("rotate") || (!kind && getenv("MACEMU_BENCH_ROTATE")!=nullptr);
#ifdef SHEEPSHAVER
    const bool store=selected("store"), long_fp=selected("longfp"), floating=long_fp || selected("float"), long_raster=selected("longraster"), raster=long_raster || selected("raster");
#else
    const bool indexed=selected("indexed"), stream=selected("stream"), post=stream || selected("post");
#endif
    const bool scaled=selected("scaled"), displaced=selected("displaced");
    const bool word=selected("word") || scaled || displaced;
    const bool trace=selected("trace"), multi=trace || selected("multi");
    const bool unary=selected("unary");
    unsigned completed=0;
    uint32_t start_pc;
    unsigned long baseline=0, links=0;
    uint64_t wall=0,cpu=0;
    static uint64_t ns(clockid_t id) {
        timespec t;
        if (clock_gettime(id,&t)) _Exit(3);
        return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;
    }
    FixedWork(uint8_t *host,uint32_t base,uint32_t size):start_pc(base+65536) {
        const char *floppy=PrefsFindString("floppy");
        if (PrefsFindString("disk") || (floppy && strcmp(floppy,"/dev/null")) ||
            PrefsFindString("floppy",1) ||
            PrefsFindString("cdrom") || !host || size<131072 ||
            !getenv("MACEMU_BENCH_EMPTY")) {
            fprintf(stderr,"Fixed work refused: disk=%d floppy=%d cd=%d ram=%u enabled=%d\n",
                    !!PrefsFindString("disk"),!!PrefsFindString("floppy"),
                    !!PrefsFindString("cdrom"),size,!!getenv("MACEMU_BENCH_EMPTY"));
            _Exit(2);
        }
        uint32_t be=__builtin_bswap32(input);
        memcpy(host+8192,&be,4);
    }
    void step(uint32_t pc,uint32_t value,unsigned long native,unsigned long errors) {
        if (pc!=start_pc || errors) _Exit(4);
        if (++completed==warm) {
            baseline=native; links=linked_blocks;
            cpu=ns(CLOCK_THREAD_CPUTIME_ID);
            wall=ns(CLOCK_MONOTONIC);
        }
        if (completed!=rounds+warm) return;
        wall=ns(CLOCK_MONOTONIC)-wall;
        cpu=ns(CLOCK_THREAD_CPUTIME_ID)-cpu;
        uint32_t ref=0;
        for (unsigned i=0;i<completed;i++) {
#ifdef SHEEPSHAVER
            if (raster) { ref+=(input>>24)*(long_raster?5u:1u); continue; }
            if (unary) { ref=(0u-(ref+input))*3u; continue; }
            if (store) { ref=(ref+5)*3+1; continue; }
            if (floating) { ++ref; continue; }
#else
            if (stream) { ref+=(i&255); continue; }
            if (word) { ref+=input>>16; continue; }
            if (indexed || post) { ref+=input>>24; continue; }
#endif
            if (rotate) {
                ref=(ref<<8)|(input&255);
                ref=(ref<<8)|(input&255);
                continue;
            }
#ifdef SHEEPSHAVER
            ref=((ref+(word?input>>16:input))^4u)*3u+1;
#else
            ref=(ref+input)^4u;
#endif
        }
        if (multi) fprintf(stderr,"LINKS %lu\n",linked_blocks-links);
        fprintf(stderr,"FIXED rounds=%u checksum=%08x expected=%08x wall_ns=%llu cpu_ns=%llu native=%lu errors=%lu\n",
            rounds,value,ref,(unsigned long long)wall,(unsigned long long)cpu,native-baseline,errors);
        fflush(stderr);
        _Exit(ref==value?0:5);
    }
};
