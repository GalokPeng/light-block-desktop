#pragma once
#include <stdint.h>
enum { LB_PLUS_ABI=2 };
struct UiPlusApi {
    uint32_t version,size;
    int (*runtime)(wchar_t*,unsigned);
    int (*devices)(int,wchar_t*,unsigned);
    int (*recognize)(unsigned char const*,int,int,int,wchar_t*,unsigned);
    int (*status)();
    int (*store_update)();
    int (*finish_conversion)(wchar_t const*,wchar_t const*,wchar_t const*,int);
};
UiPlusApi const* plus_api();
int finish_conversion(wchar_t const* source,wchar_t const* temp,wchar_t const* dest,int replace);
