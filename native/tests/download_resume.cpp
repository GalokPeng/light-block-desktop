// Deterministic WinHTTP responses. Real file writes, prefix hashing, verification
// and promotion all use production code. This executable never opens a socket.
#include "../../src/network.h"
#include <winhttp.h>
#include <filesystem>
#include <fstream>
#include <cstdio>

namespace transport {
std::string data(32000,'a');
size_t offset{},requested{};
int response=206;
bool wrong{};
bool header(wchar_t const* value){
    unsigned long long n{};
    if(swscanf(value,L"Range: bytes=%llu-",&n)!=1)return false;
    requested=size_t(n);offset=response==206?requested:0;return true;
}
bool query(DWORD field,void* buffer,DWORD* length){
    if(field==(WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER)){
        *static_cast<DWORD*>(buffer)=requested?response:200;return true;
    }
    if(field==WINHTTP_QUERY_CONTENT_LENGTH)return SUCCEEDED(StringCchPrintfW(static_cast<LPWSTR>(buffer),*length/2,L"%llu",static_cast<unsigned long long>(data.size()-offset)));
    if(field==WINHTTP_QUERY_CONTENT_RANGE)return SUCCEEDED(StringCchPrintfW(static_cast<LPWSTR>(buffer),*length/2,L"bytes %llu-31999/32000",static_cast<unsigned long long>(wrong?3:offset)));
    return false;
}
bool read(void* buf,DWORD count,DWORD* actual){
    *actual=std::min<DWORD>(count,DWORD(data.size()-offset));
    memcpy(buf,data.data()+offset,*actual);offset+=*actual;return true;
}
}
#define WinHttpOpen(...) HINTERNET(1)
#define WinHttpConnect(...) HINTERNET(2)
#define WinHttpOpenRequest(...) HINTERNET(3)
#define WinHttpSetTimeouts(...) (void)0
#define WinHttpSetOption(...) (void)0
#define WinHttpCloseHandle(...) (void)0
#define WinHttpAddRequestHeaders(handle,value,...) transport::header(value)
#define WinHttpSendRequest(...) TRUE
#define WinHttpReceiveResponse(...) TRUE
#define WinHttpQueryHeaders(handle,field,n,b,l,i) transport::query(field,b,l)
#define WinHttpQueryDataAvailable(handle,n) ((*(n)=DWORD(transport::data.size()-transport::offset)),true)
#define WinHttpReadData(handle,b,n,r) transport::read(b,n,r)
#include "../../src/network.cpp"

int wmain(int argc,wchar_t** argv){
    if(argc!=2)return 1;
    auto file=std::filesystem::path(argv[1])/L"payload.mp4";
    auto part=std::filesystem::path(file.wstring()+L".partial");
    if(std::filesystem::exists(file)||std::filesystem::exists(part))return 2;
    wchar_t digest[65]{};for(size_t n=0;n<transport::data.size();++n)transport::data[n]=char(n%251);
    if(!hash_memory(transport::data.data(),transport::data.size(),L"SHA256",digest,65))return 3;
    volatile LONG cancel=0;
    auto get=[&](bool interrupt=false){
        cancel=0;transport::offset=transport::requested=0;
        DownloadProgress hook=+[](uint64_t n,uint64_t,void* context){if(n)InterlockedExchange(static_cast<volatile LONG*>(context),1);};
        return download_https(L"https://example.org/mock.mp4",file.c_str(),40000,32000,L"SHA256",digest,&cancel,
            interrupt?hook:nullptr,const_cast<LONG*>(&cancel),[](DownloadStage,void*){});
    };
    if(get(true)!=HRESULT_FROM_WIN32(ERROR_CANCELLED)||std::filesystem::exists(file)||!std::filesystem::exists(part))return 4;
    auto bytes=std::filesystem::file_size(part);
    if(!bytes||bytes>=32000||FAILED(get())||transport::requested!=bytes||std::filesystem::file_size(file)!=32000)return 5;
    std::filesystem::remove(file);
    auto partial=[&](bool corrupt=false){std::ofstream stream(part,std::ios::binary);stream.write(transport::data.data()+(corrupt?1:0),11833);};
    partial(true);if(get()!=HRESULT_FROM_WIN32(ERROR_CRC)||std::filesystem::exists(part)||std::filesystem::exists(file))return 6;
    partial();transport::wrong=true;if(get()!=HRESULT_FROM_WIN32(ERROR_CRC)||std::filesystem::exists(part))return 7;
    transport::wrong=false;partial();transport::response=416;if(get()!=HRESULT_FROM_WIN32(ERROR_CRC)||std::filesystem::exists(part))return 8;
    partial();transport::response=200;
    if(FAILED(get())||transport::requested!=11833||std::filesystem::exists(part)||std::filesystem::file_size(file)!=32000)return 9;
    printf("PASS interrupted transfer, Range resume, prefix digest, bad Content-Range, 416, full restart.\n");return 0;
}
