#pragma once
#include "sha256_digest.h"
#include "utf8_path.h"
#include <algorithm>
#include <filesystem>
#include <unordered_map>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#endif

// Explicit diagnostics only. No GPU objects or pixel copies survive the write.
// The native trace keeps a bounded set of digests until its journal closes.
namespace NorthlightDiagnosticFiles {
inline constexpr const char* BlobDirectory=".capture-blobs";
inline constexpr const char* ReferenceMagic="NLCREF1\n";
// Large streamed targets can exceed a gigabyte of input per diagnostic.
// Prefer the system SHA-256 implementation for images. The small draw records
// use the in-process hash without acquiring a provider for every file.
class ImageHash {
    NorthlightDigest::Sha256 software;
#ifdef _WIN32
    HCRYPTPROV provider=0;
    HCRYPTHASH hash=0;
#endif
public:
    explicit ImageHash(bool large){
#ifdef _WIN32
        if(large&&CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT|CRYPT_SILENT))
            CryptCreateHash(provider,CALG_SHA_256,0,0,&hash);
#else
        (void)large;
#endif
    }
    ImageHash(const ImageHash&)=delete;
    ImageHash& operator=(const ImageHash&)=delete;
    ~ImageHash(){
#ifdef _WIN32
        if(hash)CryptDestroyHash(hash);
        if(provider)CryptReleaseContext(provider,0);
#endif
    }
    bool update(const void* data,size_t n){
#ifdef _WIN32
        if(hash)return n<=UINT32_MAX&&CryptHashData(hash,static_cast<const BYTE*>(data),DWORD(n),0);
#endif
        software.update(data,n);return true;
    }
    std::string hex(){
#ifdef _WIN32
        if(hash){
            BYTE digest[32];DWORD length=sizeof digest;
            if(!CryptGetHashParam(hash,HP_HASHVAL,digest,&length,0)||length!=sizeof digest)return {};
            const char digits[]="0123456789abcdef";std::string value;value.reserve(64);
            for(auto b:digest){value+=digits[b>>4];value+=digits[b&15];}
            return value;
        }
#endif
        return software.hex();
    }
};
// A compact trace owns its temporary list until the export journal closes.
// Legacy directories and focused draws retain their individual files.
class TraceReferences {
    FILE* file=nullptr;
    unsigned count=0;
    std::filesystem::path temporary,destination;
    std::unordered_map<std::string,uint64_t> published;
public:
    TraceReferences()=default;
    TraceReferences(const TraceReferences&)=delete;
    TraceReferences& operator=(const TraceReferences&)=delete;
    ~TraceReferences(){if(file)std::fclose(file);}
    void begin(const std::string& directory,unsigned capture)noexcept{
        if(file)return;
        try{
            const auto path=NorthlightFiles::pathFromUtf8(directory);
            if(!std::filesystem::is_directory(path/BlobDirectory))return;
            destination=path/("capture-"+std::to_string(capture)+"-native-trace.refs");
            temporary=destination;temporary+=".tmp";
            published.clear();count=0;
            file=NorthlightFiles::open(temporary,"wb");
            if(file)std::fputs("NLCTRACE1\n",file);
        }catch(...){/* Fall back to individual references. */}
    }
    TraceReferences* forRecord(const char* name){
        return file&&std::strncmp(name,"native-trace-",13)==0?this:nullptr;
    }
    const uint64_t* knownSize(const std::string& digest)const{
        const auto prior=published.find(digest);
        return prior==published.end()?nullptr:&prior->second;
    }
    bool publish(const std::filesystem::path& path,const std::string& digest,uint64_t size,bool remember){
        if(!file)return false;
        if(remember&&published.size()<2048)published.emplace(digest,size);
        if(std::fprintf(file,"%s %s %llu\n",NorthlightFiles::pathUtf8(path.filename()).c_str(),digest.c_str(),(unsigned long long)size)<=0)return false;
        ++count;return true;
    }
    bool finish()noexcept{
        if(!file)return true;
        const bool ok=std::fprintf(file,"END %u\n",count)>0&&!std::ferror(file);
        const int closed=std::fclose(file);file=nullptr;
        if(!ok||closed)return false;
        try{std::filesystem::rename(temporary,destination);return true;}
        catch(...){return false;}
    }
};
inline bool enable(const std::string& directory)noexcept{
    try{
        std::error_code error;
        std::filesystem::create_directory(NorthlightFiles::pathFromUtf8(directory)/BlobDirectory,error);
        if(error)return false;
        const auto path=directory+"/CAPTURE-FORMAT.txt";
        FILE* f=NorthlightFiles::open(path.c_str(),"wb");if(!f)return false;
        const char text[]="Northlight compact capture v1\n"
            "Keep this whole folder, including .capture-blobs, when making a ZIP.\n"
            "Binary files contain NLCREF1 references to unique SHA-256 blobs.\n"
            "Native draw trace references are grouped in capture-*-native-trace.refs.\n"
            "Restore ordinary files for existing analysis tools with:\n"
            "python scripts/capture_files.py unpack <session-or-zip> <new-output-folder>\n";
        const bool ok=std::fwrite(text,1,sizeof text-1,f)==sizeof text-1;return std::fclose(f)==0&&ok;
    }catch(...){return false;}
}

// visit supplies borrowed byte spans twice (hash, then write if new), including
// only meaningful image rows, never D3D pitch padding. It must stop on false.
template<class Visit> bool write(const std::string& path,Visit visit,TraceReferences* references=nullptr,bool large=false)noexcept{
    try{
        const auto destination=NorthlightFiles::pathFromUtf8(path);
        const auto blobs=destination.parent_path()/BlobDirectory;
        std::error_code error;
        const bool compact=references||std::filesystem::is_directory(blobs,error);
        if(error&&error!=std::errc::no_such_file_or_directory)return false;
        auto save=[&](const std::filesystem::path& target){
            FILE* f=NorthlightFiles::open(target,"wb");if(!f)return false;
            const bool ok=visit([&](const void* data,size_t size){return std::fwrite(data,1,size,f)==size;});
            return std::fclose(f)==0&&ok;
        };
        if(!compact)return save(destination);
        ImageHash hash(large);uint64_t size=0;
        if(!visit([&](const void* data,size_t count){size+=count;return hash.update(data,count);}))return false;
        const auto digest=hash.hex();if(digest.empty())return false;
        if(references)if(const auto* prior=references->knownSize(digest))
            return *prior==size&&references->publish(destination,digest,size,false);
        const auto blob=blobs/digest;
        error.clear();const bool exists=std::filesystem::exists(blob,error);if(error)return false;
        if(exists){if(std::filesystem::file_size(blob,error)!=size||error)return false;}
        else{
            const auto temporary=blobs/(digest+".tmp");
            if(!save(temporary)){std::filesystem::remove(temporary,error);return false;}
            std::filesystem::rename(temporary,blob,error);
            if(error){std::filesystem::remove(temporary,error);return false;}
        }
        // Publish the reference only after its complete blob exists. A failed
        // reference write makes the caller's export journal incomplete.
        if(references)return references->publish(destination,digest,size,true);
        FILE* f=NorthlightFiles::open(path.c_str(),"wb");if(!f)return false;
        const bool ok=std::fprintf(f,"%s%s %llu\n",ReferenceMagic,digest.c_str(),(unsigned long long)size)>0;
        return std::fclose(f)==0&&ok;
    }catch(...){return false;}
}
inline bool bytes(const std::string& path,const void* data,size_t size,TraceReferences* references=nullptr)noexcept{
    return write(path,[&](auto put){return put(data,size);},references);
}
// GPU strips are borrowed once. Publish a complete image (or compact blob
// reference) only after the final strip has reached disk.
template<class Rows> bool streamImage(const std::string& path,unsigned width,unsigned height,unsigned format,unsigned stride,Rows rows)noexcept{
    try{
        namespace fs=std::filesystem;
        const auto dest=NorthlightFiles::pathFromUtf8(path),blobs=dest.parent_path()/BlobDirectory;
        const bool compact=fs::is_directory(blobs);
        struct Temporary {
            fs::path path;FILE* file=nullptr;
            ~Temporary(){if(file)std::fclose(file);std::error_code ec;fs::remove(path,ec);}
            bool close(){FILE* f=file;file=nullptr;return std::fclose(f)==0;}
        } tmp{NorthlightFiles::pathFromUtf8(path+".part")};
        tmp.file=NorthlightFiles::open(tmp.path,"wb");if(!tmp.file)return false;
        ImageHash hash(compact);uint64_t size=0;
        auto put=[&](const void* p,size_t n){
            if(std::fwrite(p,1,n,tmp.file)!=n)return false;
            if(compact&&!hash.update(p,n))return false;
            size+=n;return true;
        };
        const uint32_t header[]={0x31524746,width,height,format,stride};
        if(!put(header,sizeof header)||!rows(put)||size!=sizeof header+uint64_t(width)*height*stride||!tmp.close())return false;
        if(compact){
            const auto digest=hash.hex();if(digest.empty())return false;
            const auto blob=blobs/digest;
            if(fs::exists(blob)){if(fs::file_size(blob)!=size)return false;}
            else fs::rename(tmp.path,blob);
            tmp.file=NorthlightFiles::open(tmp.path,"wb");
            if(!tmp.file||std::fprintf(tmp.file,"%s%s %llu\n",ReferenceMagic,digest.c_str(),(unsigned long long)size)<=0||!tmp.close())return false;
        }
        fs::rename(tmp.path,dest);return true;
    }catch(...){return false;}
}
inline bool image(const std::string& path,unsigned width,unsigned height,unsigned format,unsigned stride,
                  const void* pixels,size_t pitch)noexcept{
    if(!width||!height||!stride||uint64_t(width)*height*stride>64u*1024u*1024u||
       (pixels&&pitch<size_t(width)*stride))return false;
    const uint32_t header[]={0x31524746,width,height,format,stride};
    return write(path,[&](auto put){
        if(!put(header,sizeof header))return false;
        if(pixels){for(unsigned y=0;y<height;++y)if(!put(static_cast<const char*>(pixels)+size_t(y)*pitch,size_t(width)*stride))return false;}
        else{const unsigned char zero[4096]={};for(uint64_t left=uint64_t(width)*height*stride;left;){
            const auto count=size_t(std::min<uint64_t>(left,sizeof zero));if(!put(zero,count))return false;left-=count;}}
        return true;
    },nullptr,uint64_t(width)*height*stride>=1024*1024);
}
}
