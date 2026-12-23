// Only called by clipboard_io after switching to a private window station.
#include "../../src/capture.cpp"
#include <future>
bool capture_write_fixture(HWND owner,int delay,bool supersede){
    Surface item;item.window=owner;
    item.document=std::make_unique<Document>(CreateBitmap(96,64,1,32,nullptr));
    if(!item.document->width)return false;
    std::promise<bool> locked;auto ready=locked.get_future();
    auto other=std::async(std::launch::async,[&]{
        auto target=CreateWindowExW(0,L"STATIC",L"Second owner",WS_POPUP,0,0,8,8,nullptr,nullptr,nullptr,nullptr);
        scope_exit destroy([&]{DestroyWindow(target);});
        if(!target||!OpenClipboard(target)){locked.set_value(false);return false;}
        locked.set_value(true);Sleep(delay);
        bool ok=true;
        if(supersede){
            auto text=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,32);
            auto ptr=static_cast<wchar_t*>(GlobalLock(text));
            StringCchCopyW(ptr,16,L"new text");GlobalUnlock(text);
            ok=EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,text);
            if(!ok)GlobalFree(text);
        }
        CloseClipboard();return ok;
    });
    if(!ready.get())return false;
    auto before=GetClipboardSequenceNumber();
    bool immediate=copy_surface(item);
    auto until=GetTickCount64()+1500;
    while(item.pendingCopy&&GetTickCount64()<until){Sleep(30);retry_copy(item);}
    auto held=other.get();fprintf(stderr,"hold=%d immediate=%d sequence changed=%d held=%d pending=%d bitmap=%d\n",delay,int(immediate),int(before!=GetClipboardSequenceNumber()),int(held),int(bool(item.pendingCopy)),int(IsClipboardFormatAvailable(CF_BITMAP)));
    if(!held||item.pendingCopy)return false;
    if(supersede)return IsClipboardFormatAvailable(CF_UNICODETEXT)&&!IsClipboardFormatAvailable(CF_BITMAP);
    if(delay>=1000)return !immediate&&before==GetClipboardSequenceNumber()&&copy_surface(item);
    return before!=GetClipboardSequenceNumber()&&IsClipboardFormatAvailable(CF_BITMAP);
}
bool capture_dimensions(HWND owner,int width,int height){
    unique_gdi<HBITMAP> image(CreateBitmap(width,height,1,32,nullptr));
    return write_image(owner,image,GetClipboardSequenceNumber())==WriteResult::copied;
}
