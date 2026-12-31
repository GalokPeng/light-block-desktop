#include "preferences.hpp"
#include "frontend.hpp"
#include "shelf_screens.hpp"
#include "organizer.hpp"
#include "organizer_geometry.hpp"
#include "window_shape.hpp"
#include "desktop_surface.hpp"
#include "ui_motion.hpp"
#include "directory_watch.hpp"
#include "icon_cache.hpp"
#include "shell_menu.hpp"
#include "rename.hpp"
#include "network.h"
#include "desktop_layer.hpp"
#include "ui_api.h"
#include <commdlg.h>
#include <set>
#include <future>
#include "name_initials.hpp"
#include <emmintrin.h>

namespace lb::organizer {
namespace {
constexpr UINT changed_message=WM_APP+92;
auto popup_menu=&TrackPopupMenu;
struct Tile {
    RECT bounds;
    size_t index;
    bool group;
    std::wstring identity;
    bool current(Model const& model) const {
        if(index==SIZE_MAX) return !group&&identity.empty();
        if(group) return index<model.groups.size()&&model.groups[index].id==identity;
        return index<model.entries.size()&&model.entries[index].path==identity;
    }
    bool matches_press(std::wstring const& path,std::wstring const& group_id) const {
        if(index==SIZE_MAX) return path.empty()&&group_id.empty();
        return group ? identity==group_id : identity==path;
    }
};
struct DropBatch {
    std::atomic_bool cancel{},done{};
    std::wstring group;
    std::vector<Entry> prepared;
};
struct Loose { ULONGLONG hintUntil=GetTickCount64()+10000;size_t index{};size_t extra{}; HWND window{};std::wstring path,icon_key;POINT position{},pressed{};bool dragging{},hint{true},hint_hover{},hint_pressed{}; };
struct ArrivalAnchor {
    POINT point{};ULONGLONG captured{};bool valid{};
    void capture(POINT p,ULONGLONG now){point=p;captured=now;valid=true;}
    bool recent(ULONGLONG now)const{return valid&&now>=captured&&now-captured<=30000;}
} arrival_anchor;
struct RenameJob {std::thread worker;std::atomic_bool done{};bool ok{};std::wstring source,target;};
// Cached indices belong to one committed model revision. Search retains one
// result so typing cannot grow the cache without a bound.
struct ShelfViews {
    uint64_t revision=UINT64_MAX;
    std::optional<std::vector<size_t>> by_name,by_time;
    std::wstring query,group;
    int order=-1;
    std::vector<size_t> filtered;
    // Lazy, one revision only. Group names are indexed separately from filenames.
    std::vector<std::wstring> names,group_names;
    static std::wstring fold(std::wstring text){
        if(!text.empty())CharLowerBuffW(text.data(),DWORD(text.size()));
        return text;
    }
    static std::wstring key(std::wstring const& label){
        auto text=fold(label);
        if(std::any_of(label.begin(),label.end(),[](wchar_t c){return c>=0x3400&&c<=0x9fff;}))
            text+=L"\n"+lb::initials(label);
        return text;
    }
    using Covers=std::unordered_map<std::wstring,std::vector<size_t>>;
    std::optional<Covers> covers;
    void refresh(Model const& model){
        if(revision==model.revision)return;
        by_name.reset();by_time.reset();covers.reset();filtered.clear();names.clear();group_names.clear();order=-1;
        revision=model.revision;
    }
    std::vector<size_t> const& list(Model const& model,int sort,std::wstring_view search,std::wstring_view selected){
        refresh(model);
        if(search.empty()&&selected.empty()){
            auto& sorted=sort==1?by_time:by_name;
            if(!sorted)sorted=model.view(sort,L"");
            return *sorted;
        }
        if(sort!=order||search!=query||selected!=group){
            order=sort;query=search;group=selected;
            // Filtering a subsequence preserves pin, shell and natural sort priorities.
            auto const& sorted=list(model,sort,L"",L"");
            auto needle=fold(query);
            std::set<std::wstring> matches;
            if(!needle.empty()){
                if(names.empty()){
                    names.reserve(model.entries.size());
                    for(auto const& e:model.entries)names.push_back(key(e.name));
                }
                if(group_names.empty())for(auto const& g:model.groups)group_names.push_back(key(g.name));
                for(size_t i=0;i<model.groups.size();++i)
                    if(group_names[i].find(needle)!=std::wstring::npos)matches.insert(model.groups[i].id);
            }
            filtered.clear();filtered.reserve(sorted.size());
            for(size_t i:sorted){
                auto const& item=model.entries[i];
                if(!group.empty()&&group!=item.group)continue;
                if(needle.empty()||matches.contains(item.group)||names[i].find(needle)!=std::wstring::npos)
                    filtered.push_back(i);
            }
        }
        return filtered;
    }
    size_t pinned_count(Model const& model){
        auto const& name=list(model,0,L"",L"");
        size_t n=0;while(n<name.size()&&model.entries[name[n]].pin)++n;
        return n;
    }
    Covers const& group_covers(Model const& model){
        refresh(model);
        if(!covers){
            covers.emplace();
            for(auto index:list(model,0,L"",L"")){
                auto& cover=(*covers)[model.entries[index].group];
                if(cover.size()<4)cover.push_back(index);
            }
        }
        return *covers;
    }
};
struct DirectoryScan {
    std::atomic_bool done{},cancelled{};
    uint64_t serial{},revision{};
    std::vector<RootListing> listing;
};
// All animation state belongs to the window thread. The one-shot timer only
// posts a wake-up. A late frame never creates a queue of catch-up renders.
constexpr UINT frame_message=WM_APP+98;
struct FrameClock {
    using Clock=std::chrono::steady_clock;
    unique_handle timer;
    HANDLE wait{};
    bool pending{};
    double interval=1./60.,last{},deadline{};
    static double now(){return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();}
    static void CALLBACK wake(void* target,BOOLEAN){
        PostMessageW(static_cast<HWND>(target),frame_message,0,0);
    }
    void refresh(HWND window){
        MONITORINFOEXW monitor{};monitor.cbSize=sizeof monitor;
        DEVMODEW mode{};mode.dmSize=sizeof mode;
        auto screen=MonitorFromWindow(window,MONITOR_DEFAULTTOPRIMARY);
        int hz=60;
        if(GetMonitorInfoW(screen,&monitor)&&EnumDisplaySettingsW(monitor.szDevice,ENUM_CURRENT_SETTINGS,&mode)&&mode.dmDisplayFrequency>=24)
            hz=std::clamp(int(mode.dmDisplayFrequency),24,240);
        interval=1./hz;
    }
    void start(HWND window){
        refresh(window);
        timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_MODIFY_STATE|SYNCHRONIZE);
        if(timer&&!RegisterWaitForSingleObject(&wait,timer.get(),wake,window,INFINITE,WT_EXECUTEINWAITTHREAD)){
            wait=nullptr;timer.reset();
        }
    }
    void stop(){
        if(timer)CancelWaitableTimer(timer.get());
        if(wait)UnregisterWaitEx(std::exchange(wait,nullptr),INVALID_HANDLE_VALUE);
        timer.reset();pending=false;deadline=last=0;
    }
    ~FrameClock(){stop();}
    void request(HWND window){
        if(pending||!window)return;
        auto current=now();
        if(!last){last=current;deadline=current;}
        deadline+=interval;
        // Skip missed deadlines instead of accumulating a timer drift of one
        // render duration per tick. Never spin while waiting for the display.
        if(deadline<current)deadline=current;
        pending=true;
        LARGE_INTEGER due{};
        due.QuadPart=-std::max<LONGLONG>(1,LONGLONG((deadline-current)*1.e7));
        if(timer&&SetWaitableTimer(timer.get(),&due,0,nullptr,nullptr,FALSE))return;
        if(!SetTimer(window,1,UINT(std::max(10.,std::round((deadline-current)*1000))),nullptr))
            PostMessageW(window,frame_message,0,0);
    }
};
// A cached cell contains premultiplied pixels independent of panel opacity
// and Y position. Only the small GDI scratch surfaces use black/white passes.
struct CellRaster {
    int w{},h{};
    std::vector<uint32_t> rgba;
    std::vector<std::pair<int,int>> spans;
    std::vector<std::wstring> dependencies;
    uint64_t last_use{};
    bool missing{};
    std::wstring identity,label;
    uint64_t modified{};
    int pin{};
    bool system{},folder{};
    bool matches(Entry const& e)const{
        return e.path==identity&&e.name==label&&e.modified==modified&&e.pin==pin&&e.system==system&&e.directory==folder;
    }
    size_t bytes()const{return rgba.size()*sizeof(uint32_t)+spans.size()*sizeof(spans[0]);}
};
struct ShelfCache {
    struct Skin {
        int language;
        UINT dpi;
        int size,opacity;
        COLORREF background,plate;
        bool operator==(Skin const&)const=default;
    } skin{};
    std::unordered_map<size_t,CellRaster> cells;
    CellRaster transient;
    // One bounded, text-free (except for the built-in prompt) search field.
    CellRaster search_prompt;
    bool prompt_in_group{};
    size_t bytes{};
    uint64_t use{};
    uint64_t revision{};
    void clear(){cells.clear();bytes=0;transient={};search_prompt={};}
    void sync(Model const& model){
        if(revision==model.revision)return;
        revision=model.revision;
        // An arrival or an unrelated rename must not invalidate hundreds of
        // unchanged labels. Re-check the actual identity, not just its slot.
        for(auto it=cells.begin();it!=cells.end();){
            auto index=it->first/2;
            if(it->first!=SIZE_MAX&&((it->first&1)||index>=model.entries.size()||
                                     !it->second.matches(model.entries[index]))){
                bytes-=it->second.bytes();it=cells.erase(it);
            }else ++it;
        }
    }
    void trim(size_t budget){
        // At 4K and 100% scaling a small-icon viewport can exceed 240 cells.
        // Keep the byte limit primary so two successive paints don't evict
        // and re-rasterize the entire first row of a tall viewport.
        while(!cells.empty()&&(bytes>budget||cells.size()>512)){
            auto victim=std::min_element(cells.begin(),cells.end(),[](auto const& a,auto const& b){return a.second.last_use<b.second.last_use;});
            bytes-=victim->second.bytes();cells.erase(victim);
        }
    }
    void received(std::set<std::wstring> const& keys,bool retry){
        for(auto it=cells.begin();it!=cells.end();){
            auto const& c=it->second;
            if((retry&&c.missing)||std::any_of(c.dependencies.begin(),c.dependencies.end(),[&](auto const& k){return keys.contains(k);})){
                bytes-=c.bytes();it=cells.erase(it);
            }else ++it;
        }
    }
};
// Only the UI thread owns the live model. One immutable snapshot can be
// in flight. Later changes share the next write, including while a disk is slow.
struct ShelfWriter {
    std::optional<Model> committed,writing;
    std::future<bool> result;
    bool dirty{};
    unsigned failures{};
    void begin(Model const& m){committed=m.snapshot();failures=0;}
    bool pump(Model& m,bool drain){
        for(;;){
            if(result.valid()){
                if(!drain&&result.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return true;
                bool ok=false;try{ok=result.get();}catch(...){}
                if(ok){committed=std::move(writing);failures=0;}
                writing.reset();
                if(!ok&&!dirty)return rollback(m);
            }
            if(!dirty)return true;
            dirty=false;
            try{
                writing=m.snapshot();
                result=std::async(std::launch::async,[this]{return writing->write_snapshot();});
            }catch(...){writing.reset();return rollback(m);}
            if(!drain)return true;
        }
    }
    bool rollback(Model& m){
        failures=std::min(5u,failures+1);
        auto rev=m.revision;auto callback=m.defer;
        m=committed->snapshot();m.revision=rev+1;m.defer=callback;
        return false;
    }
} shelf_writer;
struct FrameSample {int height;double finish,cost,upload;};
struct Shelf {
    std::shared_ptr<DropBatch> batch;
    std::vector<FrameSample>* probe{};
    std::set<std::wstring> selected,box_initial;
    bool boxing{},suppress_open{};
    RECT selection_box{};
    std::unique_ptr<Model> model;
    HWND window{},search{},editor{},editor_anchor{};
    bool editing_file{};std::unique_ptr<RenameJob> rename;
    std::vector<Tile> tiles;
    std::vector<std::wstring> roots;
    IconCache icons;
    ShelfViews views;
    SIZE painted{};
    struct MotionBand {
        int top{},opacity{},gradient{};
        bool valid{};
    } band;
    uint64_t reused_pixels{},submitted_pixels{};
    bool dismiss_after_menu{},presenting_geometry{};
    HWND label_tip{};
    std::wstring tip_text;
    uint64_t painted_revision{};
    std::vector<std::unique_ptr<Loose>> loose;
    DirectoryWatch watcher;
    uint64_t change_serial{};
    std::shared_ptr<DirectoryScan> scan,startup_scan;
    unique_handle lease,stop,ready;
    unsigned retry_ms{};
    ULONGLONG startup_since{};
    bool retry_pending{},recovering{};
    ULONGLONG protect_empty_until{};
    DWORD token{};
    bool session_suspended{};
    bool fixture{},preview{},layer_preview{},enabled{},expanded{},moving{},menu{},dragging{},mouse_inside{},stopping{},reduced_motion{};
    std::wstring group,editing_entry,drag_entry,drag_group,drag_origin,query;
    bool drag_started{},drag_groups{},drag_expanded{};
    uint64_t generation{};
    double scroll_hint_until{};
    int hovered{-1},pressed_tile{-1},scroll{},height{},target{};
    POINT pressed{};
    RECT layout_work{},startup_work{};
    ULONGLONG change_started{};
    bool resizing{},scrolling{},icons_due{};
    RECT viewport{};
    FrameClock clock;
    lb::motion::Spring height_motion,header_motion,opacity_motion,scroll_motion;
    lb::desktop_surface::Buffer surface,content_black,content_white;
    ShelfCache cache;
    struct Plate {int w,h,radius;COLORREF color,edge;lb::desktop_surface::Buffer surface;};
    std::list<Plate> plates;
    // EDIT owns native input, selection and IME. The layered shelf paints the
    // entire header and results in one composition, including the text.
    bool composing{},caret_on{},clear_pressed{},clear_hot{};
    int search_line{};
    std::wstring key_result;
    HBRUSH field_brush{};
    RECT editor_bounds{};
    HBRUSH edit_brush{};
    HHOOK outside{};UINT dpi{};HFONT font{},small{},heading{},caption{},compact{};
    struct Hover {float from{},value{},target{};double start{};};std::unordered_map<int,Hover> hovers;
} shelf;
bool floating_preview(){return shelf.preview&&!shelf.layer_preview;}
void protect_shelf_position(WINDOWPOS& pos){
    // A layered resize doesn't normally change z-order. Avoid enumerating the
    // entire desktop in host() before the guard rejects that case.
    if(shelf.fixture||floating_preview()||((pos.flags&SWP_NOZORDER)&&!(pos.flags&SWP_SHOWWINDOW)))return;
    lb::desktop_layer::protect_position(pos,lb::desktop_layer::host());
}
LRESULT CALLBACK shelf_proc(HWND,UINT,WPARAM,LPARAM);
LRESULT CALLBACK loose_proc(HWND,UINT,WPARAM,LPARAM);
LRESULT CALLBACK edit_keys(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR);
void schedule_collect();
void position_edits();
void paint(HWND);
bool render_frame(HWND,RECT,RECT,bool opacity_only=false,POINT* destination=nullptr);
void rebuild_loose();
void reflow();
// Shell property sheets can run on a different thread without retaining our
// icon HWND as their owner. Check only when collection is due, not on paints.
bool native_dialog_open(){bool found=false;EnumWindows([](HWND window,LPARAM value)->BOOL{DWORD pid{};GetWindowThreadProcessId(window,&pid);if(pid!=GetCurrentProcessId()||!IsWindowVisible(window))return TRUE;wchar_t name[32]{};GetClassNameW(window,name,32);if(wcscmp(name,L"#32770"))return TRUE;*reinterpret_cast<bool*>(value)=true;return FALSE;},LPARAM(&found));return found;}
bool owned_dialog(HWND window){auto popup=window?GetLastActivePopup(window):nullptr;return popup&&popup!=window&&popup!=shelf.search&&popup!=shelf.label_tip&&IsWindowVisible(popup);}
struct MoveEditor {
    bool was_expanded{},dirty{},failed{},reset{},pending_order{};
    int hot{},pressed{};
    POINT grab{};
    HMONITOR monitor{};
    RECT work{};
} move_editor;
bool interaction_busy() { return shelf.moving||shelf.boxing||shelf.rename||owned_dialog(shelf.window)||shelf.menu||shelf.dragging||!shelf.drag_group.empty()||!shelf.drag_entry.empty()||shelf.editor||std::any_of(shelf.loose.begin(),shelf.loose.end(),[](auto const& item){return item->dragging||item->hint_pressed||owned_dialog(item->window);}); }
struct MenuGuard {
    bool previous=shelf.menu;uint64_t generation=shelf.generation;
    MenuGuard(){shelf.menu=true;}
    ~MenuGuard(){if(generation==shelf.generation){shelf.menu=previous;schedule_collect();
        if(!previous&&std::exchange(shelf.dismiss_after_menu,false)&&shelf.expanded)
            PostMessageW(shelf.window,WM_APP+94,0,0);}}
    bool alive()const{return generation==shelf.generation&&shelf.window&&IsWindow(shelf.window)&&shelf.model&&!shelf.stopping;}
};
bool show_groups(wchar_t const* query){return shelf.drag_groups||(g_app.settings.organizer_view==2&&shelf.group.empty()&&!*query);}
int scaled(int value) { return MulDiv(value,int(shelf.dpi?shelf.dpi:GetDpiForSystem()),96); }
ShelfMetrics metrics(){return ShelfMetrics::make(g_app.settings.organizer_icon_size,int(shelf.dpi?shelf.dpi:GetDpiForSystem()));}
// Layered windows reconstruct a single per-pixel alpha. RGB subpixel coverage
// cannot be represented on that surface, especially over a changing wallpaper.
void shelf_fonts(){for(auto font:{shelf.font,shelf.small,shelf.heading,shelf.caption,shelf.compact})if(font)DeleteObject(font);auto create=[](int size,int weight,DWORD quality=ANTIALIASED_QUALITY){return CreateFontW(-scaled(size),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,quality,0,L"Microsoft YaHei UI");};
    // For labels, sample the higher resolution glyphs then reduce to neutral
    // coverage below. Some CJK fonts fall back to bitmap strikes with GDI AA.
    shelf.caption=create(13,FW_NORMAL,CLEARTYPE_QUALITY);
    shelf.compact=create(12,FW_NORMAL,CLEARTYPE_QUALITY);
    shelf.font=create(14,FW_NORMAL);shelf.small=create(12,FW_NORMAL);shelf.heading=create(16,FW_MEDIUM);if(shelf.search)SendMessageW(shelf.search,WM_SETFONT,WPARAM(shelf.font),TRUE);
    HDC dc=GetDC(nullptr);
    if(dc){
        auto prev=SelectObject(dc,shelf.font);TEXTMETRICW tm{};
        if(GetTextMetricsW(dc,&tm))shelf.search_line=tm.tmHeight;
        SelectObject(dc,prev);ReleaseDC(nullptr,dc);
    }
}

COLORREF mixed(COLORREF a,COLORREF b,int weight) { return RGB((GetRValue(a)*weight+GetRValue(b)*(255-weight))/255,(GetGValue(a)*weight+GetGValue(b)*(255-weight))/255,(GetBValue(a)*weight+GetBValue(b)*(255-weight))/255); }
COLORREF foreground(COLORREF color) { return GetRValue(color)*299+GetGValue(color)*587+GetBValue(color)*114>140000?RGB(24,34,43):RGB(240,245,251); }
std::vector<std::wstring> desktop_roots() {
    std::vector<std::wstring> result;
    for(auto const& id:{FOLDERID_Desktop,FOLDERID_PublicDesktop}) {
        PWSTR path=nullptr;
        if(FAILED(SHGetKnownFolderPath(id,KF_FLAG_DONT_VERIFY,nullptr,&path))) return {};
        result.emplace_back(path);CoTaskMemFree(path);
    }
    return result;
}
int cell_size() { return metrics().cell_width; }
int row_size() { return metrics().row_height; }
int base_height() { return metrics().collapsed_height(); }
HMONITOR startup_monitor() {
    if(auto target=lb::screens::resolve(g_app.settings.organizer_screen))return target;
    POINT anchor{};
    if(g_app.settings.organizer_custom_position)anchor={g_app.settings.organizer_x,g_app.settings.organizer_y};
    return MonitorFromPoint(anchor,MONITOR_DEFAULTTOPRIMARY);
}
RECT monitor_work(HMONITOR monitor) {
    MONITORINFO info{sizeof info};
    RECT work{};
    if(!GetMonitorInfoW(monitor,&info)||!IntersectRect(&work,&info.rcWork,&info.rcMonitor))return {};
    // GetWindowRect remains valid while our helper hides the bar with an empty
    // region. No synchronous Explorer IPC or system work-area writes here.
    for(auto name:{L"Shell_TrayWnd",L"Shell_SecondaryTrayWnd"})for(HWND bar=nullptr;(bar=FindWindowExW(nullptr,bar,name,nullptr));){RECT bounds{};if(GetWindowRect(bar,&bounds))work=reserve_taskbar(work,info.rcMonitor,bounds);}
    return work;
}
RECT monitor_work(){
    if(!shelf.moving)return monitor_work(startup_monitor());
    return monitor_work(MonitorFromWindow(shelf.window,MONITOR_DEFAULTTOPRIMARY));
}
int width(RECT work) { size_t count=shelf.model?(g_app.settings.organizer_view==2?shelf.model->groups.size()+shelf.views.pinned_count(*shelf.model):shelf.views.list(*shelf.model,g_app.settings.organizer_view,L"",L"").size()):10;int cells=std::clamp(int(count)+1,4,11);return std::max(1,std::min(cell_size()*cells+scaled(24),int(work.right-work.left)-scaled(32))); }
RECT layout_bounds(RECT work,int height){
    auto const& settings=g_app.settings;
    if(settings.organizer_screen){
        auto screenId=lb::screens::resolve(settings.organizer_screen)?settings.organizer_screen:lb::screens::identity(startup_monitor());
        for(auto const& pos:settings.screen_positions)if(pos.screen==screenId){
            int w=width(work);
            return shelf_bounds(work,w,height,settings.organizer_alignment,scaled(22),true,
                work.left+lb::screens::absolute(pos.x,work.right-work.left-w),
                work.top+lb::screens::absolute(pos.y,work.bottom-work.top-height));
        }
    }
    return shelf_bounds(work,width(work),height,g_app.settings.organizer_alignment,scaled(22),
                       g_app.settings.organizer_custom_position!=0,g_app.settings.organizer_x,g_app.settings.organizer_y);
}
bool place(int height,RECT const* known_work=nullptr) {
    if(shelf.dragging&&shelf.moving) return false;
    RECT work=known_work?*known_work:monitor_work();
    if(IsRectEmpty(&work))return false;
    RECT current{};GetWindowRect(shelf.window,&current);
    RECT bounds=shelf.moving&&move_editor.dirty?
        shelf_bounds(work,width(work),height,g_app.settings.organizer_alignment,scaled(22),
                     !move_editor.reset,current.left,current.top):layout_bounds(work,height);
    bool changed=!EqualRect(&current,&bounds);
    bool presented=false;
    if(changed&&known_work&&shelf.model){
        // Move, resize and supply the matching pixels in one compositor call.
        RECT client{0,0,bounds.right-bounds.left,bounds.bottom-bounds.top};POINT origin{bounds.left,bounds.top};
        shelf.presenting_geometry=true;scope_exit finish([]{shelf.presenting_geometry=false;});
        presented=render_frame(shelf.window,client,client,false,&origin);
    }
    if(changed&&!presented){if(floating_preview()||shelf.fixture)SetWindowPos(shelf.window,HWND_TOP,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,SWP_NOACTIVATE|SWP_NOREDRAW);else lb::desktop_layer::place(shelf.window,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,SWP_NOREDRAW);}
    shelf.height=bounds.bottom-bounds.top;shelf.layout_work=work;position_edits();
    if(changed&&!presented)InvalidateRect(shelf.window,nullptr,FALSE);
    return presented;
}
LRESULT CALLBACK outside_click(int code,WPARAM wp,LPARAM lp) {
    // Reuse one event-driven hook. No mouse polling and no Shell IPC on moves.
    if(code==HC_ACTION&&wp==WM_RBUTTONDOWN){
        auto point=reinterpret_cast<MSLLHOOKSTRUCT*>(lp)->pt;auto window=WindowFromPoint(point);wchar_t type[64]{};
        GetClassNameW(window,type,64);bool desktop=!wcscmp(type,L"SysListView32")||!wcscmp(type,L"SHELLDLL_DefView")||!wcscmp(type,L"WorkerW")||!wcscmp(type,L"Progman");
        auto root=GetAncestor(window,GA_ROOT);GetClassNameW(root,type,64);desktop=desktop&&(!wcscmp(type,L"WorkerW")||!wcscmp(type,L"Progman"));
        if(desktop)arrival_anchor.capture(point,GetTickCount64());else if(wcscmp(type,L"#32768"))arrival_anchor.valid=false;
    }
    if(code==HC_ACTION&&(wp==WM_LBUTTONDOWN||wp==WM_RBUTTONDOWN)&&shelf.expanded){
        auto point=reinterpret_cast<MSLLHOOKSTRUCT*>(lp)->pt;RECT bounds{};GetWindowRect(shelf.window,&bounds);
        if(!PtInRect(&bounds,point)){
            if(shelf.menu){
                wchar_t kind[64]{};auto target=WindowFromPoint(point);GetClassNameW(target,kind,64);
                if(wcscmp(kind,L"#32768")&&!lb::desktop_layer::is_surface(target))shelf.dismiss_after_menu=true;
            }else if(!interaction_busy())PostMessageW(shelf.window,WM_APP+94,0,0);
        }
    }
    return CallNextHookEx(shelf.outside,code,wp,lp);
}
// Filtering never moves the search field out from underneath the pointer.
// Size for the unfiltered view. Extra rows (e.g. matches across groups) scroll.
static size_t item_count(wchar_t const* query){
    auto& model=*shelf.model;
    return show_groups(query)?model.groups.size()+(shelf.drag_groups?0:shelf.views.pinned_count(model)):
        shelf.views.list(model,g_app.settings.organizer_view,query,shelf.group).size();
}
int expanded_height(){
    RECT work=monitor_work();
    return metrics().expanded_height(int(item_count(L"")),width(work),
        std::max(base_height(),int(work.bottom-work.top)-scaled(80)),scaled(58));
}
struct SearchLayout { RECT field,edit,clear,count,title; };
static SearchLayout search_layout(int width){
    int margin=scaled(16),available=std::max(1,width-margin*2);
    int title=shelf.group.empty()?0:std::clamp(available/3,0,std::max(0,available-scaled(193)));
    int w=std::min(scaled(454),available-title);
    int x=title?width-margin-w:(width-w)/2,y=scaled(11),cy=y+scaled(18);
    int count=w>=scaled(280)?scaled(82):0;
    int line=std::min(scaled(32),shelf.search_line?shelf.search_line:scaled(20));
    RECT field{x,y,x+w,y+scaled(36)};
    RECT clear{x+w-scaled(34),y,x+w,field.bottom};
    RECT badge{clear.left-count,y,clear.left,field.bottom};
    int left=x+scaled(34);
    return {field,{left,cy-line/2,std::max<LONG>(left+1,badge.left-scaled(3)),cy-line/2+line},
        clear,badge,{margin+scaled(4),y,x-scaled(12),field.bottom}};
}
static SearchLayout current_search(){
    RECT client{};GetClientRect(shelf.window,&client);
    return search_layout(client.right);
}
static void invalidate_search(){
    if(shelf.window&&shelf.expanded&&!shelf.drag_groups){
        auto r=current_search().field;
        InvalidateRect(shelf.window,&r,FALSE);
    }
}
static bool search_active(){return shelf.expanded&&!shelf.drag_groups&&shelf.search;}
static COLORREF search_accent(COLORREF background){
    return GetRValue(foreground(background))>128?RGB(142,227,201):RGB(16,109,90);
}
static COLORREF field_color(){
    auto bg=g_app.settings.organizer_color;
    return mixed(bg,foreground(bg),235);
}
void invalidate_tile(int index,bool icon_only=false){
    if(index<0||size_t(index)>=shelf.tiles.size())return;
    auto bounds=shelf.tiles[size_t(index)].bounds;
    if(icon_only)bounds.bottom-=metrics().label;
    InvalidateRect(shelf.window,&bounds,FALSE);
}
void stop_scroll(){
    shelf.scroll_motion.reset(shelf.scroll);shelf.scrolling=false;
}
void release_later(){
    if(!shelf.expanded&&!shelf.resizing)SetTimer(shelf.window,12,4500,nullptr);
}
int scroll_limit(HWND window);
static void restore_anchor(){
    if(!shelf.expanded||!shelf.model){shelf.scroll=0;return;}
    auto const& model=*shelf.model;
    auto m=metrics();RECT client{};GetClientRect(shelf.window,&client);
    if(!shelf.tiles.empty()&&shelf.scroll>0&&!shelf.drag_groups){
        auto const& tile=shelf.tiles.front();
        bool groups=show_groups(shelf.query.c_str());
        auto const& list=groups?shelf.views.list(model,0,L"",L""):
            shelf.views.list(model,g_app.settings.organizer_view,shelf.query,shelf.group);
        size_t count=groups?shelf.views.pinned_count(model):list.size();
        size_t at=SIZE_MAX;
        if(groups&&tile.group){
            for(size_t i=0;i<model.groups.size();++i)if(model.groups[i].id==tile.identity){at=count+i;break;}
        }else if(!tile.group){
            for(size_t i=0;i<count;++i)if(model.entries[list[i]].path==tile.identity){at=i;break;}
        }
        if(at!=SIZE_MAX){
            int subrow=std::clamp(int(shelf.viewport.top-tile.bounds.top),0,m.row_height-1);
            shelf.scroll=int(at/m.columns(client.right))*m.row_height+subrow;
        }
    }
    shelf.scroll=std::clamp(shelf.scroll,0,scroll_limit(shelf.window));
}
static void close_label_tip(){
    if(auto tip=std::exchange(shelf.label_tip,nullptr)){
        KillTimer(shelf.window,19);
        if(IsWindow(tip))DestroyWindow(tip);
        shelf.tip_text.clear();
    }
}
void order_shelf(){
    if(!shelf.window||shelf.fixture||floating_preview())return;
    auto area=layout_bounds(shelf.layout_work,shelf.target);
    lb::desktop_layer::set_shelf(shelf.window,(shelf.expanded||shelf.moving)&&!IsRectEmpty(&area)?&area:nullptr);
}
void reflow(){
    close_label_tip();
    if(!shelf.window)return;
    shelf.resizing=false;shelf.hovered=shelf.pressed_tile=-1;
    shelf.hovers.clear();shelf.painted={};
    shelf.target=shelf.expanded?expanded_height():base_height();
    shelf.height_motion.reset(shelf.target);shelf.header_motion.reset(shelf.expanded?scaled(48):0);
    restore_anchor();stop_scroll();shelf.tiles.clear();
    place(shelf.target);order_shelf();InvalidateRect(shelf.window,nullptr,FALSE);
    release_later();
}
HICON icon_for(Entry const& entry,int size);
void hover_to(int index){
    if(index==shelf.hovered)return;
    close_label_tip();
    if(index>=0&&shelf.window&&!shelf.fixture){
        TRACKMOUSEEVENT track{sizeof track,TME_HOVER|TME_LEAVE,shelf.window,550};
        TrackMouseEvent(&track);
    }
    auto now=FrameClock::now();
    for(auto& [i,h]:shelf.hovers)if(h.target>0){
        h.from=h.value;h.target=0;h.start=now;
    }
    shelf.hovered=index;
    if(index>=0){
        // Queue the enlarged bitmap at pointer entry instead of waiting for
        // the first zoom frame. The existing image remains usable meanwhile.
        if(size_t(index)<shelf.tiles.size()&&shelf.model){
            auto const& tile=shelf.tiles[index];
            if(!tile.group&&tile.index<shelf.model->entries.size()&&tile.current(*shelf.model))
                icon_for(shelf.model->entries[tile.index],int(std::lround(metrics().icon*1.17)));
        }
        auto& h=shelf.hovers[index];h.from=h.value;h.target=1;h.start=now;
    }
    if(shelf.reduced_motion){
        for(auto& [i,h]:shelf.hovers){h.value=h.target;invalidate_tile(i);}
        std::erase_if(shelf.hovers,[](auto const& pair){return !pair.second.target;});
    }else if(!shelf.hovers.empty())shelf.clock.request(shelf.window);
}
void hover_opacity(bool inside){
    shelf.mouse_inside=inside;
    int target=std::min(255,g_app.settings.organizer_opacity+(inside?24:0));
    if(target==shelf.opacity_motion.target)return;
    shelf.opacity_motion.aim(target);
    if(shelf.reduced_motion){shelf.opacity_motion.reset(target);InvalidateRect(shelf.window,nullptr,FALSE);}
    else shelf.clock.request(shelf.window);
}
void animate(bool expanded) {
    KillTimer(shelf.window,12);
    shelf.key_result.clear();shelf.clear_hot=shelf.clear_pressed=false;
    if(!expanded)shelf.selected.clear();
    shelf.expanded=expanded;
    if(expanded)shelf.band.valid=false;
    shelf.scroll_hint_until=0;shelf.scroll=0;stop_scroll();
    shelf.hovered=shelf.pressed_tile=-1;shelf.hovers.clear();
    shelf.target=expanded?expanded_height():base_height();
    shelf.band.gradient=std::max(shelf.height,shelf.target);
    if(expanded)order_shelf();
    if(!shelf.height_motion.value)shelf.height_motion.reset(shelf.height?shelf.height:base_height());
    shelf.height_motion.aim(shelf.target);shelf.header_motion.aim(expanded?scaled(48):0);
    shelf.resizing=!shelf.reduced_motion;
    if(!expanded&&!shelf.resizing)order_shelf();
    if(shelf.resizing){
        // Allocate the final surface once. Growing in 128px steps on the
        // animation path can otherwise discard the bitmap on several frames.
        RECT bounds=layout_bounds(shelf.layout_work,std::max(shelf.height,shelf.target));
        auto previous=shelf.surface.storage();
        if(!IsRectEmpty(&bounds)&&shelf.surface.reserve(bounds.right-bounds.left,bounds.bottom-bounds.top+scaled(48))&&previous!=shelf.surface.storage()){
            shelf.painted={};shelf.band.valid=false;
        }
        shelf.clock.request(shelf.window);
    }else{
        shelf.height_motion.reset(shelf.target);shelf.header_motion.reset(shelf.header_motion.target);
        place(shelf.target);release_later();
    }
    position_edits();
    if(!expanded){
        shelf.composing=false;shelf.group.clear();shelf.query.clear();
        SetWindowTextW(shelf.search,L"");
    }
    InvalidateRect(shelf.window,nullptr,FALSE);
    if(expanded&&!shelf.fixture&&!shelf.outside) shelf.outside=SetWindowsHookExW(WH_MOUSE_LL,outside_click,g_app.instance,0);
    // Keep the hook while collapsed so a desktop New menu still has an anchor.
}
void schedule_collect() {
    if(!shelf.window||!shelf.model)return;KillTimer(shelf.window,3);if(!g_app.settings.organizer_auto_collect) return;
    auto now=std::chrono::steady_clock::now();std::chrono::milliseconds delay=std::chrono::minutes(1);bool pending=false;
    for(auto const& entry:shelf.model->entries) if(entry.loose&&!entry.manual_loose&&!lb::prefs::excluded(entry.path)) { pending=true;delay=std::min(delay,std::chrono::duration_cast<std::chrono::milliseconds>(entry.due-now)); }
    if(pending) SetTimer(shelf.window,3,UINT(std::clamp<int64_t>(delay.count(),interaction_busy()?200:100,60000)),nullptr);
}
std::wstring icon_key(Entry const& entry){return IconCache::shelf_key(entry.path,entry.modified,entry.directory,entry.system);}
HICON icon_for(Entry const& entry,int size) {
    return shelf.icons.get(icon_key(entry),entry.path,entry.directory,entry.system,size);
}
void draw_plate(HDC dc,RECT tile,int radius,COLORREF color,COLORREF edge){
    int opacity=std::clamp(g_app.settings.icon_opacity,0,100);if(!opacity)return;
    if(opacity==100){rounded(dc,tile,radius,color,edge);return;}
    int w=tile.right-tile.left,h=tile.bottom-tile.top;
    auto& cache=shelf.plates;
    auto it=std::find_if(cache.begin(),cache.end(),[&](auto const& p){
        return p.w==w&&p.h==h&&p.radius==radius&&p.color==color&&p.edge==edge;
    });
    if(it==cache.end()){
        if(cache.size()==16)cache.pop_back();
        auto& p=cache.emplace_front();p.w=w;p.h=h;p.radius=radius;p.color=color;p.edge=edge;
        if(!p.surface.reserve(w,h)){cache.pop_front();return;}
        auto dc=p.surface.dc();RECT local{0,0,w,h};unique_gdi<HBRUSH> fill(CreateSolidBrush(color));FillRect(dc,&local,fill.get());
        rounded(dc,local,radius,color,edge);GdiFlush();
        lb::desktop_surface::mask(p.surface.pixels(),p.surface.stride(),w,h,float(radius)/2);
    }else cache.splice(cache.begin(),cache,it);
    auto source=cache.front().surface.dc();
    BLENDFUNCTION blend{AC_SRC_OVER,0,BYTE((opacity*255+50)/100),AC_SRC_ALPHA};
    AlphaBlend(dc,tile.left,tile.top,w,h,source,0,0,w,h,blend);
}
static int label_width(HDC dc,HFONT font,std::wstring const& name){
    SIZE extent{};
    auto old=SelectObject(dc,font);
    GetTextExtentPoint32W(dc,name.c_str(),int(name.size()),&extent);
    SelectObject(dc,old);
    return extent.cx;
}
// Use the same integer margins for ellipsis, compact text and hover tips.
static RECT label_rect(RECT cell,int height){
    const int pad=scaled(2);
    return {cell.left+pad,cell.bottom-height,cell.right-std::min(pad,scaled(4)-pad),cell.bottom-pad};
}
static void draw_label(HDC dc,std::wstring const& name,RECT b,COLORREF ink){
    const int w=b.right-b.left;
    auto font=shelf.caption;
    if(label_width(dc,font,name)>w&&label_width(dc,shelf.compact,name)<=w)font=shelf.compact;
    draw_text(dc,name.c_str(),b,font,ink,DT_CENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
}
void draw_entry(HDC dc,Entry const& entry,RECT cell,float hover,COLORREF background,bool pressed,HICON icon,bool label_visible=true) {
    auto m=metrics();int icon_size=m.icon,zoom=int(std::lround(icon_size*(.17f*hover-(pressed?.06f:0.f))));
    int tile_side=m.tile,cx=(cell.left+cell.right)/2,top=cell.top+scaled(5);RECT tile{cx-tile_side/2,top,cx+(tile_side+1)/2,top+tile_side};
    auto plate=mixed(g_app.settings.icon_color,background,150);if(hover>0||pressed)plate=mixed(plate,foreground(background),255-int(hover*18)-(pressed?12:0));
    draw_plate(dc,tile,scaled(18),plate,mixed(plate,background,180));
    // Cache the resting and enlarged endpoints, never every animation step.
    int size=icon_size+zoom;
    if(icon){DrawIconEx(dc,cx-size/2,top+(tile_side-size)/2,icon,size,size,0,nullptr,DI_NORMAL);}
    if(entry.pin){
        RECT badge{tile.right-scaled(18),tile.top,tile.right+scaled(1),tile.top+scaled(16)};
        rounded(dc,badge,scaled(9),RGB(36,83,71),RGB(144,204,182));
        auto rank=std::to_wstring(entry.pin);
        draw_text(dc,rank.c_str(),badge,shelf.small,RGB(247,255,250),DT_CENTER|DT_VCENTER|DT_SINGLELINE);
    }
    if(!label_visible)return;
    draw_label(dc,entry.name,label_rect(cell,m.label),foreground(background));

}
// Cached BGRA is premultiplied. SSE2 is part of the x64 baseline. Apply
// src + dst * (255-src.a)/255, including the alpha channel, four pixels at a time.
static void blend_span(uint32_t* dst,uint32_t const* src,int count){
    const auto zero=_mm_setzero_si128(),ones=_mm_set1_epi16(1);
    auto over=[&](__m128i fg,__m128i bg){
        auto alpha=_mm_shufflehi_epi16(_mm_shufflelo_epi16(fg,0xff),0xff);
        auto x=_mm_mullo_epi16(bg,_mm_sub_epi16(_mm_set1_epi16(255),alpha));
        auto back=_mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(x,ones),_mm_srli_epi16(x,8)),8);
        return _mm_add_epi16(fg,back);
    };
    for(;count>=4;count-=4,dst+=4,src+=4){
        auto s=_mm_loadu_si128(reinterpret_cast<__m128i const*>(src));
        auto d=_mm_loadu_si128(reinterpret_cast<__m128i const*>(dst));
        auto low=over(_mm_unpacklo_epi8(s,zero),_mm_unpacklo_epi8(d,zero));
        auto high=over(_mm_unpackhi_epi8(s,zero),_mm_unpackhi_epi8(d,zero));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst),_mm_packus_epi16(low,high));
    }
    for(;count>0;--count,++dst,++src){
        unsigned a=255-(*src>>24),out=*src;
        for(int shift:{0,8,16,24})out+=(((*dst>>shift)&255)*a/255)<<shift;
        *dst=out;
    }
}
static void composite_cell(CellRaster const& cell,RECT rect,RECT clip){
    RECT area{};
    rect.bottom=rect.top+cell.h;rect.right=rect.left+cell.w;
    if(!IntersectRect(&area,&rect,&clip))return;
    for(int y=area.top;y<area.bottom;++y){
        int line=y-rect.top;
        auto [left,right]=cell.spans[line];
        int x=std::max(int(area.left),int(rect.left)+left);
        int end=std::min(int(area.right),int(rect.left)+right);
        if(x<end)blend_span(shelf.surface.pixels()+size_t(y)*shelf.surface.stride()+x,
            cell.rgba.data()+size_t(line)*cell.w+(x-rect.left),end-x);
    }
}
template<typename Draw>
static bool rasterize(CellRaster& cell,int w,int h,Draw draw,int label_height=0){
    auto& black=shelf.content_black;
    auto& white=shelf.content_white;
    if(!black.reserve(w,h)||!white.reserve(w,h))return false;
    RECT rect{0,0,w,h};
    FillRect(black.dc(),&rect,HBRUSH(GetStockObject(BLACK_BRUSH)));
    FillRect(white.dc(),&rect,HBRUSH(GetStockObject(WHITE_BRUSH)));
    draw(black.dc(),rect);draw(white.dc(),rect);GdiFlush();
    cell.w=w;cell.h=h;cell.rgba.resize(size_t(w)*h);cell.spans.resize(h);
    for(int y=0;y<h-label_height;++y){
        auto a=black.pixels()+size_t(y)*black.stride();
        auto b=white.pixels()+size_t(y)*white.stride();
        auto target=cell.rgba.data()+size_t(y)*w;
        int first=w,end=0;
        for(int x=0;x<w;++x){
            uint32_t pixel=lb::desktop_surface::composite(0,a[x],b[x],0);
            target[x]=pixel;
            if(pixel){first=std::min(first,x);end=x+1;}
        }
        cell.spans[y]={first,end};
    }
    return true;
}
// Build a narrow neutral keyline underneath the glyphs, never a rectangle
// under the whole label. Only run once per cached cell, never on hover frames.
// Reuse the completed white pass as scratch so there is no per-label allocation.
static void protect_label(CellRaster& cell,int height,COLORREF ink){
    int first=std::max(0,cell.h-height),width=cell.w;
    auto mask=shelf.content_white.pixels();
    int stride=shelf.content_white.stride();
    const bool feather=scaled(1)>1,light=GetRValue(ink)>128;
    // A single white-on-black glyph pass is sufficient for the label. Combine
    // RGB subpixels into one coverage and expand horizontally into scratch.
    for(int y=first;y<cell.h;++y){
        auto src=shelf.content_black.pixels()+size_t(y)*shelf.content_black.stride();
        auto dst=cell.rgba.data()+size_t(y)*width;
        auto row=mask+size_t(y)*stride;
        for(int x=0;x<width;++x){
            auto c=src[x];
            unsigned a=((c&255)+2*((c>>8)&255)+((c>>16)&255)+2)/4;
            dst[x]=(a<<24)|((GetRValue(ink)*a/255)<<16)|((GetGValue(ink)*a/255)<<8)|(GetBValue(ink)*a/255);
        }
        for(int x=0;x<width;++x){
            unsigned a=std::max({dst[std::max(0,x-1)],dst[x],dst[std::min(width-1,x+1)]})>>24;
            if(feather)a=std::max(a,std::max(dst[std::max(0,x-2)],dst[std::min(width-1,x+2)])>>25);
            row[x]=a;
        }
    }
    for(int y=first;y<cell.h;++y){
        auto row=mask+size_t(y)*stride;
        auto prev=y>first?row-stride:row,next=y+1<cell.h?row+stride:row;
        auto up=y>first+1?prev-stride:prev,down=y+2<cell.h?next+stride:next;
        auto dst=cell.rgba.data()+size_t(y)*width;
        int begin=width,end=0;
        for(int x=0;x<width;++x){
            auto a=std::max({prev[x],row[x],next[x]});
            if(feather)a=std::max(a,std::max(up[x],down[x])/2);
            if(!a)continue;
            // Source over a neutral black/white stroke, in premultiplied BGRA.
            auto back=(a*152*(255-(dst[x]>>24))+32512)/65025;
            dst[x]+=back*(light?0x01000000u:0x01010101u);
            begin=std::min(begin,x);end=x+1;
        }
        cell.spans[y]={begin,end};
    }
}
static void draw_search(HDC dc,RECT search,COLORREF background){
    int cx=(search.left+search.right)/2,cy=search.top+scaled(5)+metrics().tile/2,r=scaled(10);
    unique_gdi<HPEN> pen(CreatePen(PS_SOLID,scaled(2),foreground(background)));
    auto prior=SelectObject(dc,pen.get()),brush=SelectObject(dc,GetStockObject(NULL_BRUSH));
    Ellipse(dc,cx-r,cy-r,cx+r,cy+r);MoveToEx(dc,cx+scaled(7),cy+scaled(7),nullptr);
    LineTo(dc,cx+scaled(15),cy+scaled(15));SelectObject(dc,prior);SelectObject(dc,brush);

}
static size_t raster_key(Tile const& tile){
    if(tile.index==SIZE_MAX)return SIZE_MAX;
    return 2*tile.index+size_t(tile.group);
}
static CellRaster* cell_image(Tile const& tile,float hover,bool pressed){
    auto& cache=shelf.cache;
    auto key=raster_key(tile);
    bool dynamic=tile.index!=SIZE_MAX&&(hover>0||pressed);
    if(!dynamic){
        auto it=cache.cells.find(key);
        if(it!=cache.cells.end()){it->second.last_use=++cache.use;return &it->second;}
    }
    auto& cell=dynamic?cache.transient:cache.cells[key];
    cell.dependencies.clear();cell.missing=false;
    auto const& model=*shelf.model;
    COLORREF background=g_app.settings.organizer_color;
    auto m=metrics();
    auto resolve=[&](Entry const& entry,int size){
        auto& id=cell.dependencies.emplace_back(icon_key(entry));
        auto icon=shelf.icons.get(id,entry.path,entry.directory,entry.system,size);
        if(!icon)cell.missing=true;
        return icon;
    };
    HICON images[4]{};
    int side=m.tile,gap=scaled(4),mini=(side-scaled(14)-gap)/2;
    if(tile.group){
        auto const& covers=shelf.views.group_covers(model);
        auto cover=covers.find(tile.identity);
        if(cover!=covers.end())for(size_t k=0;k<cover->second.size()&&k<4;++k)
            images[k]=resolve(model.entries[cover->second[k]],hover>0?mini+int(mini*.1f):mini);
    }else if(tile.index!=SIZE_MAX){
        auto const& entry=model.entries[tile.index];
        if(!dynamic){
            cell.identity=entry.path;cell.label=entry.name;cell.pin=entry.pin;
            cell.modified=entry.modified;cell.folder=entry.directory;cell.system=entry.system;
        }
        images[0]=resolve(entry,hover>0?int(std::lround(m.icon*1.17)):m.icon);
    }
    // A tall shelf may have more visible cells than the shell HICON LRU.
    // Keep the resting pixels while its hover bitmap is being reloaded.
    if(dynamic&&cell.missing){
        auto idle=cache.cells.find(key);
        if(idle!=cache.cells.end()&&!idle->second.missing)return &idle->second;
    }
    auto draw=[&](HDC dc,RECT bounds){
        bool caption=!dynamic&&dc==shelf.content_black.dc();
        if(tile.group){
            auto const& group=model.groups[tile.index];
            int cx=m.cell_width/2,top=scaled(5);
            RECT plate{cx-side/2,top,cx+(side+1)/2,top+side};
            draw_plate(dc,plate,scaled(14),mixed(group.color,background,120),mixed(group.color,background,85));
            int grid=2*mini+gap,x=cx-grid/2,y=top+(side-grid)/2;
            int zoom=int(mini*(.1f*hover-(pressed?.06f:0.f)));
            for(int k=0;k<4;++k)if(images[k])
                DrawIconEx(dc,x+k%2*(mini+gap)-zoom/2,y+k/2*(mini+gap)-zoom/2,images[k],mini+zoom,mini+zoom,0,nullptr,DI_NORMAL);
            if(caption)draw_label(dc,group.name,label_rect(bounds,m.label),RGB(255,255,255));
        }else if(tile.index==SIZE_MAX){
            draw_search(dc,bounds,background);
            if(caption)draw_text(dc,tr(L"搜索",L"Search"),RECT{0,bounds.bottom-m.label,bounds.right,bounds.bottom-scaled(2)},shelf.caption,RGB(255,255,255),DT_CENTER|DT_SINGLELINE);
        }else{
            const auto& entry=model.entries[tile.index];
            draw_entry(dc,entry,bounds,hover,background,pressed,images[0],false);
            if(caption)draw_label(dc,entry.name,label_rect(bounds,m.label),RGB(255,255,255));
        }
    };
    if(!rasterize(cell,m.cell_width,m.row_height-(dynamic?m.label:0),draw,dynamic?0:m.label)){
        if(!dynamic)cache.cells.erase(key);
        return nullptr;
    }
    if(!dynamic){
        protect_label(cell,m.label,foreground(background));
        cell.last_use=++cache.use;cache.bytes+=cell.bytes();
    }
    return &cell;
}
static uint32_t tint(COLORREF color,unsigned alpha){
    return (alpha<<24)|((GetRValue(color)*alpha/255)<<16)|((GetGValue(color)*alpha/255)<<8)|(GetBValue(color)*alpha/255);
}
static void fill_panel(RECT client,RECT area,COLORREF base,BYTE opacity,int gradient=0){
    auto top=base,bottom=base;
    if(g_app.settings.organizer_glass){
        top=mixed(base,RGB(226,242,247),230);
        bottom=mixed(base,RGB(18,27,37),235);
    }
    uint32_t edge=tint(mixed(base,RGB(225,242,250),220),opacity);
    int corner=std::min({scaled(18),int(client.right)/2,int(client.bottom)/2});
    for(int y=area.top;y<area.bottom;++y){
        auto row=shelf.surface.pixels()+size_t(y)*shelf.surface.stride();
        uint32_t fill=tint(mixed(bottom,top,std::min(255,255*(y+(gradient?shelf.surface.origin():0))/(gradient?gradient:int(client.bottom)))),opacity);
        std::fill(row+area.left,row+area.right,fill);
        int distance=std::min(y,int(client.bottom)-1-y);
        if(distance<1)continue;
        if(distance>=corner){
            for(int x:{1,int(client.right)-2})if(x>=area.left&&x<area.right)row[x]=edge;
            continue;
        }
        // Span the arc between consecutive scanlines, including the pixels
        // near the horizontal tangent; one point per line leaves small gaps.
        int radius=corner-1,d=corner-distance;
        auto inset=[&](int dy){return corner-int(std::lround(std::sqrt(radius*radius-dy*dy)));};
        int start=inset(d-1),stop=distance==1?int(client.right)-start:std::max(start+1,inset(d));
        auto fill_edge=[&](int l,int r){
            l=std::max(l,int(area.left));r=std::min(r,int(area.right));
            if(l<r)std::fill(row+l,row+r,edge);
        };
        fill_edge(start,stop);
        if(distance>1)fill_edge(client.right-stop,client.right-start);
    }
}
static void outline(RECT rect,RECT clip){
    RECT area{};if(!IntersectRect(&area,&rect,&clip))return;
    for(int y=area.top;y<area.bottom;++y){
        auto pixels=shelf.surface.pixels()+size_t(y)*shelf.surface.stride();
        if(y==rect.top||y==rect.bottom-1)std::fill(pixels+area.left,pixels+area.right,0xff6cd7b7u);
        else{
            if(area.left==rect.left)pixels[area.left]=0xff6cd7b7u;
            if(area.right==rect.right)pixels[area.right-1]=0xff6cd7b7u;
        }
    }
}
static void layout_cells(RECT client,ShelfMetrics m,int top,bool groups,wchar_t const* query){
    auto& model=*shelf.model;
    int columns=m.columns(client.right);
    auto const* entries=groups?nullptr:&shelf.views.list(model,g_app.settings.organizer_view,query,shelf.group);
    size_t pins=groups&&!shelf.drag_groups?shelf.views.pinned_count(model):0;
    size_t count=groups?pins+model.groups.size():entries->size();
    int row=m.row_height,offset=shelf.expanded?shelf.scroll:0;
    bool list=shelf.expanded||(shelf.resizing&&client.bottom>m.collapsed_height());
    int bottom=std::max(top,int(client.bottom)-scaled(6));
    shelf.viewport={0,top,client.right,bottom};
    // Center a short result row under the query. Layout and picking both
    // consume these same cell bounds. Ordinary desktop positions stay put.
    int left=m.margin;
    if(shelf.expanded&&!groups&&*query&&count<size_t(columns))
        left=(client.right-int(count)*m.cell_width)/2;
    size_t first=size_t(offset/row)*columns;
    int y0=top-offset%row;
    size_t limit=list?size_t((bottom-y0+row-1)/row)*columns:size_t(std::min(10,columns-1));
    size_t n=first,used=0;
    auto put=[&](RECT bounds,size_t index,bool group,std::wstring const& identity){
        if(used>=shelf.tiles.size())shelf.tiles.emplace_back();
        auto& tile=shelf.tiles[used++];tile.bounds=bounds;tile.index=index;tile.group=group;
        if(tile.identity!=identity)tile.identity=identity;
    };
    for(;n<count&&n<first+limit;++n){
        auto at=n-first;
        int x=left+int(at%columns)*m.cell_width,y=y0+int(at/columns)*row;
        bool group=groups&&n>=pins;
        size_t index=group?n-pins:groups?shelf.views.list(model,0,L"",L"")[n]:(*entries)[n];
        put({x,y,x+m.cell_width,y+row},index,group,group?model.groups[index].id:model.entries[index].path);
    }
    if(!list)put({client.right-m.cell_width-m.margin,top,client.right-m.margin,top+row},SIZE_MAX,false,L"");
    shelf.tiles.resize(used);
}
static void prefetch(bool groups,ShelfMetrics m,RECT client,wchar_t const* query){
    if(shelf.fixture||shelf.scrolling||shelf.resizing)return;
    auto& model=*shelf.model;
    // Keep the visible icons ahead of lookahead and hover variants in the
    // bounded shell cache. Don't evict a large viewport with speculative work.
    if(shelf.tiles.size()>88)return;
    int columns=m.columns(client.right);
    if(!groups){
        auto const& rows=shelf.views.list(model,g_app.settings.organizer_view,query,shelf.group);
        size_t start=shelf.expanded?size_t(shelf.scroll/m.row_height)*columns+shelf.tiles.size():
            (shelf.tiles.empty()?0:shelf.tiles.size()-1);
        for(size_t n=start;n<std::min(rows.size(),start+size_t(columns));++n)
            icon_for(model.entries[rows[n]],m.icon);
    }
    for(size_t n=0;n<std::min(shelf.tiles.size(),size_t(columns));++n){
        auto const& t=shelf.tiles[n];
        if(!t.group&&t.index<model.entries.size())icon_for(model.entries[t.index],int(std::lround(m.icon*1.17)));
        if(t.group&&shelf.tiles.size()<=12){
            auto const& covers=shelf.views.group_covers(model);
            int mini=(m.tile-scaled(14)-scaled(4))/2;
            if(auto it=covers.find(t.identity);it!=covers.end())for(auto i:it->second)
                icon_for(model.entries[i],mini+int(mini*.1f));
        }
    }
}
// The input, result count, group title and empty state use the same viewport
// and the same filtered indices as hit-testing, including during animation.
static void paint_search(RECT client,RECT dirty,int top,COLORREF background){
    if(!search_active()||(dirty.top>=top&&!shelf.tiles.empty()))return;
    auto layout=search_layout(client.right);
    auto fg=foreground(background),fill=field_color();
    auto muted=mixed(fg,fill,174);
    auto accent=search_accent(background);
    bool focus=GetFocus()==shelf.search;
    auto& cell=shelf.cache.transient;
    auto layer=[&](RECT area,RECT clip,auto draw,bool idle_field=false){
        RECT part{};
        if(!IntersectRect(&part,&area,&clip)||!IntersectRect(&part,&part,&dirty))return;
        const int w=area.right-area.left,h=area.bottom-area.top;
        // Never cache typed text, IME composition, caret or focus state. The
        // skin already tracks DPI, language and colours. Only the empty field
        // is invariant across scroll frames and icon/opacity animations.
        if(idle_field&&size_t(w)*h<=128*1024){
            auto& saved=shelf.cache.search_prompt;
            const bool in_group=!shelf.group.empty();
            if(saved.w!=w||saved.h!=h||shelf.cache.prompt_in_group!=in_group){
                if(!rasterize(saved,w,h,draw))return;
                shelf.cache.prompt_in_group=in_group;
            }
            composite_cell(saved,area,part);
        }else if(rasterize(cell,w,h,draw))composite_cell(cell,area,part);
    };
    RECT header{0,0,client.right,std::min<LONG>(top,client.bottom)};
    if(!shelf.group.empty()){
        auto const& all=shelf.model->groups;
        auto it=std::find_if(all.begin(),all.end(),[](auto const& group){return group.id==shelf.group;});
        if(it!=all.end())layer(layout.title,header,[&](HDC dc,RECT b){
            draw_text(dc,it->name.c_str(),b,shelf.heading,fg,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
        });
    }
    size_t count=item_count(shelf.query.c_str());
    bool typed=GetWindowTextLengthW(shelf.search)>0;
    layer(layout.field,header,[&](HDC dc,RECT b){
        auto local=[&](RECT r){OffsetRect(&r,-layout.field.left,-layout.field.top);return r;};
        rounded(dc,b,scaled(22),fill,focus?accent:mixed(fg,fill,74));
        int cx=scaled(16),cy=b.bottom/2-scaled(1),r=scaled(6);
        auto pen=unique_gdi<HPEN>(CreatePen(PS_SOLID,std::max(1,scaled(2)),focus?accent:muted));
        auto prior=SelectObject(dc,pen.get()),brush=SelectObject(dc,GetStockObject(NULL_BRUSH));
        Ellipse(dc,cx-r,cy-r,cx+r,cy+r);
        MoveToEx(dc,cx+scaled(4),cy+scaled(4),nullptr);
        LineTo(dc,cx+scaled(9),cy+scaled(9));
        SelectObject(dc,brush);SelectObject(dc,prior);
        auto edit=local(layout.edit);
        if(!typed&&!shelf.composing){
            auto prompt=shelf.group.empty()?tr(L"搜索桌面与分组",L"Search desktop and groups"):tr(L"搜索此分组",L"Search this group");
            RECT label=edit;label.left+=scaled(3);label.right=b.right-scaled(10);
            draw_text(dc,prompt,label,shelf.font,muted,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
        }else{
            // Ask the native edit for its own glyphs, IME text, selection and
            // horizontal scroll offset. No second approximation of text widths.
            int saved=SaveDC(dc);
            IntersectClipRect(dc,edit.left,edit.top,edit.right,edit.bottom);
            SetViewportOrgEx(dc,edit.left,edit.top,nullptr);
            SendMessageW(shelf.search,WM_PRINTCLIENT,WPARAM(dc),PRF_CLIENT|PRF_ERASEBKGND);
            RestoreDC(dc,saved);
        }
        if(focus&&shelf.caret_on){
            POINT pos{};DWORD first{},last{};
            SendMessageW(shelf.search,EM_GETSEL,WPARAM(&first),LPARAM(&last));
            if(first==last&&GetCaretPos(&pos)){
                int x=std::clamp<int>(edit.left+pos.x,edit.left,edit.right-1);
                RECT bar{x,edit.top+1,x+std::max(1,scaled(1)),edit.bottom-1};
                unique_gdi<HBRUSH> caret(CreateSolidBrush(fg));FillRect(dc,&bar,caret.get());
            }
        }
        if(typed){
            if(!shelf.query.empty()&&!IsRectEmpty(&layout.count)){
                auto value=std::to_wstring(count)+tr(L" 项",count==1?L" match":L" matches");
                draw_text(dc,value.c_str(),local(layout.count),shelf.small,muted,DT_RIGHT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
            }
            auto clear=local(layout.clear);
            int x=(clear.left+clear.right)/2,y=b.bottom/2,d=scaled(4),radius=scaled(10);
            if(shelf.clear_hot||shelf.clear_pressed){
                auto tint=mixed(fg,fill,shelf.clear_pressed?56:32);
                rounded(dc,{x-radius,y-radius,x+radius,y+radius},radius*2,tint,tint);
            }
            unique_gdi<HPEN> cross(CreatePen(PS_SOLID,std::max(1,scaled(2)),shelf.clear_hot?fg:muted));
            prior=SelectObject(dc,cross.get());
            MoveToEx(dc,x-d,y-d,nullptr);LineTo(dc,x+d,y+d);
            MoveToEx(dc,x-d,y+d,nullptr);LineTo(dc,x+d,y-d);
            SelectObject(dc,prior);
        }
    },!typed&&!focus&&!shelf.composing);
    if(!count){
        int w=std::min(scaled(410),std::max(1,int(client.right)-scaled(30)));
        int x=(client.right-w)/2;
        int cy=(shelf.viewport.top+shelf.viewport.bottom)/2;
        bool query=!shelf.query.empty();
        layer({x,cy-scaled(27),x+w,cy+scaled(27)},shelf.viewport,[&](HDC dc,RECT b){
            auto heading=query?(shelf.group.empty()?tr(L"未找到匹配项",L"No matches found"):tr(L"此分组中没有匹配项",L"No matches in this group")):
                (shelf.group.empty()?tr(L"暂无收纳内容",L"Your shelf is empty"):tr(L"此分组暂无内容",L"This group is empty"));
            auto message=query?tr(L"换个关键词，或按 Esc 清空搜索",L"Try another keyword or press Esc to clear"):
                tr(L"拖入文件或快捷方式即可收纳",L"Drop files or shortcuts here");
            UINT flags=DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS;
            draw_text(dc,heading,{0,0,b.right,scaled(26)},shelf.heading,fg,flags);
            draw_text(dc,message,{0,scaled(29),b.right,b.bottom},shelf.small,muted,flags);
        });
    }
}
static void show_scroll_hint(){
    if(!shelf.window||!shelf.expanded||scroll_limit(shelf.window)<=0)return;
    shelf.scroll_hint_until=FrameClock::now()+.85;
    SetTimer(shelf.window,14,650,nullptr);
}
static void draw_scroll_hint(RECT client,RECT dirty,COLORREF color){
    if(!shelf.expanded||!shelf.scroll_hint_until)return;
    int limit=scroll_limit(shelf.window);
    int h=shelf.viewport.bottom-shelf.viewport.top-scaled(16);
    if(!limit||h<scaled(30))return;
    int thumb=std::max(scaled(22),MulDiv(h,h,h+limit));
    int top=shelf.viewport.top+scaled(8)+MulDiv(h-thumb,std::clamp(shelf.scroll,0,limit),limit);
    RECT strip{client.right-scaled(8),top,client.right-scaled(5),top+thumb},clip{};
    if(!IntersectRect(&clip,&strip,&dirty))return;
    auto a=uint32_t(168*std::clamp((shelf.scroll_hint_until-FrameClock::now())/.20,0.,1.));
    uint32_t px=(a<<24)|((GetRValue(color)*a/255)<<16)|((GetGValue(color)*a/255)<<8)|(GetBValue(color)*a/255);
    for(int y=clip.top;y<clip.bottom;++y){
        auto p=shelf.surface.pixels()+size_t(y)*shelf.surface.stride();
        for(int x=clip.left;x<clip.right;++x)blend_span(p+x,&px,1);
    }
}
// Keep the live window as the position draft. Configuration is touched only on Save.
struct MoveLayout {
    RECT label,reset,cancel,save;
    int hit(POINT p) const {return PtInRect(&cancel,p)?1:PtInRect(&save,p)?2:PtInRect(&reset,p)?3:0;}
};
static MoveLayout move_layout(RECT client){
    const int w=client.right,h=client.bottom,gap=scaled(8),bh=scaled(36);
    const int reset=std::min(scaled(116),std::max(1,(w-4*gap)*2/5));
    const int button=std::min(scaled(100),std::max(1,(w-4*gap-reset)/2));
    const int label=scaled(210),actions=reset+button*2+gap*2;
    const bool stack=w<label+actions+2*gap;
    const int x=(w-actions+(stack?0:label))/2;
    const int y=(h-bh+(stack?scaled(36):0))/2;
    const int cancel=x+reset+gap,save=cancel+button+gap;
    return {{stack?gap:x-label,stack?y-scaled(37):y,stack?w-gap:x-gap,stack?y-scaled(4):y+bh},
            {x,y,x+reset,y+bh},{cancel,y,cancel+button,y+bh},{save,y,save+button,y+bh}};
}
static bool paint_move(HWND window,RECT client,POINT* destination){
    const auto layout=move_layout(client);
    const COLORREF bg=g_app.settings.organizer_color,fg=foreground(bg),accent=RGB(155,231,203);
    fill_panel(client,client,bg,241);
    auto& image=shelf.cache.transient;
    auto render=[&](RECT r,auto draw){
        if(!rasterize(image,r.right-r.left,r.bottom-r.top,draw))return false;
        composite_cell(image,r,r);return true;
    };
    UINT flags=DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS;
    if(!render(layout.label,[&](HDC dc,RECT r){
        auto hint=move_editor.failed?tr(L"保存失败，请重试",L"Save failed. Retry"):
                  move_editor.reset?tr(L"已还原 · 请保存位置",L"Reset · Save to apply"):
                                    tr(L"移动中 · 拖动调整位置",L"Drag to reposition");
        const int dot=scaled(3),gap=scaled(6);
        int cx=std::max(scaled(6),(int(r.right)-scaled(158))/2);
        for(int i=0;i<2;++i)for(int j=-1;j<=1;++j){
            int x=cx+i*gap,y=r.bottom/2+j*gap-dot/2;
            rounded(dc,{x,y,x+dot,y+dot},dot,mixed(fg,bg,155),mixed(fg,bg,155));
        }
        r.left+=cx+scaled(13);r.right-=cx-scaled(6);
        draw_text(dc,hint,r,shelf.font,fg,flags);
    }))return false;
    for(int id:{1,2,3}){
        if(!render(id==1?layout.cancel:id==2?layout.save:layout.reset,[&](HDC dc,RECT r){
            bool hover=move_editor.hot==id;
            COLORREF fill=id==2?accent:mixed(fg,bg,26);
            if(hover)fill=mixed(id==2?RGB(0,70,54):fg,fill,move_editor.pressed==id?62:28);
            auto text=id==2?tr(L"保存位置",L"Save"):id==3?tr(L"恢复默认位置",L"Reset position"):tr(L"取消移动",L"Cancel");
            auto edge=id==2?fill:id==3&&move_editor.reset?search_accent(bg):mixed(fg,bg,72);
            rounded(dc,r,scaled(16),fill,edge);
            draw_text(dc,text,r,shelf.font,id==2?RGB(15,50,43):fg,flags);
        }))return false;
    }
    shelf.painted={};
    return shelf.surface.present(window,client.right,client.bottom,255,float(scaled(18)),false,nullptr,destination);
}
bool render_frame(HWND window,RECT client,RECT damage,bool opacity_only,POINT* destination) {
    const auto startFrame=shelf.probe?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
    auto prior=shelf.surface.storage();auto oldOrigin=shelf.surface.origin();
    auto header=int(std::lround(shelf.header_motion.value));
    auto origin=shelf.resizing&&!shelf.moving?std::max(0,scaled(48)-header):0;
    // Target can grow after a monitor change or during a running spring.
    // Reserve once instead of losing the whole bitmap on every 128-row boundary.
    int capacity=int(client.bottom);
    if(shelf.resizing&&shelf.target>capacity&&shelf.target<=16384-origin)capacity=shelf.target;
    if(!shelf.model||!shelf.surface.reserve(client.right,capacity,origin))return false;
    if(prior!=shelf.surface.storage()){shelf.painted={};shelf.band.valid=false;}
    if(origin!=oldOrigin)damage=client;
    auto& cache=shelf.cache;
    auto& cfg=g_app.settings;
    ShelfCache::Skin skin{int(g_app.english),shelf.dpi,int(cfg.organizer_icon_size),int(cfg.icon_opacity),
                          COLORREF(cfg.organizer_color),COLORREF(cfg.icon_color)};
    if(skin!=cache.skin){cache.clear();cache.skin=skin;shelf.painted={};}
    if(shelf.moving){shelf.band.valid=false;return paint_move(window,client,destination);}
    cache.sync(*shelf.model);
    RECT dirty=client;
    if(shelf.painted.cx==client.right&&shelf.painted.cy==client.bottom&&
       shelf.painted_revision==shelf.model->revision&&!IsRectEmpty(&damage)){
        if(!IntersectRect(&dirty,&client,&damage))return false;
    }
    bool full=EqualRect(&dirty,&client);
    auto m=metrics();
    int top=scaled(10)+int(std::lround(shelf.header_motion.value));
    auto query=shelf.query.c_str();
    bool groups=show_groups(query);
    if(full&&(!opacity_only||shelf.tiles.empty()))layout_cells(client,m,top,groups,query);
    BYTE opacity=BYTE(std::clamp(shelf.opacity_motion.value,0.,255.));
    // During an unfiltered resize only the header and newly exposed rows change.
    // Reuse the stable interior in the same DIB. Both rounded edges and the final
    // settled frame always get a fresh render. Scrolling/interaction opt out.
    auto& band=shelf.band;
    bool reusable=full&&(shelf.expanded||shelf.resizing)&&!groups&&shelf.group.empty()&&!*query&&!shelf.scroll&&!shelf.scrolling&&
        shelf.hovers.empty()&&shelf.selected.empty()&&!shelf.boxing&&!shelf.scroll_hint_until&&
        shelf.key_result.empty()&&shelf.pressed_tile<0&&client.bottom>m.collapsed_height()&&!shelf.tiles.empty();
    bool simple=reusable&&destination&&shelf.resizing&&band.gradient>0;
    int begin=0,end=0;
    if(simple&&band.valid&&band.opacity==opacity&&shelf.painted.cx==client.right&&shelf.painted_revision==shelf.model->revision){
        int edge=scaled(20)+2,delta=top-band.top;
        begin=std::max({top,edge,edge+delta});
        end=std::min(int(client.bottom),int(shelf.painted.cy)+delta)-edge;
        // Icon completion invalidates its cells, often just the last row. Preserve
        // earlier rows, but never reuse a stale placeholder after the icon arrives.
        for(const auto& tile:shelf.tiles){
            if(tile.bounds.top>=end)break;
            if(tile.bounds.bottom>begin&&!cache.cells.contains(raster_key(tile))){end=int(tile.bounds.top);break;}
        }
        if(end-begin<m.row_height||delta+origin!=oldOrigin)begin=end=0;
        if(end>begin)shelf.reused_pixels+=uint64_t(end-begin)*client.right;
    }
    band.valid=false;band.top=top;band.opacity=opacity;
    auto paint_band=[&](RECT part)->bool{
    if(IsRectEmpty(&part))return true;
    shelf.submitted_pixels+=uint64_t(part.bottom-part.top)*(part.right-part.left);
    fill_panel(client,part,skin.background,opacity,simple?band.gradient:0);
    RECT clip{};
    if(IntersectRect(&clip,&shelf.viewport,&part)){
        for(size_t i=0;i<shelf.tiles.size();++i){
            auto const& tile=shelf.tiles[i];
            RECT area{};
            if(!IntersectRect(&area,&clip,&tile.bounds))continue;
            auto it=shelf.hovers.find(int(i));
            float hover=it==shelf.hovers.end()?0.f:it->second.value;
            bool pressed=shelf.pressed_tile==int(i)&&shelf.hovered==shelf.pressed_tile;
            if(!tile.group&&!shelf.key_result.empty()&&shelf.key_result==tile.identity){
                auto accent=search_accent(skin.background);
                auto bounds=tile.bounds;InflateRect(&bounds,-scaled(1),-scaled(1));
                if(rasterize(cache.transient,bounds.right-bounds.left,bounds.bottom-bounds.top,[&](HDC dc,RECT b){
                    rounded(dc,b,scaled(23),mixed(accent,skin.background,35),accent);
                }))composite_cell(cache.transient,bounds,area);
            }
            // The label does not move with the zoom animation.
            if((hover>0||pressed)&&tile.index!=SIZE_MAX&&area.bottom>tile.bounds.bottom-m.label){
                auto label=area;label.top=std::max(label.top,tile.bounds.bottom-m.label);
                if(auto image=cell_image(tile,0,false))composite_cell(*image,tile.bounds,label);
                else return false;
                area.bottom=tile.bounds.bottom-m.label;
            }
            if(auto image=cell_image(tile,hover,pressed))composite_cell(*image,tile.bounds,area);
            else return false;
            if(!tile.group&&!shelf.selected.empty()&&shelf.selected.contains(tile.identity)){
                RECT border=tile.bounds;outline(border,clip);InflateRect(&border,-1,-1);outline(border,clip);
            }
        }
        if(shelf.boxing)outline(shelf.selection_box,clip);
    }
    return true;
    };
    if(end>begin){
        if(!paint_band({0,0,client.right,begin})||!paint_band({0,end,client.right,client.bottom}))return false;
    }else if(!paint_band(dirty))return false;
    paint_search(client,dirty,top,skin.background);
    draw_scroll_hint(client,dirty,search_accent(skin.background));
    cache.trim(24*1024*1024);
    if(full&&!opacity_only)prefetch(groups,m,client,query);
    auto startUpload=shelf.probe?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
    if(shelf.surface.present(window,client.right,client.bottom,255,float(scaled(18)),false,full?nullptr:&dirty,destination)){
        if(shelf.probe){
            auto finish=std::chrono::steady_clock::now();
            shelf.probe->push_back({int(client.bottom),std::chrono::duration<double,std::milli>(finish.time_since_epoch()).count(),
                                    std::chrono::duration<double,std::milli>(finish-startFrame).count(),
                                    std::chrono::duration<double,std::milli>(finish-startUpload).count()});
        }
        band.valid=reusable;
        shelf.painted={client.right,client.bottom};
        shelf.painted_revision=shelf.model->revision;
        return true;
    }
    shelf.painted={};return false;
}
void paint(HWND window){
    PAINTSTRUCT ps{};BeginPaint(window,&ps);
    RECT client{};GetClientRect(window,&client);
    render_frame(window,client,ps.rcPaint);
    EndPaint(window,&ps);
}
int hit(POINT point) { if(!PtInRect(&shelf.viewport,point))return -1;for(size_t n=0;n<shelf.tiles.size();++n) if(PtInRect(&shelf.tiles[n].bounds,point)&&shelf.model&&shelf.tiles[n].current(*shelf.model)) return int(n);return -1; }
bool model_result(bool ok) { if(!ok)set_status(L"收纳更改未能保存，已恢复原状态；原文件未改动。",L"Organizer changes could not be saved and were reverted. Files are untouched.");return ok; }
void launch(Entry const& entry) {
    auto path=entry.path;
    auto result=ShellExecuteW(shelf.window,L"open",path.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
    if(shelf.window)animate(false);
    if(INT_PTR(result)<=32&&!shelf.fixture)lb::frontend::inspect_item(path.c_str());
}
void open_item(Entry const& item){
    if(item.directory&&!item.system&&!shelf.fixture&&lb::prefs::number("folderPreview",1,0,1)&&
       !(GetKeyState(VK_MENU)&0x8000)&&lb::frontend::folder_preview(item.path.c_str()))return;
    launch(item);
}
void rebuild_loose();
void apply_listing(std::vector<RootListing> const& listing) {
    if(!shelf.model)return;
    auto revision=shelf.model->revision;
    std::set<std::wstring> before;if(shelf.model&&arrival_anchor.recent(GetTickCount64()))for(auto const& entry:shelf.model->entries)before.insert(entry.path);
    if(shelf.model->apply_scan(listing,true,GetTickCount64()<shelf.protect_empty_until)) {
        if(revision==shelf.model->revision)return;
        if(arrival_anchor.recent(GetTickCount64())) {
            auto entries=shelf.model->entries;unsigned placed=0;
            for(auto& entry:shelf.model->entries)if(entry.loose&&!entry.positioned&&!before.contains(entry.path)) {
                int offset=int(placed++)*scaled(24);entry.positioned=true;
                entry.position={arrival_anchor.point.x-std::max(scaled(184),cell_size())/2+offset,arrival_anchor.point.y-scaled(5)+offset};
            }
            if(placed){arrival_anchor.valid=false;if(!shelf.model->save())shelf.model->entries=std::move(entries);}
        }
        rebuild_loose();schedule_collect();reflow();
    }else if(shelf.model->over_capacity){
        set_status(L"超过收纳上限（含系统入口共 16384 项），已保留原配置，请减少桌面项目。",L"Organizer limit reached (16384 including system items). Profile preserved. Reduce desktop items.");
    }else if(shelf.window) SetTimer(shelf.window,2,5000,nullptr);
}
std::shared_ptr<DirectoryScan> begin_scan(std::vector<std::wstring> const& roots){
    try{
        auto job=std::make_shared<DirectoryScan>();
        std::thread([job,roots]{
            try{job->listing=scan_roots(roots,&job->cancelled);}catch(...){job->listing.clear();}
            job->done=true;
        }).detach();
        return job;
    }catch(...){return {};}
}
void synchronize(){
    if(!shelf.window||!shelf.model||shelf.scan)return;
    if(interaction_busy()){SetTimer(shelf.window,2,200,nullptr);return;}
    shelf.scan=begin_scan(shelf.roots);
    if(!shelf.scan){SetTimer(shelf.window,2,5000,nullptr);return;}
    shelf.scan->serial=shelf.change_serial;shelf.scan->revision=shelf.model->revision;
    SetTimer(shelf.window,9,50,nullptr);
}
void finish_scan(){
    if(!shelf.scan||!shelf.scan->done)return;
    KillTimer(shelf.window,9);
    auto job=std::move(shelf.scan);
    if(job->serial!=shelf.change_serial||job->revision!=shelf.model->revision||interaction_busy()){
        SetTimer(shelf.window,2,100,nullptr);
        return;
    }
    apply_listing(job->listing);
}
bool finish_file_rename(){
    if(!shelf.rename)return true;if(!shelf.rename->done)return false;
    auto job=std::move(shelf.rename);if(job->worker.joinable())job->worker.join();
    if(job->ok&&shelf.model){for(auto& e:shelf.model->entries)if(e.path==job->source){e.path=job->target;if(!e.custom_name){auto path=std::filesystem::path(e.path);e.name=!e.directory&&!_wcsicmp(path.extension().c_str(),L".lnk")?path.stem().wstring():path.filename().wstring();}break;}model_result(shelf.model->save());}
    else if(!job->ok&&!shelf.fixture&&!g_app.close_requested)error_box(shelf.window,tr(L"无法重命名：请检查文件是否被占用、名称是否合法或目标是否已存在。原文件已保留。",L"Cannot rename: check the name, file permissions and whether the target exists. Existing files were preserved."),E_FAIL);
    if(shelf.window){KillTimer(shelf.window,8);rebuild_loose();schedule_collect();reflow();desktop_changed();}return true;
}
std::wstring shortcut_extension(std::filesystem::path const& path,bool directory){
    if(directory) return {};
    auto ext=path.extension().wstring();
    for(auto known:{L".lnk",L".url",L".website",L".appref-ms"})
        if(!_wcsicmp(ext.c_str(),known)) return ext;
    return {};
}
bool start_file_rename(std::wstring const& path,std::wstring name){
    if(shelf.rename||!shelf.model||!safe_filename(name.c_str()))return false;
    auto item=std::find_if(shelf.model->entries.begin(),shelf.model->entries.end(),[&](auto const& entry){return entry.path==path;});
    if(item==shelf.model->entries.end()||item->system)return false;
    std::filesystem::path source(path);
    auto ext=shortcut_extension(source,item->directory);
    if(!ext.empty()&&_wcsicmp(std::filesystem::path(name).extension().c_str(),ext.c_str())) name+=ext;
    if(name.size()>255||!safe_filename(name.c_str()))return false;
    auto target=(source.parent_path()/name).wstring();if(path==target)return true;
    auto job=std::make_unique<RenameJob>();job->source=path;job->target=target;auto raw=job.get();auto data=std::filesystem::path(g_app.data);
    try{job->worker=std::thread([raw,data]{try{com_apartment apartment(COINIT_MULTITHREADED);auto plan=lb::files::preview({raw->source},L"{name}{ext}");plan.front().target=raw->target;lb::files::Journal journal(data/L"file-journal.db");journal.apply(plan);raw->ok=true;}catch(...){raw->ok=false;}raw->done=true;});}catch(...){return false;}
    shelf.rename=std::move(job);if(shelf.window)SetTimer(shelf.window,8,50,nullptr);return true;
}
void rename_group(size_t index) {
    if(index>=shelf.model->groups.size()) return;auto &group=shelf.model->groups[index];shelf.group=group.id;
    if(shelf.editor)DestroyWindow(std::exchange(shelf.editor,nullptr));shelf.editing_entry.clear();shelf.editing_file=false;shelf.editor_anchor=shelf.window;
    auto title=current_search().title;
    if(IsRectEmpty(&title))title=current_search().field;
    shelf.editor_bounds={title.left,scaled(12),std::min<LONG>(title.left+scaled(260),title.right),scaled(44)};shelf.editor=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_CLIENTEDGE,L"EDIT",group.name.c_str(),WS_POPUP|ES_AUTOHSCROLL,0,0,scaled(260),scaled(32),shelf.window,nullptr,g_app.instance,nullptr);SetWindowLongPtrW(shelf.editor,GWLP_ID,2);lb::window_shape::own_frame(shelf.editor);SendMessageW(shelf.editor,WM_SETFONT,WPARAM(shelf.font),TRUE);SendMessageW(shelf.editor,EM_SETLIMITTEXT,120,0);SetWindowSubclass(shelf.editor,edit_keys,1,0);position_edits();ShowWindow(shelf.editor,SW_SHOWNOACTIVATE);SetForegroundWindow(shelf.editor);SetFocus(shelf.editor);SendMessageW(shelf.editor,EM_SETSEL,0,-1);
}
void rename_entry(std::wstring const& path,RECT bounds,bool file=false,HWND anchor=nullptr) {
    auto found=std::find_if(shelf.model->entries.begin(),shelf.model->entries.end(),[&](auto const& e){return e.path==path;});if(found==shelf.model->entries.end())return;
    if(shelf.rename)return;if(shelf.editor)DestroyWindow(std::exchange(shelf.editor,nullptr));shelf.editing_entry=path;shelf.editing_file=file&&!found->system;shelf.editor_anchor=anchor?anchor:shelf.window;auto text=shelf.editing_file?std::filesystem::path(path).filename().wstring():found->name;
    auto ext=shelf.editing_file?shortcut_extension(path,found->directory):std::wstring{};
    auto selection_end=ext.empty()?LPARAM(-1):LPARAM(text.size()-ext.size());
    RECT client{};GetClientRect(shelf.editor_anchor,&client);int w=std::min(scaled(260),int(client.right)-scaled(24)),x=std::clamp(int(bounds.left),scaled(12),int(client.right)-w-scaled(12)),y=std::max(scaled(10),int(bounds.bottom)-metrics().label);
    shelf.editor_bounds={x,y,x+w,y+scaled(30)};shelf.editor=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_CLIENTEDGE,L"EDIT",text.c_str(),WS_POPUP|ES_AUTOHSCROLL,0,0,w,scaled(30),shelf.editor_anchor,nullptr,g_app.instance,nullptr);SetWindowLongPtrW(shelf.editor,GWLP_ID,2);lb::window_shape::own_frame(shelf.editor);SendMessageW(shelf.editor,WM_SETFONT,WPARAM(shelf.font),TRUE);SendMessageW(shelf.editor,EM_SETLIMITTEXT,shelf.editing_file?255:240,0);SetWindowSubclass(shelf.editor,edit_keys,1,0);position_edits();ShowWindow(shelf.editor,SW_SHOWNOACTIVATE);SetForegroundWindow(shelf.editor);SetFocus(shelf.editor);SendMessageW(shelf.editor,EM_SETSEL,0,selection_end);
}
void commit_title(bool confirm_file=false) {
    if(!shelf.editor)return;auto edit=std::exchange(shelf.editor,nullptr);wchar_t title[258]{};GetWindowTextW(edit,title,258);auto path=std::exchange(shelf.editing_entry,{});bool file=std::exchange(shelf.editing_file,false);shelf.editor_anchor=nullptr;log_line(L"organizer title commit file=%d length=%u",file,unsigned(wcslen(title)));
    if(file){
        DestroyWindow(edit);
        if(confirm_file&&!start_file_rename(path,title)&&!shelf.fixture)
            error_box(shelf.window,tr(L"文件名无效或项目已更改，原文件未改动。",L"Invalid name or the item changed. The original file was retained."),E_INVALIDARG);
        schedule_collect();return;
    }
    if(shelf.model){if(!path.empty())model_result(shelf.model->rename_entry(path,title));else {auto found=std::find_if(shelf.model->groups.begin(),shelf.model->groups.end(),[](auto const& group){return group.id==shelf.group;});if(found!=shelf.model->groups.end()){auto before=*found;found->name=title;found->automatic=false;if(!model_result(shelf.model->save()))*found=std::move(before);}}}
    DestroyWindow(edit);if(shelf.window){InvalidateRect(shelf.window,nullptr,FALSE);schedule_collect();}
}
static void begin_move(){
    if(shelf.moving||shelf.rename||shelf.editor||shelf.batch||!shelf.model)return;
    move_editor={};
    move_editor.was_expanded=shelf.expanded;
    shelf.expanded=false;
    shelf.moving=true;
    shelf.clear_pressed=shelf.clear_hot=false;
    reflow();
    if(!shelf.fixture){SetForegroundWindow(shelf.window);SetFocus(shelf.window);}
    UpdateWindow(shelf.window);
}
static void release_move(HWND window){
    shelf.dragging=false;
    move_editor.pressed=move_editor.hot=0;
    move_editor.monitor=nullptr;
    if(GetCapture()==window)ReleaseCapture();
}
static void preview_default_position(){
    // A reset is a draft too. Cancel must recover the exact prior placement.
    move_editor.reset=move_editor.dirty=true;
    move_editor.failed=false;
    reflow();
}
static void clear_monitor_position(Settings& cfg,int id){
    auto& slots=cfg.screen_positions;
    auto end=std::remove_if(std::begin(slots),std::end(slots),[&](auto p){return p.screen==id;});
    std::fill(end,std::end(slots),ShelfPosition{});
    // Keep the chosen display and alignment, and all other displays' offsets.
    cfg.organizer_screen=id;
    cfg.organizer_custom_position=cfg.organizer_x=cfg.organizer_y=0;
}
static void finish_move(bool save){
    if(!shelf.moving)return;
    release_move(shelf.window);
    if(save&&move_editor.dirty){
        RECT rect{};GetWindowRect(shelf.window,&rect);
        auto monitor=MonitorFromRect(&rect,MONITOR_DEFAULTTONEAREST);
        auto work=monitor_work(monitor);
        int id=lb::screens::identity(monitor);
        auto previous=g_app.settings;
        if(move_editor.reset)clear_monitor_position(g_app.settings,id);
        else lb::screens::remember(g_app.settings,id,rect,work);
        if(!id||IsRectEmpty(&work)||!save_config()){
            g_app.settings=previous;
            move_editor.failed=true;
            InvalidateRect(shelf.window,nullptr,FALSE);
            return;
        }
    }
    shelf.moving=false;
    shelf.expanded=move_editor.was_expanded;
    move_editor={};
    lb::screens::cached()={};
    shelf.clock.refresh(shelf.window);
    reflow();schedule_collect();
    POINT p{};RECT rect{};GetCursorPos(&p);GetWindowRect(shelf.window,&rect);
    hover_opacity(PtInRect(&rect,p)!=FALSE);
}
static void preview_move(HWND window,POINT p){
    ClientToScreen(window,&p);
    auto monitor=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
    if(move_editor.monitor!=monitor){
        move_editor.work=monitor_work(monitor);
        move_editor.monitor=monitor;
    }
    RECT rect{};
    if(IsRectEmpty(&move_editor.work)||!GetWindowRect(window,&rect))return;
    auto r=shelf_bounds(move_editor.work,rect.right-rect.left,rect.bottom-rect.top,0,0,true,
                        p.x-move_editor.grab.x,p.y-move_editor.grab.y);
    if((r.left!=rect.left||r.top!=rect.top)&&
        SetWindowPos(window,nullptr,r.left,r.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE)){
        move_editor.dirty=true;
        if(!move_editor.pending_order)move_editor.pending_order=SetTimer(window,21,60,nullptr)!=0;
        if(std::exchange(move_editor.reset,false))InvalidateRect(window,nullptr,FALSE);
        if(move_editor.failed){move_editor.failed=false;InvalidateRect(window,nullptr,FALSE);}
    }
}
// Consume pointer input before normal tile hit testing, including the second
// click of a double click. The grip, label and empty space are all drag handles.
static bool move_input(HWND window,UINT message,WPARAM wp,LPARAM lp,LRESULT& result){
    POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
    auto hit=[&]{RECT r{};GetClientRect(window,&r);return move_layout(r).hit(p);};
    switch(message){
    case WM_MOUSEACTIVATE:result=MA_ACTIVATE;return true;
    case WM_SETCURSOR:
        if(LOWORD(lp)!=HTCLIENT)return false;
        GetCursorPos(&p);ScreenToClient(window,&p);
        SetCursor(LoadCursorW(nullptr,!shelf.dragging&&hit()?IDC_HAND:IDC_SIZEALL));result=TRUE;return true;
    case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:
        move_editor.hot=move_editor.pressed=hit();
        shelf.dragging=move_editor.pressed==0;
        move_editor.grab=p;
        if(!shelf.fixture){SetFocus(window);SetCapture(window);}
        if(!shelf.dragging)InvalidateRect(window,nullptr,FALSE);
        return true;
    case WM_MOUSEMOVE:{
        if(shelf.dragging){preview_move(window,p);return true;}
        int hot=hit();
        if(hot!=move_editor.hot){
            move_editor.hot=hot;InvalidateRect(window,nullptr,FALSE);
            TRACKMOUSEEVENT track{sizeof track,TME_LEAVE,window,0};TrackMouseEvent(&track);
        }
        return true;
    }
    case WM_MOUSELEAVE:
        if(move_editor.hot){move_editor.hot=0;InvalidateRect(window,nullptr,FALSE);}
        return true;
    case WM_LBUTTONUP:{
        int action=hit();
        bool accept=action&&action==move_editor.pressed;
        bool drag=shelf.dragging;
        release_move(window);
        if(accept&&action==3)preview_default_position();
        else if(accept)finish_move(action==2);
        else if(drag)reflow();
        else InvalidateRect(window,nullptr,FALSE);
        return true;
    }
    case WM_CAPTURECHANGED:
        if(shelf.dragging||move_editor.pressed){release_move(window);reflow();}
        return true;
    case WM_KEYDOWN:
        if(wp==VK_ESCAPE||wp==VK_RETURN)finish_move(wp==VK_RETURN);
        return true;
    case WM_CANCELMODE:finish_move(false);return true;
    case WM_DROPFILES:DragFinish(reinterpret_cast<HDROP>(wp));return true;
    case WM_CONTEXTMENU:case WM_RBUTTONUP:case WM_RBUTTONDOWN:case WM_MOUSEWHEEL:return true;
    default:return false;
    }
}
void context_menu(POINT point,int tile) {
    if(shelf.rename)return;MenuGuard guard;HMENU menu=CreatePopupMenu();scope_exit destroy([&]{DestroyMenu(menu);});std::wstring group_id,path;RECT bounds{};bool system=false,external=false;std::vector<std::wstring> targets;
    // The popup pumps messages. Retain identifiers, never tile indices or Entry
    // references, across that nested loop (refresh/disable can replace either).
    if(tile>=0&&size_t(tile)<shelf.tiles.size()&&shelf.tiles[size_t(tile)].current(*shelf.model)){auto item=shelf.tiles[size_t(tile)];bounds=item.bounds;if(item.group&&item.index<shelf.model->groups.size())group_id=shelf.model->groups[item.index].id;else if(item.index<shelf.model->entries.size()){auto const& entry=shelf.model->entries[item.index];path=entry.path;group_id=entry.group;system=entry.system;external=entry.external;}}
    lb::shell_menu::Menu native;
    AppendMenuW(menu,MF_STRING|(shelf.model->can_undo()?0:MF_GRAYED),26,tr(L"撤销上一次收纳",L"Undo last organizer action"));
    if(!path.empty()){
        auto& entries=shelf.model->entries;
        auto found=std::find_if(entries.begin(),entries.end(),[&](auto const& e){return e.path==path;});
        bool pinned=found!=entries.end()&&found->pin;
        bool full=std::count_if(entries.begin(),entries.end(),[](auto const& e){return e.pin!=0;})>=10;
        AppendMenuW(menu,MF_STRING|(!pinned&&full?MF_GRAYED:0),pinned?25:24,pinned?tr(L"取消首排固定",L"Unpin from front row"):tr(L"固定到首排",L"Pin to front row"));
        AppendMenuW(menu,MF_STRING,20,tr(L"打开",L"Open"));if(!system)AppendMenuW(menu,MF_STRING,21,tr(L"在文件夹中显示",L"Show in folder"));AppendMenuW(menu,MF_STRING,22,tr(L"更改显示名称…",L"Change display name…"));
        AppendMenuW(menu,MF_STRING,29,tr(L"检查目标（只读）…",L"Check target (read-only)…"));
        HMENU move=CreatePopupMenu();for(auto const& group:shelf.model->groups)if(group.id!=group_id){targets.push_back(group.id);AppendMenuW(move,MF_STRING,100+targets.size()-1,group.name.empty()?tr(L"未命名分组",L"Untitled group"):group.name.c_str());}if(!targets.empty())AppendMenuW(menu,MF_POPUP,UINT_PTR(move),shelf.selected.contains(path)&&shelf.selected.size()>1?tr(L"移动选中项到分组",L"Move selection to group"):tr(L"移至分组",L"Move to group"));else DestroyMenu(move);
        AppendMenuW(menu,MF_STRING,23,external&&!system?tr(L"移除快捷入口（保留原文件）",L"Remove shortcut (keep file)"):tr(L"还原到原桌面",L"Restore to desktop"));AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    }else if(!group_id.empty()) { AppendMenuW(menu,MF_STRING,1,tr(L"重命名分组",L"Rename group"));AppendMenuW(menu,MF_STRING,2,tr(L"分组颜色…",L"Group color…"));AppendMenuW(menu,MF_STRING|(group_id==L"other"?MF_GRAYED:0),3,tr(L"删除分组（保留文件）",L"Remove group (keep files)"));AppendMenuW(menu,MF_SEPARATOR,0,nullptr); }
    if(path.empty()){AppendMenuW(menu,MF_STRING,10,tr(L"添加新分组",L"New group"));AppendMenuW(menu,MF_STRING,11,tr(L"按名称排列",L"Sort by name"));AppendMenuW(menu,MF_STRING,12,tr(L"按修改时间排列",L"Sort by modified time"));AppendMenuW(menu,MF_STRING,13,tr(L"按分组排列",L"Group view"));AppendMenuW(menu,MF_STRING,14,tr(L"移动位置",L"Move shelf"));AppendMenuW(menu,MF_STRING,15,tr(L"重新同步桌面",L"Refresh desktop"));AppendMenuW(menu,MF_STRING,16,tr(L"新建便签",L"New note"));AppendMenuW(menu,MF_STRING,17,tr(L"收纳设置…",L"Organizer settings…"));AppendMenuW(menu,MF_STRING,18,tr(L"关闭并恢复原生桌面",L"Disable and restore desktop"));}
    if(!path.empty())native.add_submenu(shelf.window,menu,path,GetKeyState(VK_SHIFT)<0);
    if(!shelf.fixture)SetForegroundWindow(shelf.window);int id=popup_menu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point.x,point.y,0,shelf.window,nullptr);
    if(!guard.alive())return;
    if(native.owns(UINT(id))){log_line(L"organizer shell rename=%d",native.is_verb(UINT(id),"rename"));if(native.is_verb(UINT(id),"rename"))rename_entry(path,bounds,true);else {native.invoke(UINT(id),point);if(guard.alive())desktop_changed();}return;}
    auto group_index=[&]{auto found=std::find_if(shelf.model->groups.begin(),shelf.model->groups.end(),[&](auto const& g){return g.id==group_id;});return size_t(found-shelf.model->groups.begin());};
    if(!path.empty()&&id>=100&&size_t(id-100)<targets.size()){auto dest=targets[size_t(id-100)];
        if(model_result(shelf.selected.contains(path)?shelf.model->collect_many(shelf.selected,dest):shelf.model->collect(path,dest))){shelf.selected.clear();PostMessageW(shelf.window,WM_APP+95,1,0);}}
    else if(!path.empty()&&id==29){lb::frontend::inspect_item(path.c_str());}
    else if(!path.empty()&&id==20){auto found=std::find_if(shelf.model->entries.begin(),shelf.model->entries.end(),[&](auto const& e){return e.path==path;});if(found!=shelf.model->entries.end())launch(*found);}
    else if(!path.empty()&&id==21&&!system){PIDLIST_ABSOLUTE item=nullptr;if(SUCCEEDED(SHParseDisplayName(path.c_str(),nullptr,&item,0,nullptr))){SHOpenFolderAndSelectItems(item,0,nullptr,0);CoTaskMemFree(item);}}
    else if((id==24||id==25)&&!path.empty()){model_result(shelf.model->set_pin(path,id==24?10:0));reflow();}
    else if(id==26){if(model_result(shelf.model->undo()))PostMessageW(shelf.window,WM_APP+95,0,0);}
    else if(!path.empty()&&id==22)rename_entry(path,bounds);
    else if(!path.empty()&&id==23){if(model_result(shelf.model->restore_entry(path)))PostMessageW(shelf.window,WM_APP+95,1,0);}
    else if(id>=1&&id<=3&&group_index()<shelf.model->groups.size()) {
        if(id==1){shelf.group=group_id;animate(true);rename_group(group_index());}
        else if(id==2){static COLORREF colors[16];CHOOSECOLORW choose{sizeof choose};choose.hwndOwner=shelf.window;choose.rgbResult=shelf.model->groups[group_index()].color;choose.lpCustColors=colors;choose.Flags=CC_FULLOPEN|CC_RGBINIT;if(ChooseColorW(&choose)&&guard.alive()&&group_index()<shelf.model->groups.size()){auto& group=shelf.model->groups[group_index()];auto prior=group.color;group.color=choose.rgbResult;if(!model_result(shelf.model->save()))group.color=prior;}}
        else {if(model_result(shelf.model->remove_group(group_id)))animate(false);}
    }
    else if(id==10) {auto before=*shelf.model;shelf.group=shelf.model->create_group(tr(L"新分组",L"New group")).id;if(model_result(shelf.model->save())){animate(true);rename_group(shelf.model->groups.size()-1);}else {*shelf.model=std::move(before);shelf.group.clear();}}
    else if(id>=11&&id<=13) { g_app.settings.organizer_view=id-11;g_app.settings.organizer_views[std::clamp(g_app.settings.organizer_alignment,0,2)]=id-11;save_config();animate(false); }
    else if(id==14)begin_move();
    else if(id==15) desktop_changed();else if(id==16) note_create(shelf.window);else if(id==17) settings_show(1);
    else if(id==18) { g_app.settings.organizer_enabled=0;save_config();shutdown(); }
    if(guard.alive())InvalidateRect(shelf.window,nullptr,FALSE);
}
void appearance(HWND window,int radius) {
    (void)radius;
    lb::window_shape::own_frame(window);
    struct Accent { int state,flags;DWORD color;int animation; };struct Data { int attribute;void *data;size_t size; };
    using Composition=BOOL(WINAPI*)(HWND,Data*);auto composition=reinterpret_cast<Composition>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetWindowCompositionAttribute"));
    if(composition) { Accent accent{};Data data{19,&accent,sizeof accent};composition(window,&data); }
    int backdrop=1;DwmSetWindowAttribute(window,38,&backdrop,sizeof backdrop);
    DWM_BLURBEHIND blur{};blur.dwFlags=DWM_BB_ENABLE;DwmEnableBlurBehindWindow(window,&blur);
    SetWindowRgn(window,nullptr,FALSE);
    BOOL animation=TRUE;SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animation,0);shelf.reduced_motion=!animation;
    shelf.opacity_motion.reset(std::min(255,g_app.settings.organizer_opacity+(shelf.mouse_inside?24:0)));
    if(shelf.edit_brush)DeleteObject(shelf.edit_brush);shelf.edit_brush=CreateSolidBrush(g_app.settings.organizer_color);
    if(shelf.field_brush)DeleteObject(shelf.field_brush);
    shelf.field_brush=CreateSolidBrush(field_color());
    InvalidateRect(window,nullptr,FALSE);
}
// A child EDIT moves with the shelf even when a layered resize bypasses
// WM_SIZE. Rename editors can still be anchored to a separate loose icon.
void position_edits(){
    if(!shelf.window)return;
    RECT bounds{};GetWindowRect(shelf.window,&bounds);
    if(shelf.search){
        RECT target=search_layout(bounds.right-bounds.left).edit,current{};
        GetWindowRect(shelf.search,&current);
        MapWindowPoints(HWND_DESKTOP,shelf.window,reinterpret_cast<POINT*>(&current),2);
        if(!EqualRect(&target,&current))SetWindowPos(shelf.search,nullptr,target.left,target.top,
            target.right-target.left,target.bottom-target.top,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOREDRAW);
        if(bool(GetWindowLongPtrW(shelf.search,GWL_STYLE)&WS_VISIBLE)!=search_active())
            ShowWindow(shelf.search,search_active()?SW_SHOWNOACTIVATE:SW_HIDE);
    }
    if(shelf.editor){if(IsWindow(shelf.editor_anchor))GetWindowRect(shelf.editor_anchor,&bounds);auto r=shelf.editor_bounds;SetWindowPos(shelf.editor,nullptr,bounds.left+r.left,bounds.top+r.top,r.right-r.left,r.bottom-r.top,SWP_NOACTIVATE|SWP_NOZORDER);}
}
static void filter_changed(){
    if(!search_active()||shelf.composing||!shelf.model)return;
    wchar_t raw[260]{};GetWindowTextW(shelf.search,raw,260);
    std::wstring_view text(raw);
    constexpr wchar_t blanks[]=L" \t\r\n\u3000";
    auto start=text.find_first_not_of(blanks);
    text=start==text.npos?std::wstring_view{}:text.substr(start,text.find_last_not_of(blanks)-start+1);
    if(text==shelf.query){invalidate_search();return;}
    shelf.query=text;shelf.selected.clear();shelf.key_result.clear();
    shelf.hovered=shelf.pressed_tile=-1;shelf.hovers.clear();
    shelf.scroll_hint_until=0;shelf.scroll=0;stop_scroll();shelf.tiles.clear();shelf.painted={};
    shelf.clear_hot=false;
    // Never resize or reorder the desktop window while typing. Invalidate
    // the hit map before another mouse event can act on the previous result.
    InvalidateRect(shelf.window,nullptr,FALSE);
}
static void reset_search_caret(){
    if(!shelf.window)return;
    KillTimer(shelf.window,13);
    shelf.caret_on=search_active()&&GetFocus()==shelf.search;
    auto blink=GetCaretBlinkTime();
    if(shelf.caret_on&&blink&&blink!=INFINITE)SetTimer(shelf.window,13,blink,nullptr);
    invalidate_search();
}
static void focus_search(){
    if(!search_active()||shelf.fixture)return;
    SetForegroundWindow(shelf.window);
    SetFocus(shelf.search);
}
static void clear_search(){
    SetWindowTextW(shelf.search,L"");
    focus_search();
}
static void escape_search(){
    if(search_active()&&GetWindowTextLengthW(shelf.search))clear_search();
    else animate(false);
}
static void choose_result(int key){
    if(!search_active()||shelf.query.empty()||!shelf.model||interaction_busy())return;
    auto const& rows=shelf.views.list(*shelf.model,g_app.settings.organizer_view,shelf.query,shelf.group);
    if(rows.empty())return;
    auto const& entries=shelf.model->entries;
    auto it=rows.end();
    if(!shelf.key_result.empty())
        it=std::find_if(rows.begin(),rows.end(),[&](size_t i){return entries[i].path==shelf.key_result;});
    if(key==VK_RETURN){
        // Do not open a different item if the selected file disappeared.
        if(it==rows.end()&&!shelf.key_result.empty())return;
        if(!shelf.fixture){
            auto item=entries[it==rows.end()?rows.front():*it];
            open_item(item);
        }
        return;
    }
    RECT client{};GetClientRect(shelf.window,&client);
    auto m=metrics();int columns=m.columns(client.right);
    if(it==rows.end())it=key==VK_UP?rows.end()-1:rows.begin();
    else{
        int pos=int(it-rows.begin()),last=int(rows.size())-1;
        if(key==VK_UP&&pos>=columns)pos-=columns;
        if(key==VK_DOWN&&(pos/columns)<last/columns)pos=std::min(last,pos+columns);
        if(key==VK_LEFT&&pos>0)--pos;
        if(key==VK_RIGHT&&pos<last)++pos;
        it=rows.begin()+pos;
    }
    shelf.key_result=entries[*it].path;
    int row=int(it-rows.begin())/columns;
    int visible=std::max(1,shelf.target-scaled(58)-m.margin);
    int y=row*m.row_height;
    shelf.scroll=std::clamp(shelf.scroll,std::max(0,y+m.row_height-std::max(visible,m.row_height)),y);
    stop_scroll();show_scroll_hint();shelf.hovered=-1;shelf.hovers.clear();
    shelf.tiles.clear();shelf.painted={};InvalidateRect(shelf.window,nullptr,FALSE);
}
static LRESULT search_input(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_ERASEBKGND)return 1;
    if(message==WM_PAINT){PAINTSTRUCT ps{};BeginPaint(window,&ps);EndPaint(window,&ps);return 0;}
    if(message==WM_MOUSEMOVE){
        if(!shelf.mouse_inside)hover_opacity(true);
        TRACKMOUSEEVENT track{sizeof track,TME_LEAVE,window,0};TrackMouseEvent(&track);
    }
    if(message==WM_MOUSELEAVE&&shelf.window)PostMessageW(shelf.window,WM_MOUSELEAVE,0,0);
    if(message==WM_MOUSEWHEEL)return SendMessageW(shelf.window,message,wp,lp);
    if(message==WM_LBUTTONDOWN||message==WM_IME_STARTCOMPOSITION||
       (message==WM_KEYDOWN&&(wp==VK_HOME||wp==VK_END||(wp=='A'&&GetKeyState(VK_CONTROL)<0)))){
        if(!shelf.key_result.empty()){shelf.key_result.clear();InvalidateRect(shelf.window,nullptr,FALSE);}
    }
    if(message==WM_LBUTTONDOWN&&GetForegroundWindow()!=shelf.window)focus_search();
    if(message==WM_IME_STARTCOMPOSITION)shelf.composing=true;
    if(!shelf.composing){
        if(message==WM_KEYDOWN){
            if(wp==VK_ESCAPE){escape_search();return 0;}
            if(wp==VK_RETURN||wp==VK_UP||wp==VK_DOWN){choose_result(int(wp));return 0;}
            if((wp==VK_LEFT||wp==VK_RIGHT)&&!shelf.key_result.empty()){
                if(GetKeyState(VK_CONTROL)>=0&&GetKeyState(VK_SHIFT)>=0){choose_result(int(wp));return 0;}
                shelf.key_result.clear();InvalidateRect(shelf.window,nullptr,FALSE);
            }
            if(wp=='A'&&GetKeyState(VK_CONTROL)<0){SendMessageW(window,EM_SETSEL,0,-1);return 0;}
        }
        if(message==WM_CHAR&&(wp==VK_ESCAPE||wp==VK_RETURN||wp==1))return 0;
    }
    auto result=DefSubclassProc(window,message,wp,lp);
    if(!shelf.window||window!=shelf.search)return result;
    switch(message){
    case WM_IME_ENDCOMPOSITION:shelf.composing=false;filter_changed();break;
    case WM_KILLFOCUS:
        if(shelf.composing){shelf.composing=false;filter_changed();}
        KillTimer(shelf.window,13);shelf.caret_on=false;invalidate_search();return result;
    case WM_SETFOCUS:HideCaret(window);break;
    case WM_MOUSEMOVE:if(!(wp&MK_LBUTTON))return result;break;
    case WM_SETTEXT:case WM_KEYDOWN:case WM_LBUTTONUP:case WM_LBUTTONDOWN:case WM_LBUTTONDBLCLK:
    case WM_CHAR:case WM_IME_COMPOSITION:case WM_PASTE:case WM_CUT:case WM_UNDO:
    case WM_CLEAR:case EM_SETSEL:case EM_REPLACESEL:break;
    default:return result;
    }
    reset_search_caret();return result;
}
LRESULT CALLBACK edit_keys(HWND window,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    if(message==WM_NCDESTROY)RemoveWindowSubclass(window,edit_keys,id);
    if(id==2)return search_input(window,message,wp,lp);
    if(message==WM_NCPAINT){HDC dc=GetWindowDC(window);RECT rect{};GetWindowRect(window,&rect);OffsetRect(&rect,-rect.left,-rect.top);unique_gdi<HBRUSH> edge(CreateSolidBrush(mixed(g_app.settings.organizer_color,foreground(g_app.settings.organizer_color),190)));FrameRect(dc,&rect,edge.get());InflateRect(&rect,-1,-1);unique_gdi<HBRUSH> inside(CreateSolidBrush(g_app.settings.organizer_color));FrameRect(dc,&rect,inside.get());ReleaseDC(window,dc);return 0;}
    (void)data;
    if(message==WM_KEYDOWN&&(wp==VK_RETURN||wp==VK_ESCAPE)){
        if(window!=shelf.editor)return 0;
        if(wp==VK_RETURN)commit_title(true);
        else{
            auto edit=std::exchange(shelf.editor,nullptr);
            shelf.editing_entry.clear();shelf.editing_file=false;shelf.editor_anchor=nullptr;
            DestroyWindow(edit);schedule_collect();
        }
        return 0;
    }
    if(message==WM_KILLFOCUS&&id==1&&shelf.editor==window&&shelf.window)PostMessageW(shelf.window,WM_COMMAND,MAKEWPARAM(2,EN_KILLFOCUS),LPARAM(window));
    return DefSubclassProc(window,message,wp,lp);
}
void rebuild_loose() {
    if(interaction_busy()){if(shelf.window)SetTimer(shelf.window,5,200,nullptr);return;}
    std::unordered_map<std::wstring,Entry const*> pending;

    RECT work=monitor_work();
    if(IsRectEmpty(&work))return;
    int loose_width=std::max(scaled(184),cell_size()),loose_height=row_size()+scaled(30);
    int rows=std::max(1,(int(work.bottom-work.top)-scaled(12))/(loose_height+scaled(8)));
    int cols=std::max(1,(int(work.right-work.left)-scaled(18))/(loose_width+scaled(8)));
    size_t limit=std::min(24,rows*cols),extra=0;
    bool layoutChanged=false;
    for(auto& entry:shelf.model->entries)if(entry.loose){
        bool overflow=pending.size()>=limit;
        if(overflow!=entry.overflow){entry.overflow=overflow;layoutChanged=true;}
        if(overflow)++extra;else pending.emplace(entry.path,&entry);
    }
    if(layoutChanged)++shelf.model->revision;
    std::erase_if(shelf.loose,[&](auto const& item){
        auto found=pending.find(item->path);
        if(found==pending.end()){
            if(item->window)DestroyWindow(item->window);
            return true;
        }
        if(item->window){
            RECT size{};GetClientRect(item->window,&size);
            RECT bounds{};GetWindowRect(item->window,&bounds);
            auto area=monitor_work(MonitorFromPoint(item->position,MONITOR_DEFAULTTONEAREST));
            if(!IsRectEmpty(&area)){
                int x=std::clamp(int(item->position.x),int(area.left),std::max(int(area.left),int(area.right)-loose_width));
                int y=std::clamp(int(item->position.y),int(area.top),std::max(int(area.top),int(area.bottom)-loose_height));
                if(size.right!=loose_width||size.bottom!=loose_height||bounds.left!=x||bounds.top!=y)
                    SetWindowPos(item->window,nullptr,x,y,loose_width,loose_height,SWP_NOZORDER|SWP_NOACTIVATE);
            }
            item->index=size_t(found->second-shelf.model->entries.data());item->extra=0;
            if(!found->second->manual_loose&&g_app.settings.organizer_auto_collect)item->hint=true;
            InvalidateRect(item->window,nullptr,FALSE);
        }
        pending.erase(found);return false;
    });
    size_t count=shelf.loose.size();
    for(auto const& entry:shelf.model->entries)if(entry.loose&&pending.contains(entry.path)){
        auto item=std::make_unique<Loose>();item->path=entry.path;item->index=size_t(&entry-shelf.model->entries.data());item->position={work.left+scaled(18)+int(count/size_t(rows))*(loose_width+scaled(8)),work.top+scaled(12)+int(count%size_t(rows))*(loose_height+scaled(8))};if(entry.positioned){MONITORINFO info{sizeof info};if(GetMonitorInfoW(MonitorFromPoint(entry.position,MONITOR_DEFAULTTONEAREST),&info))item->position={std::clamp(entry.position.x,info.rcWork.left,std::max(info.rcWork.left,info.rcWork.right-loose_width)),std::clamp(entry.position.y,info.rcWork.top,std::max(info.rcWork.top,info.rcWork.bottom-loose_height))};}++count;
        item->window=CreateWindowExW((floating_preview()?WS_EX_APPWINDOW:WS_EX_TOOLWINDOW)|WS_EX_LAYERED,L"LightBlockDesktopNative.LooseIcon",entry.name.c_str(),WS_POPUP,item->position.x,item->position.y,loose_width,loose_height,floating_preview()?nullptr:GetShellWindow(),nullptr,g_app.instance,item.get());if(item->window) { lb::desktop_layer::mark(item->window);SetLayeredWindowAttributes(item->window,0,255,LWA_ALPHA);lb::window_shape::own_frame(item->window);lb::window_shape::clip(item->window,scaled(18));if(floating_preview()&&!shelf.fixture)SetWindowPos(item->window,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_SHOWWINDOW);else lb::desktop_layer::place(item->window,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|(shelf.fixture?0:SWP_SHOWWINDOW));shelf.loose.push_back(std::move(item)); }
        if(item){ // Window creation failed. Keep the entry reachable in the organizer.
            shelf.model->entries[item->index].overflow=true;++shelf.model->revision;
        }
    }
    if(!shelf.loose.empty()){
        shelf.loose.back()->extra=extra;SetTimer(shelf.window,17,1000,nullptr);
    }else KillTimer(shelf.window,17);
}
RECT hint_bounds(HWND window){RECT bounds{};GetClientRect(window,&bounds);return {scaled(5),row_size(),bounds.right-scaled(5),bounds.bottom-scaled(3)};}
bool hit_hint(HWND window,Loose const& item,POINT point){auto bounds=hint_bounds(window);return item.hint&&PtInRect(&bounds,point);}
LRESULT CALLBACK loose_proc(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    auto item=reinterpret_cast<Loose*>(GetWindowLongPtrW(window,GWLP_USERDATA));if(message==WM_NCCREATE) { item=static_cast<Loose*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);SetWindowLongPtrW(window,GWLP_USERDATA,LPARAM(item)); }
    if(!item) return DefWindowProcW(window,message,wp,lp);
    switch(message) {
    case WM_WINDOWPOSCHANGING:protect_shelf_position(*reinterpret_cast<WINDOWPOS*>(lp));break;
    case WM_ERASEBKGND:return 1;
    case WM_SIZE:lb::window_shape::clip(window,scaled(18));return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;HDC dc=BeginPaint(window,&ps);RECT bounds{};GetClientRect(window,&bounds);unique_gdi<HBRUSH> brush(CreateSolidBrush(g_app.settings.organizer_color));FillRect(dc,&bounds,brush.get());
        auto& entries=shelf.model->entries;
        auto entry=item->index<entries.size()&&entries[item->index].path==item->path?entries.begin()+item->index:entries.end();
        if(entry!=shelf.model->entries.end()){item->icon_key=icon_key(*entry);RECT cell{0,0,bounds.right,row_size()};draw_entry(dc,*entry,cell,false,g_app.settings.organizer_color,false,icon_for(*entry,metrics().icon));}
        if(item->hint){
            bool automatic=entry!=shelf.model->entries.end()&&!entry->manual_loose&&g_app.settings.organizer_auto_collect&&!lb::prefs::excluded(entry->path);auto bubble=hint_bounds(window);
            rounded(dc,bubble,scaled(12),mixed(g_app.settings.organizer_color,RGB(166,228,202),item->hint_pressed?150:item->hint_hover?180:210),g_app.settings.organizer_color);
            int seconds=automatic?int(std::max<int64_t>(0,std::chrono::ceil<std::chrono::seconds>(entry->due-std::chrono::steady_clock::now()).count())):0;
            auto countdown=std::to_wstring(seconds)+tr(L" 秒后自动收纳",L" s to collect");
            auto label=item->hint_hover?tr(L"点击直接收纳",L"Click to collect now"):automatic?(seconds==60?tr(L"1 分钟后自动收纳",L"Auto-collect after 1 min"):countdown.c_str()):tr(L"右键放入收纳",L"Right-click to collect");
            auto more=tr(L"收纳盒内另有 ",L"Also in organizer · ")+std::to_wstring(item->extra)+tr(L" 项",L"");
            if(item->extra&&!item->hint_hover)label=more.c_str();
            draw_text(dc,label,bubble,shelf.small,foreground(g_app.settings.organizer_color),DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
        }EndPaint(window,&ps);return 0;
    }
    case WM_LBUTTONDBLCLK:if(!hit_hint(window,*item,POINT{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}))ShellExecuteW(window,L"open",item->path.c_str(),nullptr,nullptr,SW_SHOWNORMAL);return 0;
    case WM_LBUTTONDOWN:if(hit_hint(window,*item,POINT{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)})){item->hint_pressed=true;SetCapture(window);InvalidateRect(window,nullptr,FALSE);}else{GetCursorPos(&item->pressed);item->dragging=true;SetCapture(window);}return 0;
    case WM_MOUSEMOVE:{bool hover=hit_hint(window,*item,POINT{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});if(hover!=item->hint_hover){item->hint_hover=hover;auto bubble=hint_bounds(window);InvalidateRect(window,&bubble,FALSE);}TRACKMOUSEEVENT track{sizeof track,TME_LEAVE,window,0};TrackMouseEvent(&track);if(item->dragging) { POINT point;GetCursorPos(&point);RECT rect{};GetWindowRect(window,&rect);SetWindowPos(window,nullptr,rect.left+point.x-item->pressed.x,rect.top+point.y-item->pressed.y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);item->pressed=point; }return 0;}
    case WM_MOUSELEAVE:item->hint_hover=false;InvalidateRect(window,nullptr,FALSE);return 0;
    case WM_SETCURSOR:if(item->hint_hover){SetCursor(LoadCursorW(nullptr,IDC_HAND));return TRUE;}break;
    case WM_LBUTTONUP:{auto path=item->path;bool hint=item->hint_pressed,drag=item->dragging;item->hint_pressed=item->dragging=false;RECT rect{};GetWindowRect(window,&rect);ReleaseCapture();if(hint){if(hit_hint(window,*item,POINT{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)})&&model_result(shelf.model->collect(path,L"")))PostMessageW(shelf.window,WM_APP+95,0,0);InvalidateRect(window,nullptr,FALSE);schedule_collect();return 0;}if(!drag)return 0;POINT point{};GetCursorPos(&point);ScreenToClient(shelf.window,&point);int target=hit(point);if(target>=0&&shelf.tiles[size_t(target)].group){model_result(shelf.model->collect(path,shelf.model->groups[shelf.tiles[size_t(target)].index].id));PostMessageW(shelf.window,WM_APP+95,0,0);}else model_result(shelf.model->position_entry(path,POINT{rect.left,rect.top}));schedule_collect();return 0;}
    case WM_CAPTURECHANGED:item->dragging=item->hint_pressed=false;InvalidateRect(window,nullptr,FALSE);schedule_collect();return 0;
    case WM_CONTEXTMENU: { if(shelf.rename)return 0;MenuGuard guard;auto path=item->path;std::vector<std::wstring> targets;HMENU menu=CreatePopupMenu();scope_exit destroy([&]{DestroyMenu(menu);});lb::shell_menu::Menu native;AppendMenuW(menu,MF_STRING,1,tr(L"放入收纳",L"Collect"));for(auto const& group:shelf.model->groups) { targets.push_back(group.id);auto label=std::wstring(tr(L"放入分组：",L"Move to: "))+(group.name.empty()?tr(L"未命名分组",L"Untitled group"):group.name.c_str());AppendMenuW(menu,MF_STRING,99+targets.size(),label.c_str()); }native.add_submenu(window,menu,path,GetKeyState(VK_SHIFT)<0);POINT point;GetCursorPos(&point);if(!shelf.fixture)SetForegroundWindow(window);int selected=popup_menu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point.x,point.y,0,window,nullptr);if(!guard.alive()||!IsWindow(window)||GetWindowLongPtrW(window,GWLP_USERDATA)!=LPARAM(item))return 0;if(native.owns(UINT(selected))){log_line(L"organizer shell rename=%d",native.is_verb(UINT(selected),"rename"));if(native.is_verb(UINT(selected),"rename")){RECT bounds{};GetClientRect(window,&bounds);bounds.bottom=row_size();rename_entry(path,bounds,true,window);}else {native.invoke(UINT(selected),point);if(guard.alive())desktop_changed();}return 0;}if(selected==1||(selected>=100&&size_t(selected-100)<targets.size())) { auto group=selected>=100?targets[size_t(selected-100)]:L"";if(model_result(shelf.model->collect(path,group)))PostMessageW(shelf.window,WM_APP+95,1,0); }return 0; }
    case WM_DESTROY:RemovePropW(window,lb::desktop_layer::surface_property);KillTimer(window,1);return 0;
    case WM_NCDESTROY:SetWindowLongPtrW(window,GWLP_USERDATA,0);return DefWindowProcW(window,message,wp,lp);
    }return DefWindowProcW(window,message,wp,lp);
}
int scroll_limit(HWND window){
    RECT area{};GetClientRect(window,&area);
    auto m=metrics();
    int columns=m.columns(area.right);
    size_t count=item_count(shelf.query.c_str());
    int rows=int((count+columns-1)/columns);
    return std::max(0,rows*m.row_height-std::max(1,shelf.target-scaled(58)-m.margin));
}
void wheel(HWND window,int delta){
    if(!shelf.expanded||!shelf.model||interaction_busy()||shelf.pressed_tile>=0)return;
    auto& s=shelf.scroll_motion;
    const double limit=scroll_limit(window);
    double next=std::clamp(s.target-delta*double(row_size())/WHEEL_DELTA,0.,limit);
    if(next==s.target)return;
    show_scroll_hint();
    // Opposite wheel input brakes immediately. Same-direction input accumulates
    // even for a precision touchpad sending fractions of WHEEL_DELTA.
    if((next-s.target)*s.velocity<0){
        next=std::clamp(s.value-delta*double(row_size())/WHEEL_DELTA,0.,limit);
        s.velocity=0;
    }
    for(auto const& [i,h]:shelf.hovers)if(h.value>0)invalidate_tile(i,true);
    shelf.hovered=-1;shelf.hovers.clear();
    s.response=42;s.aim(next);
    if(shelf.reduced_motion){
        shelf.scroll=int(std::lround(next));s.reset(next);shelf.scrolling=false;
        InvalidateRect(window,nullptr,FALSE);
    }else{shelf.scrolling=true;shelf.clock.request(window);}
}
void advance_frame(HWND window){
    auto& clock=shelf.clock;
    if(!clock.pending||!shelf.model)return;
    const double now=FrameClock::now();
    double dt=now-clock.last;clock.last=now;
    bool reduced=shelf.reduced_motion;
    if(std::exchange(shelf.icons_due,false))SendMessageW(window,WM_APP+96,0,0);
    int old_opacity=int(shelf.opacity_motion.value),previous=shelf.scroll;
    bool active=shelf.opacity_motion.step(dt,reduced);
    bool full=old_opacity!=int(shelf.opacity_motion.value);
    if(shelf.scroll_hint_until&&now>=shelf.scroll_hint_until-.20){
        if(reduced||now>=shelf.scroll_hint_until)shelf.scroll_hint_until=0;
        else active=true;
        RECT strip{};GetClientRect(window,&strip);strip.left=strip.right-scaled(9);
        InvalidateRect(window,&strip,FALSE);
    }
    bool was_moving=shelf.scrolling||shelf.resizing;
    if(shelf.scrolling){
        shelf.scrolling=shelf.scroll_motion.step(dt,reduced);
        shelf.scroll=int(std::lround(shelf.scroll_motion.value));
        full|=shelf.scroll!=previous;
        active|=shelf.scrolling;
    }
    for(auto it=shelf.hovers.begin();it!=shelf.hovers.end();){
        auto& h=it->second;
        float t=reduced?1.f:float(std::clamp((now-h.start)/.135,0.,1.));
        float value=h.target+(h.from-h.target)*(1-t)*(1-t)*(1-t);
        if(h.value!=value&&!full)invalidate_tile(it->first,true);
        h.value=value;active|=t<1;
        if(t>=1&&!h.target)it=shelf.hovers.erase(it);else ++it;
    }
    bool presented=false;
    if(shelf.resizing){
        auto header=std::lround(shelf.header_motion.value);
        bool moving=shelf.height_motion.step(dt,reduced);
        moving=shelf.header_motion.step(dt,reduced)||moving;
        int h=int(std::lround(shelf.height_motion.value));
        shelf.resizing=moving;active|=moving;
        full|=!moving||header!=std::lround(shelf.header_motion.value);
        if(h!=shelf.height){
            presented=place(h,&shelf.layout_work);
            if(presented)ValidateRect(window,nullptr);
        }else if(full)position_edits();
        if(!moving){order_shelf();release_later();}
    }
    if(!presented){
        // Commit pixels and the hit map together. An occluded layered window
        // can have an empty update region even after InvalidateRect.
        if(full){
            RECT client{};GetClientRect(window,&client);
            ValidateRect(window,nullptr);
            if(!render_frame(window,client,client))InvalidateRect(window,nullptr,FALSE);
        }else if(GetUpdateRect(window,nullptr,FALSE))paint(window);
    }
    clock.pending=false;
    if(was_moving&&!shelf.scrolling&&!shelf.resizing&&!shelf.fixture&&shelf.mouse_inside&&!interaction_busy()){
        POINT cursor{};
        if(GetCursorPos(&cursor)&&ScreenToClient(window,&cursor))hover_to(hit(cursor));
    }
    if(active||shelf.icons_due||clock.pending)clock.request(window);
    else clock.last=0;
}
// Native hover delay, no polling, no disk or Shell lookups. The tooltip owns
// a copy of the name so an asynchronous directory refresh cannot invalidate it.
static void show_label_tip(HWND window,POINT point){
    int i=hit(point);
    if(i<0||i!=shelf.hovered||shelf.label_tip||shelf.scrolling||shelf.resizing||
       shelf.fixture||interaction_busy()||shelf.pressed_tile>=0||!IsWindowVisible(window))return;
    const auto& tile=shelf.tiles[i];
    if(tile.index==SIZE_MAX)return;
    const auto& name=tile.group?shelf.model->groups[tile.index].name:shelf.model->entries[tile.index].name;
    auto dc=GetDC(window);
    if(!dc)return;
    const RECT label=label_rect(tile.bounds,metrics().label);
    const int width=label.right-label.left;
    bool clipped=label_width(dc,shelf.caption,name)>width&&label_width(dc,shelf.compact,name)>width;
    ReleaseDC(window,dc);
    if(!clipped)return;
    shelf.tip_text=name;
    ClientToScreen(window,&point);
    auto tip=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW,TOOLTIPS_CLASSW,nullptr,
        WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,
        window,nullptr,g_app.instance,nullptr);
    if(!tip)return;
    shelf.label_tip=tip;
    TOOLINFOW info{sizeof info};info.uFlags=TTF_TRACK|TTF_TRANSPARENT;
    info.hwnd=window;info.uId=1;info.lpszText=shelf.tip_text.data();
    SendMessageW(tip,TTM_SETMAXTIPWIDTH,0,scaled(380));
    if(!SendMessageW(tip,TTM_ADDTOOLW,0,LPARAM(&info))||!SetTimer(window,19,6000,nullptr)){
        close_label_tip();return;
    }
    SendMessageW(tip,TTM_TRACKPOSITION,0,MAKELPARAM(point.x,point.y+scaled(16)));
    SendMessageW(tip,TTM_TRACKACTIVATE,TRUE,LPARAM(&info));
}
LRESULT CALLBACK shelf_proc(HWND window,UINT message,WPARAM wp,LPARAM lp) {
    if(shelf.label_tip&&(message==WM_LBUTTONDOWN||message==WM_RBUTTONDOWN||message==WM_MOUSELEAVE||
       message==WM_MOUSEWHEEL||message==WM_SHOWWINDOW||message==WM_DESTROY||message==WM_SIZE||
       message==WM_CONTEXTMENU||message==WM_KEYDOWN||message==WM_DPICHANGED))close_label_tip();
    if(shelf.moving){
        LRESULT result{};
        if(move_input(window,message,wp,lp,result))return result;
    }
    switch(message) {
    case WM_WINDOWPOSCHANGING:protect_shelf_position(*reinterpret_cast<WINDOWPOS*>(lp));break;
    case WM_MOUSEACTIVATE:return MA_NOACTIVATE;
    case WM_SETCURSOR:
        if(LOWORD(lp)==HTCLIENT&&HWND(wp)==window&&search_active()&&!shelf.moving){
            POINT cursor{};GetCursorPos(&cursor);ScreenToClient(window,&cursor);
            auto layout=current_search();
            if(PtInRect(&layout.field,cursor)){
                bool clear=GetWindowTextLengthW(shelf.search)&&PtInRect(&layout.clear,cursor);
                SetCursor(LoadCursorW(nullptr,clear?IDC_HAND:IDC_IBEAM));return TRUE;
            }
        }
        break;
    case WM_CREATE:
        shelf.query.clear();shelf.key_result.clear();shelf.composing=shelf.caret_on=shelf.clear_pressed=shelf.clear_hot=false;
        lb::desktop_layer::mark(window);shelf.dismiss_after_menu=false;shelf.clock.start(window);shelf.scroll_hint_until=0;shelf.scroll=0;stop_scroll();
        shelf.resizing=shelf.icons_due=false;shelf.painted={};shelf.views={};shelf.window=window;DragAcceptFiles(window,TRUE);
        shelf.search=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|ES_AUTOHSCROLL|WS_TABSTOP,0,0,scaled(360),scaled(24),window,HMENU(1),g_app.instance,nullptr);
        if(!shelf.search||!SetWindowSubclass(shelf.search,edit_keys,2,0))return -1;
        SendMessageW(shelf.search,WM_SETFONT,WPARAM(shelf.font),FALSE);
        SendMessageW(shelf.search,EM_SETLIMITTEXT,259,0);
        SendMessageW(shelf.search,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,0);
        shelf.icons.start(window,WM_APP+93);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:paint(window);return 0;
    case WM_SIZE:if(!shelf.presenting_geometry){position_edits();InvalidateRect(window,nullptr,FALSE);}return 0;
    case WM_WINDOWPOSCHANGED:if(!shelf.presenting_geometry)position_edits();break;
    case WM_CTLCOLOREDIT:
        if(HWND(lp)==shelf.search&&shelf.field_brush){
            SetBkColor(HDC(wp),field_color());SetTextColor(HDC(wp),foreground(g_app.settings.organizer_color));
            return LRESULT(shelf.field_brush);
        }
        SetBkColor(HDC(wp),g_app.settings.organizer_color);SetTextColor(HDC(wp),foreground(g_app.settings.organizer_color));return LRESULT(shelf.edit_brush);
    case WM_MOUSEMOVE: { POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(search_active()){
            auto layout=current_search();bool hot=GetWindowTextLengthW(shelf.search)>0&&PtInRect(&layout.clear,point);
            if(hot!=shelf.clear_hot){shelf.clear_hot=hot;invalidate_search();}
        }
        if(shelf.boxing){
            auto a=shelf.pressed;
            auto previous_box=shelf.selection_box;
            shelf.selection_box={std::min(a.x,point.x),std::min(a.y,point.y),std::max(a.x,point.x),std::max(a.y,point.y)};
            auto previous_selection=std::move(shelf.selected);
            shelf.selected=shelf.box_initial;
            for(auto const& tile:shelf.tiles){RECT area{};if(!tile.group&&tile.index!=SIZE_MAX&&IntersectRect(&area,&shelf.selection_box,&tile.bounds))shelf.selected.insert(tile.identity);}
            RECT damage{};UnionRect(&damage,&previous_box,&shelf.selection_box);
            for(auto const& tile:shelf.tiles)if(previous_selection.contains(tile.identity)!=shelf.selected.contains(tile.identity))
                UnionRect(&damage,&damage,&tile.bounds);
            if(!IsRectEmpty(&damage))InvalidateRect(window,&damage,FALSE);
            return 0;
        }
        if((!shelf.drag_entry.empty()||!shelf.drag_group.empty())&&!shelf.drag_started&&(std::abs(point.x-shelf.pressed.x)>GetSystemMetrics(SM_CXDRAG)||std::abs(point.y-shelf.pressed.y)>GetSystemMetrics(SM_CYDRAG))){shelf.drag_started=true;bool pinned=std::any_of(shelf.model->entries.begin(),shelf.model->entries.end(),[&](auto const& e){return e.pin&&e.path==shelf.drag_entry;});if(!shelf.drag_entry.empty()&&(!pinned||shelf.selected.size()>1)){shelf.drag_groups=true;shelf.expanded=true;shelf.group.clear();reflow();UpdateWindow(window);GetCursorPos(&point);ScreenToClient(window,&point);}}
        if(!shelf.scrolling&&!shelf.resizing)hover_to(hit(point));
        TRACKMOUSEEVENT track{sizeof track,TME_LEAVE,window,0};TrackMouseEvent(&track);if(!shelf.mouse_inside)hover_opacity(true);return 0; }
    case WM_MOUSELEAVE:{
        POINT point{};RECT bounds{};GetCursorPos(&point);GetWindowRect(window,&bounds);
        if(!PtInRect(&bounds,point))hover_opacity(false);
        if(shelf.clear_hot){shelf.clear_hot=false;invalidate_search();}
        hover_to(-1);return 0;
    }
    case WM_LBUTTONDOWN: { stop_scroll();if(shelf.editor)commit_title();if(!shelf.model||shelf.window!=window)return 0;POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};int target=hit(point);shelf.pressed_tile=target;
        if(!shelf.moving&&search_active()){
            auto layout=current_search();
            if(PtInRect(&layout.field,point)){
                if(GetWindowTextLengthW(shelf.search)&&PtInRect(&layout.clear,point)){
                    shelf.clear_pressed=true;SetCapture(window);invalidate_search();
                }else focus_search();
                return 0;
            }
        }
        if(!shelf.key_result.empty()){shelf.key_result.clear();InvalidateRect(window,nullptr,FALSE);}
        if(!shelf.selected.empty())InvalidateRect(window,nullptr,FALSE);else invalidate_tile(target);
        shelf.drag_group.clear();shelf.drag_entry.clear();shelf.drag_started=false;shelf.pressed=point;shelf.drag_origin=shelf.group;shelf.drag_expanded=shelf.expanded;
        shelf.suppress_open=false;
        if(!shelf.moving&&shelf.expanded&&(target<0||(wp&MK_SHIFT))&&point.y>=scaled(55)){
            if(!(wp&MK_CONTROL))shelf.selected.clear();
            shelf.box_initial=shelf.selected;shelf.boxing=true;shelf.selection_box={point.x,point.y,point.x,point.y};SetCapture(window);return 0;
        }
        if(target>=0&&!shelf.tiles[size_t(target)].group&&shelf.tiles[size_t(target)].index!=SIZE_MAX){
            auto const& key=shelf.tiles[size_t(target)].identity;
            if(wp&MK_CONTROL){if(!shelf.selected.erase(key))shelf.selected.insert(key);shelf.suppress_open=true;}
            else if(shelf.selected.contains(key))shelf.suppress_open=true;else shelf.selected.clear();
        }else shelf.selected.clear();
        if(target>=0){auto tile=shelf.tiles[size_t(target)];if(tile.group&&tile.index<shelf.model->groups.size())shelf.drag_group=shelf.model->groups[tile.index].id;else if(tile.index<shelf.model->entries.size())shelf.drag_entry=shelf.model->entries[tile.index].path;SetCapture(window);}return 0; }
    case WM_LBUTTONUP: {
        if(shelf.clear_pressed){
            auto layout=current_search();
            bool clear=PtInRect(&layout.clear,POINT{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
            shelf.clear_pressed=false;if(GetCapture()==window)ReleaseCapture();
            if(search_active()&&clear)clear_search();
            invalidate_search();return 0;
        }
        if(shelf.boxing){shelf.boxing=false;shelf.box_initial.clear();ReleaseCapture();InvalidateRect(window,nullptr,FALSE);return 0;}
        int pressed=std::exchange(shelf.pressed_tile,-1);invalidate_tile(pressed);auto source_group=std::exchange(shelf.drag_group,{}),source_entry=std::exchange(shelf.drag_entry,{});bool dragged=std::exchange(shelf.drag_started,false),groups=std::exchange(shelf.drag_groups,false);if(GetCapture()==window)ReleaseCapture();
        if(!shelf.model||shelf.window!=window)return 0;
        int target=hit(POINT{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});
        if(dragged){
            if(target>=0&&!source_entry.empty()&&!shelf.tiles[size_t(target)].group&&shelf.tiles[size_t(target)].current(*shelf.model)&&shelf.tiles[size_t(target)].index<shelf.model->entries.size()){
                int rank=shelf.model->entries[shelf.tiles[size_t(target)].index].pin;
                if(rank)model_result(shelf.model->set_pin(source_entry,rank));
            }
            if(target>=0&&shelf.tiles[size_t(target)].group&&shelf.tiles[size_t(target)].current(*shelf.model)){auto destination=shelf.tiles[size_t(target)].index;if(!source_entry.empty()){
                auto dest=shelf.model->groups[destination].id;
                if(model_result(shelf.selected.contains(source_entry)?shelf.model->collect_many(shelf.selected,dest):shelf.model->collect(source_entry,dest)))shelf.selected.clear();
            }else if(!source_group.empty()){auto from=std::find_if(shelf.model->groups.begin(),shelf.model->groups.end(),[&](auto const& group){return group.id==source_group;});if(from!=shelf.model->groups.end())model_result(shelf.model->move_group(size_t(from-shelf.model->groups.begin()),destination));}}
            if(groups){shelf.group=shelf.drag_origin;shelf.expanded=shelf.drag_expanded;}reflow();schedule_collect();return 0;}
        if(shelf.suppress_open){shelf.suppress_open=false;return 0;}
        if(target>=0&&target==pressed) { auto const tile=shelf.tiles[size_t(target)];if(!tile.current(*shelf.model)||!tile.matches_press(source_entry,source_group)) return 0;if(tile.index==SIZE_MAX) { shelf.group.clear();animate(true);focus_search(); }else if(tile.group) { shelf.group=shelf.model->groups[tile.index].id;animate(true); }else {
            open_item(shelf.model->entries[tile.index]);
        } }
        else if(shelf.expanded) {
            auto layout=current_search();POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            if(PtInRect(&layout.field,point))return 0;
            if(!shelf.group.empty()&&PtInRect(&layout.title,point)) { auto it=std::find_if(shelf.model->groups.begin(),shelf.model->groups.end(),[](auto const& g){return g.id==shelf.group;});if(it!=shelf.model->groups.end()) { rename_group(size_t(it-shelf.model->groups.begin()));SetWindowSubclass(shelf.editor,edit_keys,1,0); } }else animate(false); }return 0;
    }
    case WM_CAPTURECHANGED:{
        if(shelf.clear_pressed){shelf.clear_pressed=false;invalidate_search();}
        if(shelf.boxing)InvalidateRect(window,nullptr,FALSE);else invalidate_tile(shelf.pressed_tile);
        shelf.boxing=false;shelf.box_initial.clear();shelf.pressed_tile=-1;bool changed=shelf.drag_groups;shelf.dragging=false;shelf.drag_group.clear();shelf.drag_entry.clear();shelf.drag_started=false;shelf.drag_groups=false;if(changed){shelf.group=shelf.drag_origin;shelf.expanded=shelf.drag_expanded;reflow();}schedule_collect();return 0;}
    case WM_CONTEXTMENU: { stop_scroll();POINT point;GetCursorPos(&point);POINT local=point;ScreenToClient(window,&local);context_menu(point,hit(local));return 0; }
    case WM_DROPFILES:{HDROP drop=reinterpret_cast<HDROP>(wp);scope_exit finish([&]{DragFinish(drop);});POINT point{};DragQueryPoint(drop,&point);std::wstring group=shelf.group;int target=hit(point);if(target>=0&&shelf.tiles[size_t(target)].group)group=shelf.model->groups[shelf.tiles[size_t(target)].index].id;if(group.empty())group=L"other";UINT count=DragQueryFileW(drop,0xffffffff,nullptr,0);if(!count||count>entry_limit||shelf.batch){
            set_status(L"请等待上一批处理完成，单批最多 16384 项。",L"Wait for the current batch. Limit 16384 items.");return 0;
        }std::vector<std::wstring> paths;for(UINT n=0;n<count;++n){UINT length=DragQueryFileW(drop,n,nullptr,0);if(!length||length>=LB_PATH)return 0;std::wstring path(length+1,L'\0');DragQueryFileW(drop,n,path.data(),length+1);path.resize(length);paths.push_back(std::move(path));}
        auto batch=std::make_shared<DropBatch>();batch->group=group;
        if(!SetTimer(window,16,30,nullptr)){model_result(false);return 0;}
        try{
            std::thread([batch,files=std::move(paths)]{
                try{batch->prepared=Model::prepare_drop(files,&batch->cancel);}catch(...){}
                batch->done=true;
            }).detach();
        }catch(...){KillTimer(window,16);model_result(false);return 0;}
        shelf.batch=batch;
        set_status(L"正在检查拖入的文件，按 Esc 取消",L"Checking dropped files. Esc to cancel.");return 0;}
    case WM_COMMAND:
        if(LOWORD(wp)==1&&HIWORD(wp)==EN_CHANGE&&HWND(lp)==shelf.search)filter_changed();
        else if(LOWORD(wp)==2&&HIWORD(wp)==EN_KILLFOCUS&&HWND(lp)==shelf.editor)commit_title();
        return 0;
    case WM_KEYDOWN:if(wp==VK_ESCAPE&&shelf.batch){shelf.batch->cancel=true;return 0;}if(wp=='Z'&&GetKeyState(VK_CONTROL)<0&&shelf.model&&shelf.model->can_undo()){
        if(model_result(shelf.model->undo()))PostMessageW(window,WM_APP+95,0,0);return 0;
    }if(wp==VK_ESCAPE) { if(GetCapture()==window){ReleaseCapture();return 0;}escape_search(); }return 0;
    case WM_MOUSEHOVER:show_label_tip(window,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});return 0;
    case WM_MOUSEWHEEL:wheel(window,GET_WHEEL_DELTA_WPARAM(wp));return 0;
    case frame_message:advance_frame(window);return 0;
    case WM_TIMER:
        if(wp==21){KillTimer(window,21);move_editor.pending_order=false;if(shelf.moving){RECT box{};if(!shelf.fixture&&!floating_preview()&&GetWindowRect(window,&box))lb::desktop_layer::set_shelf(window,&box);}return 0;}
        if(wp==19){close_label_tip();return 0;}
        if(wp==16){
            if(shelf.batch&&(!shelf.batch->done||interaction_busy()))return 0;
            KillTimer(window,16);
            if(auto batch=std::exchange(shelf.batch,{})){
                if(batch->cancel)set_status(L"已取消拖入",L"Drop cancelled.");
                else if(shelf.model&&model_result(shelf.model->commit_drop(std::move(batch->prepared),batch->group))){
                    rebuild_loose();schedule_collect();reflow();set_status(L"已加入收纳",L"Added to organizer.");
                }
            }
            return 0;
        }
        if(wp==17){
            bool active=false;
            if(shelf.model)for(auto& item:shelf.loose){
                auto& entries=shelf.model->entries;
                if(item->index>=entries.size()||entries[item->index].path!=item->path)continue;
                auto& entry=entries[item->index];
                bool autoHint=g_app.settings.organizer_auto_collect&&!entry.manual_loose&&!lb::prefs::excluded(entry.path);
                bool hint=autoHint||item->extra||GetTickCount64()<item->hintUntil;
                bool changed=item->hint!=hint;item->hint=hint;active|=hint&&!item->extra;
                if(changed||autoHint){auto rect=hint_bounds(item->window);InvalidateRect(item->window,&rect,FALSE);}
            }
            if(!active)KillTimer(window,17);
            return 0;
        }
        if(wp==15){
            if(!shelf.model||interaction_busy()||shelf.editor)return 0;
            if(!shelf_writer.pump(*shelf.model,false)){
                model_result(false);shelf.group.clear();shelf.selected.clear();
                rebuild_loose();schedule_collect();reflow();
                // Avoid an immediate scan / auto-collect / failed save loop on
                // a read-only or full volume. Real directory changes still wake us.
                auto delay=2000u<<shelf_writer.failures;
                SetTimer(window,2,delay,nullptr);
                if(g_app.settings.organizer_auto_collect)SetTimer(window,3,delay,nullptr);
            }
            if(!shelf_writer.dirty&&!shelf_writer.result.valid())KillTimer(window,15);
            return 0;
        }
        if(wp==14){
            KillTimer(window,14);
            if(shelf.scroll_hint_until){
                if(FrameClock::now()<shelf.scroll_hint_until-.20)SetTimer(window,14,20,nullptr);
                else shelf.clock.request(window);
            }
            return 0;
        }
        if(wp==13){
            if(!search_active()||GetFocus()!=shelf.search)KillTimer(window,13);
            else {shelf.caret_on=!shelf.caret_on;invalidate_search();}
            return 0;
        }
        if(wp==11){KillTimer(window,11);lb::screens::cached()={};shelf.clock.refresh(window);if(shelf.model&&!interaction_busy()){reflow();rebuild_loose();}return 0;}
        if(wp==12){
            KillTimer(window,12);
            if(!shelf.expanded&&!shelf.resizing){
                RECT r{};GetClientRect(window,&r);
                shelf.cache.trim(2*1024*1024);
                // DWM keeps the last image. Rebuild on the next paint since
                // trimming may replace the surface with an empty bitmap.
                shelf.painted={};
                shelf.surface.trim(r.right,r.bottom);
            }
            return 0;
        }
        if(wp==1){KillTimer(window,1);advance_frame(window);}
        else if(wp==2) { KillTimer(window,2);shelf.change_started=0;synchronize(); }
        else if(wp==3) { KillTimer(window,3);if(interaction_busy()||native_dialog_open()){SetTimer(window,3,500,nullptr);return 0;}if(g_app.settings.organizer_auto_collect){auto now=std::chrono::steady_clock::now();bool due=std::any_of(shelf.model->entries.begin(),shelf.model->entries.end(),[&](auto const& entry){return entry.loose&&!entry.manual_loose&&entry.due<=now&&!lb::prefs::excluded(entry.path);});if(shelf.model->collect_due(now)){rebuild_loose();reflow();}else if(due){SetTimer(window,3,2000,nullptr);return 0;}}schedule_collect(); }
        else if(wp==9)finish_scan();
        else if(wp==8){
            if(finish_file_rename()&&shelf.stopping&&shutdown()&&g_app.settings.organizer_enabled) configure();
        }
        else if(wp==5){KillTimer(window,5);if(interaction_busy())SetTimer(window,5,200,nullptr);else {rebuild_loose();schedule_collect();reflow();}}
        else if(wp==6&&!interaction_busy()){auto work=monitor_work();if(!IsRectEmpty(&work)&&!EqualRect(&work,&shelf.layout_work))reflow();if(!shelf.fixture&&!floating_preview()){auto host=lb::desktop_layer::host();lb::desktop_layer::maintain(window,host);for(auto const& item:shelf.loose)lb::desktop_layer::maintain(item->window,host);}}return 0;
    case changed_message:if(wp==shelf.token)desktop_changed();return 0;
    case WM_APP+93:
        if(!shelf.fixture||shelf.probe){shelf.icons_due=true;shelf.clock.request(window);return 0;}
        [[fallthrough]];
    case WM_APP+96:{
        std::set<std::wstring> ready;
        bool retry=shelf.icons.receive(nullptr,&ready);
        if(ready.empty())return 0;
        shelf.cache.received(ready,retry);
        if(retry||shelf.views.revision!=shelf.model->revision)InvalidateRect(window,nullptr,FALSE);
        else for(auto const& tile:shelf.tiles){
            bool redraw=!tile.group&&tile.index<shelf.model->entries.size()&&ready.contains(icon_key(shelf.model->entries[tile.index]));
            if(tile.group){
                auto const& covers=shelf.views.group_covers(*shelf.model);
                auto cover=covers.find(tile.identity);
                redraw=cover!=covers.end()&&std::any_of(cover->second.begin(),cover->second.end(),
                    [&](size_t index){return ready.contains(icon_key(shelf.model->entries[index]));});
            }
            if(redraw)InvalidateRect(window,&tile.bounds,FALSE);
        }
        for(auto const& item:shelf.loose)if(retry||ready.contains(item->icon_key))InvalidateRect(item->window,nullptr,FALSE);
        return 0;
    }
    case WM_APP+94:if(shelf.expanded&&!interaction_busy()) { commit_title();animate(false); }return 0;
    case WM_APP+95:
        rebuild_loose();schedule_collect();
        if(wp&&shelf.expanded)animate(false);else reflow();
        return 0;
    case WM_DPICHANGED:shelf.clock.refresh(window);shelf.dpi=HIWORD(wp);shelf_fonts();reflow();
        if(shelf.model)PostMessageW(window,WM_APP+97,0,0);return 0;
    case WM_APP+97:if(shelf.model&&!shelf.stopping)rebuild_loose();return 0;
    case WM_POWERBROADCAST:
        if(wp!=PBT_APMRESUMEAUTOMATIC&&wp!=PBT_APMRESUMESUSPEND)break;
        [[fallthrough]];
    case WM_DISPLAYCHANGE:
        if(shelf.moving)finish_move(false);
        shelf.clock.refresh(window);lb::screens::cached()={};
        if(shelf.model){reflow();rebuild_loose();SetTimer(window,11,850,nullptr);}
        return 0;
    case WM_SETTINGCHANGE:if(wp==SPI_SETWORKAREA)reflow();else{appearance(window,scaled(36));if(shelf.reduced_motion){reflow();}}return 0;
    case WM_CLOSE:if(shelf.preview) shutdown();return 0;
    case WM_DESTROY:shelf.moving=shelf.dragging=false;move_editor={};KillTimer(window,14);KillTimer(window,15);shelf.hovered=shelf.pressed_tile=-1;shelf.clock.stop();shelf.cache.clear();KillTimer(window,12);lb::desktop_layer::set_shelf(window,nullptr,true);RemovePropW(window,lb::desktop_layer::surface_property);if(shelf.scan){shelf.scan->cancelled=true;shelf.scan.reset();}KillTimer(window,9);shelf.views={};shelf.painted={};for(auto timer:{1,2,3,4,5,6,7,8})KillTimer(window,timer);if(shelf.search)DestroyWindow(std::exchange(shelf.search,nullptr));if(shelf.editor)DestroyWindow(std::exchange(shelf.editor,nullptr));shelf.surface.clear();shelf.content_black.clear();shelf.content_white.clear();shelf.plates.clear();KillTimer(window,13);if(shelf.field_brush)DeleteObject(std::exchange(shelf.field_brush,nullptr));if(shelf.edit_brush)DeleteObject(std::exchange(shelf.edit_brush,nullptr));shelf.icons.stop();if(shelf.outside) UnhookWindowsHookEx(std::exchange(shelf.outside,nullptr));shelf.window=nullptr;shelf.search=nullptr;shelf.editor=nullptr;shelf.editor_anchor=nullptr;shelf.editing_file=false;shelf.editing_entry.clear();shelf.drag_entry.clear();shelf.drag_group.clear();shelf.drag_groups=shelf.drag_started=shelf.dragging=shelf.menu=false;for(auto font:{shelf.font,shelf.small,shelf.heading,shelf.caption,shelf.compact})if(font)DeleteObject(font);shelf.font=shelf.small=shelf.heading=shelf.caption=shelf.compact=nullptr;shelf.hovers.clear();return 0;
    }return DefWindowProcW(window,message,wp,lp);
}
bool show_shelf(RECT work,std::vector<RootListing> const* initial=nullptr) {
    if(IsRectEmpty(&work))return false;
    wchar_t layer_fixture[2]{};shelf.layer_preview=shelf.preview&&GetEnvironmentVariableW(L"LIGHTBLOCK_ORGANIZER_LAYER_FIXTURE",layer_fixture,2)&&layer_fixture[0]==L'1';
    ++shelf.generation;
    shelf.model=std::make_unique<Model>(g_app.data);
    if(!shelf.model->load()) {
        log_line(L"Organizer startup failed at profile read");
        set_status(L"无法读取收纳配置，已保留原桌面与配置文件。",L"Could not read the organizer settings. Your desktop and settings are preserved.");
        return false;
    }
    if(shelf.preview){auto root=std::filesystem::path(g_app.data)/L"sample-desktop";std::error_code error;for(auto name:{L"Documents",L"Pictures",L"Projects",L"Music",L"Videos",L"Notes",L"Archive"}){std::filesystem::create_directories(root/name,error);if(error)return false;}shelf.roots={root.wstring()};}
    bool protect=GetTickCount64()<shelf.protect_empty_until;
    bool loaded=initial?shelf.model->apply_scan(*initial,false,protect):shelf.model->synchronize(shelf.roots,false,protect);
    if(!loaded){
        DWORD code=0;
        if(initial)for(auto const& root:*initial)if(root.error){code=root.error;break;}
        log_line(L"Organizer startup failed at listing roots=%zu error=%lu capacity=%d",shelf.roots.size(),code,shelf.model->over_capacity);
        if(shelf.model->over_capacity)set_status(L"收纳超过 16384 项，已保留原桌面。",L"Over 16384 entries. Kept original desktop.");
        return false;
    }
    shelf.dpi=GetDpiForSystem();shelf_fonts();
    WNDCLASSW cls{};cls.hInstance=g_app.instance;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.lpfnWndProc=shelf_proc;cls.lpszClassName=L"LightBlockDesktopNative.Organizer";RegisterClassW(&cls);cls.style=CS_DBLCLKS;cls.lpfnWndProc=loose_proc;cls.lpszClassName=L"LightBlockDesktopNative.LooseIcon";RegisterClassW(&cls);
    RECT bounds=layout_bounds(work,base_height());
    HWND window=CreateWindowExW((floating_preview()?WS_EX_APPWINDOW:WS_EX_TOOLWINDOW)|WS_EX_LAYERED,L"LightBlockDesktopNative.Organizer",tr(L"轻块桌面 · 收纳",L"Light Block Desktop · Organizer"),WS_POPUP,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,floating_preview()?nullptr:GetShellWindow(),nullptr,g_app.instance,nullptr);
    if(!window){log_line(L"Organizer startup failed at window creation error=%lu",GetLastError());return false;}
    if(UINT dpi=GetDpiForWindow(window);dpi&&dpi!=shelf.dpi){shelf.dpi=dpi;shelf_fonts();}
    shelf.expanded=false;shelf.mouse_inside=false;shelf.header_motion.reset(0);shelf.target=base_height();shelf.height_motion.reset(shelf.target);shelf.group.clear();
    appearance(window,scaled(36));
    bounds=layout_bounds(work,shelf.target);
    RECT client{0,0,bounds.right-bounds.left,bounds.bottom-bounds.top};
    POINT origin{bounds.left,bounds.top};
    // Prepare the actual pixels and their screen destination while still hidden.
    // A layout or DPI message alone must never reveal a partially initialized shelf.
    if(!render_frame(window,client,client,false,&origin)){
        log_line(L"Organizer startup failed at first frame error=%lu size=%ldx%ld dpi=%u",GetLastError(),client.right,client.bottom,shelf.dpi);
        DestroyWindow(window);return false;
    }
    RECT current_work=monitor_work(startup_monitor());
    if(!EqualRect(&work,&current_work)){
        log_line(L"Organizer work area changed while preparing first frame");
        DestroyWindow(window);return false;
    }
    shelf.height=client.bottom;shelf.layout_work=work;position_edits();
    HWND after=floating_preview()||shelf.fixture?HWND_TOP:lb::desktop_layer::anchor(window,lb::desktop_layer::host());
    UINT flags=SWP_NOACTIVATE|SWP_NOOWNERZORDER|(shelf.fixture?0:SWP_SHOWWINDOW);
    if(!SetWindowPos(window,after,bounds.left,bounds.top,client.right,client.bottom,flags)){
        log_line(L"Organizer startup failed at placement error=%lu",GetLastError());
        DestroyWindow(window);return false;
    }
    if(!shelf.fixture){
        shelf_writer.begin(*shelf.model);
        shelf.model->defer=[](Model& m){
            if(&m!=shelf.model.get())return m.write_snapshot();
            if(!shelf_writer.dirty&&!SetTimer(shelf.window,15,90,nullptr)){
                if(!shelf_writer.pump(m,true))return false;
                if(!m.write_snapshot())return false;
                shelf_writer.begin(m);return true;
            }
            shelf_writer.dirty=true;return true;
        };
    }
    shelf.enabled=true;SetTimer(window,6,750,nullptr);rebuild_loose();schedule_collect();arrival_anchor.valid=false;if(!shelf.fixture&&!shelf.outside)shelf.outside=SetWindowsHookExW(WH_MOUSE_LL,outside_click,g_app.instance,0);shelf.watcher.start(shelf.roots,window,changed_message,shelf.token);desktop_changed();return true;
}
bool can_show_shelf(){
    return g_app.settings.organizer_enabled&&!g_app.close_requested&&!shelf.stopping&&!shelf.session_suspended&&
        !shelf.recovering&&shelf.ready&&shelf.stop&&WaitForSingleObject(shelf.stop.get(),0)==WAIT_TIMEOUT;
}
void acknowledge_shelf(){
    if(!shelf.fixture)UpdateWindow(shelf.window);
    SetEvent(shelf.ready.get());shelf.retry_ms=0;
    if(shelf.startup_since){
        log_line(L"Organizer ready token=%lu elapsed=%llu ms",shelf.token,GetTickCount64()-shelf.startup_since);
        shelf.startup_since=0;
    }
    SetTimer(g_app.window,17,1500,nullptr);
}
void finish_startup_scan(RECT work) {
    // The icon lease's existing timer samples the shell without blocking logon.
    // Keep Explorer's icons available across missing or changing work areas.
    if(can_show_shelf()&&(IsRectEmpty(&work)||!EqualRect(&work,&shelf.startup_work))){
        shelf.startup_work=work;return;
    }
    auto scan=std::move(shelf.startup_scan);
    if(!scan)return;
    const auto token=shelf.token;
    if(can_show_shelf()&&show_shelf(work,&scan->listing)){
        if(token==shelf.token&&can_show_shelf())acknowledge_shelf();
        return;
    }
    if(token!=shelf.token)return;
    // Windows may have resized its work area during the first frame. Reuse the
    // completed scan and wait for a stable pair instead of retiring the helper.
    auto current=monitor_work(startup_monitor());
    if(can_show_shelf()&&!EqualRect(&work,&current)){
        shelf.startup_work=current;shelf.startup_scan=std::move(scan);return;
    }
    if(shelf.stop)SetEvent(shelf.stop.get());
}
bool start_lease(bool restore_only) {
    // Neither an earlier scan nor a cached HMONITOR is valid across leases.
    if(shelf.startup_scan){shelf.startup_scan->cancelled=true;shelf.startup_scan.reset();}
    lb::screens::cached()={};shelf.startup_work={};shelf.startup_since=GetTickCount64();
    if(shelf.fixture){
        // The transition fixture controls helper completion with private events.
        // Never acquire the Explorer lease or use the user's Desktop here.
        ++shelf.token;shelf.recovering=restore_only;
        shelf.lease.reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));
        shelf.ready.reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));
        shelf.stop.reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));
        return shelf.lease&&shelf.ready&&shelf.stop;
    }
    auto ready_name=L"Local\\LightBlockNative.ShelfReady."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(shelf.token+1);
    shelf.ready.reset(CreateEventW(nullptr,TRUE,FALSE,ready_name.c_str()));
    if(!shelf.ready) return false;
    shelf.recovering=restore_only;
    auto stop_name=L"Local\\LightBlockNative.IconStop."+std::to_wstring(GetCurrentProcessId());shelf.stop.reset(CreateEventW(nullptr,TRUE,FALSE,stop_name.c_str()));if(!shelf.stop) return false;ResetEvent(shelf.stop.get());
    FILETIME created{},exited{},kernel{},user{};if(!GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user)) return false;ULONGLONG timestamp=(ULONGLONG(created.dwHighDateTime)<<32)|created.dwLowDateTime;
    wchar_t exe[LB_PATH*2],data[LB_PATH*2];if(!quote_arg(exe,ARRAYSIZE(exe),g_app.exe)||!quote_arg(data,ARRAYSIZE(data),g_app.data)) return false;
    auto command=std::wstring(exe)+L" --icon-lease --owner "+std::to_wstring(uintptr_t(g_app.window))+L" --token "+std::to_wstring(++shelf.token)+L" --parent-pid "+std::to_wstring(GetCurrentProcessId())+L" --parent-created "+std::to_wstring(timestamp)+L" --data-dir "+data+(restore_only?L" --restore-only":L"");
    STARTUPINFOW startup{sizeof startup};PROCESS_INFORMATION process{};if(!CreateProcessW(g_app.exe,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,g_app.directory,&startup,&process)) return false;CloseHandle(process.hThread);shelf.lease.reset(process.hProcess);SetTimer(g_app.window,17,100,nullptr);return true;
}
void retry_after_shell_settles() {
    if(shelf.session_suspended||g_app.close_requested||(!g_app.settings.organizer_enabled&&!shelf.recovering)) return;
    // A brief Explorer/monitor transition should not cost seconds. Still back
    // off for persistent failures, and never restart after the user opted out.
    shelf.retry_ms=std::min(8000u,std::max(200u,shelf.retry_ms*2));
    shelf.retry_pending=SetTimer(g_app.window,17,shelf.retry_ms,nullptr)!=0;
    log_line(L"Organizer waiting for desktop token=%lu retry=%u ms",shelf.token,shelf.retry_ms);
}
}
bool configure(bool preview) {
    if(shelf.session_suspended||g_app.close_requested) return true;
    if(std::exchange(shelf.retry_pending,false)&&g_app.window)KillTimer(g_app.window,17);
    if(!g_app.settings.organizer_enabled)shelf.retry_ms=0;
    if(!shelf.protect_empty_until)shelf.protect_empty_until=GetTickCount64()+90000;
    preview=preview||shelf.preview;
    if(preview&&!g_app.settings.organizer_enabled){shelf.preview=true;return shutdown();}
    if(shelf.lease){
        if(WaitForSingleObject(shelf.lease.get(),0)==WAIT_OBJECT_0){
            // The helper can exit between a click and the next WM_TIMER. An
            // orphaned HWND is not proof of a live Explorer visibility lease.
            if(!shutdown())return true;
        }else{
            if(!g_app.settings.organizer_enabled){shutdown();return true;}
            if(shelf.stopping||shelf.recovering||!shelf.window){
                if(shelf.stopping||shelf.recovering)SetTimer(g_app.window,17,40,nullptr);
                return true;
            }
        }
    }
    shelf.stopping=false;
    if(shelf.window){
        if(!g_app.settings.organizer_enabled&&!preview)return shutdown();
        reflow();rebuild_loose();appearance(shelf.window,scaled(26));schedule_collect();
        InvalidateRect(shelf.window,nullptr,FALSE);return true;
    }
    shelf.preview=preview;if(preview) return show_shelf(monitor_work(startup_monitor()));
    std::error_code error;
    bool restore=std::filesystem::exists(std::filesystem::path(g_app.data)/L"native-desktop-icons.json",error);
    if(!g_app.settings.organizer_enabled&&!restore) return true;
    if(start_lease(!g_app.settings.organizer_enabled)) return true;
    log_line(L"Organizer helper launch failed error=%lu",GetLastError());
    retry_after_shell_settles();return shelf.retry_pending;
}
bool has_session() { return bool(shelf.lease); }
void suspend_for_session_end() {
    if(shelf.session_suspended) return;
    shelf.session_suspended=true;
    // Let Explorer restore its own flag even if a shell rename is still busy.
    if(shelf.stop) SetEvent(shelf.stop.get());
    shutdown();
    if(shelf.lease && WaitForSingleObject(shelf.lease.get(),900)==WAIT_TIMEOUT)
        log_line(L"Session query: desktop restoration still pending");
}
void resume_after_cancelled_session() {
    if(!std::exchange(shelf.session_suspended,false)||g_app.close_requested) return;
    if(shelf.lease) tick(17);
    else if(!shelf.rename) configure();
}
bool flush_changes(){
    if(!shelf.model||!shelf.model->defer)return true;
    if(shelf.window)KillTimer(shelf.window,15);
    if(shelf_writer.pump(*shelf.model,true))return true;
    model_result(false);shelf.group.clear();shelf.selected.clear();
    if(shelf.window&&!shelf.stopping)PostMessageW(shelf.window,WM_APP+95,0,0);
    return false;
}
bool shutdown() {
    if(shelf.batch){shelf.batch->cancel=true;shelf.batch.reset();}
    if(shelf.startup_scan){shelf.startup_scan->cancelled=true;shelf.startup_scan.reset();}
    if(std::exchange(shelf.retry_pending,false)&&g_app.window)KillTimer(g_app.window,17);
    if(!g_app.settings.organizer_enabled&&!shelf.recovering)shelf.retry_ms=0;
    commit_title();if(!finish_file_rename()){shelf.stopping=true;return false;}
    flush_changes();shelf_writer.committed.reset();
    if(shelf.model)shelf.model->defer=nullptr;
    ++shelf.generation;
    shelf.stopping=true;shelf.enabled=false;commit_title();shelf.watcher.stop();for(auto &item:shelf.loose) if(item->window) DestroyWindow(item->window);shelf.loose.clear();if(shelf.window) DestroyWindow(shelf.window);shelf.window=nullptr;shelf.search=nullptr;shelf.editor=nullptr;if(shelf.stop) SetEvent(shelf.stop.get());
    shelf.model.reset();shelf.selected.clear();shelf.tiles.clear();shelf.roots.clear();shelf.change_started=0;
    if(shelf.lease&&WaitForSingleObject(shelf.lease.get(),0)!=WAIT_OBJECT_0) { if(g_app.window) SetTimer(g_app.window,17,100,nullptr);return false; }
    shelf.lease.reset();shelf.stop.reset();shelf.ready.reset();
    if(g_app.window)KillTimer(g_app.window,17);
    return true;
}
void timing_changed(){
    if(!shelf.window||!shelf.model)return;
    auto due=std::chrono::steady_clock::now()+std::chrono::seconds(lb::prefs::seconds());
    bool changed=false;
    for(auto& entry:shelf.model->entries)if(entry.loose&&!entry.manual_loose){entry.due=due;changed=true;}
    if(changed)model_result(shelf.model->save());
    if(shelf.window&&!shelf.loose.empty())SetTimer(shelf.window,17,1000,nullptr);
    for(auto& item:shelf.loose)if(item->window)InvalidateRect(item->window,nullptr,FALSE);
    schedule_collect();
}
void tick(UINT timer) {
    if(timer!=17) return;if(!shelf.lease) {
        KillTimer(g_app.window,17);
        if(std::exchange(shelf.retry_pending,false)) configure();
        return;
    }
    if(WaitForSingleObject(shelf.lease.get(),0)==WAIT_OBJECT_0) {
        if(shelf.rename&&!finish_file_rename()) return;
        DWORD code=0;if(!shelf.fixture)GetExitCodeProcess(shelf.lease.get(),&code);shelf.lease.reset();shelf.stop.reset();KillTimer(g_app.window,17);
        shelf.ready.reset();
        bool restart=shelf.stopping, recover=shelf.recovering;
        if(!restart&&!recover)log_line(L"Organizer helper exited token=%lu code=%lu shown=%d scanning=%d",
            shelf.token,code,shelf.enabled,bool(shelf.startup_scan));
        shutdown();
        shelf.stopping=false;
        if(shelf.session_suspended||g_app.close_requested) return;
        if((restart||recover)&&g_app.settings.organizer_enabled) configure();
        else if(g_app.settings.organizer_enabled||(recover&&code)) retry_after_shell_settles();
    }else if(shelf.startup_scan&&shelf.startup_scan->done){
        finish_startup_scan(monitor_work(startup_monitor()));
    }
}
void desktop_changed() { if(shelf.window){++shelf.change_serial;auto now=GetTickCount64();if(!shelf.change_started)shelf.change_started=now;SetTimer(shelf.window,2,now-shelf.change_started>=1000?1:250,nullptr);} }
void shell_restarted() {
    if(shelf.preview||!g_app.settings.organizer_enabled||g_app.close_requested||shelf.session_suspended) return;
    shelf.protect_empty_until=GetTickCount64()+90000;
    // Retire the old IFolderView lease before claiming the replacement Explorer
    // desktop. Its durable receipt keeps the user's original icon visibility.
    // tick() restarts after the old helper has acknowledged restoration.
    if(shutdown()) {shelf.stopping=false;configure();}
}
namespace {
std::unique_ptr<Model> settings_model;
Model* editable_model(bool reload) {
    if(shelf.window&&shelf.model)return shelf.model.get();
    if(reload||!settings_model){auto next=std::make_unique<Model>(g_app.data);if(!next->load())return nullptr;settings_model=std::move(next);}return settings_model.get();
}
}
// One owner for the shelf and its persisted order, even during deferred saves.
bool workspace_order(std::wstring& prior,std::wstring const* desired) try{
    if(!flush_changes())return false;
    auto m=editable_model(true);if(!m)return false;
    prior.clear();
    for(auto const& group:m->groups){if(!prior.empty())prior+=L'\n';prior+=group.id;}
    if(!desired||prior==*desired)return true;
    if(m==shelf.model.get()&&(shelf.batch||shelf.rename||interaction_busy()))return false;
    auto next=m->snapshot();auto list=L"\n"+*desired+L"\n";
    auto key=[&](Group const& g){return list.find(L"\n"+g.id+L"\n");};
    std::stable_sort(next.groups.begin(),next.groups.end(),[&](auto const& a,auto const& b){return key(a)<key(b);});
    ++next.revision;
    auto groups=next.groups;
    if(!next.write_snapshot())return false;
    m->groups.swap(groups);m->revision=next.revision;
    if(m==shelf.model.get()&&m->defer){
        // Keep the committed rollback snapshot in sync without a second disk write.
        shelf_writer.committed=std::move(next);shelf_writer.failures=0;
    }
    return true;
}catch(...){return false;}
int rule_operation(int mode,wchar_t* out,unsigned capacity)try{
    static Model::Plan preview;static uint64_t last{};static Model* owner{};
    if(!shelf.model||!shelf.window)return -1;
    auto& model=*shelf.model;
    if(mode==0&&out&&capacity){
        preview=model.plan_rules();std::wstring desc;
        auto group=[&](auto const& id){for(auto const& g:model.groups)if(g.id==id)return g.name;return id;};
        for(auto const& [path,pair]:preview){
            auto line=std::filesystem::path(path).filename().wstring()+L"    "+group(pair.first)+L" → "+group(pair.second)+L"\n";
            if(desc.size()+line.size()+4>=capacity){desc+=L"…";break;}desc+=line;
        }
        StringCchCopyW(out,capacity,desc.c_str());return int(preview.size());
    }
    if(mode==1){if(!model.apply_rules(preview))return -2;owner=&model;last=model.revision;preview.clear();}
    else if(mode==2){if(owner!=&model||model.revision!=last||!model.undo())return -2;owner=nullptr;last=0;}
    else return -1;
    PostMessageW(shelf.window,WM_APP+95,0,0);return 1;
}catch(...){return -1;}
int settings_group(int index,UiGroup* out) {
    if(index<0||!out)return 0;auto model=editable_model(index==0);if(!model||size_t(index)>=model->groups.size())return 0;auto const& group=model->groups[size_t(index)];*out={};StringCchCopyW(out->id,104,group.id.c_str());StringCchCopyW(out->name,128,group.name.c_str());StringCchCopyW(out->patterns,241,group.patterns.c_str());out->color=int(group.color);out->count=int(std::count_if(model->entries.begin(),model->entries.end(),[&](auto const& e){return e.group==group.id;}));return 1;
}
int settings_group_action(int action,wchar_t const* identifier,wchar_t const* argument,int value) {
    auto model=editable_model(true);if(!model)return 0;std::wstring id=identifier?identifier:L"",arg=argument?argument:L"";if(id.size()>100||arg.size()>=LB_PATH)return 0;auto before=*model;bool ok=false;
    auto found=std::find_if(model->groups.begin(),model->groups.end(),[&](auto const& group){return group.id==id;});
    if(action==7)return model->set_patterns(id,arg)?1:0;
    if(action==0&&arg.size()<=120&&model->groups.size()<128){model->create_group(arg);ok=true;}
    else if(action==4){ok=model->synchronize(desktop_roots(),false);}
    else if(found!=model->groups.end()) {
        if(action==1&&arg.size()<=120){found->name=arg;found->automatic=false;ok=true;}
        else if(action==2&&value>=0&&value<=0xffffff){found->color=COLORREF(value);ok=true;}
        else if(action==3&&id!=L"other")ok=model->remove_group(id);
        else if(action==5||action==6){
            bool system=action==6;DWORD attributes=system?0:GetFileAttributesW(arg.c_str());if((system&&(arg==L"shell:MyComputerFolder"||arg==L"shell:RecycleBinFolder"||arg==L"ms-settings:"))||(!system&&attributes!=INVALID_FILE_ATTRIBUTES&&!PathIsRelativeW(arg.c_str()))) {
                auto entry=std::find_if(model->entries.begin(),model->entries.end(),[&](auto const& e){return !_wcsicmp(e.path.c_str(),arg.c_str());});
                if(entry!=model->entries.end()){ok=model->collect(entry->path,id);}else if(model->entries.size()<entry_limit){Entry item;item.path=arg;item.name=system?(arg==L"shell:MyComputerFolder"?tr(L"此电脑",L"This PC"):arg==L"shell:RecycleBinFolder"?tr(L"回收站",L"Recycle Bin"):tr(L"Windows 设置",L"Windows settings")):PathFindFileNameW(arg.c_str());item.group=id;item.system=system;item.external=true;item.directory=!system&&(attributes&FILE_ATTRIBUTE_DIRECTORY);model->entries.push_back(std::move(item));ok=true;}
            }
        }
    }
    if(ok&&action!=3&&action!=4)ok=model->save();if(!ok){*model=std::move(before);set_status(L"分组更改未保存，请重试；原文件保持不变。",L"Group change could not be saved. Files remain unchanged.");return 0;}
    if(shelf.window){if(!shelf.group.empty()&&!std::any_of(model->groups.begin(),model->groups.end(),[](auto const& g){return g.id==shelf.group;}))shelf.group.clear();rebuild_loose();schedule_collect();InvalidateRect(shelf.window,nullptr,FALSE);}return 1;
}
bool message(UINT msg,WPARAM wp,LPARAM lp) {
    if(msg!=WM_APP+90&&msg!=WM_APP+91) return false;if(wp!=shelf.token||!shelf.lease) return true;
    if(msg==WM_APP+90) {
        if(!can_show_shelf()){
            if(shelf.stop)SetEvent(shelf.stop.get());
        }else if(shelf.window){if(shelf.enabled)acknowledge_shelf();}
        else if(!shelf.startup_scan){
            // Sample before the background scan. A stable desktop needs just
            // one further sample, never a speculative frame at (0,0).
            shelf.startup_work=monitor_work(startup_monitor());
            if(!shelf.fixture)shelf.roots=desktop_roots();
            shelf.startup_scan=begin_scan(shelf.roots);
            if(!shelf.startup_scan){
                log_line(L"Organizer startup failed to schedule scan");
                if(shelf.stop)SetEvent(shelf.stop.get());
            }else SetTimer(g_app.window,17,50,nullptr);
        }
    }
    else {
        if(shelf.batch){shelf.batch->cancel=true;shelf.batch.reset();}
        if(shelf.startup_scan){shelf.startup_scan->cancelled=true;shelf.startup_scan.reset();}
        if(shelf.stop) SetEvent(shelf.stop.get());
        // This helper may belong to an earlier off -> on transition. Its result
        // must never replace the user's latest desired state.
        if(shelf.stopping||g_app.close_requested||shelf.session_suspended) return true;
        log_line(L"Organizer helper reported 0x%08lX",DWORD(lp));
        set_status(L"正在等待 Windows 桌面就绪，将自动重试。",L"Waiting for the Windows desktop. Will retry automatically.");
    }return true;
}
bool settings_group_tests(std::wstring const& directory) {
    if(shelf.window||shelf.lease)return false;
    auto previous=std::wstring(g_app.data);auto cached=std::move(settings_model);
    scope_exit restore([&]{StringCchCopyW(g_app.data,LB_PATH,previous.c_str());settings_model=std::move(cached);});
    std::error_code error;std::filesystem::create_directories(directory,error);if(error)return false;
    StringCchCopyW(g_app.data,LB_PATH,directory.c_str());
    {
        auto path=std::filesystem::path(directory)/L"coalesced";
        std::filesystem::create_directories(path,error);if(error)return false;
        Model m(path);m.initialize_groups();ShelfWriter q;q.begin(m);
        m.groups.front().name=L"first";q.dirty=true;if(!q.pump(m,false))return false;
        for(int i=0;i<100;i++){m.groups.front().name=std::to_wstring(i);q.dirty=true;}
        if(!q.pump(m,true)||q.dirty||q.result.valid())return false;
        Model reload(path);if(!reload.load()||reload.groups.front().name!=L"99")return false;
        Model fail(path/L"organizer.json"/L"invalid");fail.initialize_groups();q.begin(fail);
        auto prior=fail.groups.front().name;fail.groups.front().name=L"fail";q.dirty=true;
        if(q.pump(fail,true)||fail.groups.front().name!=prior)return false;
    }
    if(!settings_group_action(0,L"",L"预览分组",0))return false;
    UiGroup group{},created{};for(int n=0;settings_group(n,&group);++n)if(!wcscmp(group.name,L"预览分组"))created=group;
    if(!created.id[0]||!settings_group_action(1,created.id,L"",0)||!settings_group_action(2,created.id,L"",RGB(80,120,220)))return false;
    auto file=std::filesystem::path(directory)/L"保留原文件.txt";if(!write_utf8_atomic(file.c_str(),L"preserve original file"))return false;
    if(!settings_group_action(5,created.id,file.c_str(),0))return false;
    bool saved=false;for(int n=0;settings_group(n,&group);++n)if(!wcscmp(group.id,created.id))saved=!group.name[0]&&group.color==int(RGB(80,120,220))&&group.count==1;
    if(!saved||settings_group_action(5,created.id,L"relative.txt",0)||settings_group_action(2,created.id,L"",-1))return false;
    if(!settings_group_action(3,created.id,L"",0)||!std::filesystem::exists(file,error))return false;
    for(int n=0;settings_group(n,&group);++n)if(!wcscmp(group.id,created.id))return false;
    return !settings_group_action(3,L"other",L"",0);
}
// Compare localized animation frames with a full repaint of exactly the same
// state. This uses an offscreen layered HWND; no screen capture is involved.
static bool hover_render_tests(HWND window){
    shelf.dpi=144;shelf_fonts();g_app.settings.organizer_icon_size=1;
    g_app.settings.icon_opacity=35;g_app.settings.organizer_glass=1;
    shelf.opacity_motion.reset(175);shelf.expanded=true;
    scope_exit cleanup([&]{shelf.expanded=false;shelf.hovers.clear();});
    auto& model=*shelf.model;
    for(int i=0;i<600;++i){
        auto number=std::to_wstring(i);
        model.entries.push_back({L"fixture-"+number,L"Item "+number,model.groups[size_t(i)%model.groups.size()].id,0,true});
    }
    ++model.revision;
    for(int sort:{0,1,2})for(auto query:{L"ItEm 5",L"Item 52",L"item",L"missing",L""}){
        for(auto const& group:{std::wstring{},model.groups.front().id})
            if(shelf.views.list(model,sort,query,group)!=model.view(sort,query,group))return false;
    }
    shelf.header_motion.reset(scaled(48));
    RECT client{0,0,scaled(990),scaled(510)};
    SetWindowPos(window,nullptr,-32000,-32000,client.right,client.bottom,SWP_NOACTIVATE|SWP_NOZORDER);
    SetWindowTextW(shelf.search,L"");
    auto pixels=[&]{
        std::vector<uint32_t> result;
        for(int y=0;y<client.bottom;++y){
            auto row=shelf.surface.pixels()+size_t(y)*shelf.surface.stride();
            result.insert(result.end(),row,row+client.right);
        }
        return result;
    };
    for(int order:{0,2}){
        g_app.settings.organizer_view=order;
        render_frame(window,client,client);
        if(shelf.tiles.size()<4||shelf.painted.cx!=client.right)return false;
        // Freeze icon availability for both paths being compared.
        shelf.icons.receive();shelf.cache.clear();
        render_frame(window,client,client);
        shelf.opacity_motion.reset(190);
        render_frame(window,client,client,true);
        auto cached_opacity=pixels();
        render_frame(window,client,client);
        if(cached_opacity!=pixels())return false;
        if(!order){
            // The recycled viewport must equal a fresh render at the same animated
            // height, including alpha, rounded edges, text and clickable cell bounds.
            auto bounds=client;POINT offscreen{-32000,-32000};
            shelf.resizing=true;shelf.band={0,0,int(client.bottom),false};
            auto used=shelf.reused_pixels;
            for(auto frame:{std::pair{330,12},std::pair{432,29},std::pair{510,48},std::pair{380,25}}){
                client.bottom=scaled(frame.first);shelf.header_motion.reset(scaled(frame.second));
                if(!render_frame(window,client,client,false,&offscreen))return false;
                auto recycled=pixels();auto tiles=shelf.tiles;
                shelf.band.valid=false;
                if(!render_frame(window,client,client,false,&offscreen)||recycled!=pixels()||tiles.size()!=shelf.tiles.size()){
                    log_line(L"Organizer motion viewport mismatch height=%d",frame.first);return false;
                }
                for(size_t n=0;n<tiles.size();++n)if(!EqualRect(&tiles[n].bounds,&shelf.tiles[n].bounds)||tiles[n].identity!=shelf.tiles[n].identity)return false;
                if(frame.first==432){
                    // Simulate a late Shell icon in the second row. The invalidated
                    // cell must refresh even when part of the same DIB is reused.
                    auto tile=tiles.at(size_t(metrics().columns(client.right)));
                    auto it=shelf.cache.cells.find(raster_key(tile));if(it==shelf.cache.cells.end())return false;
                    shelf.cache.bytes-=it->second.bytes();shelf.cache.cells.erase(it);
                    shelf.surface.pixels()[size_t(tile.bounds.top+2)*shelf.surface.stride()+tile.bounds.left+2]=0;
                }
            }
            if(shelf.reused_pixels==used)return false;
            shelf.resizing=false;shelf.band={};client=bounds;shelf.header_motion.reset(scaled(48));
            if(!render_frame(window,client,client))return false;
            log_line(L"Organizer motion: pixel and hit bounds equality at four intermediate sizes passed");
            std::vector<double> scrolled;
            for(int i=0;i<40;++i){
                if(!i){
                    int tile=int(shelf.tiles.size())-1;
                    shelf.hovers[tile].value=1;render_frame(window,client,client);shelf.hovers.clear();

                }
                int delta=i%2?-1:1;shelf.scroll+=delta*row_size();
                auto before=std::chrono::steady_clock::now();render_frame(window,client,client);
                scrolled.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-before).count());
                if(i<2){
                    auto reuse=pixels();render_frame(window,client,client);
                    if(reuse!=pixels()){log_line(L"Organizer cached scroll pixel mismatch");return false;}
                }
            }
            std::sort(scrolled.begin(),scrolled.end());
            log_line(L"Organizer cached row scroll (600 entries, 144 DPI) p95_ms=%.2f",scrolled[37]);
        }
        auto unchanged=pixels();
        auto bounds=shelf.tiles[2].bounds;
        shelf.hovers[2].value=1;
        render_frame(window,client,bounds);
        auto localized=pixels();
        render_frame(window,client,client);
        if(localized!=pixels()||(!order&&localized==unchanged))return false;
        std::vector<double> full,local;
        for(int i=0;i<40;++i){
            auto time=[&](RECT area){
                auto before=std::chrono::steady_clock::now();render_frame(window,client,area);
                return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-before).count();
            };
            shelf.hovers[2].value=(i%10)/10.f;
            if(i%2){full.push_back(time(client));local.push_back(time(bounds));}
            else{local.push_back(time(bounds));full.push_back(time(client));}
        }
        std::sort(full.begin(),full.end());std::sort(local.begin(),local.end());
        log_line(L"Organizer offscreen hover (600 added entries, 144 DPI) view=%d full_p95_ms=%.2f tile_p95_ms=%.2f",order,full[37],local[37]);
        shelf.hovers.clear();
    }
    auto& views=shelf.views;
    auto const& before=views.group_covers(model);
    auto id=model.groups[1].id;
    auto previous=before.at(id).front();
    model.entries[previous].loose=true;++model.revision;
    auto const& after=views.group_covers(model).at(id);
    if(after.empty()||after.front()==previous)return false;
    auto path=model.entries[previous].name;
    auto const& search=views.list(model,0,path,id);
    if(std::find(search.begin(),search.end(),previous)!=search.end())return false;
    return true;
}
#include "organizer_benchmark.inc"

static bool search_tests(HWND window){
    // Exercise real input and the composited DIB without inspecting the desktop.
    auto& model=*shelf.model;
    auto old_model=model;auto settings=g_app.settings;auto english=g_app.english;
    auto reduced=shelf.reduced_motion,fixture=shelf.fixture;
    shelf.fixture=true;shelf.reduced_motion=true;
    scope_exit reset([&]{
        animate(false);shelf.fixture=fixture;shelf.reduced_motion=reduced;
        model=std::move(old_model);g_app.settings=settings;g_app.english=english;
        shelf.painted={};shelf.views={};shelf.cache.clear();shelf.tiles.clear();
    });
    if(!IsChild(window,shelf.search)||model.groups.size()<2){log_line(L"Search regression failed at %d",__LINE__);return false;}
    SetWindowTextW(shelf.search,L"");
    model.groups[0].name=L"办公文档";model.groups[1].name=L"图片";
    for(int i=0;i<24;++i)model.entries.push_back({L"entry"+std::to_wstring(i),L"Sample "+std::to_wstring(i),model.groups[i%2].id,0,true});
    model.entries.front().name=L"测试中文";
    ++model.revision;
    auto render=[&]{
        RECT client{};GetClientRect(window,&client);
        return render_frame(window,client,client);
    };
    auto ink=[](RECT r){
        int n=0;
        auto& frame=shelf.surface;
        for(int y=r.top;y<r.bottom;++y)for(int x=r.left;x<r.right;++x){
            auto pixel=frame.pixels()[size_t(y)*frame.stride()+x];
            if((pixel>>24)>220&&(pixel&255)>154)++n;
        }
        return n;
    };
    g_app.settings.organizer_color=RGB(29,40,53);g_app.settings.organizer_opacity=190;
    appearance(window,scaled(36));shelf.reduced_motion=true;
    for(int mode:{0,1,2})for(int anchor_mode:{0,1,2}){
        g_app.english=anchor_mode==1;
        g_app.settings.organizer_view=mode;g_app.settings.organizer_alignment=anchor_mode;
        g_app.settings.organizer_icon_size=mode;
        shelf.dpi=96+anchor_mode*48;shelf_fonts();shelf.group.clear();
        animate(true);
        if(!render()){log_line(L"Search regression failed at %d",__LINE__);return false;}
        auto layout=current_search();
        if(!IsRectEmpty(&layout.count)&&layout.edit.right>layout.count.left){log_line(L"Search regression failed at %d",__LINE__);return false;}
        RECT anchor{},bounds{};
        GetWindowRect(shelf.search,&anchor);
        auto stable=[&]{
            GetWindowRect(shelf.search,&bounds);
            return EqualRect(&bounds,&anchor)&&shelf.expanded&&
                (GetWindowLongPtrW(shelf.search,GWL_STYLE)&WS_VISIBLE);
        };
        bool grouped=mode==2;
        if(shelf.tiles.empty()||shelf.tiles.front().group!=grouped||!ink(layout.edit)){log_line(L"Search regression failed at %d",__LINE__);return false;}
        // WM_CHAR, paste-equivalent native selection replacement, Delete and Esc.
        SendMessageW(shelf.search,WM_CHAR,L'测',0);
        if(!render()||!stable()||shelf.tiles.size()!=1||shelf.tiles[0].index!=0||!ink(layout.edit)){log_line(L"Search regression failed at %d",__LINE__);return false;}
        SendMessageW(shelf.search,EM_REPLACESEL,TRUE,LPARAM(L"试中文"));
        if(shelf.query!=L"测试中文"||!render()||!stable()||shelf.tiles.size()!=1||!ink(layout.edit)){log_line(L"Search regression failed at %d",__LINE__);return false;}
        auto sample=shelf.tiles.front().bounds;
        if(hit({(sample.left+sample.right)/2,sample.top+2})!=0){log_line(L"Search regression failed at %d",__LINE__);return false;}
        model.entries.front().name=L"Renamed";++model.revision;
        if(!render()||!stable()||!shelf.tiles.empty()||!ink(shelf.viewport)){log_line(L"Search regression failed at %d",__LINE__);return false;}
        model.entries.front().name=L"测试中文";++model.revision;
        if(!render()||!stable()||shelf.tiles.size()!=1){log_line(L"Search regression failed at %d",__LINE__);return false;}
        SendMessageW(shelf.search,WM_CHAR,L'X',0);
        if(!render()||!stable()||!shelf.tiles.empty()||!ink(layout.edit)||!ink(shelf.viewport)||
           hit({sample.left+2,sample.top+2})!=-1){log_line(L"Search regression failed at %d",__LINE__);return false;}
        SendMessageW(shelf.search,EM_SETSEL,4,4);
        SendMessageW(shelf.search,WM_KEYDOWN,VK_DELETE,0);
        if(!render()||shelf.query!=L"测试中文"||shelf.tiles.size()!=1||!stable()){log_line(L"Search regression failed at %d",__LINE__);return false;}
        SendMessageW(shelf.search,WM_KEYDOWN,VK_ESCAPE,0);
        if(!render()||!stable()||!shelf.query.empty()||shelf.tiles.empty()||shelf.tiles.front().group!=grouped){log_line(L"Search regression failed at %d",__LINE__);return false;}
        // During composition the user may still be navigating candidates.
        // Do not filter until committed or treat Enter as a launch.
        shelf.composing=true;
        SendMessageW(shelf.search,EM_REPLACESEL,TRUE,LPARAM(L"  sAmPlE　"));
        if(!shelf.query.empty()||!stable()){log_line(L"Search regression failed at %d",__LINE__);return false;}
        SendMessageW(shelf.search,WM_IME_ENDCOMPOSITION,0,0);
        if(!render()||!stable()||shelf.query!=L"sAmPlE"||item_count(shelf.query.c_str())!=24){log_line(L"Search regression failed at %d",__LINE__);return false;}
        SendMessageW(shelf.search,WM_KEYDOWN,VK_UP,0);
        if(!render()||shelf.key_result.empty()||shelf.tiles.empty()||shelf.tiles.back().identity!=shelf.key_result){log_line(L"Search regression failed at %d",__LINE__);return false;}
        SendMessageW(shelf.search,WM_KEYDOWN,VK_UP,0);
        auto const& indices=shelf.views.list(model,g_app.settings.organizer_view,shelf.query,shelf.group);
        RECT extent{};GetClientRect(window,&extent);int columns=metrics().columns(extent.right);
        if(shelf.key_result!=model.entries[indices[23-columns]].path)return false;
        choose_result(VK_LEFT);if(shelf.key_result!=model.entries[indices[22-columns]].path)return false;
        choose_result(VK_RIGHT);choose_result(VK_DOWN);
        if(shelf.key_result!=model.entries[indices[23]].path)return false;
        SetWindowTextW(shelf.search,L"cszw");
        if(!render()||shelf.tiles.size()!=1||shelf.tiles[0].index!=0)return false;
        SetWindowTextW(shelf.search,L"bgwd");
        if(!render()||item_count(shelf.query.c_str())!=13)return false;
        SetWindowTextW(shelf.search,L"办公文档");
        if(!render()||!stable()||item_count(shelf.query.c_str())!=13||!shelf.key_result.empty()||shelf.scroll){log_line(L"Search regression failed at %d",__LINE__);return false;}
        auto clear=MAKELPARAM((layout.clear.left+layout.clear.right)/2,(layout.clear.top+layout.clear.bottom)/2);
        SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,clear);SendMessageW(window,WM_LBUTTONUP,0,clear);
        if(!render()||!stable()||!shelf.query.empty()||GetWindowTextLengthW(shelf.search)||shelf.tiles.empty()||shelf.tiles.front().group!=grouped){log_line(L"Search regression failed at %d",__LINE__);return false;}
        if(grouped){
            shelf.group=model.groups[1].id;animate(true);
            SetWindowTextW(shelf.search,L"测试中文");
            if(!render()||!shelf.tiles.empty()||!ink(shelf.viewport)){log_line(L"Search regression failed at %d",__LINE__);return false;}
            clear_search();if(!render()||shelf.group!=model.groups[1].id||item_count(L"")!=12||shelf.tiles.empty()){log_line(L"Search regression failed at %d",__LINE__);return false;}
        }
        SendMessageW(shelf.search,WM_KEYDOWN,VK_ESCAPE,0);
        if(shelf.expanded||GetWindowLongPtrW(shelf.search,GWL_STYLE)&WS_VISIBLE||!render()||shelf.tiles.empty()||shelf.tiles.back().index!=SIZE_MAX){log_line(L"Search regression failed at %d",__LINE__);return false;}
    }
    log_line(L"Organizer search: 9 alignment/view combinations, native text, empty state, Delete, IME guard, clear, filter refresh and collapse passed");
    return true;
}

static bool move_editor_tests(HWND window,std::wstring const& directory){
    std::error_code ec;std::filesystem::create_directories(directory,ec);if(ec)return false;
    auto prior=g_app.settings;std::wstring config=g_app.config;
    bool fixture=shelf.fixture,expanded=shelf.expanded;
    scope_exit restore([&]{
        if(shelf.moving)finish_move(false);
        StringCchCopyW(g_app.config,LB_PATH,config.c_str());g_app.settings=prior;
        shelf.fixture=fixture;shelf.expanded=expanded;reflow();
    });
    auto fail=[](int line){log_line(L"Move editor failed at %d moving=%d dirty=%d failed=%d screen=%d dpi=%u",line,shelf.moving,move_editor.dirty,move_editor.failed,g_app.settings.organizer_screen,shelf.dpi);return false;};
    shelf.fixture=true;shelf.expanded=false;
    g_app.settings.organizer_screen=g_app.settings.organizer_custom_position=0;
    g_app.settings.organizer_view=0;g_app.settings.organizer_alignment=1;
    auto path=directory+L"\\position-test.ini";
    StringCchCopyW(g_app.config,LB_PATH,path.c_str());
    for(int dpi:{96,108,120,144,168,192}){
        RECT client{0,0,MulDiv(312,dpi,96),MulDiv(108,dpi,96)};
        auto before=shelf.dpi;shelf.dpi=dpi;
        auto layout=move_layout(client);shelf.dpi=before;
        if(layout.label.bottom>layout.save.top||layout.reset.left<0||layout.reset.right>=layout.cancel.left||layout.save.right>client.right||
           layout.save.bottom>client.bottom||layout.cancel.right>=layout.save.left)return fail(__LINE__);
    }
    reflow();
    auto bounds=[&]{RECT r{};GetWindowRect(window,&r);return r;};
    auto click=[&](int which){
        RECT r{};GetClientRect(window,&r);
        auto layout=move_layout(r);auto b=which==1?layout.cancel:which==2?layout.save:layout.reset;
        auto point=MAKELPARAM((b.left+b.right)/2,(b.top+b.bottom)/2);
        SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,point);
        SendMessageW(window,WM_LBUTTONUP,0,point);
    };
    auto drag=[&]{
        SendMessageW(window,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(12,12));
        SendMessageW(window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(12,33));
        SendMessageW(window,WM_LBUTTONUP,0,MAKELPARAM(12,12));
    };
    auto original=bounds();
    for(int action:{0,1,2}){
        begin_move();
        RECT client{};GetClientRect(window,&client);
        if(!shelf.moving||!interaction_busy()||!render_frame(window,client,client)||!shelf.tiles.empty())return fail(__LINE__);
        if(!action){
            // Only export the isolated shelf buffer, never the real desktop.
            BITMAPINFO dib{};auto& h=dib.bmiHeader;h.biSize=sizeof h;h.biWidth=client.right;
            h.biHeight=-client.bottom;h.biPlanes=1;h.biBitCount=32;
            void* bits=nullptr;
            unique_gdi<HBITMAP> shot(CreateDIBSection(nullptr,&dib,DIB_RGB_COLORS,&bits,nullptr,0));
            if(!shot||!bits)return fail(__LINE__);
            for(int y=0;y<client.bottom;++y)
                memcpy(static_cast<UINT*>(bits)+y*client.right,shelf.surface.pixels()+y*shelf.surface.stride(),client.right*4);
            if(!save_png(shot.get(),(directory+L"\\move-editor.png").c_str(),true))return fail(__LINE__);
        }
        drag();drag();auto draft=bounds();
        if(!shelf.moving||shelf.dragging||g_app.settings.organizer_screen||draft.top==original.top)return fail(__LINE__);
        if(action==2){
            auto bad=directory+L"\\missing-dir\\position.ini";
            StringCchCopyW(g_app.config,LB_PATH,bad.c_str());click(2);
            if(!shelf.moving||!move_editor.failed||g_app.settings.organizer_screen)return fail(__LINE__);
            StringCchCopyW(g_app.config,LB_PATH,path.c_str());
        }
        if(action)click(action);else SendMessageW(window,WM_KEYDOWN,VK_ESCAPE,0);
        auto final_rect=bounds();
        if(shelf.moving||shelf.dragging)return fail(__LINE__);
        if(action==2){
            if(!g_app.settings.organizer_screen||!std::filesystem::exists(path)||!EqualRect(&draft,&final_rect))return fail(__LINE__);
            begin_move();drag();click(1);auto reverted=bounds();
            if(!EqualRect(&draft,&reverted))return fail(__LINE__);
            const int screen=g_app.settings.organizer_screen;
            int other=screen==11?12:11;g_app.settings.screen_positions[1]={other,1420,3370};
            begin_move();click(3);auto reset=bounds();
            if(!shelf.moving||!move_editor.reset||!EqualRect(&original,&reset)||
               g_app.settings.screen_positions[0].screen!=screen)return fail(__LINE__);
            click(1);auto undo_reset=bounds();
            if(!EqualRect(&draft,&undo_reset))return fail(__LINE__);
            begin_move();click(3);drag();
            if(move_editor.reset||!shelf.moving)return fail(__LINE__);
            click(3);click(2);auto saved_default=bounds();
            if(shelf.moving||!EqualRect(&original,&saved_default)||g_app.settings.organizer_screen!=screen||
               g_app.settings.screen_positions[0].screen!=other||g_app.settings.screen_positions[0].x!=1420||
               g_app.settings.organizer_custom_position||g_app.settings.screen_positions[1].screen)return fail(__LINE__);
            wchar_t pos[64]{};GetPrivateProfileStringW(L"organizer",L"screen_0",L"",pos,64,path.c_str());
            if(pos!=std::to_wstring(other)+L",1420,3370")return fail(__LINE__);
        }else if(!EqualRect(&original,&final_rect)||g_app.settings.organizer_screen)return fail(__LINE__);
    }
    return true;
}
static bool desktop_stack_tests(){
    using namespace lb::desktop_layer;
    auto create=[](){return CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"Static",L"",WS_POPUP,-32000,-32000,20,20,nullptr,nullptr,g_app.instance,nullptr);};
    auto base=create(),panel=create(),note=create(),other=create();
    scope_exit cleanup([=]{for(HWND h:{panel,note,other,base})if(h)DestroyWindow(h);});
    if(!base||!panel||!note||!other)return false;
    mark(panel);mark(note);
    SetWindowPos(base,HWND_BOTTOM,0,0,0,0,layerFlags);
    SetWindowPos(note,other,0,0,0,0,layerFlags);
    SetWindowPos(panel,note,0,0,0,0,layerFlags);
    SetWindowPos(base,panel,0,0,0,0,layerFlags);
    SetPropW(panel,raised_property,HANDLE(1));
    if(anchor(panel,base)!=other)return false;
    SetWindowPos(panel,anchor(panel,base),0,0,0,0,layerFlags);
    if(GetWindow(panel,GW_HWNDPREV)!=other||GetWindow(note,GW_HWNDPREV)!=panel)return false;
    SetPropW(note,pinned_property,HANDLE(1));
    SetWindowPos(note,HWND_TOPMOST,0,0,0,0,layerFlags);
    note_order(note,true);
    if(!GetPropW(note,yielding_property)||(GetWindowLongPtrW(note,GWL_EXSTYLE)&WS_EX_TOPMOST))return false;
    note_order(note,false);
    if(GetPropW(note,yielding_property)||!(GetWindowLongPtrW(note,GWL_EXSTYLE)&WS_EX_TOPMOST))return false;
    // Exercise the real boundary functions on off-screen, non-activating windows.
    ShowWindow(note,SW_SHOWNOACTIVATE);ShowWindow(panel,SW_SHOWNOACTIVATE);
    RECT box{};if(!GetWindowRect(panel,&box))return false;
    set_shelf(panel,&box);
    auto above=[](HWND a,HWND b){for(auto h=GetWindow(a,GW_HWNDNEXT);h;h=GetWindow(h,GW_HWNDNEXT))if(h==b)return true;return false;};
    if(!GetPropW(note,yielding_property)||!above(panel,note))return false;
    SetWindowPos(note,nullptr,box.right+1,box.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    sync_note(note);
    if(GetPropW(note,yielding_property)||!(GetWindowLongPtrW(note,GWL_EXSTYLE)&WS_EX_TOPMOST))return false;
    SetWindowPos(note,nullptr,box.left,box.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    sync_note(note);
    if(!GetPropW(note,yielding_property)||!above(panel,note))return false;
    set_shelf(panel,nullptr);
    if(GetPropW(note,yielding_property)||!(GetWindowLongPtrW(note,GWL_EXSTYLE)&WS_EX_TOPMOST))return false;
    return overlap({0,0,30,40},{20,20,60,60})&&!overlap({0,0,30,40},{30,0,40,60});
}
bool surface_tests(std::wstring const& directory){
    if(!desktop_stack_tests()){log_line(L"Desktop z-order test failed");return false;}
    if(shelf.window||shelf.lease||shelf.model)return false;
    auto previous=g_app.settings;auto dpi=shelf.dpi;
    scope_exit restore([&]{if(shelf.window)DestroyWindow(shelf.window);shelf.model.reset();shelf.tiles.clear();shelf.dpi=dpi;g_app.settings=previous;});
    shelf.model=std::make_unique<Model>(directory);shelf.model->initialize_groups();shelf.model->entries.push_back({L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}",L"Icon opacity fixture",shelf.model->groups.front().id,0,true});shelf.dpi=96;shelf_fonts();
    WNDCLASSW cls{};cls.hInstance=g_app.instance;cls.lpfnWndProc=shelf_proc;cls.lpszClassName=L"LightBlockDesktopNative.OrganizerSurfaceTest";RegisterClassW(&cls);
    HWND window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_LAYERED,cls.lpszClassName,L"Isolated alpha surface",WS_POPUP,-32000,-32000,500,140,nullptr,nullptr,g_app.instance,nullptr);if(!window)return false;
    g_app.settings.organizer_color=RGB(40,90,120);g_app.settings.organizer_opacity=210;appearance(window,36);
    for(int view:{0,2})for(int size:{0,1,2})for(int align:{0,1,2}){
        g_app.settings.organizer_view=view;
        g_app.settings.organizer_icon_size=size;g_app.settings.organizer_alignment=align;
        int height=base_height(),width=600;SetWindowPos(window,nullptr,-32000,-32000,width,height,SWP_NOACTIVATE|SWP_NOZORDER);SetWindowTextW(shelf.search,L"");
        for(int opacity:{40,160,255}){
        std::vector<std::pair<size_t,uint32_t>> opaque_foreground;
        for(int plate_opacity:{0,35,100}){
        g_app.settings.icon_opacity=plate_opacity;shelf.opacity_motion.reset(opacity);paint(window);
        if(IsWindowVisible(window)||IsWindowVisible(shelf.search)||!shelf.surface.pixels())return false;
        auto p=shelf.surface.pixels();int stride=shelf.surface.stride();if(p[0]||p[width-1]||p[size_t(height-1)*stride]||p[size_t(height-1)*stride+width-1])return false;
        if((p[size_t(height-3)*stride+width/2]>>24)!=unsigned(opacity))return false;
        auto m=metrics();int plate_x=scaled(12)+m.cell_width/2+m.tile/2-scaled(3),plate_y=scaled(15)+m.tile/2;
        unsigned actual=p[size_t(plate_y)*stride+plate_x]>>24,alpha=(plate_opacity*255+50)/100,expected=alpha+unsigned(opacity)*(255-alpha)/255;
        if(std::abs(int(actual)-int(expected))>2)return false;
        for(auto [index,color]:opaque_foreground)if(p[index]!=color)return false;
        int solid=0;for(int y=0;y<height;++y){for(int x=0;x<width;++x){auto pixel=p[size_t(y)*stride+x],a=pixel>>24;if((pixel&255)>a||((pixel>>8)&255)>a||((pixel>>16)&255)>a)return false;
            if(opacity<255&&lb::desktop_surface::coverage(x,y,width,height,float(scaled(18)))==255&&a==255){
                ++solid;
                if(!plate_opacity)opaque_foreground.push_back({size_t(y)*stride+x,pixel});
            }
        }}
        if(opacity<255&&solid<100)return false;
        // Only the caption band is monochrome. A coloured icon must stay intact.
        if(!plate_opacity&&opacity==40){
            if(shelf.tiles.empty())return false;
            auto cell=cell_image(shelf.tiles.front(),0,false);
            if(!cell)return false;
            int ink=0,stroke=0;
            for(int y=cell->h-m.label;y<cell->h;++y)for(int x=0;x<cell->w;++x){
                auto c=cell->rgba[size_t(y)*cell->w+x];
                unsigned r=(c>>16)&255,g=(c>>8)&255,b=c&255;
                if(std::max({r,g,b})-std::min({r,g,b})>13)return false;
                if((c>>24)>200&&r>160)++ink;
                if((c>>24)>60&&r<25)++stroke;
            }
            if(!ink||!stroke)return false;
        }
        }}
        RECT owner{},edit{};GetWindowRect(window,&owner);GetWindowRect(shelf.search,&edit);if(edit.left<owner.left||edit.right>owner.right||edit.top<owner.top||edit.bottom>owner.bottom)return false;
        SetWindowTextW(shelf.search,L"中文 search");wchar_t text[40]{};GetWindowTextW(shelf.search,text,40);if(wcscmp(text,L"中文 search"))return false;
    }
    if(!move_editor_tests(window,directory)){log_line(L"Organizer move editor failed");return false;}
    if(!search_tests(window)||!hover_render_tests(window)||!measure_motion(window))return false;
    // The large viewport probe intentionally exceeds the icon LRU. Start
    // pixel comparisons with the same resident HICON set on both paths.
    shelf.icons.receive();shelf.cache.clear();shelf.icons_due=false;
    if(!motion_tests(window)){log_line(L"Organizer motion test failed");return false;}
    HWND search=shelf.search;DestroyWindow(window);return !shelf.window&&!IsWindow(search)&&!shelf.surface.pixels();
}
bool arrival_tests(std::wstring const& directory){
    if(shelf.window||shelf.lease||shelf.model||!shelf.loose.empty())return false;
    auto settings=g_app.settings;auto dpi=shelf.dpi;bool fixture=shelf.fixture;shelf.fixture=true;
    scope_exit restore([&]{shelf.watcher.stop();for(auto& item:shelf.loose)if(item->window)DestroyWindow(item->window);shelf.loose.clear();if(shelf.window)DestroyWindow(shelf.window);shelf.model.reset();shelf.roots.clear();shelf.tiles.clear();shelf.fixture=fixture;shelf.change_started=0;shelf.dpi=dpi;g_app.settings=settings;});
    auto root=std::filesystem::path(directory),desktop=root/L"Desktop";std::error_code error;std::filesystem::create_directories(desktop,error);if(error)return false;
    shelf.roots={desktop.wstring()};shelf.model=std::make_unique<Model>(root);if(!shelf.model->synchronize(shelf.roots,false))return false;
    shelf.dpi=96;shelf_fonts();g_app.settings.organizer_view=0;g_app.settings.organizer_icon_size=1;g_app.settings.organizer_auto_collect=1;
    WNDCLASSW cls{};cls.hInstance=g_app.instance;cls.lpfnWndProc=shelf_proc;cls.lpszClassName=L"LightBlockDesktopNative.ArrivalTest";RegisterClassW(&cls);
    cls.lpfnWndProc=loose_proc;cls.lpszClassName=L"LightBlockDesktopNative.LooseIcon";RegisterClassW(&cls);
    HWND window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_LAYERED,L"LightBlockDesktopNative.ArrivalTest",L"Hidden arrival fixture",WS_POPUP,0,0,500,140,nullptr,nullptr,g_app.instance,nullptr);if(!window)return false;
    appearance(window,36);reflow();RECT before{};GetWindowRect(window,&before);
    if(!shelf.watcher.start(shelf.roots,window,changed_message,shelf.token))return false;
    ArrivalAnchor expired;expired.capture({-300,200},100);if(!expired.recent(30100)||expired.recent(30101)||expired.recent(99))return false;
    auto work=monitor_work();POINT anchor{work.left+(work.right-work.left)/2,work.top+100};arrival_anchor.capture(anchor,GetTickCount64());
    auto file=desktop/L"New document.txt";if(!write_utf8_atomic(file.c_str(),L"new desktop document"))return false;
    auto until=GetTickCount64()+4000;while(shelf.loose.empty()&&GetTickCount64()<until){MSG message;while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}MsgWaitForMultipleObjects(0,nullptr,FALSE,10,QS_ALLINPUT);}
    auto find=[&]()->Entry*{auto it=std::find_if(shelf.model->entries.begin(),shelf.model->entries.end(),[&](auto const& e){return e.path==file.wstring();});return it==shelf.model->entries.end()?nullptr:&*it;};
    if(shelf.loose.size()!=1||!find()||!find()->loose||!shelf.loose[0]->hint||IsWindowVisible(window)||IsWindowVisible(shelf.loose[0]->window))return false;
    if(!find()->positioned||find()->position.x!=anchor.x-std::max(scaled(184),cell_size())/2||find()->position.y!=anchor.y-scaled(5)||arrival_anchor.valid)return false;
    auto revision=shelf.model->revision;
    auto listing=scan_roots(shelf.roots);
    if(listing.empty())return false;
    std::reverse(listing.front().files.begin(),listing.front().files.end());
    apply_listing(listing);
    if(shelf.model->revision!=revision||!find())return false;
    auto due=find()->due;if(due<std::chrono::steady_clock::now()+std::chrono::seconds(50))return false;
    apply_listing(scan_roots(shelf.roots));if(!find()||find()->due!=due||!find()->loose)return false;
    shelf_proc(window,WM_TIMER,3,0);if(!find()->loose)return false;
    g_app.settings.organizer_auto_collect=0;find()->due=std::chrono::steady_clock::now()-std::chrono::seconds(1);
    shelf_proc(window,WM_TIMER,3,0);if(!find()->loose)return false;
    g_app.settings.organizer_auto_collect=1;schedule_collect();shelf_proc(window,WM_TIMER,3,0);
    RECT after{};GetWindowRect(window,&after);if(find()->loose||!shelf.loose.empty()||after.right-after.left<=before.right-before.left)return false;
    // Same hidden shelf and real layered child windows. A burst must stay bounded.
    for(int n:{1,50,500}){
        auto beforeCount=shelf.model->entries.size();
        DWORD handles=GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS);
        for(int i=0;i<n;++i){
            Entry e;e.group=L"other";e.name=L"demo"+std::to_wstring(i);e.path=L"C:\\fixtures\\"+e.name;
            e.loose=true;e.due=std::chrono::steady_clock::now()+std::chrono::seconds(10);shelf.model->entries.push_back(std::move(e));
        }
        ++shelf.model->revision;rebuild_loose();
        auto active=shelf.loose.size();
        auto count=shelf.model->view(0,L"").size();
        log_line(L"isolated arrival burst=%d windows=%llu user_delta=%lu gdi=%lu",n,uint64_t(active),GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS)-handles,GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS));
        if(!active||active>24||count+active!=shelf.model->entries.size()||shelf.loose.back()->extra!=n-active)return false;
        shelf_proc(window,WM_TIMER,17,0);
        shelf.model->entries.resize(beforeCount);++shelf.model->revision;rebuild_loose();
        if(!shelf.loose.empty())return false;
    }
    animate(true);SetWindowTextW(shelf.search,L"New document");reflow();paint(window);
    auto found_tile=std::find_if(shelf.tiles.begin(),shelf.tiles.end(),[&](auto const& t){return t.identity==file.wstring();});
    if(found_tile==shelf.tiles.end())return false;
    auto real_popup=popup_menu;
    popup_menu=+[](HMENU menu,UINT,int,int,int,HWND,RECT const*)->BOOL{
        return GetMenuState(menu,23,MF_BYCOMMAND)!=UINT(-1)?23:0;
    };
    context_menu({},int(found_tile-shelf.tiles.begin()));popup_menu=real_popup;
    MSG refresh{};
    if(!PeekMessageW(&refresh,window,WM_APP+95,WM_APP+95,PM_REMOVE)||refresh.wParam!=1)return false;
    DispatchMessageW(&refresh);
    shelf.clock.last=FrameClock::now()-.3;advance_frame(window);
    if(shelf.expanded||GetWindowTextLengthW(shelf.search)||IsWindowVisible(shelf.search)||shelf.height!=base_height())return false;
    shelf_proc(window,WM_TIMER,3,0);
    if(!find()->loose||!find()->manual_loose||shelf.loose.size()!=1||!std::filesystem::exists(file))return false;
    auto loose=shelf.loose[0]->window;auto bubble=hint_bounds(loose);auto click=MAKELPARAM((bubble.left+bubble.right)/2,(bubble.top+bubble.bottom)/2);
    loose_proc(loose,WM_MOUSEMOVE,0,click);if(!shelf.loose[0]->hint_hover)return false;
    loose_proc(loose,WM_LBUTTONDOWN,0,click);if(!interaction_busy())return false;
    loose_proc(loose,WM_MOUSELEAVE,0,0);loose_proc(loose,WM_LBUTTONUP,0,MAKELPARAM(1,1));if(!find()->loose)return false;
    loose_proc(loose,WM_MOUSEMOVE,0,click);loose_proc(loose,WM_LBUTTONDOWN,0,click);loose_proc(loose,WM_LBUTTONUP,0,click);
    if(find()->loose||!std::filesystem::exists(file))return false;rebuild_loose();
    if(!shelf.loose.empty()||!shelf.model->restore_entry(file.wstring()))return false;rebuild_loose();
    auto prior=*find();if(!start_file_rename(file.wstring(),L"Renamed document.txt"))return false;
    while(shelf.rename&&!shelf.rename->done)Sleep(5);if(!finish_file_rename())return false;file=desktop/L"Renamed document.txt";
    if(!find()||find()->group!=prior.group||!find()->manual_loose||!std::filesystem::exists(file)||std::filesystem::exists(desktop/L"New document.txt"))return false;
    auto collision=desktop/L"Existing.txt";if(!write_utf8_atomic(collision.c_str(),L"keep"))return false;if(!start_file_rename(file.wstring(),L"Existing.txt"))return false;
    while(shelf.rename&&!shelf.rename->done)Sleep(5);bool rejected=!shelf.rename->ok;finish_file_rename();
    if(!rejected||!std::filesystem::exists(file)||!std::filesystem::exists(collision)||start_file_rename(file.wstring(),L"../outside.txt"))return false;
    auto link=desktop/L"Demo.url", renamed=desktop/L"Approved.url";
    if(!write_utf8_atomic(link.c_str(),L"[InternetShortcut]\r\nURL=about:blank\r\n"))return false;
    apply_listing(scan_roots(shelf.roots));
    auto edit=[&](wchar_t const* text){
        shelf.editor=CreateWindowExW(0,L"EDIT",text,WS_CHILD,0,0,100,24,window,HMENU(2),g_app.instance,nullptr);
        if(!shelf.editor)return false;
        shelf.editing_entry=link.wstring();shelf.editing_file=true;
        return SetWindowSubclass(shelf.editor,edit_keys,1,0)!=FALSE;
    };
    if(!edit(L"Unconfirmed"))return false;
    SendMessageW(window,WM_COMMAND,MAKEWPARAM(2,EN_KILLFOCUS),LPARAM(shelf.editor));
    if(shelf.editor||shelf.rename||!std::filesystem::exists(link))return false;
    if(!edit(L"Cancelled"))return false;
    SendMessageW(shelf.editor,WM_KEYDOWN,VK_ESCAPE,0);
    if(shelf.editor||shelf.rename||!std::filesystem::exists(link))return false;
    if(!edit(L"Approved"))return false;
    SendMessageW(shelf.editor,WM_KEYDOWN,VK_RETURN,0);
    if(!shelf.rename)return false;
    while(!shelf.rename->done)Sleep(5);
    bool approved=shelf.rename->ok;finish_file_rename();
    return approved&&std::filesystem::exists(renamed)&&!std::filesystem::exists(link)&&
        !std::filesystem::exists(desktop/L"Approved")&&shortcut_extension(L"DEMO.LNK",false)==L".LNK"&&shortcut_extension(L"DEMO.LNK",true).empty();
}
static bool reopen_position_test(std::filesystem::path const& dir){
    if(!shelf.fixture||shelf.window||shelf.lease)return false;
    auto config=std::wstring(g_app.config);
    auto retry=shelf.retry_ms;auto recovery=shelf.recovering;auto guard=shelf.protect_empty_until;
    scope_exit restore([&]{
        shutdown();shelf.lease.reset();shelf.stop.reset();shelf.ready.reset();
        shelf.retry_ms=retry;shelf.startup_since=0;shelf.recovering=recovery;shelf.protect_empty_until=guard;
        StringCchCopyW(g_app.config,LB_PATH,config.c_str());
    });
    auto fail=[](int line){log_line(L"Organizer reopen fixture failed at %d",line);return false;};
    StringCchCopyW(g_app.config,LB_PATH,(dir/L"reopen.ini").c_str());
    auto primary=dir/L"Desktop",shared=dir/L"Public";
    std::error_code ec;std::filesystem::create_directories(shared,ec);if(ec)return fail(__LINE__);
    for(int i=1;i<46;++i){
        auto file=(i<14?primary:shared)/(std::to_wstring(i)+L".txt");
        if(!write_utf8_atomic(file.c_str(),L"sample"))return fail(__LINE__);
    }
    auto& cfg=g_app.settings;
    cfg.organizer_enabled=1;cfg.organizer_custom_position=cfg.organizer_screen=0;
    cfg.organizer_alignment=2;cfg.organizer_view=0;cfg.organizer_icon_size=1;
    auto start=[&]{
        if(!shelf.lease||!shelf.stop||!shelf.ready||shelf.window||shelf.startup_scan)return false;
        shelf.roots={primary.wstring(),shared.wstring()};
        message(WM_APP+90,shelf.token,0);
        if(!shelf.startup_scan)return false;
        auto until=GetTickCount64()+3000;
        while(!shelf.startup_scan->done&&GetTickCount64()<until)Sleep(2);
        tick(17);
        return shelf.window&&!IsWindowVisible(shelf.window)&&!shelf.moving&&!shelf.dragging&&
               shelf.model&&shelf.model->entries.size()==49&&shelf.enabled&&!shelf.stopping&&!shelf.retry_pending&&
               WaitForSingleObject(shelf.ready.get(),0)==WAIT_OBJECT_0;
    };
    auto bounds=[]{RECT r{};GetWindowRect(shelf.window,&r);return r;};
    auto drag=[]{
        SendMessageW(shelf.window,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(10,10));
        SendMessageW(shelf.window,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(69,108));
        SendMessageW(shelf.window,WM_LBUTTONUP,0,MAKELPARAM(10,10));
    };
    if(!configure()||!start())return fail(__LINE__);
    auto original=bounds();
    begin_move();drag();finish_move(true);auto saved=bounds();
    if(shelf.moving||!cfg.organizer_screen||EqualRect(&saved,&original)||cfg.screen_positions[0].y!=10000)return fail(__LINE__);
    for(int cycle=0;cycle<12;++cycle){
        if(cycle%3==2){begin_move();preview_default_position();}
        auto token=shelf.token;
        cfg.organizer_enabled=0;configure();
        if(shelf.window||shelf.moving||!shelf.stop||WaitForSingleObject(shelf.stop.get(),0)!=WAIT_OBJECT_0)return fail(__LINE__);
        if(cycle%2==0)SetEvent(shelf.lease.get());
        cfg.organizer_enabled=1;if(!configure())return fail(__LINE__);
        if(cycle%2){
            // Enable arrives while the old helper is still restoring Explorer.
            if(shelf.token!=token||shelf.window||!shelf.stopping)return fail(__LINE__);
            SetEvent(shelf.lease.get());tick(17);
        }
        message(WM_APP+91,token,E_FAIL);
        if(shelf.token==token||!start())return fail(__LINE__);
        auto actual=bounds();if(!EqualRect(&actual,&saved))return fail(__LINE__);
        if(cycle==7){
            begin_move();preview_default_position();finish_move(true);saved=bounds();
            if(!EqualRect(&saved,&original)||cfg.screen_positions[0].screen)return fail(__LINE__);
        }
    }
    // Re-enable before an old helper's exit notification is delivered.
    SetEvent(shelf.lease.get());auto token=shelf.token;
    if(!configure()||shelf.token==token||!start())return fail(__LINE__);
    // A failed attempt should not leave the next explicit enable in backoff.
    SetEvent(shelf.lease.get());tick(17);
    if(shelf.window||!shelf.retry_pending||shelf.retry_ms!=200)return fail(__LINE__);
    cfg.organizer_enabled=0;configure();
    if(shelf.retry_pending||shelf.retry_ms)return fail(__LINE__);
    cfg.organizer_enabled=1;if(!configure()||!start())return fail(__LINE__);
    auto actual=bounds();
    if(!EqualRect(&original,&actual))return fail(__LINE__);
    log_line(L"Organizer reopen: 12 quick toggles, stale exit, retry reset, custom and default positions passed");
    return true;
}
static bool startup_scan_test(){
    auto directory=std::filesystem::path(g_app.data)/L"startup-scan";
    auto desktop=directory/L"Desktop";
    std::error_code error;std::filesystem::create_directories(desktop,error);
    if(error||!write_utf8_atomic((desktop/L"Visible.txt").c_str(),L"fixture"))return false;
    auto data=std::wstring(g_app.data);auto previous_window=g_app.window;
    auto fixture=shelf.fixture;auto stopping=shelf.stopping;auto enabled=shelf.enabled;
    auto roots=shelf.roots;auto dpi=shelf.dpi;
    auto settings=g_app.settings;
    scope_exit restore([&]{
        shelf.watcher.stop();if(shelf.window)DestroyWindow(shelf.window);
        shelf.startup_scan.reset();shelf.model.reset();shelf.ready.reset();shelf.lease.reset();shelf.stop.reset();
        shelf.fixture=fixture;shelf.stopping=stopping;shelf.enabled=enabled;shelf.roots=std::move(roots);shelf.dpi=dpi;
        g_app.settings=settings;shelf.startup_work={};
        if(g_app.window)DestroyWindow(g_app.window);g_app.window=previous_window;
        StringCchCopyW(g_app.data,LB_PATH,data.c_str());
    });
    g_app.window=CreateWindowExW(0,L"STATIC",L"Organizer handshake fixture",0,0,0,1,1,HWND_MESSAGE,nullptr,g_app.instance,nullptr);
    StringCchCopyW(g_app.data,LB_PATH,directory.c_str());
    shelf.fixture=true;shelf.stopping=false;
    shelf.ready.reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));shelf.stop.reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));
    shelf.lease.reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));shelf.roots={desktop.wstring()};
    if(!shelf.ready||!shelf.stop||!shelf.lease||!g_app.window)return false;
    g_app.settings.organizer_custom_position=0;
    RECT work=monitor_work(startup_monitor());
    if(IsRectEmpty(&work))return false;
    auto wait=[](auto const& job){
        auto until=GetTickCount64()+3000;
        while(job&&!job->done&&GetTickCount64()<until)Sleep(2);
        return job&&job->done;
    };
    shelf.startup_scan=begin_scan({(directory/L"Offline").wstring()});
    if(!wait(shelf.startup_scan))return false;
    shelf.startup_work={};
    tick(17);
    tick(17);
    if(shelf.window||WaitForSingleObject(shelf.ready.get(),0)!=WAIT_TIMEOUT||
       WaitForSingleObject(shelf.stop.get(),0)!=WAIT_OBJECT_0)return false;
    for(int cycle=0;cycle<4;++cycle){
        ResetEvent(shelf.stop.get());ResetEvent(shelf.ready.get());shelf.stopping=false;
        g_app.settings.organizer_alignment=cycle%3;
        g_app.settings.organizer_custom_position=cycle==3;
        g_app.settings.organizer_x=work.left+18;g_app.settings.organizer_y=work.top+37;
        shelf.roots={desktop.wstring()};shelf.startup_scan=begin_scan(shelf.roots);
        if(!wait(shelf.startup_scan))return false;
        shelf.startup_work={};
        RECT transient=work;
        transient.bottom-=32;
        for(RECT pending:{RECT{},transient,RECT{},work}){
            finish_startup_scan(pending);
            if(!shelf.startup_scan||shelf.window||WaitForSingleObject(shelf.ready.get(),0)!=WAIT_TIMEOUT||
               WaitForSingleObject(shelf.stop.get(),0)!=WAIT_TIMEOUT)return false;
        }
        tick(17);
        if(!shelf.window||IsWindowVisible(shelf.window)||shelf.outside||
           WaitForSingleObject(shelf.ready.get(),0)!=WAIT_OBJECT_0)return false;
        RECT actual{},expected=layout_bounds(work,base_height());
        if(!GetWindowRect(shelf.window,&actual)||!EqualRect(&actual,&expected)||
           shelf.painted.cx!=actual.right-actual.left||shelf.painted.cy!=actual.bottom-actual.top)return false;
        if(!std::any_of(shelf.model->entries.begin(),shelf.model->entries.end(),[](auto const& e){return e.name==L"Visible.txt"&&!e.loose;}))return false;
        shutdown(); // The fake lease stays alive until its owner acknowledges stop.
        if(shelf.window||shelf.model||shelf.scan||shelf.surface.pixels()||WaitForSingleObject(shelf.stop.get(),0)!=WAIT_OBJECT_0)return false;
    }
    shelf.startup_scan=begin_scan({desktop.wstring()});auto interrupted=shelf.startup_scan;
    shutdown();
    if(!interrupted||!interrupted->cancelled||shelf.startup_scan||shelf.window)return false;
    shelf.lease.reset();shelf.ready.reset();shelf.stop.reset();
    return reopen_position_test(directory);
}
bool transition_tests() {
    if(shelf.lease||shelf.window||shelf.stop) return false;auto wanted=g_app.settings.organizer_enabled;bool prior=shelf.stopping;auto token=shelf.token;
    scope_exit restore([&]{shelf.lease.reset();shelf.stop.reset();shelf.stopping=prior;shelf.token=token;g_app.settings.organizer_enabled=wanted;});
    g_app.settings.organizer_enabled=1;
    if(!startup_scan_test())return false;
    shelf.lease.reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!shelf.lease)return false;
    shelf.token=42;shelf.stopping=true;
    if(!message(WM_APP+91,42,HRESULT_FROM_WIN32(ERROR_BUSY))||!g_app.settings.organizer_enabled) return false;
    shelf.stopping=false;if(!message(WM_APP+91,41,HRESULT_FROM_WIN32(ERROR_BUSY))||!g_app.settings.organizer_enabled) return false;
    shelf.stop.reset(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!shelf.stop) return false;shell_restarted();
    if(!shelf.stopping||!g_app.settings.organizer_enabled||WaitForSingleObject(shelf.stop.get(),0)!=WAIT_OBJECT_0||!shelf.lease)return false;
    // An outstanding fake helper must receive the stop before Windows commits.
    // Its handle stays live while cancellation returns control to the monitor.
    ResetEvent(shelf.stop.get());
    suspend_for_session_end();suspend_for_session_end();
    bool suspended=shelf.session_suspended&&shelf.stopping&&configure()&&!shelf.window&&g_app.settings.organizer_enabled&&WaitForSingleObject(shelf.stop.get(),0)==WAIT_OBJECT_0;
    resume_after_cancelled_session();resume_after_cancelled_session();
    return suspended&&!shelf.session_suspended&&shelf.stopping&&g_app.settings.organizer_enabled;
}
namespace {
bool menu_probe_ok{};int menu_probe_mode{};
BOOL WINAPI test_popup(HMENU menu,UINT,int,int,int,HWND owner,RECT const*) {
    if(menu_probe_mode==2){menu_probe_ok=GetMenuState(menu,21,MF_BYCOMMAND)!=UINT(-1)&&GetMenuState(menu,22,MF_BYCOMMAND)!=UINT(-1)&&GetMenuState(menu,23,MF_BYCOMMAND)!=UINT(-1);return 0;}
    shelf_proc(shelf.window,WM_TIMER,3,0);shelf_proc(shelf.window,WM_TIMER,2,0);
    menu_probe_ok=shelf.menu&&shelf.model->entries.size()==1&&shelf.model->entries[0].loose&&shelf.loose.size()==1&&IsWindow(owner);
    if(menu_probe_mode==1){DestroyWindow(owner);shelf.loose.clear();++shelf.generation;}
    return 1;
}
}
bool interaction_tests(std::wstring const& directory) {
    if(shelf.window||shelf.lease||shelf.editor||!shelf.loose.empty())return false;
    bool old_fixture=shelf.fixture;shelf.fixture=true;auto old_model=std::move(shelf.model);auto old_roots=shelf.roots;auto old_settings=g_app.settings;auto old_generation=shelf.generation;bool old_stopping=shelf.stopping;auto old_popup=popup_menu;
    HWND window=CreateWindowExW(0,L"STATIC",L"Organizer isolated test",WS_POPUP,0,0,500,300,nullptr,nullptr,g_app.instance,nullptr);if(!window){shelf.fixture=old_fixture;shelf.model=std::move(old_model);return false;}
    scope_exit restore([&]{shelf.fixture=old_fixture;popup_menu=old_popup;for(auto const& item:shelf.loose)if(IsWindow(item->window))DestroyWindow(item->window);shelf.loose.clear();if(shelf.editor)DestroyWindow(shelf.editor);shelf.editor=nullptr;shelf.window=nullptr;shelf.search=nullptr;DestroyWindow(window);shelf.model=std::move(old_model);shelf.roots=std::move(old_roots);shelf.menu=shelf.dragging=shelf.drag_groups=shelf.drag_started=false;shelf.drag_group.clear();shelf.drag_entry.clear();shelf.tiles.clear();shelf.stopping=old_stopping;shelf.generation=old_generation;g_app.settings=old_settings;});
    std::error_code error;std::filesystem::create_directories(directory,error);if(error)return false;shelf.window=window;shelf.stopping=false;shelf.roots.clear();g_app.settings.organizer_auto_collect=1;shelf.model=std::make_unique<Model>(directory);shelf.model->initialize_groups();Entry entry;entry.path=(std::filesystem::path(directory)/L"untouched.txt").wstring();entry.name=L"untouched";entry.group=L"documents";entry.loose=true;entry.due={};shelf.model->entries.push_back(entry);if(!write_utf8_atomic(entry.path.c_str(),L"original")||!shelf.model->save())return false;
    {
        auto first=shelf.model->groups[0].id,second=shelf.model->groups[1].id;
        std::wstring prior,unused;auto desired=second+L"\n"+first;
        if(!workspace_order(prior,&desired)||shelf.model->groups.front().id!=second)return false;
        Model reloaded(directory);if(!reloaded.load()||reloaded.groups.front().id!=second)return false;
        if(!workspace_order(unused,&prior)||shelf.model->groups.front().id!=first)return false;
    }
    auto loose=std::make_unique<Loose>();loose->path=entry.path;loose->window=CreateWindowExW(0,L"STATIC",L"Hidden loose fixture",WS_POPUP,0,0,80,90,nullptr,nullptr,g_app.instance,nullptr);if(!loose->window)return false;SetWindowLongPtrW(loose->window,GWLP_USERDATA,LPARAM(loose.get()));shelf.loose.push_back(std::move(loose));
    // Both timers must defer while any gesture/editor owns stable Entry identity.
    for(int mode=0;mode<5;++mode){shelf.menu=mode==0;shelf.dragging=mode==1;shelf.loose[0]->dragging=mode==2;shelf.drag_group=mode==3?L"documents":L"";shelf.editor=mode==4?window:nullptr;shelf_proc(window,WM_TIMER,3,0);shelf_proc(window,WM_TIMER,2,0);if(shelf.model->entries.size()!=1||!shelf.model->entries[0].loose||shelf.loose.empty())return false;}
    shelf.menu=shelf.dragging=false;shelf.loose[0]->dragging=false;shelf.drag_group.clear();shelf.editor=nullptr;
    popup_menu=test_popup;menu_probe_mode=0;menu_probe_ok=false;loose_proc(shelf.loose[0]->window,WM_CONTEXTMENU,0,0);if(!menu_probe_ok||shelf.model->entries[0].loose||shelf.menu)return false;
    shelf_proc(window,WM_APP+95,0,0);if(!shelf.loose.empty()||!std::filesystem::exists(entry.path,error))return false;
    shelf.tiles.push_back({RECT{0,0,100,100},0,false,entry.path});menu_probe_mode=2;menu_probe_ok=false;context_menu(POINT{},0);if(!menu_probe_ok)return false;
    Entry shortcut;shortcut.path=(std::filesystem::path(directory)/L"微信.lnk").wstring();
    Entry pc;pc.path=L"shell:MyComputerFolder";pc.system=true;
    shelf.model->entries.push_back(shortcut);shelf.model->entries.push_back(pc);
    Tile painted{RECT{110,0,180,100},1,false,shortcut.path};
    shelf.viewport={0,0,500,300};shelf.tiles.push_back(painted);POINT inside{135,50};
    if(hit(inside)<0||!painted.matches_press(shortcut.path,L""))return false;
    std::swap(shelf.model->entries[1],shelf.model->entries[2]);
    if(hit(inside)!=-1||painted.matches_press(pc.path,L""))return false;
    shelf.model->entries.resize(1);
    if(hit(inside)!=-1)return false;
    // Disable/recreate during a nested popup destroys its target; stale command
    // must be ignored even when the model still exists after window destruction.
    shelf.model->entries[0].loose=true;auto transient=std::make_unique<Loose>();transient->path=entry.path;transient->window=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,80,90,nullptr,nullptr,g_app.instance,nullptr);if(!transient->window)return false;SetWindowLongPtrW(transient->window,GWLP_USERDATA,LPARAM(transient.get()));HWND target=transient->window;shelf.loose.push_back(std::move(transient));menu_probe_mode=1;menu_probe_ok=false;loose_proc(target,WM_CONTEXTMENU,0,0);if(!menu_probe_ok||!shelf.model->entries[0].loose||!shelf.loose.empty())return false;shelf.menu=false;
    // Idle timer now collects exactly once, without a visible window or desktop lease.
    shelf_proc(window,WM_TIMER,3,0);return !shelf.model->entries[0].loose&&std::filesystem::exists(entry.path,error);
}
}
