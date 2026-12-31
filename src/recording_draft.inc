// Stored beside managed recordings only. No file names or executable commands in the format.
namespace drafts {
constexpr size_t budget=16*1024*1024;
struct Data {
    std::vector<char> bytes;size_t at{};bool reading{},extended{},effects{};
    template<typename T> void field(T& value){
        static_assert(std::is_integral_v<T>);
        if(reading){if(at+sizeof(T)>bytes.size())throw 1;memcpy(&value,bytes.data()+at,sizeof(T));at+=sizeof(T);}
        else{if(bytes.size()+sizeof(T)>budget)throw 1;auto start=reinterpret_cast<char*>(&value);bytes.insert(bytes.end(),start,start+sizeof(T));}
    }
    void bounded(int& n,int lo,int hi){field(n);if(n<lo||n>hi)throw 1;}
    void flag(bool& b){int n=b;bounded(n,0,1);if(reading)b=n!=0;}
    void string(std::wstring& s,int limit){int n=int(s.size());bounded(n,0,limit);if(reading)s.resize(n);for(auto& ch:s)field(ch);}
    void mark(capture::Annotation& a){
        int tool=int(a.tool);bounded(tool,1,int(capture::Tool::sequence));if(reading)a.tool=capture::Tool(tool);
        auto& s=a.style;field(s.color);bounded(s.width,1,512);bounded(s.radius,0,4096);bounded(s.font_size,1,1024);
        bounded(s.number,0,1000000);bounded(s.block_size,1,4096);
        flag(s.filled);flag(s.dashed);flag(s.bold);flag(s.italic);flag(s.underline);string(s.font,256);string(a.text,262144);
        if(extended){
            bounded(s.numbering,0,4);bounded(s.path,0,2);bounded(s.tips,0,3);bounded(s.marker,0,2);
            flag(s.outline);flag(s.background);flag(s.box_erase);flag(s.multiply);flag(s.solid_mask);
            if(effects){
                bounded(s.outline_width,1,20);bounded(s.outline_color,-1,0xffffff);bounded(s.back_color,-1,0xffffff);
                bounded(s.back_opacity,0,100);bounded(s.back_radius,0,64);bounded(s.back_padding,0,64);
            }else if(reading){
                s.outline_width=std::clamp(s.font_size/18,1,5);
                s.back_padding=s.back_radius=0;s.back_opacity=81;
            }
        }
        int n=int(a.points.size());bounded(n,tool==int(capture::Tool::sequence)?0:1,1000000);
        if(reading&&size_t(n)*8>bytes.size()-at)throw 1;
        if(reading)a.points.resize(n);for(auto& p:a.points){field(p.x);field(p.y);if(p.x< -131072||p.y< -131072||p.x>131072||p.y>131072)throw 1;}
        if(n<2&&(tool==1||tool==2||tool==3||tool==4||tool==9))throw 1;
    }
};
template<class Snapshot> bool transfer(Snapshot& v,bool reading,bool recovery=false)try{
    auto file=v.source;file+=L".lbdraft";
    auto rescue=v.source;rescue+=L".recovery.lbdraft";
    if(recovery)file=rescue;
    if(reading&&!recovery){
        std::error_code ec;auto newer=std::filesystem::last_write_time(rescue,ec);
        if(!ec){auto normal=std::filesystem::last_write_time(file,ec);if(ec||newer>=normal)file=rescue;}
    }
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if(!GetFileAttributesExW(v.source.c_str(),GetFileExInfoStandard,&attr))return false;
    Data d;d.reading=reading;
    if(reading){
        std::ifstream f(file,std::ios::binary|std::ios::ate);if(!f||f.tellg()<0||f.tellg()>std::streamoff(budget))return false;
        d.bytes.resize(size_t(f.tellg()));f.seekg(0);if(!f.read(d.bytes.data(),std::streamsize(d.bytes.size())))return false;
    }
    DWORD magic=v.markers.empty()?0x3344424c:0x3444424c;d.field(magic);
    if(magic!=0x3144424c&&magic!=0x3244424c&&magic!=0x3344424c&&magic!=0x3444424c)return false;
    d.extended=magic!=0x3144424c;d.effects=magic>=0x3344424c;
    for(DWORD expected:{attr.nFileSizeLow,attr.nFileSizeHigh,attr.ftLastWriteTime.dwLowDateTime,attr.ftLastWriteTime.dwHighDateTime, DWORD(v.source_width),DWORD(v.source_height)}){
        auto n=expected;d.field(n);if(n!=expected)return false;
    }
    auto& r=v.range;
    int64_t first=r.milliseconds(r.first),last=r.last==r.frames?-1:r.milliseconds(r.last),pos=r.milliseconds(r.position);
    d.field(first);d.field(last);d.field(pos);
    if(first<0||first>86400000||last< -1||last>86400000||pos<0||pos>86400000||r.frames<1)return false;
    if(reading){
        auto frame=[&](int64_t n){return int64_t(std::llround(n*r.fps/1000.));};
        r.first=std::min(frame(first),r.frames-1);r.last=last<0?r.frames:std::clamp(frame(last),r.first+1,r.frames);
        r.position=std::clamp(frame(pos),r.first,r.last-1);
    }
    auto& c=v.edits.crop;d.field(c.left);d.field(c.top);d.field(c.right);d.field(c.bottom);
    if(c.left<0||c.top<0||c.right>v.source_width||c.bottom>v.source_height||
       ((c.right||c.bottom||c.left||c.top)&&(c.right<=c.left||c.bottom<=c.top)))return false;
    d.bounded(v.choice_format,0,2);d.bounded(v.choice_resolution,0,3);d.bounded(v.choice_fps,0,5);d.bounded(v.choice_quality,0,2);d.flag(v.choice_gif_fast);
    int count=int(v.annotations.size());d.bounded(count,0,4096);if(reading)v.annotations.resize(count);for(auto& a:v.annotations)d.mark(a);
    if(reading)v.markers.clear();
    if(magic==0x3444424c){
        int count=int(v.markers.size());d.bounded(count,0,LB_MARKERS);if(reading)v.markers.resize(count);
        int64_t prev=-1;
        for(auto& m:v.markers){
            d.field(m.ms);d.string(m.title,31);
            if(m.ms<=prev||m.ms>86400000||m.title.find(L'\0')!=std::wstring::npos)return false;
            prev=m.ms;
        }
    }
    if(reading)return d.at==d.bytes.size();
    auto tmp=file;tmp+=L".tmp";
    unique_handle handle(CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));if(!handle)return false;
    DWORD written{};bool ok=WriteFile(handle.get(),d.bytes.data(),DWORD(d.bytes.size()),&written,nullptr)&&written==d.bytes.size()&&FlushFileBuffers(handle.get());
    handle.reset();if(ok&&MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
        if(!recovery)DeleteFileW(rescue.c_str());
        return true;
    }
    DeleteFileW(tmp.c_str());return false;
}catch(...){return false;}
}
