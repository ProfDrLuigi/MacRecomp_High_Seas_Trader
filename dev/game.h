#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>

namespace hst {
using Path = std::filesystem::path;
constexpr int width = 320, height = 200;
constexpr char isoDigest[] = "3d779c1a72c76b0bd5b0fa7e7e40d666304e6923270995e0e918ef4f37b7c2ea";
constexpr auto imageSize = 176996352;
bool installed(const Path& home);
void install(const Path& iso, const Path& home);

class Session {
    struct State;
    std::unique_ptr<State> state;
public:
    explicit Session(const Path& home);
    ~Session();
    bool frame(uint32_t* pixels);
    void pointer(int x, int y, int buttons);
    void key(int ascii);
    bool needsText() const;
    void audio(int16_t* output,int frames);
};
class AudioDevice {
    struct State;
    std::unique_ptr<State> state;
public:
    explicit AudioDevice(Session&);
    ~AudioDevice();
    void pump();
};
}
