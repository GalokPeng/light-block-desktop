#include "asset_id.hpp"
#include "preferences.hpp"
#include "json.h"
#include "sqlite.hpp"
#include <algorithm>
#include <chrono>
#include <random>
#include <shlwapi.h>
#include <mutex>
#include <atomic>
#include <memory>
#include <unordered_set>
namespace lb::prefs {
namespace {
std::mutex lock;
Json doc;
bool stopped{};
ULONGLONG next{};
struct PeriodState{
    int done=-1,attempt=-1;
    unsigned failures{};
    ULONGLONG retry{},started{};
    bool waiting(int period,ULONGLONG now)const{return done==period||(attempt==period&&now<retry);}
    void defer(int period,ULONGLONG now){
        if(attempt!=period)failures=0;
        attempt=period;retry=now+std::min(300000ULL,15000ULL<<std::min(failures,5u));
        ++failures;started=0;
    }
    void finish(int period){*this={};done=period;}
} cycle;
bool requesting{},forceQueued{};
struct RotationSearch{
    HWND owner{};int mode{},period{};
    std::vector<std::wstring> paths;
    std::atomic_bool cancelled{},ready{};
    size_t found=SIZE_MAX;
};
std::shared_ptr<RotationSearch> search;
void cancel_search(){if(search)search->cancelled=true;}
void CALLBACK probe_rotation(PTP_CALLBACK_INSTANCE,void* value) noexcept {
    std::unique_ptr<std::shared_ptr<RotationSearch>> keep(static_cast<std::shared_ptr<RotationSearch>*>(value));
    auto& task=**keep;
    for(size_t i=0;i<task.paths.size()&&!task.cancelled;++i){
        DWORD a=GetFileAttributesW(task.paths[i].c_str());
        if(a!=INVALID_FILE_ATTRIBUTES&&!(a&FILE_ATTRIBUTE_DIRECTORY)){task.found=i;break;}
    }
    task.ready=true;
    DWORD pid{};
    if(!task.cancelled&&GetWindowThreadProcessId(task.owner,&pid)&&pid==GetCurrentProcessId())
        PostMessageW(task.owner,WM_TIMER,34,0);
}
std::wstring choice;
std::wstring read(char const* key){
    if(!doc.count)return {};
    auto index=json_property(&doc,0,key);if(index<0||doc.tokens[index].type!=JSON_STRING)return {};
    std::vector<wchar_t> result(size_t(doc.tokens[index].end-doc.tokens[index].start)+1);
    return json_string(&doc,index,result.data(),result.size())?result.data():L"";
}
}
namespace {
bool validPolicy=true;
std::filesystem::path policyFile;
constexpr int maxBytes=1024*1024,maxTokens=300000;
bool policy(Json const& j){
    if(!j.count||j.tokens[0].type!=JSON_OBJECT)return false;
    // Duplicate/escaped keys would otherwise mean different policies in Qt and the native reader.
    std::unordered_set<std::string_view> keys;
    for(int i=1;i<j.tokens[0].next;i=j.tokens[i+1].next){
        auto t=j.tokens[i];std::string_view k(j.data+t.start+1,t.end-t.start-2);
        if(k.find('\\')!=k.npos||!keys.insert(k).second)return false;
        if(k=="clipExclude"){
            auto value=j.tokens[i+1];std::vector<wchar_t> buf(value.end-value.start+1);
            if(value.type!=JSON_STRING||!json_string(&j,i+1,buf.data(),buf.size())||
                std::string_view(j.data+value.start,value.end-value.start).find("\\u0000")!=k.npos)return false;
        }
        if(k=="clipStrict"||k=="clipDays"||k=="clipCount"||k=="pauseUntil"){
            auto n=json_integer(&j,i+1,-1);
            if(n<0||n>INT_MAX||(k=="clipStrict"&&n>1)||(k=="clipDays"&&n>365)||(k=="clipCount"&&(n<10||n>500)))return false;
        }
    }
    return true;
}
}
bool ready(){std::lock_guard hold(lock);return validPolicy;}
int validate(char const* data,unsigned size){
    if(!data)return ready();
    try{Json temp;return size<=maxBytes&&json_parse_limited(&temp,data,size,maxTokens)&&policy(temp);}
    catch(...){return 0;}
}
void reload(){
    Json fresh;
    auto file=std::filesystem::path(g_app.data)/L"preferences.json";
    bool absent=GetFileAttributesW(file.c_str())==INVALID_FILE_ATTRIBUTES&&GetLastError()==ERROR_FILE_NOT_FOUND;
    bool ok=!absent&&json_file(&fresh,file.c_str(),maxBytes,maxTokens)&&policy(fresh);
    std::lock_guard hold(lock);
    if(policyFile!=file){doc.clear();policyFile=file;}
    if(ok)doc=std::move(fresh);
    validPolicy=ok||(absent&&!doc.count&&GetFileAttributesW((file.wstring()+L".previous").c_str())==INVALID_FILE_ATTRIBUTES&&GetLastError()==ERROR_FILE_NOT_FOUND);
    if(!validPolicy)log_line(L"Preferences unreadable. Clipboard history suspended.");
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
bool history_paused(){
    return !ready()||number("pauseUntil",0,0,INT_MAX)>std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
}
bool clipboard_allowed(HWND source){
    FILETIME ft{};GetSystemTimeAsFileTime(&ft);auto now=int64_t(((uint64_t(ft.dwHighDateTime)<<32)|ft.dwLowDateTime)/10000000)-11644473600LL;
    std::wstring rules;bool strict=false;
    {
        std::lock_guard hold(lock);
        if(!validPolicy)return false;
        if(doc.count){
            if(json_integer(&doc,json_property(&doc,0,"pauseUntil"),0)>now)return false;
            rules=read("clipExclude");
            strict=json_integer(&doc,json_property(&doc,0,"clipStrict"),0)!=0;
        }
    }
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
bool stop_rotation()try{
    reload();
    if(!ready())return false;
    if(!number("rotation",0,0,3)){stopped=true;return true;}
    std::string json;JsonToken token{};std::filesystem::path path;
    {
        std::lock_guard guard(lock);auto n=json_property(&doc,0,"rotation");
        if(n<0||doc.tokens[n].type!=JSON_NUMBER)return false;
        token=doc.tokens[n];json.assign(doc.data,doc.length);path=policyFile;
    }
    if(!write_utf8_atomic((path.wstring()+L".previous").c_str(),sql::wide(json).c_str(),true))return false;
    json.replace(token.start,token.end-token.start,"0");
    if(!write_utf8_atomic(path.c_str(),sql::wide(json).c_str(),true))return false;
    reload();
    if(!ready()||number("rotation",-1,0,3)!=0)return false;
    stopped=true;return true;
}catch(...){return false;}
void manual_wallpaper(){
    if(requesting)return;
    cancel_search();forceQueued=false;
    if(cycle.attempt!=-1)cycle.finish(cycle.attempt);
    choice.clear();
}
void rotate(bool reset,bool force){
    if(force&&g_app.wallpaper.paused){set_status(L"请先恢复桌面播放或结束专注暂停",L"Resume desktop playback or end focus pause first.");return;}
    if(reset||force){cancel_search();forceQueued=force;next=0;cycle={};stopped=false;choice.clear();}
    int mode=number("rotation",0,0,3);
    if(!mode||stopped||g_app.close_requested||g_app.import_thread||!g_app.count)return;
    auto &wall=g_app.wallpaper;if(wall.closing||wall.pending||wall.paused)return;
    auto now=GetTickCount64();
    auto interval=ULONGLONG(number("interval",30,1,1440))*60000;
    SYSTEMTIME time{};GetLocalTime(&time);auto start=number("dayHour",7,0,23),end=number("nightHour",19,0,23);
    int hour=time.wHour;
    bool daylight=day_time(hour,start,end);
    int period=daylight?1:2;
    if(search){
        if(!search->ready)return;
        auto task=std::exchange(search,{});
        if(!task->cancelled&&task->mode==mode&&(mode!=3||task->period==period)){
            if(task->found>=task->paths.size()){
                if(mode==3)cycle.defer(period,now);
                set_status(L"轮播文件暂不可用，稍后重试",L"Files unavailable. Retrying later.");return;
            }
            choice=task->paths[task->found];
            if(mode==3){cycle.attempt=period;cycle.started=now;cycle.retry=0;}
            requesting=true;player_request(choice.c_str(),TRUE);requesting=false;
            return;
        }
    }
    force=std::exchange(forceQueued,false);
    if(mode==3&&!force){
        if(cycle.attempt!=-1&&cycle.attempt!=period)cycle={};
        if(cycle.waiting(period,now))return;
        if(cycle.started){
            if(wall.ready&&!wall.failed&&!_wcsicmp(choice.c_str(),wall.pending_path))cycle.finish(period);
            else if(wall.failed||now-cycle.started>=45000)cycle.defer(period,now);
            return;
        }
    }
    if(!force&&mode!=3){if(!next)next=now+interval;if(now<next)return;}
    next=now+interval;
    auto paths=text(mode==3?(daylight?"daySet":"nightSet"):"rotationSet");
    if(paths.empty()&&number(mode==3?(daylight?"daySetEmpty":"nightSetEmpty"):"rotationSetEmpty",0,0,1)){
        cycle.finish(period);set_status(L"该轮播列表已空，请重新选择壁纸。",L"Empty rotation list. Select wallpapers to resume.");return;
    }
    auto allowed=selected_paths(paths);
    int kinds=number("rotationKinds",7,1,7);
    std::vector<size_t> list;list.reserve(g_app.count);
    for(size_t n=0;n<g_app.count;++n){
        if((kinds & (1<<int(g_app.items[n].kind)))&&(allowed.empty()||allowed.contains(wallpaper_id(g_app.items[n].path))))list.push_back(n);
    }
    if(list.empty()){if(mode==3)cycle.defer(period,now);set_status(L"轮播图库暂无可用壁纸",L"No available wallpapers in the rotation.");return;}
    auto current=*wall.pending_path?std::wstring(wall.pending_path):std::wstring(g_app.settings.active_path);
    if(current.empty())current=choice;
    size_t selected=SIZE_MAX;
    for(auto n:list)if(!_wcsicmp(current.c_str(),g_app.items[n].path.c_str())){selected=n;break;}
    size_t pick=choose_index(list,selected,mode==2);
    // File system checks can block for seconds on disconnected volumes. One bounded
    // worker owns copies of paths only. A manual choice invalidates the whole result.
    auto task=std::make_shared<RotationSearch>();
    task->owner=g_app.window;task->mode=mode;task->period=period;
    if(mode==3)cycle.attempt=period;
    task->paths.reserve(list.size());
    for(size_t n=0;n<list.size();++n)task->paths.emplace_back(g_app.items[list[(pick+n)%list.size()]].path);
    auto ctx=std::make_unique<std::shared_ptr<RotationSearch>>(task);
    if(TrySubmitThreadpoolCallback(probe_rotation,ctx.get(),nullptr)){ctx.release();search=std::move(task);}
    else if(mode==3)cycle.defer(period,now);
}
bool tests(){
    wchar_t module[32768]{};
    if(!GetModuleFileNameW(nullptr,module,DWORD(std::size(module))))return false;
    auto probe=std::make_shared<RotationSearch>();
    probe->paths={std::wstring(module)+L".offline",module};
    probe_rotation(nullptr,new std::shared_ptr<RotationSearch>(probe));
    if(!probe->ready||probe->found!=1)return false;
    probe->found=SIZE_MAX;probe->ready=false;probe->cancelled=true;
    probe_rotation(nullptr,new std::shared_ptr<RotationSearch>(probe));
    if(!probe->ready||probe->found!=SIZE_MAX)return false;
    PeriodState state;state.defer(1,10);
    if(!state.waiting(1,100)||state.waiting(1,15010)||state.waiting(2,100))return false;
    for(int i=0;i<30;++i)state.defer(1,100);
    if(state.retry!=300100)return false;
    state.finish(1);if(!state.waiting(1,999999)||state.waiting(2,999999))return false;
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
