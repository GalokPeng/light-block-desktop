// Synthetic images only. No capture hooks, profile, UI or clipboard access.
#include "../../src/annotation.hpp"
#include <psapi.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>

using namespace lb;
using namespace lb::capture;
namespace {
using Clock=std::chrono::steady_clock;
struct Usage { size_t bytes;DWORD gdi,user,handles; };
Usage sample(){
    GdiFlush();auto p=GetCurrentProcess();DWORD handles{};PROCESS_MEMORY_COUNTERS_EX m{sizeof m};
    if(!GetProcessMemoryInfo(p,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m),sizeof m)||!GetProcessHandleCount(p,&handles))throw std::runtime_error("counters");
    return {m.PrivateUsage,GetGuiResources(p,GR_GDIOBJECTS),GetGuiResources(p,GR_USEROBJECTS),handles};
}
void print(Usage const& u){
    printf("{\"privateBytes\":%zu,\"gdi\":%lu,\"user\":%lu,\"handles\":%lu}",u.bytes,u.gdi,u.user,u.handles);
}
Usage startup{},idle{};
void run(int w,int h,bool watermark,bool incremental,bool mixed){
    std::vector<double> frames;frames.reserve(120);Usage warm{},end{};size_t high=0;
    for(int batch=0;batch<7;++batch){
        {
            BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB,0,0,0,0,0};
            void* data{};unique_gdi<HBITMAP> b(CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&data,nullptr,0));
            if(!b||!data)throw std::runtime_error("DIB allocation");
            auto pixels=static_cast<DWORD*>(data);
            for(size_t n=0;n<size_t(w)*h;++n)pixels[n]=0xff000000u|((n*5153u)&0x00ffffffu);
            Document d(b.release());
            Annotation area;area.tool=Tool::spotlight;area.points={{80,80},{610,460}};
            Annotation mask;mask.tool=Tool::redaction;mask.points={{256,256},{356,356}};
            d.items={area,mask};if(watermark){
                Annotation mark;mark.tool=Tool::watermark;mark.text=L"内部审阅 / REVIEW";mark.style.opacity=30;
                d.items.push_back(mark);
            }
            if(mixed){
                Annotation lens;lens.tool=Tool::magnifier;lens.points={{110,115},{555,560}};
                Annotation tint;tint.tool=Tool::highlight;tint.style.multiply=true;tint.style.marker=2;
                tint.points={{550,100},{1190,215}};
                Annotation curve;curve.tool=Tool::arrow;curve.style.path=2;curve.style.tips=3;
                curve.points={{300,440},{650,320},{990,525},{1470,130}};
                Annotation badge;badge.tool=Tool::number;badge.style.numbering=1;badge.style.number=1994;badge.points={{950,770}};
                Annotation mask2;mask2.tool=Tool::mosaic;mask2.points={{310,370},{440,440}};
                Annotation erase;erase.tool=Tool::eraser;erase.style.box_erase=true;erase.points={{750,120},{795,180}};
                d.items={lens,tint,curve,badge,mask2,erase,mask};
                if(watermark){Annotation m;m.tool=Tool::watermark;m.text=L"REVIEW";m.style.opacity=30;d.items.push_back(m);}
            }
            for(int n=0;n<20;++n){
                auto before=d.items[0].bounds();
                d.items[0].translate(3,1);
                if(incremental){
                    bool local=mixed?d.lens_moved(before,d.items[0].bounds()):d.spotlight_moved(before,d.items[0].bounds());
                    if(n&&!local)throw std::runtime_error("unexpected full redraw");
                }else d.changed();
                auto start=Clock::now();auto image=d.render();GdiFlush();
                if(!image||d.render()!=image)throw std::runtime_error("render");
                if(batch)frames.push_back(std::chrono::duration<double,std::milli>(Clock::now()-start).count());
                if(n==19){
                    auto dc=CreateCompatibleDC(nullptr);auto old=SelectObject(dc,image);
                    auto color=GetPixel(dc,300,300);SelectObject(dc,old);DeleteDC(dc);
                    if(!old||color!=0)throw std::runtime_error("mask");
                    high=std::max(high,sample().bytes);
                    if(mixed&&incremental&&!batch){
                        auto pixelsOf=[w,h](HBITMAP frame){
                            std::vector<DWORD> data(size_t(w)*h);
                            BITMAPINFO format{};format.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB,0,0,0,0,0};
                            auto dc=CreateCompatibleDC(nullptr);
                            auto rows=GetDIBits(dc,frame,0,h,data.data(),&format,DIB_RGB_COLORS);DeleteDC(dc);
                            if(int(rows)!=h)throw std::runtime_error("read synthetic pixels");
                            return data;
                        };
                        auto partial=pixelsOf(image);d.changed();auto full=pixelsOf(d.render());
                        for(size_t i=0;i<full.size();++i)if((partial[i]^full[i])&0xffffff)
                            throw std::runtime_error("mixed partial differs from full");
                    }
                }
            }
        }
        end=sample();if(!batch)warm=end;
    }
    std::sort(frames.begin(),frames.end());
    printf("{\"mixed\":%s,\"incremental\":%s,\"width\":%d,\"height\":%d,\"watermark\":%s,\"frames\":%zu,\"medianMs\":%.3f,\"p95Ms\":%.3f,\"maxMs\":%.3f,\"sampledMaxBytes\":%zu,\"warm\":",
        mixed?"true":"false",incremental?"true":"false",w,h,watermark?"true":"false",frames.size(),frames[59],frames[113],frames.back(),high);
    print(warm);printf(",\"startup\":");print(startup);printf(",\"idle\":");print(idle);printf(",\"end\":");print(end);printf("}\n");
    if(end.gdi>warm.gdi||end.user>warm.user||end.handles>warm.handles+2||end.bytes>warm.bytes+8*1024*1024)
        throw std::runtime_error("capture render resource growth");
}
}
int wmain(int argc,wchar_t** argv){
    if(argc!=3||!_wfreopen(argv[1],L"wb",stdout))return 2;
    try{
        com_apartment init(COINIT_MULTITHREADED);
        // Separate process startup (no image constructed yet) from GDI work.
        startup=sample();Sleep(1000);idle=sample();
        for(int height:{1080,2160})for(bool mark:{false,true})run(height*16/9,height,mark,wcscmp(argv[2],L"full")!=0&&wcscmp(argv[2],L"mixed-full")!=0,wcsncmp(argv[2],L"mixed",5)==0);
        return fflush(stdout)?3:0;
    }catch(std::exception const& error){printf("{\"error\":\"%s\"}\n",error.what());fflush(stdout);return 1;}
}
