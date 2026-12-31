#pragma once
#include <stdint.h>
enum { LB_PLUS_ABI=7 };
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
    int (*validate_preferences)(char const*,unsigned);
    int (*flush_profile)();
    int (*clipboard_usage)(int*,int*);
    int (*redact)(uint64_t,int const*,int);
    int (*transfer_active)();
    int (*taskbar_events)(int clear,wchar_t*,unsigned);
};
UiPlusApi const* plus_api();
int online_transfer_active();
int finish_conversion(wchar_t const* source,wchar_t const* temp,wchar_t const* dest,int replace);

int import_report(int,wchar_t*,unsigned);
int retire_conversion(wchar_t const*,int);

int appearance_settings(int*,unsigned,int);

int capture_redact(uint64_t,int const*,int);
