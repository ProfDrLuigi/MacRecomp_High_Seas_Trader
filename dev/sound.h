#pragma once
#include <array>
#include <vector>
#include <cstdint>
#include <mutex>
#include <cstdio>
struct CPU;

class Sound {
    struct Sample {
        unsigned offset=0, size=0, rate=22050, volume=100;
        double cursor=0;
        std::vector<uint8_t> data;
    };
    struct Note {
        uint64_t start,stop;
        double increment,volume;
        uint8_t instrument;
        bool drum;
    };
    static constexpr unsigned rate=48000;
    std::array<Sample,5> samples;
    std::vector<Note> notes;
    std::vector<size_t> active;
    unsigned reserved=0;
    uint64_t position=0, duration=0;
    size_t nextNote=0;
    bool started=false;
    std::mutex guard;
    void sequence(const uint8_t*,size_t);
public:
    bool service(CPU&,const std::array<FILE*,128>&);
    void mix(int16_t* output,int frames);
};
