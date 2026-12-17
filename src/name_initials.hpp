#pragma once
#include <windows.h>
#include <algorithm>
#include <cwctype>
#include <string>
namespace lb {
inline std::wstring initials(std::wstring const& name){
    constexpr int bounds[]={1601,1637,1833,2078,2274,2302,2433,2594,2787,3106,3212,3472,3635,3722,3730,3858,4027,4086,4390,4558,4684,4925,5249};
    std::wstring out;
    for(auto ch:name){
        if(ch<128){if(iswalnum(ch))out+=wchar_t(towlower(ch));continue;}
        if(ch==L'重'&&name.find(L"重庆")!=name.npos){out+=L'c';continue;}
        if(ch==L'行'&&name.find(L"银行")!=name.npos){out+=L'h';continue;}
        if(ch==L'长'&&name.find(L"长大")==name.npos){out+=L'c';continue;}
        if(ch==L'便'){out+=L'b';continue;}
        char bytes[2];if(WideCharToMultiByte(936,0,&ch,1,bytes,2,nullptr,nullptr)!=2)continue;
        int code=((unsigned char)bytes[0]-160)*100+((unsigned char)bytes[1]-160);
        if(code<1601||code>5589||(unsigned char)bytes[1]<=160)continue;
        out+=L"abcdefghjklmnopqrstwxyz"[std::upper_bound(std::begin(bounds),std::end(bounds),code)-bounds-1];
    }
    return out;
}
}
