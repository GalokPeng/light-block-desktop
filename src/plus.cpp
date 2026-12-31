#include "plus_api.h"
#include "preferences.hpp"
#include "clipboard.hpp"
#include "media_process.hpp"
#include "runtime_identity.hpp"
#include "network.h"
#include "organizer.hpp"
#include "taskbar.hpp"
#include "../third_party/quirc/quirc.h"
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Services.Store.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
namespace {
int runtime(wchar_t* path,unsigned length)try{
    auto file=lb::media::runtime_path();
    wchar_t digest[65]{};
    return hash_file(file.c_str(),L"SHA256",digest,65)&&!_wcsicmp(digest,LB_FFMPEG_SHA256)&&SUCCEEDED(StringCchCopyW(path,length,file.c_str()));
}catch(...){return 0;}
int devices(int input,wchar_t* out,unsigned length)try{
    lb::com_apartment com(COINIT_MULTITHREADED);
    winrt::com_ptr<IMMDeviceEnumerator> enumerator;
    winrt::check_hresult(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,__uuidof(IMMDeviceEnumerator),enumerator.put_void()));
    winrt::com_ptr<IMMDeviceCollection> all;
    winrt::check_hresult(enumerator->EnumAudioEndpoints(input?eCapture:eRender,DEVICE_STATE_ACTIVE,all.put()));
    UINT count{};all->GetCount(&count);std::wstring result;
    for(UINT n=0;n<count;++n){
        winrt::com_ptr<IMMDevice> device;winrt::com_ptr<IPropertyStore> props;
        PWSTR id{};PROPVARIANT name{};lb::scope_exit cleanup([&]{CoTaskMemFree(id);PropVariantClear(&name);});
        if(FAILED(all->Item(n,device.put()))||FAILED(device->GetId(&id))||FAILED(device->OpenPropertyStore(STGM_READ,props.put()))||
           FAILED(props->GetValue(PKEY_Device_FriendlyName,&name))||name.vt!=VT_LPWSTR)continue;
        result+=std::wstring(id)+L"\t"+name.pwszVal+L"\n";
    }
    return SUCCEEDED(StringCchCopyW(out,length,result.c_str()));
}catch(...){return 0;}
int recognize(unsigned char const* data,int width,int height,int lang,wchar_t* out,unsigned length)try{
    using namespace winrt::Windows;
    if(!data||width<1||height<1||width>4096||height>4096||!length)return -1;
    std::wstring text;
    if(lang==0||lang==3||lang==4){
        std::unique_ptr<quirc,decltype(&quirc_destroy)> qr(quirc_new(),quirc_destroy);
        if(qr&&quirc_resize(qr.get(),width,height)==0){
            memcpy(quirc_begin(qr.get(),nullptr,nullptr),data,size_t(width)*height);quirc_end(qr.get());
            for(int i=0;i<quirc_count(qr.get());++i){
                quirc_code code{};quirc_data value{};quirc_extract(qr.get(),i,&code);
                if(lang==4){
                    // Never decode or export the payload in privacy mode. Even an
                    // unreadable rotated code should be offered for review.
                    int l=width,t=height,r=0,b=0;
                    for(auto corner:code.corners){
                        l=std::min(l,corner.x);r=std::max(r,corner.x);
                        t=std::min(t,corner.y);b=std::max(b,corner.y);
                    }
                    l=std::clamp(l,0,width);r=std::clamp(r,0,width);
                    t=std::clamp(t,0,height);b=std::clamp(b,0,height);
                    if(r>l&&b>t)text+=L"QR\t"+std::to_wstring(l)+L"\t"+std::to_wstring(t)+L"\t"+std::to_wstring(r)+L"\t"+std::to_wstring(b)+L"\n\n";
                    if(i>=255)break;
                    continue;
                }
                if(quirc_decode(&code,&value)){quirc_flip(&code);if(quirc_decode(&code,&value))continue;}
                if(value.payload_len)text+=L"QR  "+std::wstring(winrt::to_hstring(std::string_view(reinterpret_cast<char const*>(value.payload),size_t(value.payload_len))))+L"\r\n";
            }
        }
    }
    auto qr_length=text.size();int status=1;
    if(lang!=3)try{
        lb::com_apartment init(COINIT_MULTITHREADED);
        using namespace Media::Ocr;
        auto engine=lang==0?OcrEngine::TryCreateFromUserProfileLanguages():
            OcrEngine::TryCreateFromLanguage(Globalization::Language(lang==1?L"zh-Hans":L"en-US"));
        if(!engine&&(lang==2||lang==4)){
            engine=OcrEngine::TryCreateFromUserProfileLanguages();
            if(engine)status=2;
        }
        if(!engine)status=0;
        else{
            Storage::Streams::DataWriter bytes;bytes.WriteBytes({data,data+size_t(width)*height});
            auto bitmap=Graphics::Imaging::SoftwareBitmap::CreateCopyFromBuffer(bytes.DetachBuffer(),Graphics::Imaging::BitmapPixelFormat::Gray8,width,height);
            auto cjk=[](wchar_t ch){return (ch>=0x3400&&ch<=0x9fff)||(ch>=0x3000&&ch<=0x303f)||(ch>=0xff01&&ch<=0xff1f);};
            for(auto const& line:engine.RecognizeAsync(bitmap).get().Lines()){
                if(lang==4){
                    for(auto const& word:line.Words()){
                        auto b=word.BoundingRect();
                        auto label=word.Text();
                        text+=std::to_wstring(int(b.X))+L"\t"+std::to_wstring(int(b.Y))+L"\t"+
                            std::to_wstring(int(b.X+b.Width+1))+L"\t"+std::to_wstring(int(b.Y+b.Height+1))+L"\t"+label.c_str()+L"\n";
                    }
                    text+=L"\n";continue;
                }
                auto value=line.Text();std::wstring_view view(value);
                for(size_t n=0;n<view.size();++n){
                    if(view[n]==L' '&&n&&n+1<view.size()&&cjk(view[n-1])&&cjk(view[n+1]))continue;
                    text+=view[n];
                }
                text+=L"\r\n";
            }
        }
    }catch(...){status=-1;}
    if(lang==4&&qr_length&&(status<=0||text.size()>=length)){text.resize(qr_length);status=3;}
    if(FAILED(StringCchCopyW(out,length,text.c_str())))return -1;
    return status;
}catch(...){return -1;}
int store_update()try{
    lb::com_apartment init(COINIT_MULTITHREADED);
    auto store=winrt::Windows::Services::Store::StoreContext::GetDefault();
    auto request=store.GetAppAndOptionalStorePackageUpdatesAsync();
    using winrt::Windows::Foundation::AsyncStatus;
    if(request.wait_for(std::chrono::seconds(12))!=AsyncStatus::Completed){request.Cancel();return -1;}
    auto current=winrt::Windows::ApplicationModel::Package::Current().Id().FamilyName();
    for(auto const& update:request.GetResults())if(update.Package().Id().FamilyName()==current)return 1;
    return 0;
}catch(...){return -1;}
int status(){
    auto& active=player_active();
    int media=active.ready&&!active.closing&&active.process?128:0;
    if(media&&media_kind(active.pending_path)==MEDIA_VIDEO)media|=256;
    if(media && &active==&g_app.wallpaper)media|=512;
    return media|(lb::prefs::number("rotation",0,0,3)<<11)|(g_app.wallpaper.paused?1024:0)|(g_app.wallpaper.window&&IsWindow(g_app.wallpaper.window)?1:0)|
        (FindWindowW(L"Shell_TrayWnd",nullptr)?2:0)|(g_app.settings.organizer_enabled?4:0)|
        (g_app.settings.taskbar_enabled?8:0)|(g_app.settings.clipboard_enabled?16:0)|(lb::organizer::has_session()?32:0)|(lb::taskbar::has_session()?64:0);
}
}
UiPlusApi const* plus_api(){static UiPlusApi const api{LB_PLUS_ABI,sizeof(UiPlusApi),runtime,devices,recognize,status,store_update,finish_conversion,import_report,retire_conversion,lb::taskbar::restore_status,appearance_settings,[]()->wchar_t const*{return g_app.settings.active_path;},lb::organizer::rule_operation,
    lb::prefs::validate,[]()->int{
        if(!notes_flush())return 1;
        if(!lb::organizer::flush_changes())return 2;
        return save_config()?0:3;
    },lb::clipboard::usage,capture_redact,online_transfer_active,lb::taskbar::events};return &api;}
