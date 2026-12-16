#include "asset_id.hpp"
#include "preferences.hpp"
#include "json.h"
#include <algorithm>
#include <random>
#include <shlwapi.h>
#include <mutex>
#include <unordered_set>
namespace lb::prefs {
namespace {
std::mutex lock;
Json doc;
bool stopped{};
ULONGLONG next{};
int lastPeriod=-1;
std::wstring choice;
std::wstring read(char const* key){
    if(!doc.count)return {};
    auto index=json_property(&doc,0,key);if(index<0||doc.tokens[index].type!=JSON_STRING)return {};
    std::vector<wchar_t> result(size_t(doc.tokens[index].end-doc.tokens[index].start)+1);
    return json_string(&doc,index,result.data(),result.size())?result.data():L"";
}
}
void reload(){
    Json fresh;
    if(json_file(&fresh,(std::filesystem::path(g_app.data)/L"preferences.json").c_str(),1024*1024)&&fresh.count&&fresh.tokens[0].type==JSON_OBJECT){
        std::lock_guard hold(lock);doc=std::move(fresh);
    }
}
int number(char const* name,int fallback,int low,int high){
    std::lock_guard hold(lock);if(!doc.count)return fallback;
    return int(std::clamp<int64_t>(json_integer(&doc,json_property(&doc,0,name),fallback),low,high));
}
std::wstring text(char const* name){std::lock_guard hold(lock);return read(name);}
bool matches(std::wstring const& path,std::wstring const& patterns){
    if(patterns.empty())return false;
    auto base=PathFindFileNameW(path.c_str());
    for(size_t start=0;start<patterns.size();){
        auto end=patterns.find_first_of(L";\r\n",start);auto rule=patterns.substr(start,end-start);
        auto i=rule.find_first_not_of(L" \t");if(i!=std::wstring::npos){
            rule=rule.substr(i,rule.find_last_not_of(L" \t")-i+1);
            if(PathMatchSpecW(base,rule.c_str())||PathMatchSpecW(path.c_str(),rule.c_str()))return true;
        }
        if(end==std::wstring::npos)break;start=end+1;
    }return false;
}
bool clipboard_allowed(HWND source){
    FILETIME ft{};GetSystemTimeAsFileTime(&ft);auto now=int64_t(((uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime)/10000000)-11644473600LL;
    if(number("pauseUntil",0,0,INT_MAX)>now)return false;
    auto rules=text("clipExclude");bool strict=number("clipStrict",0,0,1)!=0;
    if(strict&&(!source||!IsWindow(source)))return false;
    if(!strict&&rules.empty())return true;
    if(!source)source=GetForegroundWindow();
    DWORD pid{};GetWindowThreadProcessId(source,&pid);if(!pid)return false;
    unique_handle proc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
    wchar_t file[LB_PATH]{};DWORD n=LB_PATH;
    return proc&&QueryFullProcessImageNameW(proc.get(),0,file,&n)&&!matches(file,rules);
}
static bool day_time(int hour,int start,int end){
    if(start==end)return ((hour+24-start)%24)<12;
    return start<end?hour>=start&&hour<end:hour>=start||hour<end;
}
static std::unordered_set<std::wstring> selected_paths(std::wstring_view paths){
    std::unordered_set<std::wstring> result;
    while(!paths.empty()){
        auto end=paths.find(L'\n');auto line=paths.substr(0,end);
        if(line.ends_with(L'\r'))line.remove_suffix(1);
        if(!line.empty())result.insert(wallpaper_id(line));
        if(end==std::wstring_view::npos)break;
        paths.remove_prefix(end+1);
    }
    return result;
}
static size_t choose_index(std::vector<size_t> const& candidates,size_t current,bool random){
    auto at=std::find(candidates.begin(),candidates.end(),current);
    if(candidates.size()<2)return 0;
    if(!random)return at==candidates.end()?0:(size_t(at-candidates.begin())+1)%candidates.size();
    static std::mt19937 rng{unsigned(GetTickCount64())};
    auto pick=std::uniform_int_distribution<size_t>(0,candidates.size()-(at==candidates.end()?1:2))(rng);
    return pick+size_t(at!=candidates.end()&&pick>=size_t(at-candidates.begin()));
}
void stop_rotation(){stopped=true;}
void rotate(bool reset,bool force){
    if(reset){next=0;lastPeriod=-1;stopped=false;}
    int mode=number("rotation",0,0,3);
    if(!mode||stopped||g_app.close_requested||g_app.import_thread||!g_app.count)return;
    auto &wall=g_app.wallpaper;if(wall.closing||wall.pending||wall.paused)return;
    auto now=GetTickCount64();
    auto interval=ULONGLONG(number("interval",30,1,1440))*60000;
    SYSTEMTIME time{};GetLocalTime(&time);auto start=number("dayHour",7,0,23),end=number("nightHour",19,0,23);
    int hour=time.wHour;
    bool daylight=day_time(hour,start,end);
    int period=daylight?1:2;
    if(!force&&mode==3&&lastPeriod==period)return;
    if(!force&&mode!=3){if(!next)next=now+interval;if(now<next)return;}
    next=now+interval;
    auto paths=text(mode==3?(daylight?"daySet":"nightSet"):"rotationSet");
    auto allowed=selected_paths(paths);
    int kinds=number("rotationKinds",7,1,7);
    std::vector<size_t> list;list.reserve(g_app.count);
    for(size_t n=0;n<g_app.count;++n){
        if((kinds & (1<<int(g_app.items[n].kind)))&&(allowed.empty()||allowed.contains(wallpaper_id(g_app.items[n].path))))list.push_back(n);
    }
    if(list.empty()){lastPeriod=period;set_status(L"轮播图库暂无可用壁纸",L"No available wallpapers in the rotation.");return;}
    auto current=*wall.pending_path?std::wstring(wall.pending_path):std::wstring(g_app.settings.active_path);
    if(current.empty())current=choice;
    size_t selected=SIZE_MAX;
    for(auto n:list)if(!_wcsicmp(current.c_str(),g_app.items[n].path.c_str())){selected=n;break;}
    size_t pick=choose_index(list,selected,mode==2);
    // The library can contain thousands of paths. Only stat candidates being considered.
    size_t remaining=list.size();
    while(remaining&&GetFileAttributesW(g_app.items[list[pick]].path.c_str())==INVALID_FILE_ATTRIBUTES){
        pick=(pick+1)%list.size();--remaining;
    }
    if(!remaining){set_status(L"轮播素材已移除，请重新选择图库",L"Files missing. Choose another rotation library.");lastPeriod=period;return;}
    lastPeriod=period;choice=g_app.items[list[pick]].path;
    if(_wcsicmp(current.c_str(),choice.c_str())||force)player_request(choice.c_str(),TRUE);
}
bool tests(){
    if(day_time(6,7,19)||!day_time(7,7,19)||day_time(19,7,19)||!day_time(2,21,8)||day_time(9,21,8))return false;
    std::vector<size_t> ids{8,12,19};if(choose_index(ids,19,false)||choose_index(ids,8,false)!=1||choose_index(ids,45,false))return false;
    for(auto id:ids)for(int n=0;n<20;++n)if(ids.at(choose_index(ids,id,true))==id)return false;
    std::wstring paths;
    for(int n=0;n<10000;++n)paths+=std::to_wstring(n)+L".mp4\r\n";
    auto selected=selected_paths(paths);
    if(selected.size()!=10000||!selected.contains(wallpaper_id(L"457.mp4"))||selected.contains(wallpaper_id(L"10000.mp4")))return false;
    Json before;
    {std::lock_guard guard(lock);before=std::move(doc);}
    scope_exit restore([&]{std::lock_guard guard(lock);doc=std::move(before);});
    constexpr char config[]=R"({"collectSeconds":30,"exclude":"*.tmp; foo.txt","pauseUntil":2147483647,"power":8,"daySet":"C:\\first.mp4\nC:\\second.mp4"})";
    if(!json_parse(&doc,config,sizeof(config)-1)||seconds()!=30||!excluded(L"foo.txt")||!excluded(L"test.tmp")||
        number("power",1,0,2)!=2||clipboard_allowed(nullptr)||text("daySet")!=L"C:\\first.mp4\nC:\\second.mp4")return false;
    constexpr char strict[]=R"({"clipStrict":1})";
    if(!json_parse(&doc,strict,sizeof(strict)-1)||clipboard_allowed(nullptr)||clipboard_allowed(HWND(-1)))return false;
    constexpr char normal[]=R"({"clipStrict":0})";
    if(!json_parse(&doc,normal,sizeof(normal)-1)||!clipboard_allowed(nullptr))return false;
    return matches(L"C:\\test\\readme.TXT",L"*.png; *.txt")&&
    matches(L"C:\\bin\\example.EXE",L"example.exe")&&!matches(L"C:\\a.md",L"*.txt");}
}
