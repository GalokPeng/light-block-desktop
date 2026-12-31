#pragma once
#include "lb.h"
#include <filesystem>
namespace lb::prefs {
bool ready();
int validate(char const*,unsigned);
void reload();
int number(char const* name,int fallback,int low,int high);
std::wstring text(char const* name);
bool matches(std::wstring const& path,std::wstring const& patterns);
inline int seconds(){return number("collectSeconds",60,1,86400);}
inline bool excluded(std::wstring const& path){return matches(path,text("exclude"));}
bool history_paused();
bool clipboard_allowed(HWND source);
void rotate(bool reset=false,bool force=false);
void manual_wallpaper();
bool stop_rotation();
bool tests();
}
