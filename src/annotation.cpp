#include "annotation.hpp"
#include <gdiplus.h>
#include <limits>

namespace lb::capture {
std::wstring badge_label(int value,int format){
    int n=std::clamp(value,1,9999);
    std::wstring out;
    if(format==1){
        static constexpr int levels[]={1000,900,500,400,100,90,50,40,10,9,5,4,1};
        static constexpr const wchar_t* roman[]={L"M",L"CM",L"D",L"CD",L"C",L"XC",L"L",L"XL",L"X",L"IX",L"V",L"IV",L"I"};
        for(size_t i=0;i<std::size(levels);++i)while(n>=levels[i]){out+=roman[i];n-=levels[i];}
        return out;
    }
    if(format==2||format==3){
        while(n){--n;out.insert(out.begin(),wchar_t((format==2?L'a':L'A')+n%26));n/=26;}
        return out;
    }
    if(format==4){
        bool zero=false;
        for(int unit=1000,k=3;unit;unit/=10,--k){
            int digit=n/unit%10;
            if(!digit){zero=!out.empty();continue;}
            if(zero)out+=L'零';
            zero=false;
            if(digit!=1||k!=1||!out.empty())out+=L"零一二三四五六七八九"[digit];
            if(k)out+=L" 十百千"[k];
        }
        return out;
    }
    return std::to_wstring(n);
}
namespace {
struct GdiPlus {
    ULONG_PTR token{};
    GdiPlus() { Gdiplus::GdiplusStartupInput input;Gdiplus::GdiplusStartup(&token,&input,nullptr); }
    ~GdiPlus() { if(token) Gdiplus::GdiplusShutdown(token); }
};
Gdiplus::Color color(COLORREF value,BYTE alpha=255) { return {alpha,GetRValue(value),GetGValue(value),GetBValue(value)}; }
Gdiplus::RectF number_badge(Annotation const& item){
    float height=float(std::max(1,item.style.font_size));const auto mode=item.style.numbering;
    float width=std::max(height,float(badge_label(item.style.number,mode).size())*height*(mode?.61f:.37f)+8.f);auto p=item.points.front();return {float(p.x)-width/2,float(p.y)-height/2,width,height};
}
void rounded_path(Gdiplus::GraphicsPath &path,RECT const& bounds,int radius) {
    float x=float(bounds.left),y=float(bounds.top),w=float(bounds.right-bounds.left),h=float(bounds.bottom-bounds.top),r=float(std::min({radius,int(w/2),int(h/2)}))*2;
    if(r<1) { path.AddRectangle(Gdiplus::RectF{x,y,w,h});return; }
    path.AddArc(x,y,r,r,180,90);path.AddArc(x+w-r,y,r,r,270,90);path.AddArc(x+w-r,y+h-r,r,r,0,90);path.AddArc(x,y+h-r,r,r,90,90);path.CloseFigure();
}
void brush_path(Gdiplus::GraphicsPath& path,Annotation const& item){
    using namespace Gdiplus;if(item.points.empty())return;REAL width=REAL(std::clamp(item.style.width,1,160)),radius=width/2;path.SetFillMode(FillModeWinding);
    // Union identical capsules for live segments and full history replay. A
    // single widened polyline can self-intersect into holes or change joins.
    for(size_t n=0;n<item.points.size();++n){auto p=item.points[n];REAL x=REAL(p.x)+.5f,y=REAL(p.y)+.5f;path.AddEllipse(x-radius,y-radius,width,width);if(!n)continue;auto a=item.points[n-1];double dx=p.x-a.x,dy=p.y-a.y,length=std::hypot(dx,dy);if(!length)continue;REAL nx=REAL(-dy/length*radius),ny=REAL(dx/length*radius),ax=REAL(a.x)+.5f,ay=REAL(a.y)+.5f;PointF polygon[]={{ax-nx,ay-ny},{x-nx,y-ny},{x+nx,y+ny},{ax+nx,ay+ny}};path.AddPolygon(polygon,4);}
}
unique_gdi<HRGN> brush_region(HDC dc,Annotation const& item){
    if(item.tool==Tool::eraser&&item.style.box_erase){
        auto r=item.bounds();return unique_gdi<HRGN>(CreateRectRgn(r.left,r.top,r.right,r.bottom));
    }
    Gdiplus::GraphicsPath path;brush_path(path,item);Gdiplus::Region region(&path);Gdiplus::Graphics graphics(dc);return unique_gdi<HRGN>(region.GetHRGN(&graphics));}
bool brush_contains(Annotation const& item,POINT p){
    if(item.tool==Tool::eraser&&item.style.box_erase){auto r=item.bounds();return PtInRect(&r,p)!=FALSE;}
    double radius=std::max(1,item.style.width)*.5;if(item.points.empty())return false;
    if(item.points.size()==1)return std::hypot(double(p.x-item.points[0].x),double(p.y-item.points[0].y))<=radius;
    for(size_t n=1;n<item.points.size();++n){auto a=item.points[n-1],b=item.points[n];double x=b.x-a.x,y=b.y-a.y,length=x*x+y*y,t=length?std::clamp(((p.x-a.x)*x+(p.y-a.y)*y)/length,0.,1.):0.;if(std::hypot(p.x-a.x-t*x,p.y-a.y-t*y)<=radius)return true;}return false;
}
void erase_pixels(HDC destination,HDC original,Annotation const& item){
    auto region=brush_region(destination,item);if(!region)return;SaveDC(destination);ExtSelectClipRgn(destination,region.get(),RGN_AND);RECT bounds{};if(GetClipBox(destination,&bounds)!=NULLREGION)BitBlt(destination,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,original,bounds.left,bounds.top,SRCCOPY);RestoreDC(destination,-1);
}
bool erase_alpha(void* pixels,int width,int height,Annotation const& item){
    HDC dc=CreateCompatibleDC(nullptr);if(!dc)return false;auto region=brush_region(dc,item);DeleteDC(dc);if(!region)return false;DWORD bytes=GetRegionData(region.get(),0,nullptr);if(!bytes||bytes>64*1024*1024)return false;std::vector<BYTE> storage(bytes);auto data=reinterpret_cast<RGNDATA*>(storage.data());if(!GetRegionData(region.get(),bytes,data))return false;auto rects=reinterpret_cast<RECT const*>(data->Buffer);for(DWORD n=0;n<data->rdh.nCount;++n){auto r=rects[n];int left=std::clamp(int(r.left),0,width),right=std::clamp(int(r.right),0,width);for(int y=std::max(0L,r.top);y<std::min(LONG(height),r.bottom);++y)std::fill_n(static_cast<DWORD*>(pixels)+size_t(y)*width+left,std::max(0,right-left),DWORD{});}return true;
}
bool mosaic(HDC dc,Annotation const& item) {
    RECT shape=item.bounds(),bounds=shape;BITMAP selected{};if(GetObjectW(GetCurrentObject(dc,OBJ_BITMAP),sizeof selected,&selected)){RECT image{0,0,selected.bmWidth,selected.bmHeight};if(!IntersectRect(&bounds,&shape,&image))return true;}if(bounds.right<=bounds.left||bounds.bottom<=bounds.top) return true;
    int block=std::clamp(item.style.block_size,6,64),w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
    HRGN region=nullptr;
    if(item.tool==Tool::mosaic) region=CreateRoundRectRgn(shape.left,shape.top,shape.right,shape.bottom,item.style.radius*2,item.style.radius*2);
    else region=brush_region(dc,item).release();
    unique_gdi<HRGN> clip(region);if(!region||!SaveDC(dc))return false;
    scope_exit restore([&]{RestoreDC(dc,-1);});
    if(ExtSelectClipRgn(dc,region,RGN_AND)==ERROR)return false;
    if(item.style.solid_mask)return PatBlt(dc,bounds.left,bounds.top,w,h,BLACKNESS)!=FALSE;
    HDC temporary=CreateCompatibleDC(dc);if(!temporary) return false;scope_exit close([&]{DeleteDC(temporary);});unique_gdi<HBITMAP> small(CreateCompatibleBitmap(dc,std::max(1,(w+block-1)/block),std::max(1,(h+block-1)/block)));if(!small) return false;auto old=SelectObject(temporary,small.get());if(!old)return false;scope_exit select([&]{SelectObject(temporary,old);});
    SetStretchBltMode(temporary,COLORONCOLOR);if(!StretchBlt(temporary,0,0,std::max(1,(w+block-1)/block),std::max(1,(h+block-1)/block),dc,bounds.left,bounds.top,w,h,SRCCOPY))return false;
    SetStretchBltMode(dc,COLORONCOLOR);return StretchBlt(dc,bounds.left,bounds.top,w,h,temporary,0,0,std::max(1,(w+block-1)/block),std::max(1,(h+block-1)/block),SRCCOPY);
}
// A shaft must stop inside the filled head. Keep vertices unchanged so
// double-click, export and hit-testing all use the exact same endpoint.
struct Head {
    Gdiplus::PointF tip,left,notch,right,shaft;
};
std::optional<Head> line_head(Annotation const& a,int end){
    if(a.tool!=Tool::arrow||!a.style.path||a.points.size()<2||!(a.style.tips&(1<<end)))return {};
    auto p=end?a.points.back():a.points.front();
    auto q=end?a.points[a.points.size()-2]:a.points[1];
    float x=float(p.x-q.x),y=float(p.y-q.y),d=std::hypot(x,y);
    if(d<.5f)return {};
    x/=d;y/=d;
    float cap=a.points.size()==2&&a.style.tips==3?.48f:.88f;
    float length=std::min(d*cap,3.f*a.style.width+7.f),wing=length*.45f;
    auto at=[&](float k,float w){return Gdiplus::PointF(p.x-k*x-w*y,p.y-k*y+w*x);};
    return Head{at(0,0),at(length,wing),at(length*.75f,0),at(length,-wing),at(length*.59f,0)};
}
void make_line(Gdiplus::GraphicsPath& path,Annotation const& a){
    using namespace Gdiplus;
    if(a.points.size()<2)return;
    const auto& p=a.points;
    if(!a.style.path){
        path.AddLine(INT(p.front().x),INT(p.front().y),INT(p.back().x),INT(p.back().y));
        return;
    }
    std::vector<PointF> points;points.reserve(p.size());
    for(auto pt:p)points.emplace_back(REAL(pt.x),REAL(pt.y));
    if(auto head=line_head(a,0))points.front()=head->shaft;
    if(auto head=line_head(a,1))points.back()=head->shaft;
    if(a.style.path==2&&p.size()>2)path.AddCurve(points.data(),INT(points.size()),.54f);
    else path.AddLines(points.data(),INT(points.size()));
}
template<class F> void tips(Annotation const& a,F draw){
    if(a.tool!=Tool::arrow||a.points.size()<2)return;
    for(int end=0;end<2;++end){
        if(!(a.style.tips&(1<<end)))continue;
        auto pt=[&](size_t i){return a.points[end?a.points.size()-i-1:i];};
        auto b=pt(0),from=pt(a.points.size()-1);
        double want=a.style.width*4+8.;
        double angle=std::atan2(double(b.y-from.y),double(b.x-from.x)),length=std::min(want,std::hypot(double(b.x-from.x),double(b.y-from.y)));
        if(length>0)for(double delta:{-.55,.55})draw(b.x,b.y,b.x-length*std::cos(angle+delta),b.y-length*std::sin(angle+delta));
    }
}
// Multi-segment arrows follow the terminal tangent, even after a very short bend.
void arrow_heads(Gdiplus::GraphicsPath& heads,Annotation const& a){
    using namespace Gdiplus;
    for(int end=0;end<2;++end)if(auto head=line_head(a,end)){
        PointF v[]={head->tip,head->left,head->notch,head->right};
        heads.AddPolygon(v,4);
    }
}
RECT text_bounds(Annotation const& item);
void render_vector(Gdiplus::Graphics &graphics,Annotation const& item) {
    using namespace Gdiplus;if(item.points.empty()) return;
    if(item.tool==Tool::magnifier||item.tool==Tool::mosaic||item.tool==Tool::mosaic_brush||item.tool==Tool::select||item.tool==Tool::eraser||item.tool==Tool::sequence||item.tool==Tool::image_crop) return;
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);graphics.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);graphics.SetPixelOffsetMode(PixelOffsetModeHalf);
    Pen pen(color(item.style.color,item.tool==Tool::highlight?100:255),REAL(item.tool==Tool::highlight?item.style.width*3:item.style.width));pen.SetLineJoin(LineJoinRound);pen.SetStartCap(LineCapRound);pen.SetEndCap(LineCapRound);if(item.style.dashed) pen.SetDashStyle(DashStyleDash);
    SolidBrush brush(color(item.style.color));auto first=item.points.front(),last=item.points.back();RECT rect=item.tool==Tool::text?text_bounds(item):item.bounds();
    if(item.tool==Tool::text) { Font font(item.style.font.c_str(),REAL(item.style.font_size),(item.style.bold?FontStyleBold:0)|(item.style.italic?FontStyleItalic:0)|(item.style.underline?FontStyleUnderline:0),UnitPixel);RectF bounds{REAL(first.x),REAL(first.y),REAL(std::max(1L,rect.right-first.x)),REAL(std::max(1L,rect.bottom-first.y))};StringFormat format(StringFormatFlagsNoWrap);auto c=item.style.color;
        bool dark=GetRValue(c)*3+GetGValue(c)*6+GetBValue(c)<1280;
        auto contrast=dark?RGB(255,255,255):RGB(12,22,36);
        auto const& style=item.style;
        if(style.background&&style.back_opacity){
            auto r=rect;InflateRect(&r,style.back_padding,style.back_padding);
            GraphicsPath background;rounded_path(background,r,style.back_radius);
            SolidBrush bg(color(style.back_color<0?contrast:COLORREF(style.back_color),BYTE((style.back_opacity*255+50)/100)));
            graphics.FillPath(&bg,&background);
        }
        if(style.outline&&!item.text.empty()){
            // Stroke actual glyph contours. Translated copies of the text leave gaps at large widths.
            FontFamily family;GraphicsPath glyphs;
            if(font.GetFamily(&family)==Ok&&glyphs.AddString(item.text.c_str(),-1,&family,font.GetStyle(),
                REAL(style.font_size),bounds,&format)==Ok){
                Pen stroke(color(style.outline_color<0?contrast:COLORREF(style.outline_color)),
                           2.f*std::clamp(style.outline_width,1,20));
                stroke.SetLineJoin(LineJoinRound);
                graphics.DrawPath(&stroke,&glyphs);
            }
        }
        graphics.DrawString(item.text.c_str(),-1,&font,bounds,&format,&brush); }
    else if(item.tool==Tool::number) {
        auto badge=number_badge(item);GraphicsPath path;path.AddArc(badge.X,badge.Y,badge.Height,badge.Height,90,180);path.AddArc(badge.GetRight()-badge.Height,badge.Y,badge.Height,badge.Height,270,180);path.CloseFigure();graphics.FillPath(&brush,&path);
        Font font(item.style.numbering==4?L"Microsoft YaHei UI":L"Segoe UI",REAL(std::max(1L,std::lround(badge.Height*.56f))),FontStyleBold,UnitPixel);StringFormat format;format.SetAlignment(StringAlignmentCenter);format.SetLineAlignment(StringAlignmentCenter);
        double luminance=GetRValue(item.style.color)*.299+GetGValue(item.style.color)*.587+GetBValue(item.style.color)*.114;SolidBrush ink(luminance>150?Color(255,21,32,40):Color(255,255,255,255));auto label=badge_label(item.style.number,item.style.numbering);graphics.DrawString(label.c_str(),-1,&font,badge,&format,&ink);
    }else if(item.tool==Tool::rectangle||item.tool==Tool::ellipse) {
        GraphicsPath path;if(item.tool==Tool::ellipse) path.AddEllipse(RectF{REAL(rect.left),REAL(rect.top),REAL(rect.right-rect.left),REAL(rect.bottom-rect.top)});else rounded_path(path,rect,item.style.radius);if(item.style.filled){SolidBrush fill(color(item.style.color,80));graphics.FillPath(&fill,&path);}graphics.DrawPath(&pen,&path);
    }else if(item.tool==Tool::line||item.tool==Tool::arrow) {
        GraphicsPath path;make_line(path,item);
        if(item.style.path&&item.tool==Tool::arrow){
            if(item.style.tips&1)pen.SetStartCap(LineCapFlat);
            if(item.style.tips&2)pen.SetEndCap(LineCapFlat);
            graphics.DrawPath(&pen,&path);
            GraphicsPath heads(FillModeWinding);arrow_heads(heads,item);graphics.FillPath(&brush,&heads);
            return;
        }
        graphics.DrawPath(&pen,&path);
        Pen tip(color(item.style.color),REAL(item.style.width));tip.SetStartCap(LineCapRound);tip.SetEndCap(LineCapRound);
        tips(item,[&](double x,double y,double tx,double ty){graphics.DrawLine(&tip,REAL(x),REAL(y),REAL(tx),REAL(ty));});
    }else if(item.tool==Tool::highlight&&item.style.marker==2){
        SolidBrush tint(color(item.style.color,100));graphics.FillRectangle(&tint,INT(rect.left),INT(rect.top),INT(rect.right-rect.left),INT(rect.bottom-rect.top));
    }else if(item.tool==Tool::highlight&&item.style.marker==1){
        graphics.DrawLine(&pen,REAL(first.x),REAL(first.y),REAL(last.x),REAL(last.y));
    }else { if(item.points.size()==1) graphics.DrawEllipse(&pen,REAL(first.x),REAL(first.y),1.f,1.f);else { std::vector<PointF> points;points.reserve(item.points.size());for(auto const& point:item.points) points.emplace_back(REAL(point.x),REAL(point.y));graphics.DrawLines(&pen,points.data(),INT(points.size())); } }
    graphics.Flush(FlushIntentionSync);
}
// Limit the temporary surface regardless of screenshot dimensions. The circle
// reads from the already composited frame, never from the unmasked original.
static void magnify(HDC dc,Annotation const& item,std::vector<Annotation> const& marks){
    RECT r=item.bounds();const int w=r.right-r.left,h=r.bottom-r.top;
    if(w<3||h<3)return;
    const int z=std::clamp(item.style.zoom,2,5),sw=std::max(1,w/z),sh=std::max(1,h/z);
    if(uint64_t(sw)*sh>4*1024*1024)return;
    HDC from=CreateCompatibleDC(dc);if(!from)return;
    scope_exit close([&]{DeleteDC(from);});
    unique_gdi<HBITMAP> copy(CreateCompatibleBitmap(dc,sw,sh));
    if(!copy)return;
    auto old=SelectObject(from,copy.get());if(!old)return;
    scope_exit reset([&]{SelectObject(from,old);});
    int x=r.left+(w-sw)/2,y=r.top+(h-sh)/2;
    BITMAP src{};if(!GetObjectW(GetCurrentObject(dc,OBJ_BITMAP),sizeof src,&src))return;
    if(!PatBlt(from,0,0,sw,sh,BLACKNESS))return;
    RECT box{x,y,x+sw,y+sh},full{0,0,src.bmWidth,src.bmHeight},use{};
    if(!IntersectRect(&use,&box,&full)||!BitBlt(from,use.left-x,use.top-y,use.right-use.left,use.bottom-use.top,dc,use.left,use.top,SRCCOPY))return;
    // A later mask also protects the sampled copy. Mask on the small
    // scratch bitmap only, so the actual mark keeps its shape and pixel size.
    for(auto const& a:marks){
        if(a.tool!=Tool::mosaic&&a.tool!=Tool::mosaic_brush&&a.tool!=Tool::redaction)continue;
        auto b=a.bounds();RECT overlap{};if(!IntersectRect(&overlap,&box,&b))continue;
        unique_gdi<HRGN> hidden;
        if(a.tool==Tool::mosaic_brush)hidden=brush_region(dc,a);
        else hidden.reset(CreateRectRgn(b.left,b.top,b.right+1,b.bottom+1));
        if(!hidden||OffsetRgn(hidden.get(),-x,-y)==ERROR||!FillRgn(from,hidden.get(),HBRUSH(GetStockObject(BLACK_BRUSH))))return;
    }
    unique_gdi<HRGN> mask(CreateEllipticRgn(r.left,r.top,r.right,r.bottom));
    if(!mask||!SaveDC(dc))return;
    scope_exit restore([&]{RestoreDC(dc,-1);});
    if(ExtSelectClipRgn(dc,mask.get(),RGN_AND)==ERROR)return;
    SetStretchBltMode(dc,COLORONCOLOR);StretchBlt(dc,r.left,r.top,w,h,from,0,0,sw,sh,SRCCOPY);
    unique_gdi<HBRUSH> stroke(CreateSolidBrush(item.style.color));FrameRgn(dc,mask.get(),stroke.get(),3,3);
}
static bool multiply_marker(HDC dc,Annotation const& a){
    RECT r=a.bounds(),clip{};int pad=a.style.marker==2?0:a.style.width*2+2;
    InflateRect(&r,pad,pad);
    if(!GetClipBox(dc,&clip)||!IntersectRect(&r,&clip,&r))return true;
    constexpr int tile=256;
    BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),tile,-tile,1,32,BI_RGB,0,0,0,0,0};
    HDC temp=CreateCompatibleDC(dc);if(!temp)return false;
    scope_exit close([&]{DeleteDC(temp);});
    void* bits{};unique_gdi<HBITMAP> bmp(CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0));if(!bmp||!bits)return false;
    auto old=SelectObject(temp,bmp.get());if(!old)return false;scope_exit reset([&]{SelectObject(temp,old);});
    unique_gdi<HRGN> clip_region;
    if(a.style.marker==2)clip_region.reset(CreateRectRgn(r.left,r.top,r.right,r.bottom));
    else{auto stroke=a;stroke.style.width=std::min(160,stroke.style.width*3);clip_region=brush_region(dc,stroke);}
    if(!clip_region||!SaveDC(dc))return false;
    scope_exit restore([&]{RestoreDC(dc,-1);});
    if(ExtSelectClipRgn(dc,clip_region.get(),RGN_AND)==ERROR)return false;
    auto c=a.style.color;
    for(int y=r.top;y<r.bottom;y+=tile)for(int x=r.left;x<r.right;x+=tile){
        int w=std::min(tile,int(r.right-x)),h=std::min(tile,int(r.bottom-y));RECT part{x,y,x+w,y+h};
        if(!RectVisible(dc,&part))continue;
        if(!BitBlt(temp,0,0,w,h,dc,x,y,SRCCOPY))return false;
        GdiFlush();
        for(int j=0;j<h;++j){
            auto px=static_cast<BYTE*>(bits)+j*tile*4;
            for(int i=0;i<w;++i,px+=4){
                px[0]=BYTE(px[0]*(255+GetBValue(c))/510);
                px[1]=BYTE(px[1]*(255+GetGValue(c))/510);
                px[2]=BYTE(px[2]*(255+GetRValue(c))/510);
            }
        }
        BitBlt(dc,x,y,w,h,temp,0,0,SRCCOPY);
    }
    return true;
}
void render_item(HDC dc,Annotation const& item) {
    if(item.tool==Tool::highlight&&item.style.multiply&&multiply_marker(dc,item))return;
    RECT bounds{};if(GetClipBox(dc,&bounds)<=NULLREGION)return;
    Gdiplus::Graphics graphics(dc);
    graphics.SetClip(Gdiplus::Rect(INT(bounds.left),INT(bounds.top),INT(bounds.right-bounds.left),INT(bounds.bottom-bounds.top)));
    render_vector(graphics,item);
}
RECT text_bounds(Annotation const& item){
    using namespace Gdiplus;if(item.points.empty())return {};auto point=item.points.front();static GdiPlus runtime;if(!runtime.token)return {point.x,point.y,point.x+1,point.y+item.style.font_size+2};Bitmap canvas(1,1);Graphics graphics(&canvas);Font font(item.style.font.c_str(),REAL(item.style.font_size),(item.style.bold?FontStyleBold:0)|(item.style.italic?FontStyleItalic:0)|(item.style.underline?FontStyleUnderline:0),UnitPixel);StringFormat format(StringFormatFlagsNoWrap|StringFormatFlagsMeasureTrailingSpaces);RectF measured{};if(graphics.MeasureString(item.text.c_str(),int(item.text.size()),&font,RectF(0,0,16384,16384),&format,&measured)!=Ok)return {point.x,point.y,point.x+1,point.y+item.style.font_size+2};return {point.x,point.y,point.x+LONG(std::ceil(measured.Width))+4,point.y+LONG(std::ceil(measured.Height))+2};
}
bool annotation_hit(Annotation const& item,POINT point,double margin){
    using namespace Gdiplus;if(item.points.empty())return false;auto first=item.points.front(),last=item.points.back();auto rect=item.bounds();
    if(item.tool==Tool::spotlight||(item.tool==Tool::highlight&&item.style.marker==2))return PtInRect(&rect,point)!=FALSE;
    if(item.tool==Tool::magnifier){
        GraphicsPath circle;circle.AddEllipse(INT(rect.left),INT(rect.top),INT(rect.right-rect.left),INT(rect.bottom-rect.top));return circle.IsVisible(INT(point.x),INT(point.y));
    }
    if(item.tool==Tool::text||item.tool==Tool::number){int pad=int(std::ceil(margin));InflateRect(&rect,pad,pad);return PtInRect(&rect,point)!=FALSE;}
    double radius=std::max(margin,item.style.width*(item.tool==Tool::highlight?1.5:.5)+margin*.5);
    if(item.tool==Tool::rectangle||item.tool==Tool::ellipse||item.tool==Tool::mosaic){GraphicsPath path;if(item.tool==Tool::ellipse)path.AddEllipse(RectF(REAL(rect.left),REAL(rect.top),REAL(rect.right-rect.left),REAL(rect.bottom-rect.top)));else rounded_path(path,rect,item.style.radius);if(item.tool==Tool::mosaic)return path.IsVisible(INT(point.x),INT(point.y));Pen pen(Color(255,255,255,255),REAL(radius*2));pen.SetLineJoin(LineJoinRound);return (item.style.filled&&path.IsVisible(INT(point.x),INT(point.y)))||path.IsOutlineVisible(INT(point.x),INT(point.y),&pen);}
    if(item.tool==Tool::mosaic_brush)return brush_contains(item,point);
    auto segment_hit=[&](double ax,double ay,double bx,double by){double dx=bx-ax,dy=by-ay,length=dx*dx+dy*dy,t=length?std::clamp(((point.x-ax)*dx+(point.y-ay)*dy)/length,0.,1.):0.;return std::hypot(point.x-ax-t*dx,point.y-ay-t*dy)<=radius;};
    if((item.tool==Tool::arrow||item.tool==Tool::line)&&item.points.size()>1){
        bool hit=false;
        if(item.style.path&&item.tool==Tool::arrow){
            GraphicsPath heads(FillModeWinding);arrow_heads(heads,item);
            Pen halo(Color(255,0,0,0),REAL(std::max(1.,margin*2)));
            hit=heads.IsVisible(INT(point.x),INT(point.y))||heads.IsOutlineVisible(INT(point.x),INT(point.y),&halo);
        }else tips(item,[&](auto... args){hit|=segment_hit(args...);});
        if(hit)return true;
        if(!item.style.path)return segment_hit(first.x,first.y,last.x,last.y);
        GraphicsPath path;make_line(path,item);Pen pen(Color(255,0,0,0),REAL(2*radius));
        pen.SetLineJoin(LineJoinRound);return path.IsOutlineVisible(INT(point.x),INT(point.y),&pen);
    }
    if(item.points.size()==1)return segment_hit(first.x,first.y,first.x,first.y);for(size_t n=1;n<item.points.size();++n)if(segment_hit(item.points[n-1].x,item.points[n-1].y,item.points[n].x,item.points[n].y))return true;return false;
}
}
void preview_path(HDC dc,RECT area,RECT source,Annotation const& path,size_t fixed){
    using namespace Gdiplus;
    static GdiPlus runtime;
    if(!runtime.token||source.right<=source.left||source.bottom<=source.top)return;
    Graphics g(dc);
    g.SetClip(Rect(INT(area.left),INT(area.top),INT(area.right-area.left),INT(area.bottom-area.top)),CombineModeIntersect);
    float sx=float(area.right-area.left)/(source.right-source.left),sy=float(area.bottom-area.top)/(source.bottom-source.top);
    g.TranslateTransform(REAL(area.left),REAL(area.top));g.ScaleTransform(sx,sy);
    g.TranslateTransform(-REAL(source.left),-REAL(source.top));
    if(path.points.size()>=2)render_vector(g,path);
    g.ResetTransform();g.SetSmoothingMode(SmoothingModeAntiAlias);
    SolidBrush fill(Color(255,33,114,232));Pen outline(Color(255,255,255,255),1.5f);
    for(size_t i=0;i<std::min(fixed,path.points.size());++i){
        auto pt=path.points[i];
        float x=area.left+(pt.x-source.left+.5f)*sx,y=area.top+(pt.y-source.top+.5f)*sy;
        g.FillEllipse(&fill,x-3.5f,y-3.5f,7.f,7.f);g.DrawEllipse(&outline,x-3.5f,y-3.5f,7.f,7.f);
    }
}
RECT Annotation::bounds() const {
    if(points.empty()) return {};RECT result{points.front().x,points.front().y,points.front().x+1,points.front().y+1};for(auto const& point:points) { result.left=std::min(result.left,point.x);result.top=std::min(result.top,point.y);result.right=std::max(result.right,point.x);result.bottom=std::max(result.bottom,point.y); }
    if(tool==Tool::text){
        auto r=text_bounds(*this);
        auto pad=style.text_margin();
        InflateRect(&r,pad,pad);return r;
    }
    if(tool==Tool::number){auto badge=number_badge(*this);result={LONG(std::floor(badge.X)),LONG(std::floor(badge.Y)),LONG(std::ceil(badge.GetRight())),LONG(std::ceil(badge.GetBottom()))};}
    if(tool==Tool::mosaic_brush||(tool==Tool::eraser&&!style.box_erase)) InflateRect(&result,std::max(1,(style.width+1)/2),std::max(1,(style.width+1)/2));return result;
}
void Annotation::translate(int x,int y) { for(auto &point:points) { point.x+=x;point.y+=y; } }
unique_gdi<HBITMAP> crop(HBITMAP source,RECT bounds) {
    int width=bounds.right-bounds.left,height=bounds.bottom-bounds.top;if(!source||width<=0||height<=0||uint64_t(width)*height>64*1024*1024) return {};
    HDC screen=GetDC(nullptr);if(!screen) return {};scope_exit release([&]{ReleaseDC(nullptr,screen);});HDC src=CreateCompatibleDC(screen),dst=CreateCompatibleDC(screen);scope_exit close([&]{if(src) DeleteDC(src);if(dst) DeleteDC(dst);});if(!src||!dst) return {};
    unique_gdi<HBITMAP> bitmap(CreateCompatibleBitmap(screen,width,height));if(!bitmap) return {};auto a=SelectObject(src,source),b=SelectObject(dst,bitmap.get());BOOL ok=BitBlt(dst,0,0,width,height,src,bounds.left,bounds.top,SRCCOPY);SelectObject(src,a);SelectObject(dst,b);if(!ok) return {};return bitmap;
}
unique_gdi<HBITMAP> overlay(int width,int height,std::vector<Annotation> const& items) {
    if(width<1||height<1||uint64_t(width)*height>32*1024*1024) return {};static GdiPlus runtime;if(!runtime.token) return {};
    BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB,0,0,0,0,0};void* pixels=nullptr;unique_gdi<HBITMAP> bitmap(CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&pixels,nullptr,0));if(!bitmap) return {};memset(pixels,0,size_t(width)*height*4);
    Gdiplus::Bitmap target(width,height,width*4,PixelFormat32bppPARGB,static_cast<BYTE*>(pixels));Gdiplus::Graphics graphics(&target);for(auto const& item:items){if(item.tool==Tool::eraser){graphics.Flush(Gdiplus::FlushIntentionSync);if(!erase_alpha(pixels,width,height,item))return {};}else render_vector(graphics,item);}graphics.Flush(Gdiplus::FlushIntentionSync);return bitmap;
}
Document::Document(HBITMAP source):original_(source) { BITMAP bitmap{};if(source&&GetObjectW(source,sizeof bitmap,&bitmap)) { width=bitmap.bmWidth;height=bitmap.bmHeight; } }
namespace {size_t snapshot_bytes(std::vector<Annotation> const& snapshot){size_t bytes=256+snapshot.capacity()*sizeof(Annotation);for(auto const& item:snapshot)bytes+=item.points.capacity()*sizeof(POINT)+(item.text.capacity()+item.style.font.capacity()+2)*sizeof(wchar_t);return bytes;}}
size_t Document::history_bytes() const{size_t total=0;for(auto const& entry:history_)total+=snapshot_bytes(entry);for(auto const& entry:future_)total+=snapshot_bytes(entry);return total;}
void Document::trim_history(){while(history_.size()>24)history_.pop_front();while(future_.size()>24)future_.pop_front();size_t total=history_bytes();while(total>8*1024*1024&&(!history_.empty()||!future_.empty())){auto& queue=!history_.empty()?history_:future_;total-=snapshot_bytes(queue.front());queue.pop_front();}}
void Document::checkpoint(){finish_edit();pending_before_=items;changed();}
void Document::finish_edit(){if(!pending_before_)return;if(*pending_before_!=items){history_.push_back(std::move(*pending_before_));future_.clear();}pending_before_.reset();trim_history();}
bool Document::undo() {finish_edit();if(history_.empty()) return false;future_.push_back(items);items=std::move(history_.back());history_.pop_back();trim_history();changed();return true; }
bool Document::redo() {finish_edit();if(future_.empty()) return false;history_.push_back(items);items=std::move(future_.back());future_.pop_back();trim_history();changed();return true; }
// Privacy blocks are composited last, including during an incremental eraser stroke.
static bool cover_private(HDC dc,std::vector<Annotation> const& items){
    for(auto const& a:items)if(a.tool==Tool::redaction){
        auto r=a.bounds();if(!PatBlt(dc,r.left,r.top,r.right-r.left,r.bottom-r.top,BLACKNESS))return false;
    }
    return true;
}
// One mask for all holes. Draw the tiled text in document space, then cover
// private regions last. No screen-sized intermediate alpha bitmap is needed.
static bool effects(HDC dc,int width,int height,std::vector<Annotation> const& items,RECT area){
    using namespace Gdiplus;
    int strength=0;Annotation const* mark=nullptr;
    for(auto const& item:items){
        if(item.tool==Tool::spotlight)strength=item.style.opacity;
        if(item.tool==Tool::watermark)mark=&item;
    }
    if(!strength&&!mark)return true;
    Graphics g(dc);
    Rect clip(int(area.left),int(area.top),int(area.right-area.left),int(area.bottom-area.top));
    if(g.SetClip(clip)!=Ok)return false;
    if(strength){
        Region dim(clip);
        for(auto const& spot:items)if(spot.tool==Tool::spotlight){
            auto r=spot.bounds();
            if(dim.Exclude(Rect(int(r.left),int(r.top),int(r.right-r.left),int(r.bottom-r.top)))!=Ok)return false;
        }
        SolidBrush shade(Color(BYTE(std::clamp(strength,1,95)*255/100),7,12,22));
        if(g.FillRegion(&shade,&dim)!=Ok)return false;
    }
    if(!mark||mark->text.empty())return true;
    RECT view{0,0,width,height};
    for(auto it=items.rbegin();it!=items.rend();++it){
        if(it->tool!=Tool::image_crop||it->points.size()!=2)continue;
        RECT box{it->points[0].x,it->points[0].y,it->points[1].x,it->points[1].y},piece{};
        if(IntersectRect(&piece,&view,&box))view=piece;
        break;
    }
    width=view.right-view.left;height=view.bottom-view.top;
    if(g.SetClip(Rect(INT(view.left),INT(view.top),width,height),CombineModeIntersect)!=Ok)return false;
    auto const& s=mark->style;
    int size=s.watermark_pixels?std::clamp(s.watermark_pixels,8,160):std::clamp(std::min(width,height)/22,12,36);
    Font requested(s.font.c_str(),REAL(size),FontStyleRegular,UnitPixel);
    Font fallback(L"Microsoft YaHei UI",REAL(size),FontStyleRegular,UnitPixel);
    const auto* font=requested.GetLastStatus()==Ok?&requested:&fallback;
    StringFormat fmt(StringFormatFlagsNoWrap);fmt.SetAlignment(StringAlignmentCenter);fmt.SetLineAlignment(StringAlignmentCenter);
    int alpha=std::clamp(s.opacity,5,100)*255/100;
    SolidBrush ink(color(s.color,BYTE(alpha)));
    const bool dark=GetRValue(s.color)*3+GetGValue(s.color)*6+GetBValue(s.color)<1280;
    SolidBrush stroke(color(dark?RGB(255,255,255):RGB(12,20,31),BYTE(alpha)));
    RectF bounds{};int len=int(std::min<size_t>(64,mark->text.size()));
    if(g.MeasureString(mark->text.c_str(),len,font,PointF(0,0),&fmt,&bounds)!=Ok)return false;
    const bool tiled=s.watermark_position==0;
    int cols=tiled?std::clamp(int(width/(bounds.Width+size*3)),1,12):1;
    int rows=tiled?std::clamp(height/(size*6),1,48):1;
    float pad=tiled?0.f:std::min(24.f,float(std::min(width,height))*.055f);
    float outline=s.outline?float(std::clamp(size/17,1,4)):0.f;
    float w=bounds.Width+4+outline*2,h=bounds.Height+4+outline*2;
    float fit=std::min({1.f,(width-2*pad)/cols/(w+(tiled?.17f*h:0)),(height-2*pad)/rows/(h+(tiled?.17f*w:0))});
    for(int j=0;j<rows;++j)for(int i=0;i<cols;++i){
        float cx=(i+.5f)*width/cols,cy=(j+.5f)*height/rows;
        auto x=pad+w*fit/2,y=pad+h*fit/2;
        switch(s.watermark_position){
        case 1:cx=width-x;cy=height-y;break;
        case 2:cx=x;cy=height-y;break;
        case 3:cx=width-x;cy=y;break;
        case 4:cx=x;cy=y;break;
        case 5:cy=y;break;
        case 6:cy=height-y;break;
        default:break;
        }
        cx+=view.left;cy+=view.top;
        float rx=(w+.2f*h)*fit*.5f+size,ry=(h+.2f*w)*fit*.5f+size;
        if(cx+rx<area.left||cx-rx>area.right||cy+ry<area.top||cy-ry>area.bottom)continue;
        g.ResetTransform();g.TranslateTransform(cx,cy);
        if(tiled)g.RotateTransform(-9);
        g.ScaleTransform(fit,fit);
        if(s.outline){
            for(auto d:{PointF(-outline,0),PointF(outline,0),PointF(0,outline),PointF(0,-outline)})
                if(g.DrawString(mark->text.c_str(),len,font,d,&fmt,&stroke)!=Ok)return false;
        }
        if(g.DrawString(mark->text.c_str(),len,font,PointF(0,0),&fmt,&ink)!=Ok)return false;
    }
    return true;
}
std::unique_ptr<Document> Document::flattened(COLORREF background)const{
    if(!transparent_png||!original_||width<=0||height<=0||uint64_t(width)*height>64*1024*1024)return {};
    auto src=CreateCompatibleDC(nullptr),dst=CreateCompatibleDC(nullptr);
    scope_exit close([&]{if(src)DeleteDC(src);if(dst)DeleteDC(dst);});
    if(!src||!dst||!SelectObject(src,original_.get()))return {};
    BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB,0,0,0,0,0};
    void* data=nullptr;unique_gdi<HBITMAP> flat(CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&data,nullptr,0));
    if(!flat)return {};
    auto old=SelectObject(dst,flat.get());if(!old)return {};
    RECT full{0,0,width,height};unique_gdi<HBRUSH> brush(CreateSolidBrush(background));
    bool ok=brush&&FillRect(dst,&full,brush.get())&&AlphaBlend(dst,0,0,width,height,src,0,0,width,height,{AC_SRC_OVER,0,255,AC_SRC_ALPHA});
    SelectObject(dst,old);if(!ok)return {};
    auto result=std::make_unique<Document>(flat.get());flat.release();
    result->items=items;return result;
}
// Only a change to a spotlight rectangle can reuse the rest of a frame.
 // Other tools can sample background pixels outside the changed rectangle.
bool Document::spotlight_moved(RECT before,RECT after){
    RECT full{0,0,width,height},box{},affected{};UnionRect(&box,&before,&after);
    if(!composite_||render_skip_!=-1||(dirty_&&IsRectEmpty(&damage_))||
       !IntersectRect(&affected,&full,&box)||std::any_of(items.begin(),items.end(),[](auto const& a){
           return a.tool!=Tool::spotlight&&a.tool!=Tool::redaction&&a.tool!=Tool::watermark;
       })){
        changed();return false;
    }
    ocr_ticket=0;dirty_=true;
    RECT combined{};UnionRect(&combined,&damage_,&affected);damage_=combined;
    return true;
}
// A single moving lens samples only the centre of its own bounds. Expand
// the repair area to include pixelation sources to avoid resampling a stale
// tile. Multiple lenses can sample one another, so use the normal full pass.
bool Document::lens_moved(RECT before,RECT after){
    if(!composite_||render_skip_!=-1||(dirty_&&IsRectEmpty(&damage_))||
       std::count_if(items.begin(),items.end(),[](auto const& a){return a.tool==Tool::magnifier;})!=1){
        changed();return false;
    }
    RECT full{0,0,width,height},box{},affected{};
    UnionRect(&box,&before,&after);InflateRect(&box,4,4);
    if(!IntersectRect(&affected,&full,&box)){changed();return false;}
    for(auto const& a:items)if(a.tool==Tool::mosaic||a.tool==Tool::mosaic_brush){
        auto region=a.bounds();RECT inside{};
        if(IntersectRect(&inside,&full,&region))UnionRect(&affected,&affected,&inside);
    }
    ocr_ticket=0;dirty_=true;UnionRect(&damage_,&damage_,&affected);
    return true;
}
HBITMAP Document::render(int skip) {
    if(items.empty()) {dirty_=false;composite_.reset();return original_.get();}
    static GdiPlus runtime;if(!runtime.token)return nullptr;
    if(!dirty_&&composite_&&render_skip_==skip)return composite_.get();
    RECT damage=std::exchange(damage_,RECT{});
    RECT area=(skip==-1&&!IsRectEmpty(&damage)&&composite_)?damage:RECT{0,0,width,height};
    dirty_=true;
    if(!composite_)composite_=crop(original_.get(),RECT{0,0,width,height});
    if(!composite_)return nullptr;
    HDC dc=CreateCompatibleDC(nullptr),source=CreateCompatibleDC(nullptr);
    scope_exit close([&]{if(dc)DeleteDC(dc);if(source)DeleteDC(source);});
    if(!dc||!source)return nullptr;
    if(!SelectObject(dc,composite_.get())||!SelectObject(source,original_.get())||
       !BitBlt(dc,area.left,area.top,area.right-area.left,area.bottom-area.top,source,area.left,area.top,SRCCOPY))return nullptr;
    if(!IsRectEmpty(&damage)&&skip==-1&&IntersectClipRect(dc,area.left,area.top,area.right,area.bottom)==ERROR)return nullptr;
    for(size_t n=0;n<items.size();++n){
        if(int(n)==skip)continue;
        auto const& item=items[n];
        if(item.tool==Tool::magnifier){
            if(!cover_private(dc,items))return nullptr;
            magnify(dc,item,items);continue;
        }
        if(item.tool==Tool::mosaic||item.tool==Tool::mosaic_brush){
            if(!mosaic(dc,item))return nullptr;
            continue;
        }
        if(item.tool==Tool::eraser)erase_pixels(dc,source,item);
        else if(item.tool!=Tool::redaction&&item.tool!=Tool::spotlight&&item.tool!=Tool::watermark)render_item(dc,item);
    }
    if(!effects(dc,width,height,items,area)||!cover_private(dc,items))return nullptr;
    dirty_=false;render_skip_=skip;return composite_.get();
}
bool Document::begin_erase(POINT point,int diameter){
    if(items.empty()||items.size()>=256)return false;render();if(!composite_||dirty_)return false;checkpoint();Annotation stroke;stroke.tool=Tool::eraser;stroke.style.width=std::clamp(diameter,1,160);stroke.points.push_back(point);items.push_back(std::move(stroke));dirty_=false;
    if(std::any_of(items.begin(),items.end(),[](auto const& a){return a.tool==Tool::watermark||a.tool==Tool::spotlight;})){dirty_=true;return true;}
    HDC dc=CreateCompatibleDC(nullptr),source=CreateCompatibleDC(nullptr);if(!dc||!source){if(dc)DeleteDC(dc);if(source)DeleteDC(source);dirty_=true;return true;}auto a=SelectObject(dc,composite_.get()),b=SelectObject(source,original_.get());erase_pixels(dc,source,items.back());if(!a||!b||!cover_private(dc,items))dirty_=true;SelectObject(dc,a);SelectObject(source,b);DeleteDC(dc);DeleteDC(source);return true;
}
bool Document::extend_erase(POINT point){
    if(items.empty()||items.back().tool!=Tool::eraser||items.back().points.empty())return false;auto& stroke=items.back();auto before=stroke.points.back();if(before.x==point.x&&before.y==point.y)return false;if(stroke.points.size()>=4096)return false;stroke.points.push_back(point);
    if(dirty_||!composite_||std::any_of(items.begin(),items.end(),[](auto const& a){return a.tool==Tool::watermark||a.tool==Tool::spotlight;})){dirty_=true;return true;}Annotation segment;segment.tool=Tool::eraser;segment.style.width=stroke.style.width;segment.points={before,point};HDC dc=CreateCompatibleDC(nullptr),source=CreateCompatibleDC(nullptr);if(!dc||!source){if(dc)DeleteDC(dc);if(source)DeleteDC(source);dirty_=true;return true;}auto a=SelectObject(dc,composite_.get()),b=SelectObject(source,original_.get());erase_pixels(dc,source,segment);if(!a||!b||!cover_private(dc,items))dirty_=true;SelectObject(dc,a);SelectObject(source,b);DeleteDC(dc);DeleteDC(source);return true;
}
int Document::hit(POINT point,double margin,bool include_mosaic,int skip) const {static GdiPlus runtime;if(!runtime.token)return -1;for(size_t n=items.size();n>0;--n){if(int(n-1)==skip)continue;auto const& item=items[n-1];if(item.tool==Tool::sequence||item.tool==Tool::image_crop||item.tool==Tool::redaction||item.tool==Tool::watermark)continue;if(item.tool==Tool::eraser){if(brush_contains(item,point))return -1;continue;}if(!include_mosaic&&(item.tool==Tool::mosaic||item.tool==Tool::mosaic_brush))continue;if(annotation_hit(item,point,std::max(0.,margin)))return int(n-1);}return -1;}
bool annotation_tests() {
    if(badge_label(0,0)!=L"1"||badge_label(9999,0)!=L"9999"||badge_label(1994,1)!=L"MCMXCIV"||
       badge_label(26,2)!=L"z"||badge_label(27,2)!=L"aa"||badge_label(703,3)!=L"AAA"||
       badge_label(10,4)!=L"十"||badge_label(1050,4)!=L"一千零五十"||badge_label(1001,4)!=L"一千零一")return false;
    HDC screen=GetDC(nullptr);unique_gdi<HBITMAP> source(CreateCompatibleBitmap(screen,160,120));ReleaseDC(nullptr,screen);if(!source) return false;HDC dc=CreateCompatibleDC(nullptr);auto old=SelectObject(dc,source.get());RECT area{0,0,160,120};FillRect(dc,&area,static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));SelectObject(dc,old);DeleteDC(dc);
    auto raw=crop(source.get(),area);if(!raw)return false;
    Document doc(source.release());doc.checkpoint();Annotation rect;rect.tool=Tool::rectangle;rect.points={{10,10},{80,80}};rect.style.filled=true;rect.style.color=RGB(255,0,0);doc.items.push_back(rect);auto bitmap=doc.render();dc=CreateCompatibleDC(nullptr);old=SelectObject(dc,bitmap);COLORREF value=GetPixel(dc,30,30);SelectObject(dc,old);DeleteDC(dc);if(GetRValue(value)!=255||std::abs(int(GetGValue(value))-175)>1||std::abs(int(GetBValue(value))-175)>1||doc.hit({30,30})!=0) return false;
    {
        auto read_pixel=[](HBITMAP bm,int x,int y){
            if(!bm)return COLORREF(CLR_INVALID);
            auto ctx=CreateCompatibleDC(nullptr);auto saved=SelectObject(ctx,bm);
            auto c=GetPixel(ctx,x,y);SelectObject(ctx,saved);DeleteDC(ctx);return c;
        };
        Document sample(raw.release());Annotation lens,mask;
        lens.tool=Tool::magnifier;lens.points={{10,10},{110,110}};lens.style.zoom=2;
        mask.tool=Tool::mosaic;mask.points={{70,54},{78,65}};mask.style.solid_mask=true;
        sample.items={lens,mask};sample.changed();
        if(read_pixel(sample.render(),86,60)!=RGB(0,0,0)||read_pixel(sample.render(),40,60)!=RGB(255,255,255))return false;
        Annotation erase;erase.tool=Tool::eraser;erase.style.box_erase=true;erase.points={{25,25},{45,45}};
        sample.items={rect,erase};sample.changed();
        if(read_pixel(sample.render(),30,30)!=RGB(255,255,255)||read_pixel(sample.render(),55,55)==RGB(255,255,255))return false;
        Annotation tint=rect;tint.tool=Tool::highlight;tint.style.marker=2;tint.style.multiply=true;
        sample.items={tint};sample.changed();
        if(read_pixel(sample.render(),25,25)!=RGB(255,127,127))return false;
        Annotation curve;curve.tool=Tool::arrow;curve.points={{10,90},{65,22},{125,75}};curve.style.path=2;curve.style.tips=3;
        sample.items={curve};sample.changed();
        if(!sample.render()||sample.hit({65,22})!=0||sample.hit({65,82})!=-1)return false;
        curve.points={{12,88},{64,51},{139,51}};curve.style.width=10;curve.style.tips=2;
        for(int path:{1,2}){
            curve.style.path=path;sample.items={curve};sample.changed();
            auto arrow=sample.render();if(!arrow||sample.hit({139,51},1)!=0)return false;
            if(read_pixel(arrow,136,47)!=RGB(255,255,255)||read_pixel(arrow,125,51)==RGB(255,255,255))return false;
        }
        Annotation label;label.tool=Tool::text;label.text=L"Ab";label.points={{38,32}};
        auto& style=label.style;style.background=true;style.back_opacity=100;
        style.back_padding=12;style.back_radius=12;style.back_color=RGB(10,121,208);
        style.outline=true;style.outline_width=4;style.outline_color=RGB(236,0,0);style.color=RGB(0,0,0);
        sample.items={label};sample.changed();auto image=sample.render();
        if(read_pixel(image,27,21)!=RGB(255,255,255)||read_pixel(image,49,23)!=COLORREF(style.back_color)||
           sample.hit({29,42},0)!=0||read_pixel(image,25,42)!=RGB(255,255,255))return false;
        bool red=false;
        for(int y=32;y<65&&!red;++y)for(int x=32;x<85&&!red;++x)red=read_pixel(image,x,y)==COLORREF(style.outline_color);
        if(!red)return false;
        sample.items.front().style.back_opacity=0;sample.changed();
        if(read_pixel(sample.render(),49,23)!=RGB(255,255,255))return false;
    }
    doc.items[0].translate(20,0);doc.changed();if(doc.hit({15,15})!=-1||!doc.undo()||!doc.items.empty()) return false;
    {Document guard(crop(doc.render(),{0,0,80,80}).release());guard.checkpoint();
    Annotation block;block.tool=Tool::redaction;block.points={{10,10},{50,50}};guard.items.push_back(block);
    guard.changed();guard.finish_edit();if(!guard.begin_erase({20,20},15)||!guard.extend_erase({25,25}))return false;
    auto check=CreateCompatibleDC(nullptr);auto prior=SelectObject(check,guard.render());auto pixel=GetPixel(check,22,22);
    auto outside=GetPixel(check,55,55);SelectObject(check,prior);DeleteDC(check);
    if(pixel!=RGB(0,0,0)||outside!=RGB(255,255,255)||!guard.undo()||!guard.undo()||!guard.items.empty())return false;}
    Annotation text;text.tool=Tool::text;text.text=L"中文\ntext";text.points={{10,10}};if(text.bounds().bottom<=text.bounds().top+24) return false;
    // Redo restores the complete annotation state, and a new edit branches history.
    if(doc.can_undo()||!doc.can_redo()||!doc.redo()||doc.items.size()!=1||doc.items[0].points[0].x!=30) return false;
    if(!doc.can_undo()||doc.can_redo()||!doc.undo()) return false;
    doc.checkpoint();doc.items.push_back(text);doc.changed();if(doc.can_redo()||doc.redo()) return false;
    if(!doc.undo()||!doc.items.empty()||!doc.redo()||doc.items[0].text!=text.text) return false;
    Document bounded(nullptr);for(int n=0;n<30;++n) { bounded.checkpoint();rect.style.number=n;bounded.items={rect}; }
    int undos=0;while(bounded.undo()) ++undos;if(undos!=24||bounded.items[0].style.number!=5) return false;
    int redos=0;while(bounded.redo()) ++redos;if(redos!=24||bounded.items[0].style.number!=29) return false;
    if(!bounded.undo()) return false;bounded.checkpoint();bounded.items.clear();if(bounded.can_redo()||bounded.redo()) return false;

    // Pixel size is independent of brush width. Render a nonuniform image so this
    // checks the actual raster output rather than just the stored style fields.
    screen=GetDC(nullptr);unique_gdi<HBITMAP> pattern(CreateCompatibleBitmap(screen,96,64));ReleaseDC(nullptr,screen);if(!pattern) return false;
    dc=CreateCompatibleDC(nullptr);if(!dc) return false;old=SelectObject(dc,pattern.get());
    for(int y=0;y<64;++y) for(int x=0;x<96;++x) SetPixelV(dc,x,y,RGB((x*3)%256,(y*4)%256,((x+y)*7)%256));
    SelectObject(dc,old);DeleteDC(dc);
    auto pixels=[&](int width,int block) {
        auto bitmap=crop(pattern.get(),RECT{0,0,96,64});std::vector<COLORREF> values;if(!bitmap) return values;
        Document image(bitmap.release());Annotation mosaic_item;mosaic_item.tool=Tool::mosaic;mosaic_item.points={{0,0},{96,64}};mosaic_item.style.width=width;mosaic_item.style.block_size=block;image.items.push_back(mosaic_item);
        HDC rendered=CreateCompatibleDC(nullptr);if(!rendered) return values;auto previous=SelectObject(rendered,image.render());
        for(int y=3;y<64;y+=5) for(int x=3;x<96;x+=5) values.push_back(GetPixel(rendered,x,y));
        SelectObject(rendered,previous);DeleteDC(rendered);return values;
    };
    auto fine=pixels(3,8),wide=pixels(30,8),coarse=pixels(3,32);if(fine.empty()||fine!=wide||fine==coarse) return false;
    Annotation stroke;stroke.tool=Tool::mosaic_brush;stroke.points={{40,30}};stroke.style.width=24;stroke.style.block_size=64;
    auto brush_bounds=stroke.bounds();if(brush_bounds.left!=28||brush_bounds.top!=18||brush_bounds.right!=53||brush_bounds.bottom!=43) return false;
    stroke.style.block_size=6;auto small_blocks=stroke.bounds();if(!EqualRect(&brush_bounds,&small_blocks)) return false;
    // An isolated eraser must never paint over a recording's transparent layer.
    stroke.tool=Tool::eraser;auto transparent=overlay(80,60,{stroke});BITMAP info{};if(!transparent||!GetObjectW(transparent.get(),sizeof info,&info)||!info.bmBits) return false;
    auto data=static_cast<BYTE const*>(info.bmBits);for(int n=0;n<80*60;++n) if(data[n*4+3]) return false;
    return true;
}
bool eraser_tests(){
    constexpr int width=180,height=120;BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB,0,0,0,0,0};void* raw{};unique_gdi<HBITMAP> base(CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&raw,nullptr,0));if(!base)return false;
    auto data=static_cast<DWORD*>(raw);for(int y=0;y<height;++y)for(int x=0;x<width;++x)data[y*width+x]=DWORD((x*5)%256)<<16|DWORD((y*7)%256)<<8|DWORD((x+y)*3%256);
    auto pixels=[](HBITMAP image){BITMAP b{};GetObjectW(image,sizeof b,&b);std::vector<COLORREF> result;HDC dc=CreateCompatibleDC(nullptr);auto old=SelectObject(dc,image);for(int y=0;y<b.bmHeight;++y)for(int x=0;x<b.bmWidth;++x)result.push_back(GetPixel(dc,x,y));SelectObject(dc,old);DeleteDC(dc);return result;};
    auto background=pixels(base.get());
    for(auto tool:{Tool::pen,Tool::arrow,Tool::text,Tool::rectangle,Tool::number,Tool::mosaic,Tool::mosaic_brush}){
        Document doc(crop(base.get(),{0,0,width,height}).release());Annotation item;item.tool=tool;item.style.width=30;item.style.font_size=60;item.style.filled=true;item.style.color=RGB(230,14,25);item.style.block_size=24;item.style.radius=18;item.text=L"MMMM";item.points=tool==Tool::text?std::vector<POINT>{{12,16}}:tool==Tool::number?std::vector<POINT>{{80,60}}:std::vector<POINT>{{15,20},{150,90}};doc.items={item};
        auto before=pixels(doc.render());auto cache=doc.render();if(before==background||!doc.begin_erase({60,0},18)||!doc.extend_erase({60,119})||doc.render()!=cache)return false;auto after=pixels(doc.render());if(doc.items.size()!=2||doc.items.back().tool!=Tool::eraser)return false;int removed=0,retained=0;
        for(int y=0;y<height;++y)for(int x=0;x<width;++x){auto index=size_t(y*width+x);if(x>=54&&x<=66){if(after[index]!=background[index])return false;if(before[index]!=background[index])++removed;}if(x<45||x>76){if(after[index]!=before[index])return false;if(after[index]!=background[index])++retained;}}
        if(!removed||!retained||!doc.undo()||pixels(doc.render())!=before||!doc.redo()||pixels(doc.render())!=after)return false;
        doc.checkpoint();Annotation later;later.tool=Tool::line;later.points={{25,60},{120,60}};later.style.width=5;later.style.color=RGB(11,240,19);doc.items.push_back(later);doc.changed();auto drawn=pixels(doc.render());if(drawn[60*width+60]!=later.style.color||doc.can_redo())return false;
        // Video export must clear only earlier annotations, and later drawing
        // is allowed over erased pixels. Mosaic is intentionally image-only.
        if(tool!=Tool::mosaic&&tool!=Tool::mosaic_brush){auto layer=overlay(width,height,{item,doc.items[1]});BITMAP b{};if(!layer||!GetObjectW(layer.get(),sizeof b,&b)||!b.bmBits)return false;auto alpha=static_cast<BYTE*>(b.bmBits);for(int y=0;y<height;++y)if(alpha[(y*width+60)*4+3])return false;auto over=overlay(width,height,doc.items);if(!over||!GetObjectW(over.get(),sizeof b,&b)||static_cast<BYTE*>(b.bmBits)[(60*width+60)*4+3]<250)return false;}
    }
    // A sparse fast gesture remains continuous; all intermediate updates use
    // one cached raster and vector history rather than full-screen snapshots.
    Document doc(crop(base.get(),{0,0,width,height}).release());Annotation fill;fill.tool=Tool::rectangle;fill.style.filled=true;fill.style.color=RGB(10,20,30);fill.points={{0,0},{width,height}};doc.items={fill};auto cache=doc.render();if(!doc.begin_erase({10,60},20)||!doc.extend_erase({170,60}))return false;auto erased=pixels(doc.render());for(int x=10;x<170;++x)if(erased[60*width+x]!=background[60*width+x])return false;for(int n=0;n<300;++n)if(!doc.extend_erase({20+n%140,30+n%50})||doc.render()!=cache)return false;auto incremental=pixels(doc.render());doc.changed();if(pixels(doc.render())!=incremental)return false;
    // Rounded region mosaic clips every sampled pixel to its real shape.
    doc.items={fill};doc.items[0].tool=Tool::mosaic;doc.items[0].points={{20,20},{160,100}};doc.items[0].style.radius=25;doc.items[0].style.block_size=20;doc.changed();auto mosaic=pixels(doc.render());if(mosaic[20*width+20]!=background[20*width+20]||mosaic[60*width+90]==background[60*width+90])return false;
    doc.items[0].tool=Tool::mosaic_brush;doc.items[0].points={{20,60},{160,60}};doc.items[0].style.width=20;doc.changed();mosaic=pixels(doc.render());if(mosaic[60*width+90]==background[60*width+90]||mosaic[30*width+90]!=background[30*width+90])return false;
    Document empty(crop(base.get(),{0,0,width,height}).release());if(empty.begin_erase({20,20},20)||pixels(base.get())!=background)return false;
    Annotation erase;erase.tool=Tool::eraser;erase.style.width=17;erase.points={{22,22},{100,82},{140,15}};doc.items={fill,erase};doc.changed();auto composited=pixels(doc.render());auto layer=overlay(width,height,doc.items);BITMAP b{};if(!layer||!GetObjectW(layer.get(),sizeof b,&b)||!b.bmBits)return false;auto alpha=static_cast<BYTE*>(b.bmBits);for(int y=4;y<height-4;++y)for(int x=4;x<width-4;++x){auto i=y*width+x;if((composited[i]==background[i])!=(alpha[i*4+3]==0))return false;}
    doc.finish_edit();auto history=doc.history();Document reopened(crop(base.get(),{0,0,width,height}).release());reopened.items=doc.items;reopened.restore_history(history);if(reopened.can_undo()!=doc.can_undo()||reopened.can_redo()!=doc.can_redo())return false;
    Annotation text;text.tool=Tool::text;text.points={{10,10}};text.text=L"Underline";auto plain=overlay(width,height,{text});text.style.underline=true;auto underlined=overlay(width,height,{text});if(!plain||!underlined||pixels(plain.get())==pixels(underlined.get()))return false;Document editing(crop(base.get(),{0,0,width,height}).release());editing.items={text};auto visible=pixels(editing.render());return visible!=background&&pixels(editing.render(0))==background&&pixels(editing.render())==visible;
}
bool hit_tests(){
    Document doc(nullptr);Annotation item;item.tool=Tool::rectangle;item.points={{20,20},{120,100}};item.style.width=4;doc.items={item};if(doc.hit({60,60})!=-1||doc.hit({21,60})!=0)return false;doc.items[0].style.filled=true;if(doc.hit({60,60})!=0)return false;doc.items[0].style.filled=false;doc.items[0].style.radius=25;if(doc.hit({20,20},0)!=-1||doc.hit({45,20},0)!=0)return false;
    doc.items[0].tool=Tool::ellipse;if(doc.hit({60,60})!=-1||doc.hit({20,60})!=0)return false;doc.items[0].tool=Tool::line;doc.items[0].points={{10,10},{150,100}};if(doc.hit({80,55})!=0||doc.hit({10,100})!=-1)return false;
    doc.items[0].tool=Tool::arrow;doc.items[0].points={{10,60},{150,60}};if(doc.hit({130,47},1)!=0||doc.hit({130,30},1)!=-1)return false;
    doc.items[0].tool=Tool::mosaic;doc.items[0].points={{20,20},{120,100}};doc.items[0].style.radius=24;if(doc.hit({20,20},0)!=-1||doc.hit({60,60},0)!=0||doc.hit({60,60},0,false)!=-1)return false;
    doc.items[0].tool=Tool::text;doc.items[0].points={{10,10}};doc.items[0].style.font_size=20;doc.items[0].text=L"i";auto narrow=doc.items[0].bounds();doc.items[0].text=L"WWWW";auto wide=doc.items[0].bounds();if(wide.right-narrow.right<20||doc.hit({wide.right+30,20})!=-1||doc.hit({wide.left+5,wide.top+5})!=0)return false;
    doc.checkpoint();doc.items[0].text=L"changed";doc.finish_edit();if(!doc.undo()||!doc.can_redo())return false;doc.checkpoint();doc.finish_edit();if(!doc.can_redo()||!doc.redo()||doc.items[0].text!=L"changed")return false;
    for(int n=0;n<40;++n){doc.checkpoint();doc.items[0].style.number=n;doc.finish_edit();}auto before=doc.history();doc.checkpoint();doc.finish_edit();auto after=doc.history();if(before.past!=after.past||before.future!=after.future)return false;
    Annotation sequence;sequence.tool=Tool::sequence;sequence.style.number=9876;doc.items.push_back(sequence);Annotation crop_item;crop_item.tool=Tool::image_crop;crop_item.points={{0,0},{180,120}};doc.items.push_back(crop_item);return doc.hit({160,110})==-1;
}
bool history_budget_tests(){
    constexpr size_t limit=8*1024*1024;Document doc(nullptr);Annotation line;line.tool=Tool::pen;line.points.resize(4096,{20,30});doc.items.assign(20,line);
    for(int n=0;n<30;++n){doc.checkpoint();doc.items[0].style.number=n+2;doc.finish_edit();if(doc.history_bytes()>limit||doc.items[0].style.number!=n+2)return false;}if(doc.history().past.size()>=24||!doc.can_undo())return false;
    auto complete=doc.items;int undone=0;while(doc.undo()){++undone;if(doc.history_bytes()>limit)return false;}if(!undone||!doc.can_redo())return false;while(doc.redo())if(doc.history_bytes()>limit)return false;if(doc.items!=complete)return false;
    if(!doc.undo())return false;auto before=doc.history();doc.checkpoint();doc.finish_edit();if(doc.history().past!=before.past||doc.history().future!=before.future)return false;
    Document::History imported;for(int n=0;n<30;++n)imported.past.push_back(complete);doc.restore_history(std::move(imported));if(doc.history_bytes()>limit||doc.items==complete)return false;auto transferred=doc.take_history();if(doc.history_bytes()!=0||transferred.past.empty())return false;Document reopened(nullptr);reopened.items=complete;reopened.restore_history(std::move(transferred));return reopened.history_bytes()<=limit&&reopened.items==complete;
}
}
