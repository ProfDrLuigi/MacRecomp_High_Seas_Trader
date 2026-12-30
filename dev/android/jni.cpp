#include <jni.h>
#include "game.h"
#include <exception>

using namespace hst;
#define METHOD(name) Java_com_profdrluigi_highseastrader_MainActivity_##name
static std::unique_ptr<Session> game;
static std::unique_ptr<AudioDevice> sound;
static Path path(JNIEnv* env,jstring input) {
    auto chars=env->GetStringUTFChars(input,nullptr);
    Path result(chars);
    env->ReleaseStringUTFChars(input,chars);
    return result;
}
static void fail(JNIEnv* env,const std::exception& e) {
    env->ThrowNew(env->FindClass("java/lang/IllegalStateException"),e.what());
}
extern "C" JNIEXPORT jboolean JNICALL METHOD(ready)(JNIEnv* env,jclass,jstring home) {
    return installed(path(env,home));
}
extern "C" JNIEXPORT void JNICALL METHOD(importIso)(JNIEnv* env,jclass,jstring file,jstring home) {
    try{install(path(env,file),path(env,home));}
    catch(const std::exception& e){fail(env,e);}
}
extern "C" JNIEXPORT void JNICALL METHOD(start)(JNIEnv* env,jclass,jstring home) {
    try{sound.reset();game=std::make_unique<Session>(path(env,home));sound=std::make_unique<AudioDevice>(*game);}
    catch(const std::exception& e){fail(env,e);}
}
extern "C" JNIEXPORT void JNICALL METHOD(stop)(JNIEnv*,jclass) {sound.reset();game.reset();}
extern "C" JNIEXPORT void JNICALL METHOD(key)(JNIEnv*,jclass,jint code) {
    if(game)game->key(code);
}
extern "C" JNIEXPORT void JNICALL METHOD(pointer)(JNIEnv* env,jclass,jint x,jint y,jint buttons) {
    try{if(game)game->pointer(x,y,buttons);}
    catch(const std::exception& e){fail(env,e);}
}
extern "C" JNIEXPORT jint JNICALL METHOD(render)(JNIEnv* env,jclass,jintArray output) {
    if(!game)return -1;
    auto pixels=env->GetIntArrayElements(output,nullptr);
    int status=-1;
    try{
        if(game->frame(reinterpret_cast<uint32_t*>(pixels)))status=game->needsText()?1:0;
    } catch(const std::exception& e){fail(env,e);}
    env->ReleaseIntArrayElements(output,pixels,0);
    return status;
}
