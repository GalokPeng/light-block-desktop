#pragma once
#include <windows.h>
namespace lb::desktop_layer {
inline constexpr wchar_t surface_property[]=L"LightBlock.DesktopSurface";
inline constexpr wchar_t raised_property[]=L"LightBlock.OpenShelf";
inline constexpr wchar_t pinned_property[]=L"LightBlock.NotePinned";
inline constexpr wchar_t yielding_property[]=L"LightBlock.NoteYielding";
inline bool ours(HWND h,LPCWSTR key){
    DWORD pid{};return h&&GetPropW(h,key)&&GetWindowThreadProcessId(h,&pid)&&pid==GetCurrentProcessId();
}
inline void mark(HWND window){SetPropW(window,surface_property,HANDLE(1));}
inline bool is_surface(HWND window){
    for(int depth=0;window&&depth<16;++depth,window=GetWindow(window,GW_OWNER))
        if(GetPropW(window,surface_property))return true;
    return false;
}
inline HWND host(){
    HWND result{};EnumWindows([](HWND window,LPARAM parameter)->BOOL{
        if(FindWindowExW(window,nullptr,L"SHELLDLL_DefView",nullptr)){*reinterpret_cast<HWND*>(parameter)=window;return FALSE;}return TRUE;
    },LPARAM(&result));return result?result:GetShellWindow();
}
// HWND_BOTTOM can be *below* Explorer's WorkerW. Place desktop tools directly
// above the icon host, while retaining normal application windows above them.
inline HWND anchor(HWND window,HWND desktop){
    if(!desktop)return HWND_BOTTOM;
    HWND after=GetWindow(desktop,GW_HWNDPREV);
    if(after==window)after=GetWindow(window,GW_HWNDPREV);
    if(ours(window,raised_property)){
        // Move only within the contiguous desktop band, never across an app.
        for(int n=0;after&&n<256;++n){
            if(after!=window&&(!ours(after,surface_property)||(GetWindowLongPtrW(after,GWL_EXSTYLE)&WS_EX_TOPMOST)))break;
            after=GetWindow(after,GW_HWNDPREV);
        }
    }
    if(after&&(GetWindowLongPtrW(after,GWL_EXSTYLE)&WS_EX_TOPMOST))return HWND_NOTOPMOST;
    return after?after:HWND_TOP;
}
inline void protect_show(WINDOWPOS& position,HWND desktop){
    if(!(position.flags&SWP_SHOWWINDOW))return;
    position.hwndInsertAfter=anchor(position.hwnd,desktop);
    position.flags=(position.flags&~SWP_NOZORDER)|SWP_NOACTIVATE;
}
// The organizer is a desktop surface throughout its lifetime. Owner-window
// activation and programmatic raises do not necessarily include SHOWWINDOW.
inline void protect_position(WINDOWPOS& position,HWND desktop){
    if((position.flags&SWP_NOZORDER)&&!(position.flags&SWP_SHOWWINDOW))return;
    position.hwndInsertAfter=anchor(position.hwnd,desktop);
    position.flags=(position.flags&~SWP_NOZORDER)|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
}
inline void place(HWND window,int x,int y,int width,int height,UINT flags){
    SetWindowPos(window,anchor(window,host()),x,y,width,height,flags|SWP_NOACTIVATE);
}
inline constexpr UINT layerFlags=SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER;
inline bool overlap(RECT shelf,RECT note){RECT intersection{};return IntersectRect(&intersection,&shelf,&note);}
inline void note_order(HWND note,bool yield){
    if(!ours(note,pinned_property))return;
    if(yield){
        if(GetPropW(note,yielding_property))return;
        if(!SetPropW(note,yielding_property,HANDLE(1)))return;
        SetWindowPos(note,HWND_NOTOPMOST,0,0,0,0,layerFlags);
        SetWindowPos(note,anchor(note,host()),0,0,0,0,layerFlags);
    }else if(GetPropW(note,yielding_property)){
        RemovePropW(note,yielding_property);
        SetWindowPos(note,HWND_TOPMOST,0,0,0,0,layerFlags);
    }
}
// Re-evaluate only on boundaries, never for every animation tick. Persistent
// pin preferences and temporary-pin timers are deliberately left untouched.
inline void set_shelf(HWND shelf,RECT const* extent,bool destroying=false){
    if(extent)SetPropW(shelf,raised_property,HANDLE(1));
    else if(!RemovePropW(shelf,raised_property))return;
    struct Context { RECT const* bounds; } ctx{extent};
    EnumThreadWindows(GetWindowThreadProcessId(shelf,nullptr),[](HWND w,LPARAM arg)->BOOL{
        if(ours(w,pinned_property)){
            auto rect=reinterpret_cast<Context*>(arg)->bounds;RECT note{};
            note_order(w,rect&&IsWindowVisible(w)&&GetWindowRect(w,&note)&&overlap(*rect,note));
        }
        return TRUE;
    },LPARAM(&ctx));
    if(!destroying)SetWindowPos(shelf,anchor(shelf,host()),0,0,0,0,layerFlags);
}
inline void sync_note(HWND note){
    if(!ours(note,pinned_property))return;
    RECT rect{};GetWindowRect(note,&rect);
    bool yield=false;
    for(auto h=GetTopWindow(nullptr);h;h=GetWindow(h,GW_HWNDNEXT)){
        RECT box{};
        if(ours(h,raised_property)&&IsWindowVisible(h)&&GetWindowRect(h,&box)&&overlap(box,rect)){yield=true;break;}
    }
    note_order(note,yield);
}
inline void maintain(HWND window,HWND desktop){
    if(!IsWindowVisible(window)||!desktop)return;
    // Repair drift in either direction, including changes made with
    // SWP_NOSENDCHANGING that bypass the pre-position guard.
    bool seen=false,repair=(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0;
    for(HWND current=GetTopWindow(nullptr);!repair&&current;current=GetWindow(current,GW_HWNDNEXT)){
        if(current==window){seen=true;continue;}
        if(!seen&&ours(window,raised_property)&&ours(current,surface_property)&&!(GetWindowLongPtrW(current,GWL_EXSTYLE)&WS_EX_TOPMOST))repair=true;
        if(current==desktop){repair=!seen;break;}
        auto owner=GetAncestor(current,GA_ROOTOWNER);
        if(seen&&IsWindowVisible(current)&&!IsIconic(current)&&owner!=desktop&&owner!=GetShellWindow()&&!is_surface(current))repair=true;
    }
    if(repair)SetWindowPos(window,anchor(window,desktop),0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER);
}
inline void maintain(HWND window){maintain(window,host());}
}
