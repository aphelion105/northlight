#include "renderer_assets.h"
#include "renderer_asset_manifest.h"
#include "backend_loader.h"
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include "resource_array_checks.h"
#include "renderer_shader_catalog.h"
#include "shader_warmup_objects.h"

struct TestShader {
    ULONG refs=0;
    ULONG AddRef(){return ++refs;}
    ULONG Release(){assert(refs);return --refs;}
};
static void checkWarmupObjects(){
    using namespace NorthlightAssets;
    TestShader shader;
    unsigned calls=0;
    const auto create=[&](TestShader** output){
        if(!output)return E_POINTER;
        ++calls;
        *output=&shader;
        shader.AddRef();
        return S_OK;
    };
    const auto* key=data+Shaders[0].offset;
    {
        NorthlightShaderWarmup::Objects<TestShader> device,other;
        for(const auto& item:Shaders)device.track(data+item.offset);
        other.track(key);
        TestShader* draw=nullptr;
        assert(device.request(key,&draw,create)==S_OK&&draw==&shader);
        draw->Release();
        assert(device.warm(key,create)==S_OK&&calls==1);
        assert(device.request(key,nullptr,create)==E_POINTER);
        assert(other.warm(key,[](TestShader**){return E_FAIL;})==E_FAIL);
        assert(other.warm(key,create)==S_OK&&calls==2);
        assert(other.request(key,&draw,create)==S_OK&&calls==2);
        draw->Release();
        // Equal contents at an unregistered address have no immutable lifetime.
        unsigned char dynamic[4];
        std::memcpy(dynamic,key,4);
        assert(device.request(dynamic,&draw,create)==S_OK&&calls==3);
        draw->Release();
        ++dynamic[0];
        assert(device.request(dynamic,&draw,create)==S_OK&&calls==4);
        draw->Release();
        assert(shader.refs==2);
    }
    assert(!shader.refs);
}

static std::string hash(const std::vector<unsigned char>& bytes){
    NorthlightBackendLoader::Sha256 h;h.update(bytes.data(),bytes.size());return h.hex();
}
int main(){
    using namespace NorthlightAssets;
    std::ifstream file("northlight-assets.bin",std::ios::binary);
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(file)),{});
    assert(bytes.size()==PackBytes);
    std::vector<std::uint32_t> decoded;std::string error;
    assert(decode(bytes.data(),bytes.size(),hash(bytes).c_str(),RawBytes,decoded,error));
    std::ofstream("decoded.bin",std::ios::binary).write(reinterpret_cast<const char*>(decoded.data()),RawBytes);
    auto reject=[&](std::vector<unsigned char> bad,std::size_t rawSize,const char* expected=nullptr){
        std::vector<std::uint32_t> kept{0x12345678};
        assert(!decode(bad.data(),bad.size(),expected?expected:hash(bad).c_str(),rawSize,kept,error));
        assert(!error.empty()&&kept==std::vector<std::uint32_t>{0x12345678});
    };
    reject(bytes,RawBytes,"wrong hash");reject(bytes,RawBytes+4);reject(bytes,32u<<20);
    reject({},RawBytes);reject(std::vector<unsigned char>(bytes.begin(),bytes.begin()+8),RawBytes);
    auto bad=bytes;bad.pop_back();reject(bad,RawBytes);
    bad=bytes;bad.push_back(0);reject(bad,RawBytes);
    bad=bytes;bad[8]^=255;reject(bad,RawBytes);
    bad=bytes;bad.back()^=1;reject(bad,RawBytes);
    assert(!initialize("missing-assets.bin",error)&&!data);
    assert(initialize("northlight-assets.bin",error)&&data);
    checkWarmupObjects();
    checkArrays(reinterpret_cast<const unsigned char*>(decoded.data()));
    std::puts("PASS production decoder: exact arrays, malformed inputs, bounded output, missing-file failure");
}
