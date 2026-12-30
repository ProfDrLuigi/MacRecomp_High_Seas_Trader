#include "sound.h"
#include "cpu.h"
#include <cmath>

namespace {
constexpr unsigned firstSample=0x1c0000;
constexpr unsigned stride=256;
constexpr unsigned sequenceHandle=0x1c1000;

unsigned bigEndian(const uint8_t* p) {
    return unsigned(p[0])<<24u|p[1]<<16u|p[2]<<8u|p[3];
}
}

void Sound::sequence(const uint8_t* bytes,size_t length) {
    notes.clear();
    active.clear();
    nextNote=position=duration=0;
    const auto* end=bytes+length;
    static constexpr uint8_t tag[]={69,86,78,84};
    auto* p=std::search(bytes,end,std::begin(tag),std::end(tag));
    if(end-p<8)return;
    const auto size=bigEndian(p+4);
    p+=8;
    if(size>size_t(end-p))return;
    end=p+size;
    std::array<uint8_t,16> programs{},volume{};
    volume.fill(100);
    uint64_t tick=0;
    // XMIDI uses 120 ticks per second. A note-on includes its duration.
    while(p<end){
        if(*p<128){tick+=*p++;continue;}
        unsigned code=*p++, channel=code&15;
        if(code==255){
            if(end-p<2)break;
            unsigned type=*p++,n=*p++;
            if(type==47||n>unsigned(end-p))break;
            p+=n;
            continue;
        }
        if(code==240||code==247){
            if(p==end)break;
            unsigned n=*p++;
            if(n>unsigned(end-p))break;
            p+=n;
            continue;
        }
        if(p==end)break;
        unsigned a=*p++;
        if(code>>4==12){programs[channel]=a;continue;}
        if(code>>4==13)continue;
        if(p==end)break;
        unsigned b=*p++;
        if(code>>4==11&&a==7)volume[channel]=b;
        if(code>>4!=9)continue;
        unsigned length=0;
        while(p<end){
            unsigned part=*p++;
            length=(length<<7)|(part&127);
            if(part<128)break;
        }
        if(!b)continue;
        double note=440.*std::exp2((double(a)-69)/12.);
        auto start=tick*rate/120;
        auto stop=(tick+length)*rate/120;
        notes.push_back({start,stop,note*6.283185307179586/rate,
                         b*volume[channel]/(127.*127.),programs[channel],channel==9});
        duration=std::max(duration,stop+rate/10);
    }
}

bool Sound::service(CPU& c, const std::array<FILE*,128>& files) {
    auto call=c.ip;
    if(call<0x16cd5c||call>0x170a04)return false;
    switch(call){
    case 0x16cd5c:case 0x16ced8:case 0x16cf6b:case 0x16e173:case 0x16e2cd:
    case 0x16e4ab:case 0x16e518:case 0x16e68b:case 0x16e70d:case 0x16e78f:
    case 0x16e8d6:case 0x16e943:case 0x16e9b9:case 0x16ea2f:case 0x16eb1b:
    case 0x16f192:case 0x16fb41:case 0x16fc9b:case 0x16fd80:case 0x16fded:case 0x16fee6:
    case 0x16ff53:case 0x170214:case 0x1706a1:case 0x170a04:break;
    default:return false;
    }
    std::lock_guard lock(guard);
    auto arg=[&](unsigned n){return c.get<4>(c.r[4]+4*n);};
    unsigned handle=arg(1), result=1;
    if(call==0x16f192)result=~0u;
    else if(call==0x16e2cd){
        result=reserved<samples.size()?firstSample+stride*reserved++:0;
    }else if(call==0x16fc9b){
        result=sequenceHandle;
    }else if(call==0x16fded){
        auto start=arg(2);
        if(start<CPU::ramSize-8){
            auto* file=c.bytes(start,8);
            uint64_t count=uint64_t(bigEndian(file+4))+8;
            if(!memcmp(file,"FORM",4)&&count>=12&&count<=CPU::ramSize-start){
                if(!memcmp(file+8,"XDIR",4)&&count+8<CPU::ramSize-start)
                    count+=8+bigEndian(file+count+4);
                if(count<=CPU::ramSize-start)sequence(file,count);
            }
        }
    }else if(call==0x16fee6)started=true;
    else if(call==0x16ff53||call==0x16fd80)started=false;
    else if(call==0x170214)result=started?4:2;
    else if(call==0x16ced8){
        started=false;
        for(auto& s:samples)s.data.clear();
    }else if(handle>=firstSample&&handle<firstSample+stride*samples.size()){
        auto& sample=samples[(handle-firstSample)/stride];
        switch(call){
        case 0x16e518:sample=Sample{};break;
        case 0x16e68b:
            sample.offset=arg(2);sample.size=arg(3);
            c.put<4>(handle+8,sample.offset);break;
        case 0x16e70d:break;
        case 0x16e943:sample.rate=std::clamp(arg(2),4000u,48000u);break;
        case 0x16e9b9:sample.volume=std::min(arg(2),127u);break;
        case 0x16e78f:{
            sample.cursor=0;
            if(!sample.size){
                auto id=c.get<4>(0x197337);
                if(id<files.size()&&files[id]&&c.get<4>(0x197333)==handle){
                    FILE* f=files[id];
                    fseek(f,0,SEEK_END);
                    long length=ftell(f);
                    rewind(f);
                    if(length>0&&length<2*1024*1024){
                        sample.data.resize(length);
                        sample.data.resize(fread(sample.data.data(),1,length,f));
                    }
                }
            }
            if(sample.size&&sample.size<2*1024*1024){
                auto p=c.bytes(sample.offset,sample.size);
                sample.data.assign(p,p+sample.size);
            }
            break;
        }
        case 0x16e4ab:case 0x16e8d6:sample.data.clear();break;
        case 0x16eb1b:result=sample.data.empty()?2:4;break;
        }
    }else if(call==0x16eb1b)result=2;
    c.r[0]=result;
    c.ip=c.pop<4>();
    return true;
}

void Sound::mix(int16_t* output,int frames){
    std::lock_guard lock(guard);
    for(int i=0;i<frames;i++){
        double value=0;
        for(auto& sample:samples){
            if(sample.data.empty())continue;
            unsigned idx=unsigned(sample.cursor);
            if(idx>=sample.data.size()){
                sample.data.clear();
                continue;
            }
            value+=(sample.data[idx]-128)*sample.volume/25000.;
            sample.cursor+=double(sample.rate)/rate;
        }
        if(started&&duration){
            if(position>=duration){position=0;nextNote=0;active.clear();}
            while(nextNote<notes.size()&&notes[nextNote].start<=position)active.push_back(nextNote++);
            for(auto it=active.begin();it!=active.end();){
                const auto& n=notes[*it];
                if(position>=n.stop+rate/10){it=active.erase(it);continue;}
                double age=double(position-n.start)/rate, phase=n.increment*(position-n.start);
                double env=std::min(1.,age*90);
                if(position>n.stop)env*=1.-double(position-n.stop)*10/rate;
                double signal=std::sin(phase);
                if(n.drum){
                    signal=std::sin(phase*0.25)+std::sin(phase*7.37);
                    env*=std::exp(-age*28);
                }else if(n.instrument<8){
                    signal+=0.24*std::sin(phase*2);
                    env*=std::exp(-age*2.8);
                }else if(n.instrument>=40&&n.instrument<80){
                    signal+=0.32*std::sin(phase*2)+0.15*std::sin(phase*3);
                }
                value+=0.085*n.volume*env*signal;
                ++it;
            }
            position++;
        }
        output[2*i]=output[2*i+1]=int16_t(std::clamp(value,-1.,1.)*32767);
    }
}
