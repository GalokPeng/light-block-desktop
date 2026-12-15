#pragma once
#include "lb.h"
#include <filesystem>
namespace lb::prefs {
void reload();
int number(char const* name,int fallback,int low,int high);
std::wstring text(char const* name);
bool matches(std::wstring const& path,std::wstring const& patterns);
inline int seconds(){return number("collectSeconds",60,1,86400);}
inline bool excluded(std::wstring const& path){return matches(path,text("exclude"));}
bool clipboard_allowed(HWND source);
void rotate(bool reset=false,bool force=false);
void stop_rotation();
bool tests();
}
