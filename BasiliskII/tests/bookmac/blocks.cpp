#ifndef MACEMU_68K_CARRY
#define MACEMU_68K_CARRY 1
#endif
#include "../../src/include/arm64_leaf.h"
#ifdef MACEMU_ARM64_LEAF
#include <cassert>
#include <random>
#include <cstdio>
using namespace a64leaf;
int main() {
    setenv("MACEMU_MULTI_BLOCK","1",1);
    {
        unsigned rejected=0;
        for (Word op=0;op<65536;op++) {
            bool skip=(op&MPixelEntry::Reject)!=0;
            bool swapped=(__builtin_bswap16(op)&__builtin_bswap16(MPixelEntry::Reject))!=0;
            assert(skip==swapped);
            if (op==0x3018 || op==0x2818 || op==0x1c31 || op==0x2a02 || op==0x2a01) assert(!skip);
            rejected+=skip;
        }
        assert(rejected==64512);
    }
    std::mt19937 span_random(755);
    {
        MQuad q;
        uint8_t mem[32768]={};
        const Word pc=4096;
        const uint16_t part[]={0x2a01,0x0285,0xfc00,0x003f,0xed9d,0x9483,0x9384,
                               0x1c32,0x5800,0x1e30,0x6000,0xe09f};
        const uint16_t end[]={0x2307,0x5980,0xb0bc,0,3,0x6c94};
        for (unsigned i=0;i<54;i++) {
            uint16_t word=i<48?part[i%12]:end[i-48];
            mem[pc+2*i]=word>>8; mem[pc+2*i+1]=word;
        }
        for (unsigned i=0;i<108;i++) {
            mem[pc+i]^=1; assert(!q.matches(mem+pc)); mem[pc+i]^=1;
        }
        for (unsigned i=8192;i<sizeof mem;i++) mem[i]=span_random();
        for (unsigned i=0;i<4096;i++) {
            Word f[16], ref[16];
            for (auto &v:f) v=span_random();
            f[0]=i<10?i:i<20?0x80000000u+i-10:f[0];
            f[6]=(f[6]&0xffff00ffu)|(i&1?0xff00:0);
            f[8]=16384; f[9]=30000; f[10]=8192;
            memcpy(ref,f,sizeof f);
            MQuad::Result r;
            auto run=[&](){return q.run(f,mem,0,sizeof mem,pc,r);};
            f[9]=pc+4; assert(!run()); f[9]=ref[9];
            f[8]=0; assert(!run()); f[8]=ref[8];
            assert(!memcmp(ref,f,sizeof f) && run());
            for (unsigned j=0;j<4;j++) {
                Word v=ref[1]&0xfc00003fu;
                ref[5]=(v<<6)|(v>>26);
                uint64_t pair=(uint64_t(ref[1])<<32)|ref[2];
                pair-=(uint64_t(ref[4])<<32)|ref[3];
                ref[1]=pair>>32; ref[2]=Word(pair);
                ref[6]=(ref[6]&~255u)|mem[ref[10]+ref[5]];
                ref[7]=(ref[7]&~255u)|mem[ref[8]+int16_t(ref[6])];
                ref[7]=(ref[7]>>8)|(ref[7]<<24);
            }
            assert(r.x==(ref[0]<4));
            ref[0]-=4; ref[9]-=4;
            assert(!memcmp(ref,f,sizeof f) && r.addr==ref[9] && r.bits==ref[7]);
            assert(r.c==(ref[0]<3) && r.z==(ref[0]==3) && r.n==((ref[0]-3)>>31));
            assert(r.v==(int64_t(int32_t(ref[0]))-3<INT32_MIN));
            assert(r.delta==((r.n==r.v)?0:108));
        }
    }
    {
        PMasked k;
        const Word pc=4096;
        Word pages[1]={}, f[32]={};
        uint8_t mem[16384]={};
        const Word ops[]={0x7cc05430,0x7c0700ae,0x280000ff,0x41a20028,
            0x7c0400ae,0x7c0859ee,0x7cc61a14,0x42200008,0x48000020,
            0x7cc05430,0x7c0700ae,0x280000ff,0x4082ffe0,
            0x7cc61a14,0x7d085a14,0x4200ffc4};
        for (unsigned i=0;i<16;i++) {
            Word op=__builtin_bswap32(ops[i]); memcpy(mem+pc+4*i,&op,4);
        }
        for (unsigned i=0;i<64;i++) {
            mem[pc+i]^=1;
            assert(k.matches(mem,0,sizeof mem,pc)==(i/4==8));
            mem[pc+i]^=1;
        }
        for (Word i=0;i<4096;i++) {
            f[3]=span_random(); f[4]=12288; f[6]=span_random();
            f[10]=i%128; f[11]=320; f[8]=15000;
            f[7]=8192-Word(uint64_t(f[6])>>(i%64));
            bool skip=i&128;
            mem[8192]=skip?255:7; mem[12295]=uint8_t(i);
            PMasked::State s{}; s.cr=5; s.ctr=(i>>8)%3;
            Word ct=s.ctr, old=f[6];
            auto run=[&](){return k.run(f,mem,0,sizeof mem,pc,pages,s,i&1);};
            f[7]+=8192; assert(!run()); f[7]-=8192;
            if (!skip) {
                pages[0]=8; assert(!run()); pages[0]=0;
                f[4]=0; assert(!run()); f[4]=12288;
                f[8]=pc-320; assert(!run()); f[8]=15000;
            }
            assert(s.ctr==ct && f[6]==old);
            assert(run()==(skip?7:8) && f[0]==(skip?255:uint8_t(i)));
            assert(s.skip==skip && s.addr==15320 && f[8]==s.addr && f[6]==old+f[3]);
            assert(s.ctr==ct-1 && s.next==pc+(skip?(ct==1?64:0):(ct==1?32:36)));
            assert(s.cr==(((skip?2u:8u)|(i&1))<<28|5));
        }
        puts("PASS 4096 quad and 4096 masked column cases, guards, flags and both exits");
    }
    {
        using M=RegisterMoves;
        assert(!M::valid(0,8192,4092,16) && !M::valid(0,8192,4098,16));
        assert(!M::valid(0,8192,8180,16) && M::valid(0,8192,8176,16));
        assert(!M::valid(0xfffff000,8192,4096,16));
        assert(!M::valid(0,8192,4096,12) && M::valid(0,8192,4096,128));
        for (Word i=0;i<65536;i++) {
            Word reversed=0;
            for (unsigned k=0;k<16;k++) reversed|=((i>>k)&1)<<(15-k);
            assert(M::reverse16(i)==reversed);
        }
        for (unsigned i=0;i<288;i++) {
            M code;
            Word bits=i<32 ? ~Word(0)<<i : (span_random()&0x7fff)|0x4411;
            uint8_t mem[136], ref[136];
            Word regs[32], out[32];
            memset(mem,0xa7,sizeof mem);
            memcpy(ref,mem,sizeof ref);
            unsigned n=4;
            for (unsigned j=0;j<32;j++) {
                regs[j]=span_random();
                if (!(bits&(Word(1)<<j))) continue;
                for (unsigned k=0;k<4;k++) ref[n++]=uint8_t(regs[j]>>(24-8*k));
            }
            auto store=code.get(bits,false), load=code.get(bits,true);
            assert(store && load && store==code.get(bits,false) && !code.get(0,true));
            store(regs,mem+4);
            assert(!memcmp(mem,ref,sizeof mem));
            memset(out,0,sizeof out);
            load(out,mem+4);
            for (unsigned j=0;j<32;j++)
                assert(out[j]==((bits>>j)&1 ? regs[j] : 0));
            assert(!memcmp(mem,ref,sizeof mem));
        }
    }
    {
        uint8_t ram[16384]={}, *code=ram+sizeof ram-52;
        const uint8_t group[]={0x30,0x18,0x2c,0x33,0x0c,0,0x23,0x86,0x70,0,0x22,0xc6};
        const uint8_t tail[]={0x51,0xc9,0xff,0xce};
        for (unsigned i=0;i<4;i++) memcpy(code+12*i,group,12);
        memcpy(code+48,tail,4);
        assert(MSpan::matches(code));
        for (unsigned i=0;i<52;i++) {
            code[i]^=1; assert(!MSpan::matches(code)); code[i]^=1;
        }
        MSpan k;
        MSpan::Result r;
        Word f[16]={}, pc=sizeof ram-52;
        auto run=[&]() { return k.run(f,ram,0,sizeof ram,pc,0,0,r); };
        for (unsigned i=0;i<4096;i++) {
            Word hi=Word(span_random())&0xffff0000, count=i==0?0x12340000:Word(span_random());
            f[0]=hi|7; f[1]=count; f[7]=i%2?320:-320;
            f[8]=4096; f[9]=5120; f[11]=8192-(hi<<2);
            uint8_t expected[16];
            for (unsigned j=0;j<4;j++) {
                unsigned index=j*256+(span_random()&255);
                ram[4096+j*2]=index>>8; ram[4097+j*2]=index;
                for (unsigned a=0;a<4;a++)
                    expected[4*j+a]=ram[8192+4*index+a]=span_random();
            }
            assert(run() && r.row==5120 && r.other==5120+f[7]);
            assert(!memcmp(expected,r.pixels,16));
            Word last; memcpy(&last,expected+12,4);
            assert(f[6]==__builtin_bswap32(last) && f[0]==(hi|768|ram[4103]));
            assert(f[1]==((count&0xffff0000)|uint16_t(count-1)) && f[8]==4104 && f[9]==5136);
        }
        f[0]=0; f[7]=320; f[8]=4096; f[11]=8192;
        auto reject=[&]() {
            Word saved[16]; memcpy(saved,f,sizeof f);
            assert(!run() && !memcmp(saved,f,sizeof f));
        };
        f[9]=pc; reject(); f[9]=4102; reject();
        f[9]=8192+4*ram[4097]; reject();
        f[9]=5000; f[7]=8; reject();
        f[7]=320; f[8]=sizeof ram-6; reject();
        f[8]=4096; f[11]=sizeof ram-2; reject();
        f[11]=8192; pc+=2; reject();
    }
    {
        struct Insn { Word opcode; };
        Insn code[]={{0x7fc32670},{0x5463003b},{0x41800010},
            {0x7c63582e},{0x7c6300d0},{0x4800000c},{0x7c6300d0},{0x7c63582e},{0x7fdeea14},{0x7cbc19d6},
            {0x7cdb19d6},{0x7cb42a14},{0x7cd53214},{0x849ffffc},{0x7ca0cc30},
            {0x7cd3bc30},{0x7c03c030},{0x7e73d214},{0x7c0398ae},{0x7c0400ae},
            {0x7c12b1ee},{0x4200ffac}};
        PSample k;
        uint8_t mem[32768]={};
        Word pages[1]={}, pc=sizeof mem-88;
        for (unsigned j=0;j<22;j++) {
            Word be=__builtin_bswap32(code[j].opcode);
            memcpy(mem+pc+4*j,&be,4);
        }
        assert(k.matches(mem,0,sizeof mem,pc));
        assert(!k.matches(mem,0,sizeof mem-1,pc));
        for (unsigned j=0;j<88;j++) {
            mem[pc+j]^=1; assert(!k.matches(mem,0,sizeof mem,pc)); mem[pc+j]^=1;
        }
        for (unsigned i=0;i<8192;i++) {
            Word f[32], v[32];
            for (auto &a:f) a=span_random();
            if (i<256) f[30]=i-128;
            bool neg=f[30]>>31;
            Word magnitude=neg?(-f[30]+63)/64:f[30]/64;
            Word factor=span_random();
            f[11]=4096-4*magnitude; f[31]=4104; f[18]=24576-f[22];
            Word be=__builtin_bswap32(neg?factor:-factor); memcpy(mem+4096,&be,4);
            be=__builtin_bswap32(16384u); memcpy(mem+4100,&be,4);
            auto right=[](Word x,Word s) { return (s&32)?0u:x>>(s&31); };
            Word x=f[20]+factor*f[28], y=f[21]+factor*f[27];
            Word tx=(f[24]&32)?0u:right(x,f[25])<<(f[24]&31);
            Word ty=right(y,f[23]);
            f[26]=8192-tx-ty;
            mem[8192]=span_random(); mem[16384+mem[8192]]=span_random();
            memcpy(v,f,sizeof f);
            v[0]=mem[16384+mem[8192]]; v[3]=tx; v[4]=16384; v[5]=x; v[6]=y;
            v[18]=24576; v[19]=ty+f[26]; v[30]+=f[29]; v[31]-=4;
            PSample::State s{};
            s.cr=5; s.carry=1; s.ctr=i;
            auto run=[&]() { return k.run(f,mem,0,sizeof mem,pc,pages,s,i&1); };
            Word saved[32]; memcpy(saved,f,sizeof f);
            pages[0]=1<<6; assert(!run()); pages[0]=0;
            f[26]-=8192; assert(!run()); f[26]+=8192;
            mem[4100]=1; assert(!run()); mem[4100]=0;
            f[31]++; assert(!run()); f[31]--;
            f[18]=pc+8-f[22]; assert(!run()); f[18]=saved[18];
            assert(!memcmp(saved,f,sizeof f) && s.ctr==i);
            assert(run()==(neg?19:20) && !memcmp(f,v,sizeof f));
            Word field=(neg?8u:magnitude?4u:2u)|(i&1);
            assert(s.ctr==i-1 && s.cr==((field<<28)|5) && s.carry==(neg && (saved[30]&15)));
            assert(s.addr==24576 && s.value==v[0]);
        }
    }
    std::mt19937 rand(755);
    for (unsigned op=0;op<65536;op++)
        assert(MBlock::entry(op)==(MBlock::indexed(op) || MBlock::displaced(op) ||
               MBlock::post(op) || MBlock::cmp(op) || MBlock::rotate(op) || (op>>8)==0x4a));
    {
        // Match unaligned code at the very end of a RAM span. Any
        // change, even in the last branch operand, must force fallback.
        auto check_code=[](const uint16_t *ops,unsigned words,bool texture,bool masked) {
            uint8_t bytes[51]={};
            for (unsigned i=0;i<words;i++) {
                bytes[2*i+1]=ops[i]>>8;
                bytes[2*i+2]=uint8_t(ops[i]);
            }
            assert(MPixel::matches(bytes+1,texture,masked));
            for (unsigned i=1;i<=2*words;i++) {
                bytes[i]^=1;
                assert(!MPixel::matches(bytes+1,texture,masked));
                bytes[i]^=1;
            }
        };
        static const uint16_t column[]={0x2a02,0xe8ad,0x1c31,0x5800,0xbc3c,0xffff,0x6704,
                                       0x14b0,0x6000,0xd5c3,0xd480,0x51c9,0xffe8};
        check_code(column,13,true,true);
        static const uint16_t lookup[]={0x1c31,0x4800,0x14b0,0x6000,0xd480,0xd987,0xd5cb,0xc883,0x51c9,0xffee};
        check_code(lookup,10,true,false);
        static const uint16_t double_row[]={0x2818,
            0xe19c,0x1404,0xe19a,0x1404,0xe19a,0xe19c,0x1404,0xe19a,0x1404,0x22c2,0x24c2,
            0xe19c,0x1404,0xe19a,0x1404,0xe19a,0xe19c,0x1404,0xe19a,0x1404,0x22c2,0x24c2,
            0x51c9,0xffd0};
        check_code(double_row,25,false,false);
        MPixel rows, tex, mask;
        assert(mask.compile(true,true));
        assert(rows.compile(false) && tex.compile(true));
        for (unsigned i=0;i<65536;i++) {
            Word f[16]={}, out[2];
            const Word high=Word(i*40503u)<<16;
            f[1]=high|i;
            Word x=Word(rand())^(Word(i)<<16);
            f[4]=~x; // D4 must be updated from the input, even on the final DBRA.
            auto run=[&](MPixel &k) {
                return reinterpret_cast<Word(*)(Word*,Word*,Word)>(k.page.code)(f,out,x);
            };
            assert(run(rows)==((i-1)&65535) && f[1]==(high|((i-1)&65535)));
            for (unsigned j=0;j<2;j++) {
                Word pair=x>>(16-16*j);
                assert(out[j]==((pair>>8&255)*0x01010000u+(pair&255)*0x101u));
            }
            assert(f[2]==out[1] && f[4]==x);
            MPixel::Result r{};
            memcpy(r.data,out,sizeof out);
            uint8_t span[22]={};
            r.store_rows(span+2,span+12);
            for (unsigned j=0;j<8;j++) {
                uint8_t expected=uint8_t(x>>(24-(j/2)*8));
                assert(span[2+j]==expected && span[12+j]==expected);
            }
            assert(!span[1] && !span[10] && !span[11] && !span[20]);
            f[0]=rand(); f[3]=rand(); f[7]=rand();
            uint64_t sum=uint64_t(f[2])+f[0], ext=uint64_t(x)+f[7]+(sum>>32);
            run(tex);
            assert(f[2]==Word(sum) && f[4]==(Word(ext)&f[3]) && out[1]==(ext>>32));
            int64_t signed_sum=int64_t(int32_t(f[2]))+int32_t(f[0]);
            sum=uint64_t(f[2])+f[0];
            run(mask);
            assert(f[2]==Word(sum) && ((out[1]>>29)&1)==(sum>>32));
            assert(((out[1]>>28)&1)==(signed_sum>INT32_MAX || signed_sum<INT32_MIN));
        }
    }
    Word f[16]={}, nz;
    for (unsigned cond: {0x66f8,0x6706}) {
        MBlock b;
        unsigned ops[]={0xe19a,0x1404,cond};
        auto fetch=[&](unsigned i){return ops[i];};
        for (int i=1;i<32;i++) assert(!b.ready(fetch));
        assert(b.ready(fetch));
        for (int i=0;i<100000;i++) {
            Word x=f[2]=rand(), y=f[4]=rand();
            Word delta=b.run(f,nullptr,nz);
            assert(f[2]==((x<<8)|(y&255)));
            assert(nz==Word(int8_t(y)));
            assert(delta==6+((cond==0x66f8?!!nz:!nz)?int8_t(cond):0));
        }
        ops[1]=0x4e75;
        assert(!b.ready(fetch));
    }
    // CMP.L D1,D0 with each short integer condition, including overflow.
    for (unsigned cc=2;cc<16;cc++) {
        MBlock cmp, tst;
        unsigned test[]={0x4a80,0x60fc|(cc<<8)};
        for (int j=0;j<32;j++) tst.ready([&](unsigned k){return test[k];});
        assert(tst.n==2 && tst.alternate);
        uint8_t bytes[]={0,0x4a,0x80,uint8_t(0x60|cc),0xfc,0};
        assert(tst.matches(bytes+1,false));
        for (unsigned j=1;j<=4;j++) {
            bytes[j]^=1;
            assert(!tst.matches(bytes+1,false));
            bytes[j]^=1;
        }
        assert(tst.matches(bytes+1,false));
        MBlock::Carry carried;
        f[0]=42;
        tst.run(f,nullptr,nz,nullptr,nullptr,&carried);
        assert(carried.guest==0 && carried.value==42);
        f[0]=1; // poison the load that should be skipped
        tst.run(f,nullptr,nz,nullptr,nullptr,&carried);
        assert(nz==42);
        carried.guest=1;
        tst.run(f,nullptr,nz,nullptr,nullptr,&carried);
        assert(nz==1);
        unsigned code[10]={0xb081,0x60fc|(cc<<8)};
        for (int i=0;i<32;i++) cmp.ready([&](unsigned j){return code[j];});
        assert(cmp.n==2 && cmp.comparison);
        for (int i=0;i<50000;i++) {
            Word a=f[0]=rand(), b=f[1]=(i%8)?rand():a;
            Word x=i&1, vc;
            Word delta=cmp.run(f,nullptr,nz,&x,&vc);
            int64_t diff=int64_t(int32_t(a))-int32_t(b);
            bool v=diff>INT32_MAX || diff<INT32_MIN, neg=(a-b)>>31;
            bool take[]={false,false,a>b,a<=b,a>=b,a<b,a!=b,a==b,!v,v,!neg,neg,
                         diff>=0,diff<0,diff>0,diff<=0};
            assert(delta==(take[cc]?0:4) && nz==a-b && vc==2*v+(a<b));
            assert(x==Word(i&1) && f[0]==a && f[1]==b);
            int32_t s=int32_t(f[0]=i%5?a:0);
            bool sign[]={false,false,s!=0,!s,true,false,s!=0,!s,true,false,
                         s>=0,s<0,s>=0,s<0,s>0,s<=0};
            assert(tst.run(f,nullptr,nz,&x,&vc)==(sign[cc]?0:4));
            assert(nz==f[0] && !vc && x==Word(i&1));
        }
    }
    alignas(4) uint8_t ram[4100]={};
    ram[4096]=0x80; ram[4099]=1;
    for (Word offset: {0u,4092u,4097u,4100u,0xfffffffcu})
        assert(!ram_word(ram,0,sizeof ram,offset));
    auto addr=ram_word(ram,0x10000,sizeof ram,0x11000);
    assert(addr==ram+4096);
    MBlock load;
    unsigned seq[]={0x2011,0x2200,0x4841,0x4a81,0x6604};
    for (int i=0;i<32;i++) load.ready([&](unsigned j){return seq[j];});
    assert(load.base==9 && load.run(f,addr,nz)==14);
    assert(f[0]==0x80000001 && f[1]==0x18000 && nz==f[1]);
    struct Insn { Word opcode; };
    {
        PPixel tex, advance;
        Insn line[]={{0x54ab353e},{0x7cc93010},{0x7caa2910},{0x7d8858ae},
                     {0x7d8c20ae},{0x9d87ffff},{0x4200ffe8}};
        assert(PPixel::classify(line,7)==PPixel::Texture6);
        for (auto &i:line) {
            i.opcode^=1; assert(!PPixel::classify(line,7)); i.opcode^=1;
        }
        uint8_t mem[24576]={};
        Word pages[1]={}, regs[32]={};
        for (unsigned i=4096;i<16384;i++) mem[i]=uint8_t(rand());
        PPixel::State s{};
        for (unsigned j=0;j<20000;j++) {
            regs[4]=4096; regs[8]=8192; regs[7]=18000;
            regs[5]=rand(); regs[6]=rand(); regs[9]=rand(); regs[10]=rand();
            uint64_t a=(uint64_t(regs[5])<<32)|regs[6];
            uint64_t b=(uint64_t(regs[10])<<32)|regs[9];
            unsigned sh=j&1?7:6;
            unsigned index=((regs[5]&63u)<<sh)|(regs[5]>>(32-sh));
            s.ctr=j;
            assert(tex.run(j&1?PPixel::Texture7:PPixel::Texture6,regs,mem,0,sizeof mem,pages,s,false));
            assert(regs[11]==index && regs[12]==mem[4096+mem[8192+index]]);
            assert(regs[5]==Word((a-b)>>32) && regs[6]==Word(a-b) && s.carry==(a>=b));
            assert(s.ctr==j-1 && regs[7]==17999);
            s.commit(mem,0,false);
            assert(s.matches(mem,0,false));
        }
        PPixel packing;
        {
            Word v[32]={};
            v[3]=4092; v[5]=16000; v[12]=16128; v[31]=16384;
            mem[4096]=0xab; mem[4097]=0xcd; mem[4098]=0x12; mem[4099]=0x34;
            s.previous=0xfff80000abcd0123ULL; s.ctr=2;
            assert(packing.run(PPixel::Pack,v,mem,0,sizeof mem,pages,s,false));
            assert(v[0]==0xababcdcd && v[11]==0x12123434 && v[10]==0xabcd1234);
            assert(s.result==0xababcdcd12123434ULL && s.ctr==1);
            s.commit(mem,0,false);
            assert(mem[16008]==0xff && mem[16399]==0x23 && mem[16128]==0xab);
            assert(s.matches(mem,0,false));
            uint8_t scanout[32]={};
            s.display=scanout; s.frame=32768; s.length=sizeof scanout;
            v[5]=32760; v[31]=32784;
            assert(packing.run(PPixel::Pack,v,mem,0,sizeof mem,pages,s,false));
            s.commit(mem,0,false);
            assert(scanout[0]==0xff && scanout[31]==0x23);
            assert(!packing.run(PPixel::Pack,v,mem,0,sizeof mem,pages,s,false));
            v[12]=v[5]+8;
            assert(!packing.run(PPixel::Pack,v,mem,0,sizeof mem,pages,s,false));
        }
        {
            // Alternate the row destinations on one state. Neither a
            // display mapping nor page permissions survive a new check.
            PPixel::State packed{};
            uint8_t screen[16]={};
            packed.frame=32768; packed.length=16; packed.display=screen;
            auto attempt=[&](Word top,Word scratch,Word bottom,Word decoded) {
                Word v[32]={};
                v[3]=4092; v[5]=top-8; v[12]=scratch; v[31]=bottom-8;
                packed.ctr=1;
                packed.previous=0x0102030405060708ULL;
                Word original[32];
                memcpy(original,v,sizeof v);
                if (!packing.run(PPixel::Pack,v,mem,0,sizeof mem,&decoded,packed,false)) {
                    assert(packed.ctr==1 && !memcmp(original,v,sizeof v));
                    return false;
                }
                packed.commit(mem,0,false);
                assert(packed.matches(mem,0,false));
                return true;
            };
            assert(attempt(32768,8192,24568,0));
            assert(screen[7]==8 && mem[24568]==1);
            assert(attempt(4096,8192,32776,0));
            assert(mem[4103]==8 && screen[8]==1);
            assert(attempt(4096,8192,4096,0));
            assert(!attempt(4096,4096,16384,0));
            assert(!attempt(4096,8192,8192,0));
            assert(!attempt(4096,32776,16384,0));
            assert(!attempt(4096,8192,32784,0));
            assert(!attempt(4096,8192,24576,0));
            assert(!attempt(4096,8192,32769,0));
            assert(!attempt(4088,8192,16384,0));
            for (unsigned page:{1u,2u,8u})
                assert(!attempt(4096,8192,32768,1u<<page));
        }
        for (unsigned i=0;i<16384;i++) {
            Word v[32]={};
            v[3]=4092; v[5]=16000; v[12]=16128; v[31]=16384;
            uint64_t doubled=0;
            Word x=rand();
            for (unsigned j=0;j<4;j++) {
                uint8_t b=mem[4096+j]=uint8_t(x>>(24-8*j));
                doubled=(doubled<<16)|Word(b)*257u;
            }
            PPixel::State pack{};
            pack.ctr=1;
            assert(packing.run(PPixel::Pack,v,mem,0,sizeof mem,pages,pack,false));
            assert(v[10]==x && v[0]==doubled>>32 && v[11]==Word(doubled));
            assert(pack.result==doubled && !pack.ctr);
            assert(v[1]==0 && v[9]==0 && v[12]==16128);
        }
        PPackedBatch batch;
        // Independent scalar reference, including the delayed first
        // payload, raw final FPR, full dirty ranges and both canaries.
        for (unsigned i=0;i<4096;i++) {
            uint8_t ram[8192]={}, video[8192], expected[8192];
            memset(video,0x7b,sizeof video); memcpy(expected,video,sizeof video);
            Word v[32]={}, ref[32]={}, pending=0, decoded=0;
            v[3]=4092; v[5]=16384+4080; v[31]=16384+4600; v[12]=6000;
            memcpy(ref,v,sizeof v);
            PPixel::State state{};
            state.frame=16384; state.display=video; state.length=sizeof video;
            state.previous=(uint64_t(rand())<<32)|rand();
            state.ctr=2+rand()%31;
            unsigned limit=i%2?16:8, n=state.ctr<limit?state.ctr:limit;
            Word count=state.ctr;
            uint64_t data=state.previous;
            for (unsigned j=0;j<n;j++) {
                uint64_t be=__builtin_bswap64(data);
                memcpy(expected+4088+j*8,&be,8); memcpy(expected+4608+j*8,&be,8);
                data=0; ref[10]=0;
                for (unsigned k=0;k<4;k++) {
                    uint8_t c=ram[4096+j*4+k]=rand();
                    ref[10]=(ref[10]<<8)|c;
                    data=(data<<16)|Word(c)*257u;
                }
                ref[0]=data>>32; ref[11]=Word(data);
            }
            ref[3]+=4*n; ref[5]+=8*n; ref[31]+=8*n;
            PPackedBatch::Scratch check;
            auto run=[&](bool verify) {
                return batch.run(v,ram,0,sizeof ram,&decoded,state,&pending,limit,verify?&check:nullptr);
            };
            pending=1; assert(!run(false)); pending=0;
            decoded=1u<<5; assert(!run(false)); decoded=0;
            v[12]=4096; assert(!run(false)); v[12]=6000;
            v[31]=v[5]+8; assert(!run(false)); v[31]=16384+4600;
            v[3]=8184; assert(!run(false)); v[3]=4092;
            state.length=4608+8*n-1; assert(!run(false)); state.length=sizeof video;
            assert(state.ctr==count && !v[10] && video[4088]==0x7b && !ram[6000]);
            bool shadow=i&2;
            assert(run(shadow)==n && !memcmp(v,ref,sizeof v));
            assert(state.ctr==count-n && state.result==data);
            uint64_t be=__builtin_bswap64(data);
            if (shadow) {
                assert(video[4088]==0x7b && !ram[6000]);
                memcpy(video,expected,sizeof video); memcpy(ram+6000,&be,8);
                assert(batch.matches(ram,0,state,check,n));
                check.bottom[8*n-1]^=1;
                assert(!batch.matches(ram,0,state,check,n));
            } else {
                assert(!memcmp(video,expected,sizeof video) && !memcmp(ram+6000,&be,8));
            }
        }
        PPixel eight;
        for (unsigned n=0;n<10000;n++) {
            Word v[32]={}, expected[8];
            v[11]=4096; v[10]=8192; v[12]=15000;
            for (unsigned j=4;j<=9;j++) v[j]=rand();
            Word x=v[9], count=v[7];
            for (unsigned j=0;j<8;j++) {
                Word coord=x+(j>=4?v[4]:0)+(j%4==1?v[8]:j%4==2?v[6]:j%4==3?v[5]:0);
                expected[j]=mem[8192+mem[4096+(coord>>25)]];
            }
            assert(eight.run(PPixel::Eight,v,mem,0,sizeof mem,pages,s,false));
            assert(v[9]==x+2*v[4] && v[7]==count-8 && s.carry==(count>=8));
            assert(v[12]==17560);
            for (unsigned j=0;j<8;j++) assert(v[PPixel::colour(j)]==expected[j]);
            s.commit(mem,0,false);
            assert(s.matches(mem,0,false));
            for (unsigned j=0;j<8;j++) {
                assert(mem[17560+320*j]==expected[j]);
                mem[17560+320*j]^=1;
                assert(!s.matches(mem,0,false));
                mem[17560+320*j]^=1;
            }
        }
        {
            Word v[32]={};
            v[11]=4096; v[10]=8192;
            auto column=[&](Word first,Word decoded) {
                v[12]=first-2560;
                Word before[32];
                memcpy(before,v,sizeof v);
                bool ok=eight.run(PPixel::Eight,v,mem,0,sizeof mem,&decoded,s,false);
                if (!ok) assert(!memcmp(before,v,sizeof v));
                return ok;
            };
            assert(!column(16383,1u<<3));
            assert(!column(16383,1u<<4));
            assert(column(16383,1u<<5));
            assert(!column(4095,0));
            assert(column(4096,0));
            assert(column(sizeof mem-2241,0));
            assert(!column(sizeof mem-2240,0));
            assert(!column(0xfffffff0u,0));
        }
        PPixel col,affine;
        regs[8]=8192; regs[9]=17680; regs[31]=4096; regs[7]=0;
        s.cr=0xabcdef; s.ctr=1;
        assert(col.run(PPixel::Column,regs,mem,0,sizeof mem,pages,s,true));
        assert(regs[4]==mem[8192] && regs[5]==mem[4096+mem[8192]]);
        assert(regs[7]==~0u && regs[8]==8193 && regs[9]==18000);
        assert(s.cr==0x30abcdef && !s.carry && s.ctr==1);
        regs[7]=18000; regs[9]=4096; regs[31]=1;
        regs[3]=0xffff1234; regs[4]=0xfffe0000; regs[6]=8200;
        regs[10]=6; regs[11]=65536; regs[12]=2;
        assert(affine.run(PPixel::Affine,regs,mem,0,sizeof mem,pages,s,false));
        assert(s.carry && s.ctr==0 && regs[8]==0xfffffffe && regs[7]==18001);
        assert(regs[3]==0x1234 && regs[4]==0xfffe0002 && regs[0]==mem[4096+mem[8192]]);
        PPixel pair;
        regs[6]=1; regs[3]=2; regs[7]=8192; regs[4]=4096;
        regs[8]=19000; regs[9]=4; regs[10]=0;
        s.carry=1; s.ctr=1;
        assert(pair.run(PPixel::Pair,regs,mem,0,sizeof mem,pages,s,false));
        assert(regs[0]==mem[4096+mem[8195]] && regs[6]==5 && regs[8]==19008);
        assert(s.values[0]==mem[4096+mem[8193]] && !s.ctr && s.carry);
        s.commit(mem,0,false);
        assert(s.matches(mem,0,false));
        regs[8]=8195; // first store aliases second source
        assert(!pair.run(PPixel::Pair,regs,mem,0,sizeof mem,pages,s,false));
        regs[8]=8192; regs[6]=10000; regs[1]=12000;
        regs[4]=0xabcd; s.cr=0xabcdef;
        memset(mem+12032,0,4); mem[12035]=1;
        assert(advance.run(PPixel::Advance,regs,mem,0,sizeof mem,pages,s,true));
        assert(regs[6]==10004 && !regs[0] && s.carry && s.cr==0x30abcdef);
        s.commit(mem,0,true);
        assert(s.matches(mem,0,true));
        pages[0]=1u<<2;
        assert(!advance.run(PPixel::Advance,regs,mem,0,sizeof mem,pages,s,true));
        pages[0]=0; regs[8]=regs[6];
        assert(!advance.run(PPixel::Advance,regs,mem,0,sizeof mem,pages,s,false));
    }
    {
        Insn head[]={{0x7c64282e},{0x7cc61a14},{0x48000008}};
        Insn tail[]={{0x7c64282e},{0x7cc63a78},{0x7cc641d6},{0x38c60001},{0x4bffffe0}};
        PBlock a,b;
        for (unsigned i=0;i<33;i++) {
            a.ready(head,3,false,10);
            b.ready(tail,5,false,11);
        }
        PPair pair;
        assert(!pair.ready(a,b,100,120)); // incorrect edge
        assert(pair.ready(a,b,100,116));
        assert(pair.saved[2*PPair::laps]>0 && !pair.saved[1]);
        Word flags=1, regs[32]={};
        assert(pair.run(regs,&flags,nullptr,nullptr)==0);
        flags=0;
        for (unsigned j=0;j<10000;j++) {
            Word x=rand(), y=rand(), input=regs[6]=rand(), ar=__builtin_bswap32(x), br=__builtin_bswap32(y);
            regs[7]=4; regs[8]=3;
            for (unsigned i=0;i<PPair::laps;i++) input=((input+x)^4u)*3u+1;
            assert(pair.run(regs,&flags,(uint8_t*)&ar,(uint8_t*)&br)==2*PPair::laps);
            assert(regs[3]==y && regs[6]==input);
        }
        Insn mid[]={{0x7c64282e},{0x7cc63a78},{0x7cc641d6},{0x38c60001},{0x48000008}};
        Insn end[]={{0x7c64282e},{0x38c60000},{0x4bffffd0}};
        PBlock m,c;
        for (unsigned j=0;j<33;j++) {
            m.ready(mid,5,false,20);
            c.ready(end,3,false,21);
        }
        PPair cycle;
        assert(cycle.ready(a,m,100,116,&c,140));
        Word ar=__builtin_bswap32(3u), br=0, cr=__builtin_bswap32(12u);
        Word ref=regs[6]=3;
        for (unsigned i=0;i<PPair::laps;i++) ref=((ref+3)^4u)*3u+1;
        assert(cycle.run(regs,&flags,(uint8_t*)&ar,(uint8_t*)&br,(uint8_t*)&cr)==3*PPair::laps);
        assert(regs[6]==ref && regs[3]==12);
        c.matched++;
        assert(!cycle.ready(a,m,100,116,&c,140));
        assert(b.ready(tail,5,false,12));
        assert(!pair.ready(a,b,100,116)); // replaced descriptor
        PPair other;
        b.modified|=1u<<4;
        assert(!other.ready(a,b,100,116)); // writes head address
        b.modified=0;
        b.ops[4]|=1;
        assert(!other.ready(a,b,100,116)); // link register side effect
    }
    Insn code[]={{0x80640000},{0x3883ffff},{0x7ca41a14},{0x7cc521d6},{0x4bfffff1}};
    PBlock p;
    bool ok;
    Word g[32]={}, lr=0;
    for (int i=0;i<32;i++) p.ready(code,5);
    assert(p.n==5 && p.branch && !p.stable_address);
    g[4]=0x11001;
    p.run(400,g,lr,ram,0x10000,sizeof ram,ok);
    assert(!ok && lr==0 && g[3]==0);
    for (int i=0;i<100000;i++) {
        Word x=rand();
        for (int j=0;j<4;j++) ram[4096+j]=x>>(24-8*j);
        g[4]=0x11000;
        assert(p.run(400,g,lr,ram,0x10000,sizeof ram,ok)==400);
        assert(ok && lr==420 && g[3]==x && g[4]==x-1 &&
            g[5]==x+x-1 && g[6]==g[5]*g[4]);
    }
    code[0].opcode++;
    assert(!p.ready(code,5));
    Insn batch[]={{0x80640000},{0x80a40004},{0x48000008}};
    PBlock multi;
    for (int i=0;i<32;i++) multi.ready(batch,3);
    assert(multi.loads==2 && multi.branch);
    g[4]=0x11000;
    g[3]=42;
    multi.run(100,g,lr,ram,0x10000,sizeof ram,ok);
    assert(!ok && g[3]==42);
    alignas(4) uint8_t pair[4104]={};
    pair[4099]=7; pair[4100]=9;
    assert(multi.run(100,g,lr,pair,0x10000,sizeof pair,ok)==116);
    assert(ok && g[3]==7 && g[5]==0x09000000);
    batch[0].opcode=0x80840000; // overwrites the base
    PBlock hazard;
    for (int i=0;i<64;i++) assert(!hazard.ready(batch,3));
    for (unsigned math : {0xd081,0x9081}) {
        MBlock longer;
        unsigned loop[]={0x2030,0x28fc,math,0xb580,0x4840,0x4840,0x4a80,0x66f0};
        for (int i=0;i<32;i++) longer.ready([&](unsigned j){return loop[j];});
        assert(longer.count()==7 && longer.extended);
        f[8]=4096;
        f[2]=4;
        assert(longer.address(f)==4096);
        for (int i=0;i<100000;i++) {
            Word a=rand(), b=f[1]=rand(), x=0;
            for (int j=0;j<4;j++) pair[4096+j]=a>>(24-8*j);
            Word expect=(math==0xd081?a+b:a-b)^4;
            Word delta=longer.run(f,pair+4096,nz,&x);
            assert(nz==expect && f[0]==expect && delta==(expect?0:16));
            assert(x==(math==0xd081?(a+b<a):(a<b)));
        }
        loop[1]=0x29fc;
        assert(!longer.ready([&](unsigned j){return loop[j];}));
    }
    // lwzx/lbzx, add, xor, and, subf, mullw, addi, or, backward b
    for (Word first : {0x7c64282eu,0x7c6428aeu}) {
        Insn seq[]={{first},{0x7cc33a14},{0x7cc84278},{0x7d094838},
                    {0x7d493050},{0x7d6a39d6},{0x398b0001},{0x7d8d6378},{0x4bffffe0}};
        PBlock group;
        for (int i=0;i<32;i++) group.ready(seq,9);
        assert(group.n==9 && group.stable_address);
        for (int i=0;i<100000;i++) {
            Word a=rand(), b=g[7]=rand(), c=g[8]=rand(), d=g[9]=rand();
            for (int j=0;j<4;j++) pair[4096+j]=a>>(24-8*j);
            g[4]=4096; g[5]=0;
            if (first&128) a>>=24;
            assert(group.run(100,g,lr,pair,0,sizeof pair,ok)==100 && ok);
            assert(g[3]==a && g[13]==((a+b)-(((a+b)^c)&d))*b+1);
        }
    }
    // Unary arithmetic including aliased registers. Reserved encodings
    // and forms that update CR/XER must fall through to the interpreter.
    for (Word xo: {208u,1844u,1908u}) for (Word dst: {3u,6u}) {
        Word op=0x7c000000u|xo|(xo==208?(dst<<21)|(3u<<16):(3u<<21)|(dst<<16));
        assert(PBlock::unary_integer(op));
        assert(!PBlock::unary_integer(op|1) && !PBlock::unary_integer(op|2048));
        Insn seq[]={{0x7c64282e},{op},{0x48000004}};
        PBlock unary;
        for (int j=0;j<32;j++) unary.ready(seq,3);
        assert(unary.n==3);
        for (unsigned j=0;j<65536;j++) {
            Word a=j<2?j<<31:rand();
            g[4]=4096; g[5]=0;
            for (unsigned i=0;i<4;i++) ram[4096+i]=a>>(24-i*8);
            assert(unary.run(100,g,lr,ram,0,sizeof ram,ok)==112 && ok);
            assert(g[dst]==(xo==208?0u-a:xo==1844?Word(int16_t(a)):Word(int8_t(a))));
        }
    }
    // D-form loads with a negative displacement. Exhaust both signed
    // and unsigned interpretations and exercise the final bytes of RAM.
    for (Word k: {34u,40u,42u}) {
        Insn seq[]={{(k<<26)|0x64fffe},{0x38830001},{0x48000004}};
        PBlock load;
        for (int j=0;j<32;j++) load.ready(seq,3);
        assert(load.n==3 && !load.stable_address);
        for (Word i=0;i<65536;i++) {
            g[4]=4100;
            ram[4098]=i>>8; ram[4099]=i;
            Word value=k==34?i>>8:k==40?i:Word(int16_t(i));
            assert(load.run(100,g,lr,ram,0,sizeof ram,ok)==112 && ok);
            assert(g[3]==value && g[4]==value+1);
        }
        for (Word addr: {4095u,4099u,4100u}) {
            g[4]=addr+2;
            load.run(100,g,lr,ram,0,sizeof ram,ok);
            assert(ok==(k==34 && addr==4099));
            if (!ok) assert(g[4]==addr+2);
        }
    }
    for (Word xo: {558u,686u}) {
        Insn seq[]={{0x7c642800|xo},{0x38830001},{0x48000004}};
        PBlock half;
        for (int i=0;i<32;i++) half.ready(seq,3);
        assert(half.n==3 && !half.stable_address);
        for (Word i=0;i<65536;i++) {
            g[4]=4096; g[5]=2;
            ram[4098]=i>>8; ram[4099]=i;
            Word value=xo==558?i:Word(int16_t(i));
            assert(half.run(100,g,lr,ram,0,sizeof ram,ok)==112 && ok);
            assert(g[3]==value && g[4]==value+1);
        }
        for (Word offset: {1u,3u,4u}) {
            g[4]=4096; g[5]=offset;
            assert(half.run(100,g,lr,ram,0,sizeof ram,ok)==100 && !ok && g[4]==4096);
        }
    }
    for (unsigned length=1;length<=5;length++) {
        MBlock pack;
        unsigned ops[10]={};
        for (unsigned i=0;i<length;i++) {
            ops[i*2]=0xe19a;
            ops[i*2+1]=0x1404+i%2;
        }
        auto read=[&](unsigned i){ assert(i<10); return ops[i]; };
        for (int i=0;i<32;i++) pack.ready(read);
        assert(pack.n==2*length);
        for (unsigned j=0;j<20000;j++) {
            Word v=f[2]=rand(), x=1, vc=3;
            f[4]=rand(); f[5]=rand();
            for (unsigned i=0;i<length;i++) v=v<<8|(f[4+i%2]&255);
            assert(pack.run(f,nullptr,nz,&x,&vc)==4*length);
            assert(f[2]==v && nz==Word(int8_t(v)) && x==1 && !vc);
        }
        ops[1]=0x1402;
        assert(!pack.ready(read));
    }
    for (unsigned branch: {0x6606u,0x67f8u}) {
        MBlock packed;
        unsigned ops[]={0xe199,0x1204,0xe199,0x1204,0x4a85,branch};
        for (int i=0;i<32;i++) packed.ready([&](unsigned j){return ops[j];});
        assert(packed.n==6);
        for (Word t: {0u,1u,0x80000000u}) {
            f[5]=t;f[4]=0xdf;f[1]=0x12345678;
            Word delta=packed.run(f,nullptr,nz);
            assert(f[1]==0x5678dfdf && nz==t);
            assert(delta==12+((branch==0x6606?!!t:!t)?int8_t(branch):0));
        }
    }
    for (Word k: {20u,21u}) for (unsigned j=0;j<1024;j++) {
        unsigned mb=j>>5, me=j&31, shift=rand()&31, src=j&1?3:6;
        Word op=k<<26|src<<21|6<<16|shift<<11|mb<<6|me<<1;
        Insn seq[]={{0x7c64282e},{op},{0x48000004}};
        PBlock rot;
        for (int i=0;i<32;i++) rot.ready(seq,3);
        assert(rot.n==3);
        Word mask=0;
        for (unsigned i=mb;;i=(i+1)%32) {
            mask|=Word(1)<<(31-i);
            if (i==me) break;
        }
        for (int i=0;i<32;i++) {
            Word a=rand(), b=g[6]=rand(), v=src==3?a:b;
            for (int t=0;t<4;t++) ram[4096+t]=a>>(24-8*t);
            g[4]=4096;g[5]=0;
            Word r=(v<<shift)|(v>>((32-shift)&31));
            assert(rot.run(100,g,lr,ram,0,sizeof ram,ok)==112 && ok);
            assert(g[6]==((r&mask)|(k==20?b&~mask:0)));
        }
        seq[1].opcode|=1;
        assert(!rot.ready(seq,3));
        PBlock record;
        for (int i=0;i<32;i++) assert(!record.ready(seq,3));
    }
    // An early LWZU and later dependent LBZX must both be safe before
    // the updated base or any arithmetic result is visible to the guest.
    for (Word xo: {48u,1072u}) {
        Insn code[]={{0x7c642a14}, // add r3,r4,r5
                     {0x84c7fffc}, // lwzu r6,-4(r7)
                     {0x7cc84800|xo}, // slw/srw r8,r6,r9
                     {0x7d4358ae}, // lbzx r10,r3,r11
                     {0x396a0001}, // addi r11,r10,1
                     {0x48000004}};
        PBlock mix;
        for (int i=0;i<32;i++) mix.ready(code,6);
        assert(mix.guarded && mix.n==6 && mix.loads==2 && !mix.stable_address);
        for (unsigned i=0;i<100000;i++) {
            Word x=rand(), shift=g[9]=rand();
            for (int j=0;j<4;j++) ram[4096+j]=x>>(24-8*j);
            g[4]=0x10000;g[5]=4096;g[7]=0x11004;g[11]=i&3;
            assert(mix.run(100,g,lr,ram,0x10000,sizeof ram,ok)==124 && ok);
            Word v=shift&32?0:xo==48?x<<(shift&31):x>>(shift&31);
            assert(g[3]==0x11000 && g[6]==x && g[7]==0x11000 && g[8]==v);
            assert(g[10]==ram[4096+(i&3)] && g[11]==g[10]+1);
        }
        for (Word bad: {0u,1u,2u,3u}) {
            g[7]=bad==0?0x11005:bad==1?0x11000:0x11004;
            g[11]=bad==2?4:bad==3?~Word(0):1;
            Word saved[32], link=lr;
            memcpy(saved,g,sizeof g);
            assert(mix.run(100,g,lr,ram,0x10000,sizeof ram,ok)==100 && !ok);
            assert(!memcmp(saved,g,sizeof g) && link==lr);
        }
    }
    for (Word xo: {302u,366u,430u,494u}) {
        Insn code[]={{0x7c642a14},{0x7cc74000u|xo},{0x48000004}};
        PBlock st;
        for(int i=0;i<32;i++) st.ready(code,3);
        PBlock::Store pending{};
        assert(st.store_width && st.n==3 && !st.stable_address);
        for(unsigned i=0;i<4096;i++) {
            g[6]=rand();g[7]=4096;g[8]=st.store_width==1?i%4:0;
            Word addr=g[7]+g[8];
            assert(st.run(100,g,lr,ram,0,sizeof ram,ok,nullptr,&pending)==112 && ok);
            assert(g[7]==((xo&64)?addr:4096) && pending.offset==addr);
            pending.commit(ram,st.store_width);
            assert(pending.matches(ram,st.store_width) && ram[addr]==uint8_t(g[6]>>(st.store_width==4?24:0)));
        }
        for(Word off: {4u,0xfffffffcu,1u}) {
            if(off==1 && st.store_width==1) continue;
            g[3]=555;g[7]=4096;g[8]=off;
            assert(st.run(100,g,lr,ram,0,sizeof ram,ok,nullptr,&pending)==100 && !ok);
            assert(g[3]==555 && g[7]==4096);
        }
    }
    for (Word bo: {0u,2u,4u,8u,10u,12u,16u,18u,20u}) {
        for (unsigned bi=0;bi<32;bi++) for (Word mode=0;mode<4;mode++) {
            Word br=0x4000fff8|(bo<<21)|(bi<<16)|mode;
            Insn ops[]={{0x7c64282e},{0x38c30001},{br}};
            PBlock branch;
            for(int i=0;i<32;i++) branch.ready(ops,3);
            assert(branch.conditional && !branch.stable_address);
            for (Word c: {0u,1u,2u}) for (Word flag: {0u,1u}) {
                g[4]=4096;g[5]=0;
                Word count=c, link=999;
                Word next=branch.run(100,g,link,ram,0,sizeof ram,ok,nullptr,nullptr,&count,flag<<(31-bi));
                bool take=((bo&4) || (bo&2?c==1:c!=1)) && ((bo&16) || (bo&8?flag:!flag));
                assert(ok && next==(take?(mode&2?Word(-8):100u):112u));
                assert(count==(bo&4?c:c-1) && link==(mode&1?112u:999u));
            }
        }
    }
    for (unsigned scale=0;scale<4;scale++) for (unsigned full: {0u,0x800u}) {
        unsigned code[]={0x3030,0x20feu|full|(scale<<9),0x51c9,0xfffa};
        auto read=[&](unsigned i){return code[i];};
        MBlock block;
        for (unsigned i=0;i<32;i++) block.ready(read,true);
        assert(block.n==4 && block.ready(read,false)==(scale==0));
        f[2]=full?0xfffffffe:0xabcdfffe;
        f[8]=4100+(2<<scale);
        assert(block.operand(ram,0,sizeof ram,f)==ram+4098);
        code[1]|=0x100;
        MBlock indirect;
        for (unsigned i=0;i<64;i++) assert(!indirect.ready(read,true));
    }
    for (unsigned op: {0x1028u,0x2028u,0x3028u}) {
        unsigned code[]={op,0xfffc,0x51c9,0xfffa};
        MBlock disp;
        for (int i=0;i<32;i++) disp.ready([&](unsigned j){return code[j];});
        f[8]=4100; f[0]=0x12345678; f[1]=1;
        assert(disp.n==4 && disp.operand(ram,0,sizeof ram,f)==ram+4096);
        ram[4096]=0x80; ram[4097]=1; ram[4098]=2; ram[4099]=3;
        assert(disp.run(f,ram+4096,nz)==0 && f[8]==4100);
        assert(f[0]==(op==0x1028?0x12345680u:op==0x2028?0x80010203u:0x12348001u));
    }
    for (unsigned op: {0x3018u,0x301fu,0x3030u}) {
        MBlock loop;
        unsigned code[]={op,0x51c9,0xfffc,0};
        if (op==0x3030) { code[1]=0x2002;code[2]=0x51c9;code[3]=0xfffa; }
        for (int j=0;j<32;j++) loop.ready([&](unsigned i){return code[i];});
        assert(loop.dbra && loop.count()==2);
        for (Word i=0;i<65536;i++) {
            f[0]=0xabcd0000; f[1]=1; f[2]=0xfffe; f[loop.base]=4098;
            ram[4098]=i>>8; ram[4099]=i;
            Word x=1,vc=3;
            auto ptr=loop.operand(ram,0,sizeof ram,f);
            assert(ptr==ram+4098);
            assert(loop.run(f,ptr,nz,&x,&vc)==0);
            assert(f[0]==(0xabcd0000u|i) && nz==Word(int16_t(i)) && x==1 && !vc);
            assert(f[loop.base]==(op==0x3030?4098:4100));
        }
        for (Word addr: {4094u,4097u,4100u}) {
            f[loop.base]=addr;
            assert(!loop.operand(ram,0,sizeof ram,f));
        }
    }
    for (unsigned op: {0x1018u,0x101fu,0x1030u,0x2018u}) {
        MBlock loop;
        unsigned code[]={op,0x51c9,0xfffc,0};
        if(op==0x1030) { code[1]=0x2001;code[2]=0x51c9;code[3]=0xfffa; }
        for(int i=0;i<32;i++) loop.ready([&](unsigned j){return code[j];});
        assert(loop.dbra && loop.count()==2);
        for(unsigned i=0;i<65536;i++) {
            f[0]=0xabcdef01;f[1]=0x12340000|i;f[2]=0xffff;f[loop.base]=4096;
            ram[4096]=0x80;ram[4097]=1;ram[4098]=2;ram[4099]=3;
            Word x=1,vc=3;
            Word next=loop.run(f,loop.operand(ram,0,sizeof ram,f),nz,&x,&vc);
            assert(next==(i?0:2*loop.n) && f[1]==(0x12340000u|uint16_t(i-1)));
            assert(f[0]==(op==0x2018?0x80010203u:0xabcdef80u));
            assert(nz==(op==0x2018?0x80010203u:0xffffff80u) && x==1 && !vc);
            assert(f[loop.base]==4096+(op==0x2018?4:op==0x101f?2:op==0x1030?0:1));
        }
        f[loop.base]=4095;
        assert(!loop.operand(ram,0,sizeof ram,f));
    }
    for (Word op: {0xfc61102au,0xfc611028u,0xfc6100b2u}) {
        Insn code[]={{op},{0xfc801850},{0xfca02210},{0xfcc02910},{0xfce03090},{0x48000004}};
        FBlock fp;
        for (int i=0;i<32;i++) fp.ready(code,6);
        assert(fp.n==5);
        double file[32]={};
        for(int i=0;i<10000;i++) {
            double a=file[1]=int(rand()%4000)-2000,b=file[2]=int(rand()%4000)-2000;
            double e=op==0xfc61102a?a+b:op==0xfc611028?a-b:a*b;
            Word status=0xa0000000;
            assert(fp.run(file,status) && file[3]==e && file[4]==-e);
            assert(file[5]==__builtin_fabs(e) && file[6]==-file[5] && file[7]==file[6]);
            assert(status==(0xa0000000u|(e<0?8u:e>0?4u:__builtin_signbit(e)?18u:2u)<<12));
        }
        Word status=0;
        file[1]=0.25;
        assert(!fp.run(file,status));
        file[1]=1;status=1;
        assert(!fp.run(file,status));
    }
    {
        Insn code[]={{0x7c64282e},{0x7cc61a14},{0x4bfffff8}};
        PBlock chain;
        for(int i=0;i<32;i++) chain.ready(code,3);
        assert(chain.chain);
        Word pending=1;
        g[4]=4096;g[5]=0;g[6]=1;
        assert(!chain.repeat(g,ram+4096,&pending) && g[6]==1);
        pending=0;
        for(int i=0;i<10000;i++) {
            Word x=rand(),v=g[6];
            for(unsigned k=0;k<4;k++) ram[4096+k]=x>>(24-8*k);
            assert(chain.repeat(g,ram+4096,&pending)==31 && g[6]==v+31*x);
        }
    }
    {
        Cost probe;
        LoopFilter filter;
        assert(!filter.revisit(0) && filter.revisit(0));
        assert(!filter.revisit(2) && !filter.revisit(0));
        assert(PBlock::direct_loop(0x4bffffec,6));
        assert(PBlock::direct_loop(0x4200ffec,6));
        assert(!PBlock::direct_loop(0x4bffffed,6));
        assert(!PBlock::direct_loop(0x4bffffec,5));
        assert(!filter.repeated(0,0) && filter.repeated(0,0));
        assert(!filter.repeated(2,0) && !filter.repeated(2,1));
        assert(!Cost::fp_candidate(6) && Cost::fp_candidate(7));
        for(unsigned i=0;i<16;i++) probe.record(99,100);
        assert(!probe.allowed());
        Cost cost;
        for (unsigned i=1;i<=1024;i++) assert(cost.trial()==(i==1024));
        for (unsigned i=1;i<=16;i++) assert(cost.record(30,10)==(i==16));
        for (unsigned i=0;i<65536;i++) assert(!cost.allowed());
        assert(cost.allowed());
        for (unsigned i=0;i<128;i++) assert(!cost.record(10,30));
        assert(cost.allowed() && Cost::now()!=0);
    }
    for (unsigned width: {1u,4u}) {
        Insn code[]={{0x7cc63a14},{0x38c60001},{0x7cc641d6},{0x38c60001},
                     {width==1?0x7cc429aeu:0x7cc4292eu},{0x4200ffec}};
        PBlock st;
        for (int i=0;i<32;i++) st.ready(code,6);
        assert(st.counted_store && st.chain);
        Word pending=0, count=31;
        assert(!st.repeat_store(g,ram+4096,&pending,count));
        for (unsigned i=0;i<10000;i++) {
            count=100;
            Word x=g[6]=rand(), y=g[7]=rand(), z=g[8]=rand();
            for(int j=0;j<31;j++) x=(x+y+1)*z+1;
            assert(st.repeat_store(g,ram+4096,&pending,count)==31);
            assert(g[6]==x && count==69);
            PBlock::Store expected{4096,x};
            assert(expected.matches(ram,width));
        }
        code[4].opcode=0x7cc6292e; // RA aliases an arithmetic result
        PBlock hazard;
        for (int i=0;i<32;i++) hazard.ready(code,6);
        assert(!hazard.counted_store);
    }
    static Word pages[32768]={};
    static uint8_t mem[8192]={};
    uint64_t floats[32]={};
    TransferBlock::Args args;
    for (bool idx: {false,true}) {
        Insn code[]={{idx?0x7c642deeu:0xdc640008u}, // stfdu[x] f3,8(r4)
                     {idx?0x7cc72ceeu:0xccc70008u},{0x48000004}};
        TransferBlock tx;
        for(int i=0;i<32;i++) tx.ready(code,3);
        assert(tx.n==2 && tx.fp_count==2);
        for (unsigned j=0;j<10000;j++) {
            g[4]=g[7]=4096;g[5]=8;
            floats[3]=j?uint64_t(rand())<<32|rand():0x7ff0000000000001ull;
            assert(tx.prepare(args,g,mem,0,sizeof mem,pages,j%2));
            tx.execute(g,floats,args);
            assert(g[4]==4104 && g[7]==4104 && floats[6]==floats[3]);
            if (j%2) {
                assert(!tx.matches(args));
                memcpy(mem+4104,args.refs[0].ptr,8);
                assert(tx.matches(args));
            }
            for (int k=0;k<8;k++) assert(mem[4104+k]==uint8_t(floats[3]>>(56-8*k)));
        }
        g[7]=8184;
        assert(!tx.prepare(args,g,mem,0,sizeof mem,pages,false));
        g[7]=4097;
        assert(!tx.prepare(args,g,mem,0,sizeof mem,pages,false));
        g[7]=4096;pages[0]=2;
        assert(!tx.prepare(args,g,mem,0,sizeof mem,pages,false));
        pages[0]=0;
    }
    {
        Insn code[]={{0x7c0802a6},{0x7d800026},{0xbe81ffd0},{0x90010008},
                     {0x91810004},{0x9421ff90},{0x8122fc14},{0x80690000},{0x4e800020}};
        TransferBlock tx;
        for(int i=0;i<32;i++) tx.ready(code,9);
        assert(tx.prologue && tx.multiple && tx.n==7);
        auto word=[&](unsigned i){Word v;memcpy(&v,mem+i,4);return __builtin_bswap32(v);};
        for (int i=0;i<10000;i++) {
            for(auto &v:g) v=rand();
            Word link=rand(),cr=rand();
            g[1]=7000;g[2]=6000;
            assert(tx.prepare(args,g,mem,0,sizeof mem,pages,false));
            tx.execute(g,floats,args,link,cr);
            assert(g[0]==link && g[12]==cr && g[1]==6888 && word(6888)==7000);
            assert(g[9]==word(4996) && word(7008)==link && word(7004)==cr);
            for(unsigned r=20;r<32;r++) assert(word(7000-4*(32-r))==g[r]);
        }
        g[1]=8200;
        assert(!tx.prepare(args,g,mem,0,sizeof mem,pages,false));
        code[2].opcode++;
        assert(!tx.ready(code,9));
    }
    {
        // LWZU, STFD, OR, RLWIMI, STW and LFD sharing one scratch page.
        Insn code[]={{0x85430004},{0xdc050008},{0x7d405378},{0x5140c22e},
                     {0x900c0000},{0xc82c0000},{0x4e800020}};
        TransferBlock tx;
        for(int i=0;i<32;i++) tx.ready(code,7);
        assert(tx.n==6 && tx.packing);
        for(int i=0;i<10000;i++) {
            Word v=rand();
            for(int j=0;j<4;j++) mem[4100+j]=v>>(24-8*j);
            floats[0]=0x1122334455667788ull;
            g[3]=4096;g[5]=4200;g[12]=4208;
            assert(tx.prepare(args,g,mem,0,sizeof mem,pages,i%2));
            tx.execute(g,floats,args);
            Word expect=(v&0xff0000ff)|((v>>8)&0x00ffff00);
            assert(g[0]==expect && g[3]==4100 && g[10]==v);
            assert(floats[1]==((uint64_t(expect)<<32)|0x55667788u));
        }
    }
    {
        Insn code[]={{0x7cc05430},{0x7c0700ae},{0x7c0400ae},{0x7cc61a14},{0x7c0849ee},{0x4200ffec}};
        PBlock raster;
        for(int i=0;i<32;i++) raster.ready(code,6,true);
        assert(raster.n==4 && !raster.store_width && raster.loads==2);
        for(int i=0;i<10000;i++) {
            Word x=g[6]=rand(), count=g[10]=rand(), step=g[3]=rand();
            g[7]=4096; g[4]=4608;
            Word idx=count&32?0:x>>(count&31);
            if(idx>=4096) g[10]=32,idx=0;
            mem[4096+idx]=91;mem[4608+91]=143;
            assert(raster.run(100,g,lr,mem,0,sizeof mem,ok)==116 && ok);
            // The random source can alias the palette entry just written.
            assert(g[0]==mem[4608+mem[4096+idx]] && g[6]==x+step);
        }
    }
    {
        Insn code[]={{0x7c054814},{0x541f3e7e},{0x7c1f58ae},{0x7fe64814},{0x4e800020}};
        PBlock raster;
        assert(PBlock::raster_entry(code[0].opcode,code[1].opcode));
        for(int i=0;i<32;i++) raster.ready(code,5,true);
        assert(raster.n==4 && raster.writes_carry);
        for(int i=0;i<10000;i++) {
            Word carry=2, a=g[5]=rand(), b=g[9]=Word(rand())<<1, c=g[6]=Word(rand())<<1;
            g[11]=4096;
            Word index=((a+b)>>25)&127;
            mem[4096+index]=179;
            assert(raster.run(100,g,lr,mem,0,sizeof mem,ok,nullptr,nullptr,nullptr,0,&carry)==116 && ok);
            assert(g[0]==179 && g[31]==c+b && carry==Word(c+b<c));
            g[11]=0;carry=2;
            assert(raster.run(100,g,lr,mem,0,sizeof mem,ok,nullptr,nullptr,nullptr,0,&carry)==100 && !ok);
            assert(carry==2 && g[0]==179 && g[31]==c+b);
        }
    }
    {
        // Two texture lookups after LWZU and three shifts. This block
        // exceeds twelve inputs. A late guard must undo all register work.
        Insn code[]={{0x7fdeea14},{0x7cbc19d6},{0x7cdb19d6},{0x7cb42a14},
            {0x7cd53214},{0x849ffffc},{0x7ca0cc30},{0x7cd3bc30},{0x7c03c030},
            {0x7e73d214},{0x7c0398ae},{0x7c0400ae},{0x7c12b1ee},{0x4200ffac}};
        PBlock raster;
        for(int i=0;i<32;i++) raster.ready(code,14,true);
        assert(raster.n==12 && raster.loads==3);
        for(int i=0;i<10000;i++) {
            for(auto &v:g) v=rand();
            g[31]=4100;g[25]=g[23]=26;g[24]=6;g[26]=4120;
            Word x=g[20]+g[28]*g[3],y=g[21]+g[27]*g[3],sum=g[30]+g[29];
            Word u=(x>>26)<<6,v=(y>>26)+g[26];
            if (u+v>=8000) {g[26]-=256;v-=256;}
            mem[u+v]=131;mem[7131]=19;
            Word expected[32];memcpy(expected,g,sizeof expected);
            memset(mem+4096,0,4);
            assert(raster.run(100,g,lr,mem,0,sizeof mem,ok)==100 && !ok);
            assert(!memcmp(g,expected,sizeof expected));
            mem[4098]=7000>>8;mem[4099]=7000&255;
            expected[31]=4096;expected[4]=7000;expected[30]=sum;
            expected[5]=x;expected[6]=y;expected[3]=u;expected[19]=v;
            expected[0]=mem[7000+mem[u+v]];
            assert(raster.run(100,g,lr,mem,0,sizeof mem,ok)==148 && ok);
            assert(!memcmp(g,expected,sizeof expected));
        }
    }
    for (unsigned first=2;first<=28;first++) {
        Insn save[]={{0x7c0802a6},{0xbc01ff80|(first<<21)},{0x4e800020}};
        Insn load[]={{0x80010008},{first%2?0x38210070u:0x30210070u},
                     {0x7c0803a6},{0xb801ff10|(first<<21)},{0x4e800020}};
        TransferBlock out,in;
        assert(TransferBlock::entry(load[0].opcode,load[1].opcode));
        for(int i=0;i<32;i++) {out.ready(save,3);in.ready(load,5);}
        assert(in.epilogue && in.n==4 && in.add_carry==!(first%2) && out.n==2 && in.loads==2);
        for(int i=0;i<500;i++) {
            for (auto &r:g) r=rand();
            g[1]=7004;
            unsigned start=g[1]-128,end=start+4*(32-first);
            mem[start-1]=71;mem[end]=52;
            assert(out.prepare(args,g,mem,0,sizeof mem,pages,false));
            out.execute(g,floats,args);
            assert(mem[start-1]==71 && mem[end]==52);
            Word expected[32];memcpy(expected,g,sizeof expected);
            for (unsigned r=first;r<32;r++) {
                Word word;memcpy(&word,mem+start+(r-first)*4,4);
                assert(__builtin_bswap32(word)==g[r]);
                g[r]=rand();
            }
            expected[1]+=112;
            expected[0]=rand();
            Word link=__builtin_bswap32(expected[0]);
            memcpy(mem+g[1]+8,&link,4);
            assert(in.prepare(args,g,mem,0,sizeof mem,pages,i%2));
            in.execute(g,floats,args);
            assert(!memcmp(g,expected,sizeof expected));
        }
        g[1]=4220;
        assert(!in.prepare(args,g,mem,0,sizeof mem,pages,false));
    }
    {
        Insn code[]={{0x60000000},{0x80010078},{0x30210070},{0x7c0803a6},
                     {0xba41ffc8},{0x4e800020}};
        TransferBlock in;
        for (int i=0;i<32;i++) in.ready(code,6);
        assert(in.n==5 && in.add_carry && in.frame==112);
        g[1]=7000;
        assert(in.prepare(args,g,mem,0,sizeof mem,pages,false));
        in.execute(g,floats,args);
        assert(g[1]==7112);
        code[3].opcode++;
        TransferBlock reject;
        for (int i=0;i<32;i++) assert(!reject.ready(code,6));
    }
    {
        Insn code[]={{0x7c0802a6},{0x90010008},{0x9421ff90},{0x8122fc14},{0x4e800020}};
        TransferBlock tx;
        for(int i=0;i<33;i++) tx.ready(code,5,10);
        assert(tx.matched==10 && tx.frame_only);
        g[1]=7000;g[2]=6000;
        assert(tx.prepare(args,g,mem,0,sizeof mem,pages,false) && !args.cached);
        assert(tx.prepare(args,g,mem,0,sizeof mem,pages,false) && args.cached);
        pages[0]=2;
        assert(!tx.prepare(args,g,mem,0,sizeof mem,pages,false));
        pages[0]=0;
        g[2]=32;
        assert(!tx.prepare(args,g,mem,0,sizeof mem,pages,false));
        g[2]=6000;
        assert(!tx.prepare(args,g,mem,4096,sizeof mem,pages,false));
        assert(!tx.prepare(args,g,mem,0,4096,pages,false));
        assert(tx.prepare(args,g,mem,0,sizeof mem,pages,true) && !args.cached);
        assert(args.refs[1].ptr!=mem+7008);
        code[2].opcode++;
        assert(!tx.ready(code,5,11));
        assert(!tx.ready(code,5));
    }
    {
        Insn code[]={{0x7cc05430},{0x7c0700ae},{0x7c0400ae},{0x7cc61a14},{0x4200fff0}};
        PBlock raster;
        for(int i=0;i<33;i++) raster.ready(code,5,true,100);
        assert(raster.n==5 && raster.branch && raster.conditional && raster.matched==100);
        g[6]=0;g[10]=0;g[3]=4096;g[7]=4096;g[4]=4800;
        mem[4096]=10;mem[4810]=88;
        Word counter=3;
        assert(raster.run(100,g,lr,mem,0,sizeof mem,ok,nullptr,nullptr,&counter)==100 && ok);
        assert(g[0]==88 && g[6]==4096 && counter==2);
        assert(raster.run(100,g,lr,mem,0,sizeof mem,ok,nullptr,nullptr,&counter)==100 && !ok);
        assert(g[0]==88 && g[6]==4096 && counter==2);
        code[2].opcode++;
        assert(!raster.ready(code,5,true,101));
    }
    puts("68K and PPC block tests passed");
}
#endif
