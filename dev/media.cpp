#include "game.h"
#include <fstream>
#include <stdexcept>
#include <vector>
#include <array>
#include <cstring>

#if defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#elif defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#endif

namespace hst {
namespace fs=std::filesystem;
struct Entry { const char* name; uint32_t offset, size; };
#include "media.inc"
static const Entry entries[] = {
#include "entries.inc"
};

#ifndef __ANDROID__
static void verify(std::ifstream& file) {
    std::array<unsigned char,32> digest{};
    std::vector<unsigned char> chunk(1024*1024);
#ifdef __APPLE__
    CC_SHA256_CTX hash;
    CC_SHA256_Init(&hash);
    while(file.read(reinterpret_cast<char*>(chunk.data()),chunk.size()) || file.gcount())
        CC_SHA256_Update(&hash,chunk.data(),CC_LONG(file.gcount()));
    CC_SHA256_Final(digest.data(),&hash);
#elif defined(_WIN32)
    BCRYPT_ALG_HANDLE alg=nullptr;
    BCRYPT_HASH_HANDLE hash=nullptr;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)
        throw std::runtime_error("SHA-256 unavailable");
    bool ok=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)>=0;
    while(ok && (file.read(reinterpret_cast<char*>(chunk.data()),chunk.size()) || file.gcount()))
        ok=BCryptHashData(hash,chunk.data(),ULONG(file.gcount()),0)>=0;
    if(ok)ok=BCryptFinishHash(hash,digest.data(),digest.size(),0)>=0;
    if(hash)BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg,0);
    if(!ok)throw std::runtime_error("Cannot verify disc");
#endif
    const char* digits="0123456789abcdef";
    std::string hex;
    for(auto byte:digest){hex+=digits[byte>>4];hex+=digits[byte&15];}
    if(hex!=isoDigest)throw std::runtime_error("Select the English High Seas Trader 1.1 HST.ISO.");
    file.clear();
}
#endif

// The ISO hash pins the bound LE loader, its two objects and their fixups.
static void unpackProgram(std::ifstream& file,const Path& dest) {
    constexpr uint32_t header=0x28f0c, pages=0x5ce54, table=header+756, records=header+1264;
    constexpr uint32_t bases[]={0x110000,0x190000};
    constexpr uint32_t bytes=0x1bdf50;
    std::vector<uint8_t> raw(0xdabfb), mem(bytes);
    file.seekg(programOffset);
    if(!file.read(reinterpret_cast<char*>(raw.data()),raw.size()))
        throw std::runtime_error("Cannot read program");
    memcpy(mem.data()+bases[0],raw.data()+pages,117*4096);
    memcpy(mem.data()+bases[1],raw.data()+pages+117*4096,8*4096+3495);
    auto read=[&](uint32_t at,unsigned length){
        if(at+length>raw.size())throw std::runtime_error("Invalid relocation");
        uint32_t value=0;
        memcpy(&value,raw.data()+at,length);
        return value;
    };
    for(unsigned page=0;page<126;page++) {
        const auto base=page<117?bases[0]+page*4096:bases[1]+(page-117)*4096;
        auto at=records+read(table+4*page,4), end=records+read(table+4*page+4,4);
        while(at<end){
            unsigned kind=read(at,1), flags=read(at+1,1), object=read(at+4,1);
            auto patch=base+int16_t(read(at+2,2));
            unsigned width=flags?4:2;
            if(object<1||object>2||patch>bytes-4||(kind!=7&&kind!=8))
                throw std::runtime_error("Invalid executable");
            uint32_t value=bases[object-1]+read(at+5,width);
            if(kind==8)value-=patch+4;
            memcpy(mem.data()+patch,&value,4);
            at+=5+width;
        }
    }
    std::ofstream out(dest,std::ios::binary);
    out.write(reinterpret_cast<char*>(mem.data()),mem.size());
    out.close();
    if(!out)throw std::runtime_error("Could not save game image");
}
bool installed(const Path& home) {
    std::error_code ec;
    return fs::file_size(home/"data"/"image.bin",ec)==0x1bdf50 &&
           fs::is_regular_file(home/"data"/"MAP.DAT",ec);
}
void install(const Path& iso,const Path& home) {
    if(installed(home))return;
    if(fs::file_size(iso)!=imageSize)throw std::runtime_error("Select the English High Seas Trader 1.1 HST.ISO.");
    std::ifstream file(iso,std::ios::binary);
    if(!file)throw std::runtime_error("Cannot open HST.ISO");
#ifndef __ANDROID__
    verify(file);
#endif
    fs::create_directories(home);
    const auto temp=home/"importing";
    fs::create_directories(temp);
    std::vector<char> buffer;
    for(auto entry:entries) {
        auto path=temp/entry.name;
        fs::create_directories(path.parent_path());
        buffer.resize(entry.size);
        file.seekg(entry.offset);
        if(!file.read(buffer.data(),buffer.size()))throw std::runtime_error("Unable to read disc");
        std::ofstream out(path,std::ios::binary);
        out.write(buffer.data(),buffer.size());
        out.close();
        if(!out)throw std::runtime_error("Cannot copy game files. Check available disk space.");
    }
    unpackProgram(file,temp/"image.bin");
    fs::rename(temp,home/"data");
}
}
