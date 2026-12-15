#pragma once
#include "lb.h"

namespace lb::screens {
inline int identity(HMONITOR monitor){
    MONITORINFOEXW info{};info.cbSize=sizeof info;
    if(!GetMonitorInfoW(monitor,&info))return 0;
    DISPLAY_DEVICEW item{};item.cb=sizeof item;
    auto name=EnumDisplayDevicesW(info.szDevice,0,&item,EDD_GET_DEVICE_INTERFACE_NAME)&&item.DeviceID[0]?item.DeviceID:info.szDevice;
    unsigned h=2166136261u;
    while(*name)h=(h^unsigned(*name++))*16777619u;
    return int(h&0x7fffffffU)|1;
}
struct Target {int id{};HMONITOR monitor{};};
inline BOOL CALLBACK find(HMONITOR monitor,HDC,LPRECT,LPARAM context){
    auto& result=*reinterpret_cast<Target*>(context);
    if(identity(monitor)!=result.id)return TRUE;
    result.monitor=monitor;return FALSE;
}
inline Target& cached(){static Target target;return target;}
inline HMONITOR resolve(int id){
    auto& target=cached();
    if(target.id!=id){
        target={id,nullptr};
        if(id)EnumDisplayMonitors(nullptr,nullptr,find,reinterpret_cast<LPARAM>(&target));
    }
    return target.monitor;
}
inline int relative(int value,int space){
    return space<=0?5000:MulDiv(value<0?0:value>space?space:value,10000,space);
}
inline int absolute(int ratio,int space){return space<=0?0:MulDiv(ratio,space,10000);}
inline void remember(Settings& settings,int id,RECT rect,RECT work){
    if(!id||IsRectEmpty(&work))return;
    settings.organizer_screen=id;settings.organizer_custom_position=0;
    auto& saved=settings.screen_positions;
    int slot=0;
    while(slot<15&&saved[slot].screen!=id)++slot;
    for(int n=slot;n>0;--n)saved[n]=saved[n-1];
    saved[0]={id,relative(rect.left-work.left,work.right-work.left-(rect.right-rect.left)),
                 relative(rect.top-work.top,work.bottom-work.top-(rect.bottom-rect.top))};
}
inline bool tests(){
    Settings s{};remember(s,1,{-1400,200,-1000,400},{-1600,0,0,1000});
    remember(s,3,{600,600,1000,800},{0,0,1600,800});
    if(s.screen_positions[1].screen!=1||absolute(s.screen_positions[1].x,2400)!=400||
       absolute(s.screen_positions[1].y,1200)!=300||s.screen_positions[0].y!=10000)return false;
    remember(s,1,{-2000,-50,-1600,150},{-1600,0,0,1000});
    return !s.screen_positions[0].x&&!s.screen_positions[0].y&&s.screen_positions[1].screen==3;
}
}
