#include "game.h"
#include <array>
#include <AudioToolbox/AudioToolbox.h>

namespace hst {
struct AudioDevice::State {
    Session& game;
    static constexpr int frames=1024;
    explicit State(Session& session):game(session){}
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
};
AudioDevice::AudioDevice(Session& game):state(std::make_unique<State>(game)){state->start();}
AudioDevice::~AudioDevice()=default;
}
