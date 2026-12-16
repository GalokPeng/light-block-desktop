#pragma once
#include <stdint.h>
enum { LB_PLUS_ABI=4 };
struct UiPlusApi {
    uint32_t version,size;
    int (*runtime)(wchar_t*,unsigned);
    int (*devices)(int,wchar_t*,unsigned);
    int (*recognize)(unsigned char const*,int,int,int,wchar_t*,unsigned);
    int (*status)();
    int (*store_update)();
    int (*finish_conversion)(wchar_t const*,wchar_t const*,wchar_t const*,int);
    int (*import_report)(int,wchar_t*,unsigned);
    int (*retire)(wchar_t const*,int);
    int (*taskbar_result)();
    int (*appearance)(int*,unsigned,int);
    wchar_t const* (*active_path)();
    int (*rule_operation)(int,wchar_t*,unsigned);
    int (*redact)(uint64_t,int const*,int);
};
UiPlusApi const* plus_api();
int finish_conversion(wchar_t const* source,wchar_t const* temp,wchar_t const* dest,int replace);

int import_report(int,wchar_t*,unsigned);
int retire_conversion(wchar_t const*,int);

int appearance_settings(int*,unsigned,int);

int capture_redact(uint64_t,int const*,int);
