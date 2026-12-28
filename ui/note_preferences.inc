// Only local preferences. Sound data stays in the user's own profile.
struct NotePrefs {
    bool minimal{true};
    QColor tint{"#a6e4ca"},accent{"#a6e4ca"};
    int tone{1};
};
QString preferenceHome(){
    if(!fixture_notes_root.isEmpty())return fixture_notes_root;
    return s(state.data);
}
NotePrefs& notePrefs(){
    static NotePrefs current;
    static QString loaded;
    auto dir=preferenceHome();
    if(dir!=loaded){
        loaded=dir;current=NotePrefs{};
        auto values=loadObject(dir+"/note-preferences.json");
        current.minimal=values["minimal"].toBool(true);
        current.tone=std::clamp(values["tone"].toInt(1),0,5);
        auto color=[](QString raw){QColor c(raw);return c.isValid()?QColor(c.name()):QColor("#a6e4ca");};
        current.tint=color(values["tint"].toString());
        current.accent=color(values["accent"].toString());
    }
    return current;
}
bool writePrefs(NotePrefs next){
    auto home=preferenceHome();
    if(home.isEmpty()||!QDir().mkpath(home)||!storeBytes(home+"/note-preferences.json",
        encode({{"minimal",next.minimal},{"tint",next.tint.name()},{"accent",next.accent.name()},{"tone",next.tone}})))return false;
    notePrefs()=next;return true;
}
QByteArray toneWav(int tone){
    // Three short non-musical UI cues. Generate once, then use asynchronous playback.
    int rate=24000,n=rate*(tone==2?25:tone==3?48:68)/100;
    QByteArray data;QDataStream s(&data,QIODevice::WriteOnly);s.setByteOrder(QDataStream::LittleEndian);
    s.writeRawData("RIFF",4);s<<quint32(n*2+36);s.writeRawData("WAVEfmt ",8);
    s<<quint32(16)<<quint16(1)<<quint16(1)<<quint32(rate)<<quint32(rate*2)<<quint16(2)<<quint16(16);
    s.writeRawData("data",4);s<<quint32(n*2);
    for(int i=0;i<n;++i){
        double t=double(i)/rate,phase=6.283185307*t;
        double v=tone==2?std::sin(phase*620)*std::exp(-29*t):
            tone==3?(std::sin(phase*990)+.3*std::sin(phase*2225))*std::exp(-10*t):
            std::sin(phase*(420+90*std::exp(-13*t)))*std::exp(-6*t);
        s<<qint16(9650*v*std::min(1.,t*180)*std::min(1.,double(n-i)/180));
    }
    return data;
}
QByteArray pcmClip(QString name){
    QFile f(name);if(!f.open(QIODevice::ReadOnly)||f.size()<44||f.size()>4*1024*1024)return {};
    auto a=f.read(4*1024*1024);
    if(!a.startsWith("RIFF")||a.mid(8,4)!="WAVE")return {};
    auto value=[&](int at,int size){quint32 v{};for(int i=size-1;i>=0;i--)v=(v<<8)|quint8(a[at+i]);return v;};
    quint32 rate=0,alignment=0;
    for(int at=12;at+8<=a.size();){
        auto tag=a.mid(at,4);auto size=value(at+4,4);at+=8;
        if(size>quint32(a.size()-at))return {};
        if(tag=="fmt "){
            if(size<16||value(at,2)!=1||rate)return {};
            auto channels=value(at+2,2),hz=value(at+4,4),bits=value(at+14,2);
            if(!channels||channels>2||hz<8000||hz>96000||(bits!=8&&bits!=16))return {};
            alignment=channels*(bits/8);rate=hz*alignment;
            if(value(at+8,4)!=rate||value(at+12,2)!=alignment)return {};
        }
        if(tag=="data"){
            if(!rate||!size||size%alignment||size>10*rate)return {};
            return a;
        }
        at+=int(size+(size&1));
    }
    return {};
}
bool playNoteTone(int tone){
    if(!tone)return true;
    using Play=BOOL (WINAPI*)(LPCWSTR,HMODULE,DWORD);
    static auto winmm=LoadLibraryExW(L"winmm.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    static auto play=winmm?std::bit_cast<Play>(GetProcAddress(winmm,"PlaySoundW")):nullptr;
    if(!play)return false;
    constexpr DWORD async=1,noDefault=2,alias=0x10000,filename=0x20000;
    if(tone==1)return play(L"SystemNotification",nullptr,alias|async)!=FALSE;
    auto dir=preferenceHome();if(dir.isEmpty())return false;
    auto name=dir+QString("/note-tone-%1.wav").arg(tone);
    if(tone==5){if(pcmClip(name).isEmpty())return false;}
    else if(!QFileInfo::exists(name)&&!storeBytes(name,toneWav(tone)))return false;
    return play(w(QDir::toNativeSeparators(name)),nullptr,async|filename|noDefault)!=FALSE;
}
