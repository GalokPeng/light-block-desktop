#include "thumbnails.hpp"
#include "media_process.hpp"
#include <thread>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <set>
namespace lb::thumbnails {
namespace {
struct Reply { std::wstring path;unique_gdi<HBITMAP> bitmap; };
struct Queue {
    std::mutex mutex;std::condition_variable changed;
    std::deque<std::wstring> requests;std::set<std::wstring> pending;
    std::vector<Reply> replies;std::thread thread;media::Control control;
    std::atomic_bool done{};bool stop{};
};
std::unique_ptr<Queue> queue;
// 32 decoded 400x225 covers cap native pixel residency near 11 MiB.
// The visible Qt grid has its own smaller cache; neither grows with library size.
constexpr size_t cache_limit=32;
std::deque<std::wstring> recent;
std::set<std::wstring> failed;
void touch(std::wstring const& path){auto it=std::find(recent.begin(),recent.end(),path);if(it!=recent.end())recent.erase(it);recent.push_back(path);while(recent.size()>cache_limit){auto oldest=std::move(recent.front());recent.pop_front();for(auto& item:g_app.items)if(oldest==item.path&&item.thumb){DeleteObject(item.thumb);item.thumb=nullptr;++g_app.thumbnail_revision;break;}}}

// image_thumbnail returns a bounded, top-down PBGRA DIB. Test content,
// not just average luma: a small patch of lights can be a valid night scene.
bool visible_frame(HBITMAP bitmap){
    BITMAP info{};
    if(!bitmap||!GetObjectW(bitmap,sizeof info,&info)||!info.bmBits||info.bmBitsPixel!=32||
       info.bmWidth<=0||info.bmHeight<=0||info.bmWidth>400||info.bmHeight>225)return false;
    int pixels=info.bmWidth*info.bmHeight,light=0,highlights=0;
    for(int y=0;y<info.bmHeight;++y){
        auto row=static_cast<BYTE const*>(info.bmBits)+y*info.bmWidthBytes;
        for(int x=0;x<info.bmWidth;++x,row+=4){
            int peak=std::max({row[0],row[1],row[2]});
            light+=peak;highlights+=peak>=56;
        }
    }
    return light>=pixels*12||highlights*500>=pixels;
}
std::filesystem::path cache_path(std::wstring const& path){
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&info))return {};
    uint64_t key=14695981039346656037ull;
    for(wchar_t ch:path)key=(key^uint64_t(towlower(ch)))*1099511628211ull;
    key^=(uint64_t(info.ftLastWriteTime.dwHighDateTime)<<32)|info.ftLastWriteTime.dwLowDateTime;
    key^=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
    return std::filesystem::path(g_app.data)/L"thumbnails"/(std::to_wstring(key)+L".png");
}
// Reuse the first decode's container header. No extra probe process or full
// video scan, including for files too short to seek a whole second into.
int duration_ms(std::filesystem::path const& log){
    std::unique_ptr<wchar_t,decltype(&free)> text(read_utf8_file(log.c_str(),131072),free);
    auto duration=text?wcsstr(text.get(),L"Duration: "):nullptr;
    unsigned hours{},minutes{},seconds{},hundredths{};
    if(!duration||swscanf(duration,L"Duration: %3u:%2u:%2u.%2u",&hours,&minutes,&seconds,&hundredths)!=4||
       hours>=24||minutes>=60||seconds>=60)return 0;
    return int(((hours*60+minutes)*60+seconds)*1000+hundredths*10);
}
unique_gdi<HBITMAP> load(std::wstring const& path,media::Control &control) {
    if(control.cancel)return {};
    if(media_kind(path.c_str())!=MEDIA_VIDEO)return unique_gdi<HBITMAP>(image_thumbnail(path.c_str(),400,225));
    auto cached=cache_path(path);
    if(cached.empty()||!ensure_directory(cached.parent_path().c_str()))return {};
    bool black_cache=false;
    if(GetFileAttributesW(cached.c_str())!=INVALID_FILE_ATTRIBUTES){
        unique_gdi<HBITMAP> bitmap(image_thumbnail(cached.c_str(),400,225));
        if(visible_frame(bitmap.get()))return bitmap;
        black_cache=bool(bitmap);
    }

    auto stem=cached.wstring()+L"."+std::to_wstring(GetCurrentProcessId());
    auto temp=stem+L".partial",log=stem+L".log";
    auto prior_timeout=control.timeout_ms;
    scope_exit clean([&]{control.timeout_ms=prior_timeout;DeleteFileW(temp.c_str());DeleteFileW(log.c_str());});
    // All seeks share a single deadline and the existing cancellable worker.
    auto deadline=GetTickCount64()+6000;
    // Skip fades and out-of-focus title transitions when the first frame is blank.
    constexpr int intro_ms=3000;
    int times[]={black_cache?intro_ms:0,black_cache?250:intro_ms,5000,15000};
    for(unsigned n=0;n<ARRAYSIZE(times);++n){
        int at=times[n];
        if(std::find(times,times+n,at)!=times+n)continue;
        auto now=GetTickCount64();
        if(control.cancel||now>=deadline)return {};
        control.timeout_ms=DWORD(deadline-now);
        // FFmpeg can exit successfully without writing a frame at EOF.
        if(!DeleteFileW(temp.c_str())&&GetLastError()!=ERROR_FILE_NOT_FOUND)return {};
        std::vector<std::wstring> args{L"-loglevel",n?L"error":L"info",L"-threads",L"2"};
        if(at>0)args.insert(args.end(),{L"-ss",std::to_wstring(at)+L"ms"});
        args.insert(args.end(),{L"-i",path,L"-map",L"0:V:0",L"-an",L"-frames:v",L"1",L"-vf",
            L"scale=400:225:force_original_aspect_ratio=decrease",L"-update",L"1",L"-f",L"image2",L"-c:v",L"png",temp});
        auto result=media::run(args,log,control);
        if(control.cancel||result.error==HRESULT_FROM_WIN32(ERROR_TIMEOUT))return {};
        if(SUCCEEDED(result.error)){
            unique_gdi<HBITMAP> frame(image_thumbnail(temp.c_str(),400,225));
            if(visible_frame(frame.get())){
                if(control.cancel||cache_path(path)!=cached)return {};
                // A cache in use by another process must not prevent displaying the cover.
                MoveFileExW(temp.c_str(),cached.c_str(),MOVEFILE_REPLACE_EXISTING);
                return frame;
            }
        }
        if(n==0){
            int ms=duration_ms(log);
            if(!ms&&FAILED(result.error)&&!black_cache)return {};
            if(ms>0){
                times[1]=black_cache?ms/3:std::min(intro_ms,ms/3);
                times[2]=ms/2;
                times[3]=ms*4/5;
            }
        }
    }
    // A genuinely blank video keeps the UI placeholder, never a cached black tile.
    return {};
}
}
void start() {
    if(queue||g_app.close_requested) return;queue=std::make_unique<Queue>();auto state=queue.get();state->thread=std::thread([state] {
        com_apartment apartment(COINIT_MULTITHREADED);scope_exit done([&]{state->done=true;});
        for(;;) {
            std::wstring path;{ std::unique_lock lock(state->mutex);state->changed.wait(lock,[&]{return state->stop||!state->requests.empty();});if(state->stop) return;path=std::move(state->requests.front());state->requests.pop_front();state->control.cancel=false; }
            Reply reply;reply.path=path;try { reply.bitmap=load(path,state->control); }catch(...) {}
            { std::lock_guard lock(state->mutex);if(state->stop) return;state->replies.push_back(std::move(reply)); }
            PostMessageW(g_app.window,WM_APP+98,0,0);
        }
    });
}
void request(std::wstring path) { if(g_app.close_requested)return;if(!queue) start();if(!queue)return;{ std::lock_guard lock(queue->mutex);if(queue->stop||queue->pending.size()>=cache_limit||failed.contains(path)||!queue->pending.insert(path).second) return;queue->requests.push_back(std::move(path)); }queue->changed.notify_one(); }
void prioritize(int const* indices,int count){
    if(!indices||count<=0||g_app.close_requested)return;
    if(!queue)start();
    if(!queue)return;
    std::lock_guard lock(queue->mutex);
    if(queue->stop)return;
    // Running work finishes normally. Only queued covers from the old viewport
    // are displaced, so scrolling never waits behind a page of old video decodes.
    for(auto const& path:queue->requests)queue->pending.erase(path);
    queue->requests.clear();
    for(int i=0;i<std::min(count,int(cache_limit));++i){
        int n=indices[i];
        if(n<0||n>=int(g_app.count))continue;
        auto const& item=g_app.items[n];
        if(!item.thumb&&!failed.contains(item.path)&&queue->pending.insert(item.path).second)
            queue->requests.emplace_back(item.path);
    }
    queue->changed.notify_one();
}
void receive() {
    if(!queue) return;std::vector<Reply> replies;{ std::lock_guard lock(queue->mutex);replies=std::move(queue->replies);for(auto const& reply:replies) queue->pending.erase(reply.path); }
    for(auto& reply:replies){if(!reply.bitmap){failed.insert(reply.path);continue;}for(auto& item:g_app.items)if(reply.path==item.path){if(item.thumb)DeleteObject(item.thumb);item.thumb=reply.bitmap.release();touch(reply.path);++g_app.thumbnail_revision;break;}}

    InvalidateRect(g_app.window,nullptr,FALSE);
}
HBITMAP get(int index){if(index<0||index>=int(g_app.count))return nullptr;auto& item=g_app.items[index];if(item.thumb){touch(item.path);return item.thumb;}request(item.path);return nullptr;}
bool cache_tests(){if(queue||!g_app.items.empty())return false;auto closing=g_app.close_requested;g_app.close_requested=TRUE;request(L"late-shutdown-request.png");start();g_app.close_requested=closing;if(queue)return false;auto count=g_app.count;auto revision=g_app.thumbnail_revision;scope_exit restore([&]{for(auto& item:g_app.items)if(item.thumb)DeleteObject(item.thumb);g_app.items.clear();g_app.count=count;g_app.thumbnail_revision=revision;recent.clear();});for(int n=0;n<140;++n){Item item{};item.path=L"cache-fixture-"+std::to_wstring(n);item.thumb=CreateBitmap(1,1,1,32,nullptr);if(!item.thumb)return false;g_app.items.push_back(item);++g_app.count;if(!get(n))return false;}size_t held=0;for(auto& item:g_app.items)held+=item.thumb!=nullptr;return held==cache_limit&&!g_app.items.front().thumb&&g_app.items.back().thumb&&recent.size()==cache_limit;}
bool video_cover_tests()try{
    if(queue)return false;
    auto root=std::filesystem::path(g_app.data)/L"cover-fixture";
    if(!ensure_directory(root.c_str()))return false;
    // This clip ends before the usual seek point. Its first two frames are black.
    auto path=(root/L"短片 dark intro.mp4").wstring();
    media::Control control;int runs=0;control.started=[&]{++runs;};control.timeout_ms=8000;
    auto make=media::run({L"-f",L"lavfi",L"-i",L"color=black:size=160x90:rate=10",
        L"-f",L"lavfi",L"-i",L"testsrc2=size=160x90:rate=10",L"-filter_complex",L"overlay=enable='gte(t,0.15)'",
        L"-t",L"0.6",L"-an",L"-c:v",L"libx264",L"-preset",L"ultrafast",L"-f",L"mp4",path},root/L"make.log",control);
    auto cached=cache_path(path);
    if(FAILED(make.error)||cached.empty()||!ensure_directory(cached.parent_path().c_str()))return false;
    auto cover=load(path,control);
    if(!visible_frame(cover.get())||control.timeout_ms!=8000)return false;
    auto old=media::run({L"-i",path,L"-frames:v",L"1",L"-update",L"1",L"-f",L"image2",L"-c:v",L"png",cached.wstring()},root/L"old.log",control);
    unique_gdi<HBITMAP> first(image_thumbnail(cached.c_str(),400,225));
    if(FAILED(old.error)||!first||visible_frame(first.get()))return false;
    control.cancel=true;int before=runs;
    if(load(path,control)||runs!=before)return false;
    control.cancel=false;
    auto repaired=load(path,control);
    if(!visible_frame(repaired.get())||runs<=before||runs-before>4)return false;
    before=runs;
    auto warm=load(path,control);
    return visible_frame(warm.get())&&runs==before;
}catch(...){return false;}
bool shutdown() {
    if(!queue) return true;{ std::lock_guard lock(queue->mutex);queue->stop=true;queue->control.cancel=true; }queue->changed.notify_all();if(!queue->done) return false;if(queue->thread.joinable()) queue->thread.join();queue.reset();recent.clear();failed.clear();return true;
}
}
