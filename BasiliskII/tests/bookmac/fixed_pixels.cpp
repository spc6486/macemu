#include "arm64_leaf.h"
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cassert>
#include <algorithm>
using namespace a64leaf;
alignas(64) static uint8_t ram[65536];
static Word pages[1]={};
static uint64_t now(){
    timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID,&ts);
    return uint64_t(ts.tv_sec)*1000000000+ts.tv_nsec;
}
static unsigned checksum(void *p,size_t n){
    auto *bytes=static_cast<uint8_t*>(p);
    unsigned h=0;
    for(size_t i=0;i<n;i++) h=h*31+bytes[i];
    return h;
}
static void fill(){
    for (unsigned i=0;i<sizeof ram;i++) ram[i]=uint8_t(i*71+(i>>5));
}
static void mtest(unsigned n){
    fill();
    const uint16_t code[]={0x2818,
        0xe19c,0x1404,0xe19a,0x1404,0xe19a,0xe19c,0x1404,0xe19a,0x1404,0x22c2,0x24c2,
        0xe19c,0x1404,0xe19a,0x1404,0xe19a,0xe19c,0x1404,0xe19a,0x1404,0x22c2,0x24c2,
        0x51c9,0xffd0};
    for (unsigned i=0;i<25;i++) {
        ram[4096+2*i]=code[i]>>8;
        ram[4096+2*i+1]=code[i]&255;
    }
    MPixel k;
    assert(k.compile(false));
    unsigned long candidates=0;
    Word f[16]={};
    MPixel::Result r{};
    auto t=now();
    for(unsigned i=0;i<n;i++){
        if(!(i%80)){f[1]=79;f[8]=8192;f[9]=16384;f[10]=17024;}
        auto top=f[9],bottom=f[10];
        assert(k.run(false,f,ram,0,sizeof ram,4096,r,0,0,candidates,false,i%8!=0));
#ifdef NEW_ROWS
        r.store_rows(ram+top,ram+bottom);
#else
        for(unsigned j=0;j<2;j++){
            Word be=__builtin_bswap32(r.data[j]);
            memcpy(ram+top+j*4,&be,4);memcpy(ram+bottom+j*4,&be,4);
        }
#endif
    }
    double ns=double(now()-t)/n;
    printf("rows %.3f %08x\n",ns,checksum(ram,sizeof ram)^checksum(f,sizeof f));
}
__attribute__((noinline)) static void ptest(unsigned n,unsigned kind){
    fill();
    PPixel k;
    PPixel::State s{};
    Word f[32]={};
    f[10]=8192;f[11]=4096;f[4]=0x02468135;f[5]=0x12349876;
    f[6]=0xabcdefff;f[7]=10000;f[8]=0xf09abbbb;
    if(kind==PPixel::Pack)assert(k.compile_pack());else assert(k.compile_eight());
    auto t=now();
    for(unsigned i=0;i<n;i++){
        if(kind==PPixel::Pack){
            if(!(i%80)){
                f[3]=8188;f[5]=16376;f[31]=17016;f[12]=24576;s.ctr=80;
            }
        } else if(!(i%16)) f[12]=16384-2560;
        assert(k.run(kind,f,ram,0,sizeof ram,pages,s,false));
        s.commit(ram,0,false);
        if(s.packed)s.previous=s.result;
    }
    double ns=double(now()-t)/n;
    printf("%s %.3f %08x\n",kind==PPixel::Pack?"pack":"eight",ns,checksum(ram,sizeof ram)^checksum(f,sizeof f));
}
int main(int argc,char **argv){
    setenv("MACEMU_PIXEL_LOOPS","all",1);
    auto n=argc==2?atoi(argv[1]):4000000;
    mtest(n);
    ptest(n,PPixel::Pack);
    ptest(n,PPixel::Eight);
}
