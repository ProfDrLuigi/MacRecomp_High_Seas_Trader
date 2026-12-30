#include "game.h"
#include <array>
#ifdef __APPLE__
#include <AudioToolbox/AudioToolbox.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#elif defined(__ANDROID__)
#include <aaudio/AAudio.h>
#endif

namespace hst {
struct AudioDevice::State {
    Session& game;
    static constexpr int frames=1024;
    explicit State(Session& session):game(session){}
#ifdef __APPLE__
    AudioQueueRef queue=nullptr;
    static void supply(void* ctx,AudioQueueRef queue,AudioQueueBufferRef buffer) {
        auto& self=*static_cast<State*>(ctx);
        self.game.audio(static_cast<int16_t*>(buffer->mAudioData),frames);
        buffer->mAudioDataByteSize=frames*4;
        AudioQueueEnqueueBuffer(queue,buffer,0,nullptr);
    }
    void start(){
        AudioStreamBasicDescription fmt{};
        fmt.mSampleRate=48000;
        fmt.mFormatID=kAudioFormatLinearPCM;
        fmt.mFormatFlags=kLinearPCMFormatFlagIsSignedInteger|kLinearPCMFormatFlagIsPacked;
        fmt.mBytesPerPacket=fmt.mBytesPerFrame=4;
        fmt.mFramesPerPacket=1;
        fmt.mChannelsPerFrame=2;
        fmt.mBitsPerChannel=16;
        if(AudioQueueNewOutput(&fmt,supply,this,nullptr,nullptr,0,&queue)!=noErr)return;
        for(int i=0;i<3;i++){
            AudioQueueBufferRef buffer=nullptr;
            if(AudioQueueAllocateBuffer(queue,frames*4,&buffer)==noErr)supply(this,queue,buffer);
        }
        AudioQueueStart(queue,nullptr);
    }
    ~State(){if(queue)AudioQueueDispose(queue,true);}
#elif defined(_WIN32)
    HWAVEOUT device=nullptr;
    std::array<std::array<int16_t,frames*2>,4> pcm{};
    std::array<WAVEHDR,4> buffers{};
    void start(){
        WAVEFORMATEX fmt{WAVE_FORMAT_PCM,2,48000,192000,4,16,0};
        if(waveOutOpen(&device,WAVE_MAPPER,&fmt,0,0,CALLBACK_NULL)!=MMSYSERR_NOERROR)return;
        for(int i=0;i<4;i++){
            buffers[i].lpData=reinterpret_cast<char*>(pcm[i].data());
            buffers[i].dwBufferLength=frames*4;
            waveOutPrepareHeader(device,&buffers[i],sizeof(WAVEHDR));
        }
        pump();
    }
    void pump(){
        if(!device)return;
        for(int i=0;i<4;i++){
            if(buffers[i].dwFlags&WHDR_INQUEUE)continue;
            game.audio(pcm[i].data(),frames);
            waveOutWrite(device,&buffers[i],sizeof(WAVEHDR));
        }
    }
    ~State(){
        if(!device)return;
        waveOutReset(device);
        for(auto& buf:buffers)waveOutUnprepareHeader(device,&buf,sizeof buf);
        waveOutClose(device);
    }
#elif defined(__ANDROID__)
    AAudioStream* stream=nullptr;
    static aaudio_data_callback_result_t supply(AAudioStream*,void* ctx,void* data,int32_t count){
        auto& self=*static_cast<State*>(ctx);
        self.game.audio(static_cast<int16_t*>(data),count);
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    void start(){
        AAudioStreamBuilder* builder=nullptr;
        if(AAudio_createStreamBuilder(&builder)!=AAUDIO_OK)return;
        AAudioStreamBuilder_setDirection(builder,AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setUsage(builder,AAUDIO_USAGE_GAME);
        AAudioStreamBuilder_setFormat(builder,AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setChannelCount(builder,2);
        AAudioStreamBuilder_setSampleRate(builder,48000);
        AAudioStreamBuilder_setDataCallback(builder,supply,this);
        auto result=AAudioStreamBuilder_openStream(builder,&stream);
        AAudioStreamBuilder_delete(builder);
        if(result==AAUDIO_OK)AAudioStream_requestStart(stream);
    }
    ~State(){if(stream){AAudioStream_requestStop(stream);AAudioStream_close(stream);}}
#endif
};
AudioDevice::AudioDevice(Session& game):state(std::make_unique<State>(game)){state->start();}
AudioDevice::~AudioDevice()=default;
void AudioDevice::pump(){
#ifdef _WIN32
    state->pump();
#endif
}
}
