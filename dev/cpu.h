#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

enum class Op {
    ADD, ADC, SUB, SBB, AND, OR, XOR, INC, DEC,
    SHL, SHR, SAR, SHLD, SHRD, ROL, ROR, RCL, RCR,
    IMUL, MUL, IDIV, DIV, MOVS, STOS, SCAS, LODS, CMPS
};

struct CPU {
    static constexpr uint32_t ramSize = 64*1024*1024;
    std::vector<uint8_t> mem = std::vector<uint8_t>(ramSize);
    uint32_t r[8]{}, seg[6]{0x24,0x0f,0x17,0x17,0,0};
    uint32_t ip = 0x172784, flags=0x202, control=1;
    std::array<uint32_t,65536> bases{};
    uint32_t base(int s) const {return bases[uint16_t(seg[s])];}
    uint32_t unsupported(uint32_t addr);
    void interrupt(unsigned number);
    uint32_t input(uint32_t port);
    void output(uint32_t port,uint32_t value);
    bool running=true;
    uint64_t ticks=0;
    uint32_t previous=0;
    void* host=nullptr;

    uint8_t* bytes(uint32_t a, size_t n) {
        if (uint64_t(a)+n>mem.size()) fault(a);
        return mem.data()+a;
    }
    [[noreturn]] void fault(uint32_t a) const;
    template<unsigned N> static constexpr uint32_t mask = N==4 ? 0xffffffffu : (1u<<(N*8))-1;
    template<unsigned N> static constexpr uint32_t msb = 1u<<(N*8-1);
    template<unsigned N> uint32_t get(uint32_t a) {
        static_assert(N==1||N==2||N==4);
        uint32_t v=0;
        std::memcpy(&v,bytes(a,N),N);
        return v;
    }
    template<unsigned N> void put(uint32_t a,uint32_t v) {
        static_assert(N==1||N==2||N==4);
        std::memcpy(bytes(a,N),&v,N);
    }
    template<unsigned N> uint32_t low(int n) const {return r[n]&mask<N>;}
    template<unsigned N> void putLow(int n,uint32_t value) {r[n]=(r[n]&~mask<N>)|(value&mask<N>);}
    uint32_t high(int n) const {return (r[n]>>8)&255;}
    void putHigh(int n,uint32_t v) {r[n]=(r[n]&~0xff00u)|((v&255)<<8);}
    template<unsigned N> static int32_t signedValue(uint32_t v) {
        if constexpr(N==1)return int8_t(v);
        if constexpr(N==2)return int16_t(v);
        return int32_t(v);
    }
    template<unsigned N> void push(uint32_t v) {r[4]-=N;put<N>(r[4],v);}
    template<unsigned N> uint32_t pop() {auto v=get<N>(r[4]);r[4]+=N;return v;}
    void pushAll() {
        auto sp=r[4];
        for(int i=0;i<8;i++)push<4>(i==4?sp:r[i]);
    }
    void popAll() {
        for(int i=7;i>=0;i--)if(i!=4) r[i]=pop<4>();else r[4]+=4;
    }

    bool z()const{return flags&64;}
    bool sign()const{return flags&128;}
    bool carry()const{return flags&1;}
    bool overflow()const{return flags&2048;}
    bool parity()const{return flags&4;}
    void setCarry(bool value) {flags=(flags&~1u)|value;}
    template<unsigned N> void resultFlags(uint32_t v) {
        flags=(flags&~0xc4u)|((v&mask<N>)==0?64:0)|(v&msb<N>?128:0)|(__builtin_parity(v&255)?0:4);
    }
    template<unsigned N,Op O> uint32_t alu(uint32_t x,uint32_t y) {
        x&=mask<N>;y&=mask<N>;
        auto oldCarry=carry();
        uint32_t v;
        flags&=~0x811u;
        if constexpr(O==Op::OR) v=x|y;
        else if constexpr(O==Op::AND) v=x&y;
        else if constexpr(O==Op::XOR) v=x^y;
        else {
            constexpr bool sub=O==Op::SUB||O==Op::DEC||O==Op::SBB;
            uint32_t in=(O==Op::ADC||O==Op::SBB)&&oldCarry;
            uint64_t wide=sub ? uint64_t(x)-y-in : uint64_t(x)+y+in;
            v=uint32_t(wide)&mask<N>;
            bool of=(sub ? (x^y) : ~(x^y)) & (x^v) & msb<N>;
            flags|=(of?0x800:0)|((x^y^v)&16);
            setCarry(O==Op::INC||O==Op::DEC ? oldCarry : wide>mask<N>);
        }
        resultFlags<N>(v);
        return v;
    }
    template<unsigned N,Op O> uint32_t shift(uint32_t x,uint32_t y,uint32_t n=0) {
        constexpr unsigned bits=8*N;
        x&=mask<N>;
        if constexpr(O==Op::SHLD||O==Op::SHRD)n&=31;
        else n=y&31;
        if(!n)return x;
        uint32_t v=x;
        bool cf=false,of=false;
        if constexpr(O==Op::ROL||O==Op::ROR||O==Op::RCL||O==Op::RCR) {
            cf=carry();
            for(unsigned k=0;k<n;k++){
                bool old=cf;
                if constexpr(O==Op::ROL||O==Op::RCL){
                    cf=v&msb<N>;
                    v=((v<<1)|(O==Op::ROL?cf:old))&mask<N>;
                }else{
                    cf=v&1;
                    v=(v>>1)|((O==Op::ROR?cf:old)?msb<N>:0);
                }
            }
            of=O==Op::ROL||O==Op::RCL ? bool(v&msb<N>)!=cf : bool((v^(v<<1))&msb<N>);
        }else{
            if constexpr(O==Op::SHL||O==Op::SHLD){
                cf=n<=bits && ((x>>(bits-n))&1);
                v=(x<<n)&mask<N>;
                if constexpr(O==Op::SHLD)if(n<bits)v|=(y&mask<N>)>>(bits-n);
                of=bool(v&msb<N>)!=cf;
            }else{
                cf=n<=bits && ((x>>(n-1))&1);
                v=O==Op::SAR?uint32_t(signedValue<N>(x)>>n):x>>n;
                if constexpr(O==Op::SHRD)if(n<bits)v|=y<<(bits-n);
                of=O!=Op::SAR&&bool((x^v)&msb<N>);
            }
            resultFlags<N>(v);
        }
        setCarry(cf);
        if(n==1)flags=(flags&~0x800u)|(of?0x800u:0);
        return v&mask<N>;
    }
    template<unsigned N> uint32_t mul(uint32_t x,uint32_t y) {
        auto p=int64_t(signedValue<N>(x))*signedValue<N>(y);
        flags=(flags&~0x801u)|(p!=signedValue<N>(uint32_t(p))?0x801u:0);
        return uint32_t(p);
    }
    template<unsigned N,Op O> void mulDiv(uint32_t y) {
        constexpr unsigned bits=8*N;
        uint64_t x=low<N>(0);
        uint64_t lo,hi;
        if constexpr(O==Op::MUL||O==Op::IMUL){
            auto product=O==Op::IMUL?uint64_t(int64_t(signedValue<N>(x))*signedValue<N>(y)):x*y;
            lo=product&mask<N>;hi=(product>>bits)&mask<N>;
            bool over=O==Op::IMUL?int64_t(product)!=signedValue<N>(lo):hi!=0;
            flags=(flags&~0x801u)|(over?0x801u:0);
        }else{
            if(!y)fault(ip);
            uint64_t dividend=x|((N==1?high(0):uint64_t(low<N>(2)))<<bits);
            if constexpr(O==Op::IDIV){
                auto a=N==4?int64_t(dividend):N==2?int32_t(dividend):int16_t(dividend);
                auto b=signedValue<N>(y);
                if(a==INT64_MIN&&b==-1)fault(ip);
                lo=a/b;hi=a%b;
            }else{lo=dividend/y;hi=dividend%y;}
        }
        putLow<N>(0,lo);
        if constexpr(N==1)putHigh(0,hi);else putLow<N>(2,hi);
    }
    template<unsigned N,Op O> void stringOp(unsigned repeat,int segment) {
        uint32_t n=repeat?r[1]:1;
        int delta=(flags&1024)?-int(N):N;
        if constexpr(O==Op::MOVS) {
            if(delta>0&&n>0){
                auto src=base(segment)+r[6],dst=base(0)+r[7];
                auto len=uint64_t(n)*N;
                std::memmove(bytes(dst,len),bytes(src,len),len);
                r[6]+=len;r[7]+=len;
                if(repeat)r[1]=0;
                return;
            }
        }
        while(n--){
            if constexpr(O==Op::MOVS)put<N>(base(0)+r[7],get<N>(base(segment)+r[6]));
            if constexpr(O==Op::STOS)put<N>(base(0)+r[7],r[0]);
            if constexpr(O==Op::LODS)putLow<N>(0,get<N>(base(segment)+r[6]));
            if constexpr(O==Op::SCAS)alu<N,Op::SUB>(r[0],get<N>(base(0)+r[7]));
            if constexpr(O==Op::CMPS)alu<N,Op::SUB>(get<N>(base(segment)+r[6]),get<N>(base(0)+r[7]));
            if constexpr(O!=Op::LODS)r[7]+=delta;
            if constexpr(O!=Op::STOS&&O!=Op::SCAS)r[6]+=delta;
            if(repeat)r[1]--;
            if constexpr(O==Op::CMPS||O==Op::SCAS)if(repeat&&z()!=(repeat==1))break;
        }
    }

    double fp[8]{};
    unsigned top=0, status=0, fcontrol=0x37f;
    double& st(unsigned i) {return fp[(top+i)&7];}
    void pushFp(double x){top=(top+7)&7;st(0)=x;}
    void popFp(){top=(top+1)&7;}
    void initFp(){top=status=0;fcontrol=0x37f;}
    void compareFp(double x){
        status=(status&~0x4500u)|(std::isunordered(st(0),x)?0x4500u:st(0)==x?0x4000u:st(0)<x?0x100u:0u);
    }
    double roundFp(double x) const {
        switch((fcontrol>>10)&3) {
        case 1:return std::floor(x);
        case 2:return std::ceil(x);
        case 3:return std::trunc(x);
        default:return std::nearbyint(x);
        }
    }
    template<unsigned N> double readFloat(uint32_t a){
        if constexpr(N==4){float v;std::memcpy(&v,bytes(a,4),4);return v;}
        if constexpr(N==8){double v;std::memcpy(&v,bytes(a,8),8);return v;}
        uint64_t m;std::memcpy(&m,bytes(a,8),8);
        unsigned exp=get<2>(a+8);
        return std::ldexp(double(m),(exp&32767)-16383-63)*(exp&32768?-1:1);
    }
    template<unsigned N> void writeFloat(uint32_t a,double value){
        if constexpr(N==4){float v=float(value);std::memcpy(bytes(a,4),&v,4);}
        if constexpr(N==8)std::memcpy(bytes(a,8),&value,8);
        if constexpr(N==10){
            int exp=0;
            auto frac=std::frexp(std::abs(value),&exp);
            auto m=uint64_t(std::ldexp(frac,64));
            std::memcpy(bytes(a,8),&m,8);
            put<2>(a+8,(value<0?32768:0)|(m?exp+16382:0));
        }
    }
    template<unsigned N> double readInt(uint32_t a){
        if constexpr(N==8){int64_t v;std::memcpy(&v,bytes(a,8),8);return double(v);}
        else return signedValue<N>(get<N>(a));
    }
    template<unsigned N> void writeInt(uint32_t a,double x){
        auto v=int64_t(roundFp(x));
        if constexpr(N==8)std::memcpy(bytes(a,8),&v,8);
        else put<N>(a,uint32_t(v));
    }
    void fpState(uint32_t a,bool save){
        if(save){
            put<2>(a,fcontrol);put<2>(a+4,status|(top<<11));
            for(int i=0;i<8;i++)writeFloat<10>(a+28+i*10,st(i));
            initFp();
        }else{
            fcontrol=get<2>(a);status=get<2>(a+4);top=(status>>11)&7;
            for(int i=0;i<8;i++)st(i)=readFloat<10>(a+28+i*10);
        }
    }
};
uint32_t step(CPU&);
