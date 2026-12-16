#pragma once
#include <cstdint>
#include <string>
#include <string_view>
// Managed names are unique within media/ and survive profile moves and title edits.
// Both compilers use the same UTF-16 code units. Keep IDs independent of locale.
inline std::wstring wallpaper_id(std::wstring_view path){
    if(path.size()==17&&path.front()==L'@')return std::wstring(path);
    auto file=path.substr(path.find_last_of(L"\\/")+1);
    uint64_t hash=14695981039346656037ull;
    for(auto ch:file){hash^=uint16_t(ch);hash*=1099511628211ull;}
    std::wstring id(17,L'@');
    for(int i=16;i>0;--i){id[i]=L"0123456789abcdef"[hash&15];hash>>=4;}
    return id;
}
