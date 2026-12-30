#include "cpu.h"
#include "game.h"
#include "sound.h"
#include <filesystem>
#include <map>
#include <fstream>
#include <chrono>
#include <cctype>
#include <memory>
#include <cstdlib>
#include <ctime>
#include <deque>

namespace fs=std::filesystem;
using U=uint32_t;
using Byte=uint8_t;
struct Game {
    CPU c;
    Sound audio;
    fs::path data,save;
    std::array<FILE*,128> files{};
    std::array<U,256> vectors{};
    std::array<Byte,768> palette{};
    U paletteIndex=0,mode=3,scan=0;
    U selector=0x40, heap=0x200000,lowMem=0x4000;
    U clock=0, buttons=0,mouseX=320,mouseY=100;
    bool trace=false;
    U mouseHandler=0;
    std::deque<Byte> keys;
    void pointer(U x,U y,U mask);
    void press(U ascii){if(keys.size()<32)keys.push_back(Byte(ascii));}
    bool advance(){
        if(c.ip==0x172a36&&keys.empty()&&!c.get<4>(0x197e60))return false;
        c.previous=c.ip;
        if(!audio.service(c,files))c.ip=step(c);
        return c.running;
    }
    void start(const fs::path& path,const fs::path& saves){
        data=path;save=saves;
        fs::create_directories(save);
        c.host=this;
        std::ifstream image(data/"image.bin",std::ios::binary);
        if(!image.read(reinterpret_cast<char*>(c.mem.data()),0x1bdf50))throw std::runtime_error("Missing or incomplete game image");
        c.r[4]=0x1bdf50;
        c.bases[0x24]=0x1000;
        c.bases[0x30]=0x2000;
        c.put<2>(0x102c,0x30);
        const char env[]="COMSPEC=C:\\COMMAND.COM\0PATH=C:\\HIGHSEAS\0\0\1\0C:\\HIGHSEAS\\HST.EXE";
        memcpy(c.bytes(0x2000,sizeof env),env,sizeof env);
        c.put<1>(0x1080,0);
        c.put<1>(0x1081,13);
        c.put<4>(0x46c,100);
        c.put<2>(0x410,0x21);
        trace=getenv("HST_TRACE")!=nullptr;
    }
    ~Game(){for(auto f:files)if(f)fclose(f);}
    std::string text(U at){
        std::string s;
        while(s.size()<260){
            auto v=c.get<1>(at++);
            if(!v)break;
            s+=char(v);
        }
        return s;
    }
    std::string file(U at){
        auto name=text(at);
        for(char& v:name){
            if(v=='\\')v='/';
            v=char(std::toupper(static_cast<unsigned char>(v)));
        }
        if(name.size()>1&&name[1]==':')name.erase(0,2);
        while(!name.empty()&&name[0]=='/')name.erase(0,1);
        if(name.rfind("HIGHSEAS/",0)==0)name.erase(0,9);
        if(name.find("..")!=std::string::npos||name.find(':')!=std::string::npos)return {};
        return name;
    }
    void dos(U fn);
    void dpmi(U fn);
    void video(U fn);
    void tick();
    void dump(const fs::path& dest){
        std::ofstream out(dest,std::ios::binary);
        out<<"P6\n320 200\n255\n";
        for(int p=0;p<64000;p++){
            auto index=c.mem[0xa0000+p];
            for(int i=0;i<3;i++)out.put(char(palette[index*3+i]*255/63));
        }
    }
};
[[noreturn]] void CPU::fault(U a)const{
    char message[128];
    snprintf(message,sizeof message,"Memory error %08x at %08x after %08x",a,ip,previous);
    throw std::runtime_error(message);
}
U CPU::unsupported(U addr){
    char message[128];
    snprintf(message,sizeof message,"Untranslated address %08x after %08x",addr,previous);
    throw std::runtime_error(message);
}
void Game::dos(U fn){
    auto& r=c.r;
    auto ax=c.low<2>(0);
    c.setCarry(false);
    auto error=[&](U e){c.setCarry(true);c.putLow<2>(0,e);};
    auto handle=c.low<2>(3);
    FILE* f=handle<files.size()?files[handle]:nullptr;
    switch(fn){
    case 0x00:case 0x4c:c.running=false;return;
    case 0x02:if(trace)fprintf(stderr,"%c",char(r[2]));return;
    case 0x06:case 0x08:case 0x01:
        c.putLow<1>(0,keys.empty()?0:keys.front());if(!keys.empty())keys.pop_front();return;
    case 0x09:if(trace)fprintf(stderr,"%s",text(c.base(3)+r[2]).c_str());return;
    case 0x0b:c.putLow<1>(0,keys.empty()?0:255);return;
    case 0x0e:c.putLow<1>(0,4);return;
    case 0x19:c.putLow<1>(0,2);return;
    case 0x1a:return;
    case 0x25:vectors[ax&255]=r[2];return;
    case 0x2a:case 0x2c:{
        auto time=std::time(nullptr);
        auto local=*std::localtime(&time);
        if(fn==0x2a){
            r[1]=local.tm_year+1900;r[2]=(local.tm_mon+1)*256+local.tm_mday;
            c.putLow<1>(0,local.tm_wday);
        }else{
            r[1]=local.tm_hour*256+local.tm_min;
            r[2]=local.tm_sec*256+clock%100;
        }
        return;
    }
    case 0x30:r[0]=0x1607;r[3]=0;r[1]=0;return;
    case 0x33:c.putLow<1>(2,0);return;
    case 0x35:r[3]=vectors[ax&255];c.seg[0]=0x0f;return;
    case 0x36:r[0]=8;r[1]=0x7000;r[2]=512;r[3]=0x7fff;return;
    case 0x39:case 0x3a:case 0x3b:return;
    case 0x3c:case 0x3d:{
        auto name=file(c.base(3)+r[2]);
        auto target=save/name;
        bool writing=fn==0x3c||(ax&3)!=0;
        if(!writing&&!fs::is_regular_file(target))target=data/name;
        unsigned index=5;
        while(index<files.size()&&files[index])index++;
        if(trace)fprintf(stderr,"open %s %s\n",name.c_str(),writing?"write":"read");
        if(name.empty()||index==files.size()){error(4);return;}
#ifdef _WIN32
        auto fp=_wfopen(target.c_str(),fn==0x3c?L"wb+":writing?L"rb+":L"rb");
#else
        auto fp=fopen(target.c_str(),fn==0x3c?"wb+":writing?"rb+":"rb");
#endif
        if(!fp){error(2);return;}
        files[index]=fp;r[0]=index;return;
    }
    case 0x3e:
        if(!f){error(6);return;}
        fclose(f);files[handle]=nullptr;return;
    case 0x3f:
        if(!f){error(6);return;}
        r[0]=U(fread(c.bytes(c.base(3)+r[2],r[1]),1,r[1],f));return;
    case 0x40:
        if(handle<3){
            if(trace)fwrite(c.bytes(c.base(3)+r[2],r[1]),1,r[1],stderr);
            r[0]=r[1];return;
        }
        if(!f){error(6);return;}
        r[0]=U(fwrite(c.bytes(c.base(3)+r[2],r[1]),1,r[1],f));return;
    case 0x41:{
        auto name=file(c.base(3)+r[2]);
        if(name.empty()||!fs::remove(save/name))error(2);
        return;
    }
    case 0x42:{
        if(!f){error(6);return;}
        auto off=int32_t((r[1]<<16)|c.low<2>(2));
        if(fseek(f,off,ax&3)){error(1);return;}
        U pos=U(ftell(f));
        r[0]=pos&65535;r[2]=pos>>16;return;
    }
    case 0x43:{
        auto name=file(c.base(3)+r[2]);
        if(!fs::exists(data/name)&&!fs::exists(save/name))error(2);else r[1]=0;
        return;
    }
    case 0x44:
        if((ax&255)==0){r[2]=handle<3?0x80:0;return;}
        error(1);return;
    case 0x47:memcpy(c.bytes(c.base(3)+r[6],9),"HIGHSEAS",9);return;
    case 0x4a:if(r[3]>0x200000){error(8);r[3]=0x8000;}return;
    case 0x48:case 0x49:error(8);r[3]=0x8000;return;
    case 0x4e:case 0x4f:error(18);return;
    case 0x51:case 0x62:r[3]=0x24;return;
    case 0x57:r[1]=0;r[2]=0x1e90;return;
    case 0x59:r[0]=2;return;
    case 0x67:return;
    case 0xed:case 0xff:c.putLow<1>(0,0);return;
    default:if(trace)fprintf(stderr,"dos unhandled %04x\n",ax);error(1);
    }
}
void Game::dpmi(U fn){
    auto& r=c.r;
    c.setCarry(false);
    auto selectorBase=[&](){return c.bases[c.low<2>(3)];};
    auto seg=[&](U addr){U n=selector;selector+=8;c.bases[n]=addr;return n;};
    switch(fn){
    case 0:r[0]=seg(0);return;
    case 1:return;
    case 2:r[0]=seg(c.low<2>(3)<<4);return;
    case 3:r[0]=8;return;
    case 6:r[1]=selectorBase()>>16;r[2]=selectorBase()&65535;return;
    case 7:c.bases[c.low<2>(3)]=(r[1]<<16)|c.low<2>(2);return;
    case 8:case 9:return;
    case 0x100:{
        auto p=lowMem;lowMem+=c.low<2>(3)*16;
        r[0]=p>>4;r[2]=seg(p);return;
    }
    case 0x101:return;
    case 0x200:case 0x202:case 0x204:r[1]=0x0f;r[2]=vectors[c.low<1>(3)];return;
    case 0x201:case 0x203:case 0x205:vectors[c.low<1>(3)]=r[2];return;
    case 0x300:{
        U address=c.base(0)+r[7];
        U number=c.low<1>(3);
        U old[8];std::copy_n(r,8,old);
        auto flags=c.flags;
        for(int i=0;i<8;i++)r[7-i]=c.get<4>(address+4*i);
        c.interrupt(number);
        for(int i=0;i<8;i++)c.put<4>(address+4*i,r[7-i]);
        c.put<2>(address+32,c.flags);
        std::copy_n(old,8,r);c.flags=flags;
        return;
    }
    case 0x400:r[0]=0x90;r[3]=5;r[1]=4;r[2]=0x0870;return;
    case 0x500:{
        U p=c.base(0)+r[7];
        for(unsigned n=0;n<12;n++)c.put<4>(p+4*n,n==0?0x2000000:0x2000);
        return;
    }
    case 0x501:{
        auto size=(r[3]<<16)|c.low<2>(1);
        U start=heap;heap+=(size+4095)&~4095u;
        if(heap>CPU::ramSize){c.setCarry(true);r[0]=0x8012;return;}
        r[3]=r[6]=start>>16;r[1]=r[7]=start&65535;return;
    }
    case 0x502:case 0x600:case 0x601:return;
    default:if(trace)fprintf(stderr,"dpmi unhandled %04x\n",fn);c.setCarry(true);r[0]=0x8001;
    }
}
void Game::video(U fn){
    if(fn==0){mode=c.low<1>(0);return;}
    if(fn==0x0f)c.r[0]=mode|0x5000;
    if(fn==0x10&&c.low<1>(0)==0x12){
        U n=c.low<2>(1),b=c.low<2>(3);
        if(b+n<=256)memcpy(palette.data()+3*b,c.bytes(c.base(0)+c.r[2],n*3),n*3);
    }
}
void CPU::interrupt(unsigned number){
    auto& g=*static_cast<Game*>(host);
    if(g.trace&&number!=0x1a&&!(number==0x21&&(high(0)==0x2c||high(0)==0x0b)))fprintf(stderr,"int %02x ax=%04x bx=%08x cx=%08x dx=%08x ip=%x\n",number,low<2>(0),r[3],r[1],r[2],ip);
    switch(number){
    case 0x10:g.video(high(0));break;
    case 0x16:flags|=64;break;
    case 0x1a:r[1]=g.clock>>16;r[2]=g.clock;break;
    case 0x21:g.dos(high(0));break;
    case 0x2f:if(low<2>(0)==0x1500){r[3]=1;r[1]=3;}break;
    case 0x31:g.dpmi(low<2>(0));break;
    case 0x33:switch(low<2>(0)){
        case 0:r[0]=0xffff;r[3]=2;break;
        case 3:r[3]=g.buttons;putLow<2>(1,g.mouseX);putLow<2>(2,g.mouseY);break;
        case 4:g.mouseX=low<2>(1);g.mouseY=low<2>(2);break;
        case 0x0c:g.mouseHandler=r[2];break;
        }break;
    default:if(g.trace)fprintf(stderr,"unhandled interrupt %02x\n",number);
    }
}
U CPU::input(U port){
    auto& g=*static_cast<Game*>(host);
    if(port==0x3da)return (++g.scan&1)?8:0;
    if(port==0x21)return 0;
    if(port==0x60)return 0;
    return 0;
}
void CPU::output(U port,U v){
    auto& g=*static_cast<Game*>(host);
    if(port==0x3c8)g.paletteIndex=3*(v&255);
    if(port==0x3c9)g.palette[g.paletteIndex++%768]=v&63;
}
void Game::pointer(U x,U y,U mask){
    U changed=buttons^mask;
    U event=(mouseX!=x*2||mouseY!=y)?1:0;
    if(changed&1)event|=(mask&1)?2:4;
    if(changed&2)event|=(mask&2)?8:16;
    mouseX=x*2;mouseY=y;buttons=mask;
    if(!event||!mouseHandler)return;
    U regs[8];std::copy_n(c.r,8,regs);
    U flags=c.flags,ip=c.ip,previous=c.previous;
    c.push<4>(c.seg[1]);c.push<4>(ip);
    c.r[0]=event;c.r[3]=buttons;c.r[1]=mouseX;c.r[2]=mouseY;
    c.ip=mouseHandler;
    for(int count=0;c.ip!=ip&&count<1000;count++){
        c.previous=c.ip;c.ip=step(c);
    }
    if(c.ip!=ip)throw std::runtime_error("Mouse handler failed");
    std::copy_n(regs,8,c.r);c.flags=flags;c.previous=previous;
}
void Game::tick(){
    const U before=clock*182/1000;
    clock++;
    U timer=clock*182/1000;
    c.put<4>(0x46c,100+timer);
    if(vectors[0x1c]==0x16862d&&timer!=before)c.put<4>(0x1bc9cc,c.get<4>(0x1bc9cc)+1);
}

namespace hst {
struct Session::State : Game {
    using Clock=std::chrono::steady_clock;
    Clock::time_point last=Clock::now();
    uint64_t millis=0, resume=0;
    bool textEntry=false;
    struct Pointer { int x,y,buttons; };
    std::deque<Pointer> pending;
    uint64_t downUntil=0;
    void runFrame(){
        auto now=Clock::now();
        auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(now-last);
        last+=elapsed;
        millis+=std::min<int64_t>(elapsed.count(),100);
        while(clock<millis/10)tick();
        if(!pending.empty()){
            auto p=pending.front();
            if(p.buttons==buttons||millis>=downUntil||(buttons&&c.get<1>(0x1974cb))){
                pending.pop_front();
                if(p.buttons!=buttons&&p.buttons)downUntil=millis+85;
                pointer(p.x,p.y,p.buttons);
            }
        }
        if(millis<resume)return;
        auto until=now+std::chrono::milliseconds(8);
        for(unsigned n=0;c.running&&n<180000;n++){
            // Watcom delay() uses a CPU-speed calibration loop on DOS.
            if(c.ip==0x171cd0||c.ip==0x17b6a2){
                resume=millis+std::min<U>(c.r[0],30000);
                c.ip=c.pop<4>();
                if(resume>millis)break;
            }
            if(c.ip==0x17b670){c.ip=c.pop<4>();continue;}
            if(!advance())break;
            if((n&1023)==0&&Clock::now()>=until)break;
        }
        textEntry=c.ip==0x172a36&&keys.empty();
    }
};
Session::Session(const Path& home):state(std::make_unique<State>()){
    auto cfg=home/"saves"/"SOUND.CFG";
    fs::create_directories(cfg.parent_path());
    std::ifstream existing(cfg,std::ios::binary);
    const int driver=existing.get();
    existing.close();
    if(driver!=2){
        const char options[]={2,0,1,7,'D'};
        std::ofstream out(cfg,std::ios::binary);
        out.write(options,sizeof options);
    }
    state->start(home/"data",home/"saves");
}
Session::~Session()=default;
void Session::key(int ascii){if(ascii>0&&ascii<128)state->press(ascii);}
bool Session::needsText() const {return state->textEntry;}
void Session::audio(int16_t* output,int frames){state->audio.mix(output,frames);}
void Session::pointer(int x,int y,int buttons){
    State::Pointer p{std::clamp(x,0,width-1),std::clamp(y,0,height-1),buttons&3};
    if(!state->pending.empty()&&state->pending.back().buttons==p.buttons)state->pending.back()=p;
    else state->pending.push_back(p);
}
bool Session::frame(uint32_t* pixels) {
    state->runFrame();
    uint32_t colors[256];
    for(int i=0;i<256;i++){
        auto rgb=&state->palette[i*3];
        colors[i]=0xff000000u|((rgb[0]*255/63)<<16)|((rgb[1]*255/63)<<8)|(rgb[2]*255/63);
    }
    for(int i=0;i<width*height;i++)pixels[i]=colors[state->c.mem[0xa0000+i]];
    return state->c.running;
}
}

#ifdef HST_DIAGNOSTIC
int main(int argc,char** argv){
    if(argc<4)return 2;
    auto game=std::make_unique<Game>();
    auto& c=game->c;
    try{
        game->start(argv[1],argv[2]);
        auto count=std::strtoull(argv[3],nullptr,0);
        auto log=getenv("HST_STEPS");
        auto events=getenv("HST_EVENTS");
        unsigned when=0,x=0,y=0,mask=0;
        auto next=[&](){
            int n=0;
            if(events&&sscanf(events,"%u,%u,%u,%u%n",&when,&x,&y,&mask,&n)==4)events+=n;
            else when=~0u;
        };
        next();
        auto tickRate=std::getenv("HST_TICK")?atoi(std::getenv("HST_TICK")):5000;
        while(c.running&&c.ticks<count){
            if(log&&c.ticks<strtoull(log,nullptr,10))fprintf(stderr,"step %llu %x sp=%x ax=%x bx=%x cx=%x dx=%x es=%x ds=%x\n",(unsigned long long)c.ticks,c.ip,c.r[4],c.r[0],c.r[3],c.r[1],c.r[2],c.seg[0],c.seg[3]);
            game->advance();
            if(++c.ticks%tickRate==0){
                game->tick();
                if(getenv("HST_AUDIO")){
                    int16_t pcm[960];
                    game->audio.mix(pcm,480);
                }
                while(when<=game->clock){
                    if(mask==9)game->press(x);
                    else game->pointer(x,y,mask);
                    next();
                }
            }
        }
    }catch(const std::exception& e){fprintf(stderr,"ERR %s\n",e.what());c.running=false;}
    fprintf(stderr,"Final ip=%x previous=%x sp=%x ticks=%llu mode=%x colors=%u\n",c.ip,c.previous,c.r[4],(unsigned long long)c.ticks,game->mode,game->paletteIndex);
    fprintf(stderr,"eax=%x ebx=%x ecx=%x edx=%x esi=%x edi=%x ebp=%x es=%x ds=%x\n",c.r[0],c.r[3],c.r[1],c.r[2],c.r[6],c.r[7],c.r[5],c.seg[0],c.seg[3]);
    fprintf(stderr,"clock=%u mouse=%x %u %u %u timer=%u stack=",game->clock,game->mouseHandler,game->mouseX,game->mouseY,game->buttons,c.get<4>(0x1bc9cc));
    for(int i=0;i<20;i++)fprintf(stderr,"%x ",c.get<4>(c.r[4]+4*i));
    fprintf(stderr,"\\n");
    if(argc>4)game->dump(argv[4]);
    return c.running?0:1;
}
#endif
