// Fixed guest work for the ARM64 rendering kernels, without SDL or disk I/O.
// Build on AArch64 Linux with g++ -std=c++11 -O2 -I BasiliskII/src/include.
#include "arm64_leaf.h"
#include <cassert>
#include <cstdio>
#include <ctime>

using namespace a64leaf;
alignas(64) static uint8_t mem[65536], display[4096];
static Word decoded[1];

static uint64_t stamp(clockid_t clock) {
    timespec t;
    clock_gettime(clock,&t);
    return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;
}

static Word digest(const void *data,size_t n) {
    Word h=0;
    auto p=static_cast<const uint8_t *>(data);
    for (size_t i=0;i<n;i++) h=h*31+p[i];
    return h;
}

static void init() {
    for (unsigned i=0;i<sizeof mem;i++) mem[i]=uint8_t(i*71+(i>>5));
    memset(display,0,sizeof display);
}

// 640 pixels on each of two adjacent output rows.
static Word packed(unsigned pairs,unsigned batch) {
    init();
    PPixel scalar;
    PPackedBatch native;
    PPixel::State s{};
    s.frame=65536; s.length=sizeof display; s.display=display;
    Word pending=0, f[32]={};
    for (unsigned i=0;i<pairs;i++) {
        f[3]=8188+(i%16)*320; f[5]=s.frame-8; f[31]=s.frame+632;
        f[12]=24576; s.ctr=80;
        while (s.ctr) {
            if (batch>1) {
                unsigned n=native.run(f,mem,0,sizeof mem,decoded,s,&pending,batch,nullptr);
                assert(n==batch);
            } else {
                bool ok=scalar.run(PPixel::Pack,f,mem,0,sizeof mem,decoded,s,false);
                assert(ok);
                s.commit(mem,0,false);
            }
            s.previous=s.result;
        }
    }
    return digest(display,sizeof display)^digest(mem,sizeof mem)^digest(f,sizeof f)^Word(s.previous);
}

static Word indexed(unsigned pairs,unsigned batch) {
    init();
    MSpan kernel;
    const uint8_t group[]={0x30,0x18,0x2c,0x33,0x0c,0,0x23,0x86,0x70,0,0x22,0xc6};
    const uint8_t tail[]={0x51,0xc9,0xff,0xce};
    for (unsigned j=0;j<4;j++) memcpy(mem+4096+j*12,group,12);
    memcpy(mem+4096+48,tail,4);
    for (unsigned j=0;j<16*320;j+=2) mem[8192+j]=0;
    Word f[16]={};
    for (unsigned i=0;i<pairs;i++) {
        f[1]=39; f[8]=8192+(i%16)*320; f[9]=65536; f[7]=640; f[11]=16384;
        for (unsigned j=0;j<40;j++) {
            MSpan::Result r;
            bool ok=kernel.run(f,mem,0,sizeof mem,4096,65536,sizeof display,r,j%batch!=0);
            assert(ok);
            memcpy(display+(r.row-65536),r.pixels,16);
            memcpy(display+(r.other-65536),r.pixels,16);
        }
        assert(uint16_t(f[1])==0xffff);
    }
    return digest(display,sizeof display)^digest(f,sizeof f);
}

int main(int argc,char **argv) {
    if (argc!=4) return 2;
    bool ppc=!strcmp(argv[1],"packed");
    if (!ppc && strcmp(argv[1],"indexed")) return 2;
    unsigned batch=atoi(argv[2]), pairs=atoi(argv[3]);
    if (!pairs || !(batch==1 || batch==8 || (ppc && batch==16))) return 2;
    auto run=ppc?packed:indexed;
    Word reference=run(64,1), warm=run(64,batch);
    if (reference!=warm) return 3;
    uint64_t cpu=stamp(CLOCK_THREAD_CPUTIME_ID), t=stamp(CLOCK_MONOTONIC);
    Word sum=run(pairs,batch);
    uint64_t end=stamp(CLOCK_MONOTONIC);
    double ns=double(stamp(CLOCK_THREAD_CPUTIME_ID)-cpu)/pairs;
    printf("%s %u %u %08x %.3f %.6f %.6f\n",argv[1],batch,pairs,sum,ns,t/1e9,end/1e9);
}
