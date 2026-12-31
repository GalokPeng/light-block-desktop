#pragma once
#include "ui.hpp"
#include "note_limits.hpp"
#include "../src/capture_styles.hpp"
#include "../src/organizer_limits.hpp"
#include "../src/plus_api.h"
#include "dialogs.hpp"
#include <QtConcurrent>

namespace ui::backup {
constexpr int MaxBytes=32*1024*1024;
constexpr int MaxEncoded=48*1024*1024;
constexpr int MaxFiles=4096;
using Files=QMap<QString,QByteArray>;
enum class Fault { none, count, bytes, note, styles, invalid, changed, write };
inline thread_local Fault fault{};
inline std::atomic<Fault> lastFault{};
inline bool fail(Fault f){fault=f;return false;}
inline QString reason(Fault f){
    switch(f){
    case Fault::count:return ui::tr("文件数超过 4,096。","More than 4,096 files.");
    case Fault::bytes:return ui::tr("总大小超过 32 MiB。","Data exceeds 32 MiB.");
    case Fault::note:return ui::tr("便签内容异常或超过上限（正文 1 MiB，格式 9 MiB）。请先另存原件。","Invalid note or size limit exceeded (1 MiB text, 9 MiB styles). Keep the original.");
    case Fault::styles:return ui::tr("截屏样式 capture-styles.txt 损坏或版本不支持。","Invalid or unsupported capture-styles.txt.");
    case Fault::changed:return ui::tr("保存期间数据有变，请重试。","Data changed during backup. Retry.");
    case Fault::write:return ui::tr("请检查剩余空间和写入权限。","Check disk space and permissions.");
    default:return ui::tr("文件无法读取、损坏或版本不兼容。","Unreadable, invalid or incompatible data.");
    }
}
inline QString path(QString const& root,QString const& key){return QDir(root).filePath(key);}
inline bool plain(QString const& file){
    auto attributes=GetFileAttributesW(w(QDir::toNativeSeparators(file)));
    if(attributes==INVALID_FILE_ATTRIBUTES){auto e=GetLastError();return e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND;}
    return !(attributes&FILE_ATTRIBUTE_REPARSE_POINT);
}
inline bool safe(QString const& root){
    return plain(root)&&plain(path(root,"notes"))&&plain(path(root,"backups"));
}
inline bool personal(QString const& key){
    return key=="albums.json"||key=="appearance.json"||key=="rename-presets.json";
}
inline bool allowed(QString const& key){
    static QRegularExpression note(R"(\Anotes/note-[a-z0-9A-Z_-]{1,128}\.txt(?:\.ini|\.rich)?\z)");
    return personal(key)||key=="note-preferences.json"||key=="capture-styles.txt"||key=="preferences.json"||key=="settings.ini"||key=="organizer.json"||key=="library.json"||note.match(key).hasMatch();
}
inline thread_local UiPlusApi const* restoring{};
inline bool readablePreferences(QByteArray const& data){
    if(data.size()>1024*1024||!QJsonDocument::fromJson(data).isObject())return false;
    auto p=restoring?restoring:api.extension?static_cast<UiPlusApi const*>(api.extension(8)):nullptr;
    return p&&(p->version==LB_PLUS_ABI&&p->size>=sizeof *p&&p->validate_preferences(data.constData(),unsigned(data.size())));
}
inline bool valid(QString const& key,QByteArray const& data){
    if(!allowed(key))return false;
    if(key=="settings.ini"){
        if(data.size()>1024*1024||data.size()%2||!data.startsWith("\xff\xfe"))return false;
        auto text=QString::fromUtf16(reinterpret_cast<const char16_t*>(data.constData()),data.size()/2);
        return text.contains("[appearance]")&&text.contains("[organizer]")&&!text.contains(QChar(0));
    }
    if(key.startsWith("notes/")){
        if(key.endsWith(".txt"))return (data.size()<=noteBodyBytes&&data.isValidUtf8())||fail(Fault::note);
        if(key.endsWith(".rich")){
            if(data.size()>noteRichBytes)return fail(Fault::note);
            auto obj=QJsonDocument::fromJson(data).object();
            return (obj["runs"].isArray()&&obj["runs"].toArray().size()<=32768&&obj["hash"].isString())||fail(Fault::note);
        }
        return data.size()<=4*1024*1024||fail(Fault::note);
    }
    if(key=="capture-styles.txt"){
        lb::capture::Styles styles{};
        return lb::capture::parse_styles({data.constData(),size_t(data.size())},styles)||fail(Fault::styles);
    }
    auto object=QJsonDocument::fromJson(data).object();
    if(key=="note-preferences.json"){
        static QRegularExpression hex(R"(\A#[a-fA-F0-9]{6}\z)");
        return data.size()<=2048&&object["minimal"].isBool()&&object["tone"].toInt(-1)>=0&&object["tone"].toInt(-1)<=5
            &&hex.match(object["tint"].toString()).hasMatch()&&hex.match(object["accent"].toString()).hasMatch();
    }
    if(personal(key)){
        if(data.size()>8*1024*1024||!QJsonDocument::fromJson(data).isObject())return false;
        for(auto it=object.constBegin();it!=object.constEnd();++it){
            if(it.key().size()>41||it.key().isEmpty())return false;
            auto v=it.value();if(key=="albums.json"){
                if(!v.isString())return false;
                static QRegularExpression id(R"(^@[0-9a-f]{16}$)");
                for(auto item:v.toString().split('\n',Qt::SkipEmptyParts))if(!id.match(item).hasMatch())return false;
            }else if(key=="appearance.json"){
                auto preset=v.toObject();if(preset["format"].toInt()!=1||!preset["dark"].isBool()||preset["values"].toArray().size()!=21)return false;
            }else if(!v.isString()||v.toString().size()>256)return false;
        }
        return true;
    }
    if(key=="preferences.json")return readablePreferences(data);
    if(key=="library.json")return data.size()<=4096&&object["hidden_builtins"].isDouble();
    auto groups=object["groups"].toArray();auto entries=object["entries"].toArray();
    if(data.size()>4194304||object["schema"].toInt()!=1||!object["entries"].isArray()||groups.isEmpty()||groups.size()>128)return false;
    QSet<QString> ids;
    for(auto group:groups){
        auto id=group.toObject()["id"].toString();
        if(id.isEmpty()||id.size()>100||ids.contains(id)||group.toObject()["name"].toString().size()>120||
           group.toObject()["patterns"].toString().size()>240)return false;
        ids.insert(id);
    }
    if(entries.size()>lb::organizer::entry_limit)return false;
    QSet<QString> paths;
    for(auto entry:entries){
        auto item=entry.toObject();auto file=item["path"].toString();auto name=file.toLower();
        if(file.isEmpty()||paths.contains(name)||!ids.contains(item["group"].toString())||
           item["pin"].toInt()<0||item["pin"].toInt()>10)return false;
        if(item["system"].toBool()){
            if(file!="shell:MyComputerFolder"&&file!="shell:RecycleBinFolder"&&file!="ms-settings:")return false;
        }else if(!QDir::isAbsolutePath(QDir::fromNativeSeparators(file)))return false;
        paths.insert(name);
    }
    return true;
}
inline bool save(QString const& file,QByteArray const& data){
    if(!plain(file))return false;
    QSaveFile output(file);
    return output.open(QIODevice::WriteOnly)&&output.write(data)==data.size()&&output.commit();
}
inline QByteArray read(QString const& file,int limit){
    if(!plain(file))return {};
    QFile f(file);
    if(!f.open(QIODevice::ReadOnly)||f.size()>limit)return {};
    auto bytes=f.read(limit+1);
    if(bytes.size()!=f.size()||f.error()!=QFileDevice::NoError)return {};
    return bytes.isEmpty()?QByteArray(""):bytes;
}
inline bool collect(QString const& root,Files& out){
    out.clear();fault=Fault::invalid;
    if(!safe(root))return false;
    QStringList names{"settings.ini","preferences.json","note-preferences.json","organizer.json","library.json","albums.json","appearance.json","rename-presets.json","capture-styles.txt"};
    for(auto const& name:QDir(path(root,"notes")).entryList({"note-*.txt","note-*.txt.ini","note-*.txt.rich"},QDir::Files|QDir::Hidden))
        names<<"notes/"+name;
    int left=MaxBytes;
    for(auto const& name:names){
        auto file=path(root,name);
        if(!QFileInfo::exists(file))continue;
        if(out.size()>=MaxFiles)return fail(Fault::count);
        if(QFileInfo(file).size()>left)return fail(Fault::bytes);
        auto data=read(file,left);
        if(data.isNull()||!valid(name,data))return false;
        out.insert(name,data);left-=int(data.size());
    }
    return out.contains("settings.ini");
}
inline QByteArray encode(Files const& files){
    QJsonObject rows;
    for(auto i=files.cbegin();i!=files.cend();++i)rows.insert(i.key(),QString::fromLatin1(i.value().toBase64()));
    auto payload=QJsonDocument(rows).toJson(QJsonDocument::Compact);
    return "LightBlock/1\n"+QCryptographicHash::hash(payload,QCryptographicHash::Sha256).toHex()+"\n"+payload;
}
inline bool noteBody(QString const& key){return key.startsWith("notes/note-")&&key.endsWith(".txt")&&allowed(key);}
inline bool decode(QByteArray const& bytes,Files& out,Files* oversized=nullptr){
    out.clear();fault=Fault::invalid;
    if(oversized)oversized->clear();
    Files large;
    if(bytes.size()>MaxEncoded||!bytes.startsWith("LightBlock/1\n")||bytes.size()<80||bytes[77]!='\n')return false;
    auto payload=bytes.mid(78);
    if(bytes.mid(13,64)!=QCryptographicHash::hash(payload,QCryptographicHash::Sha256).toHex())return false;
    auto rows=QJsonDocument::fromJson(payload).object();
    if(rows.size()>MaxFiles)return fail(Fault::count);
    if(!rows.contains("settings.ini"))return false;
    QSet<QString> known;int left=MaxBytes;
    for(auto it=rows.begin();it!=rows.end();++it){
        auto key=it.key();auto folded=key.toCaseFolded();
        if(!allowed(key)||!it.value().isString()||known.contains(folded))return false;
        known.insert(folded);
        auto parsed=QByteArray::fromBase64Encoding(it.value().toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
        if(!parsed)return false;
        if(parsed.decoded.size()>left)return fail(Fault::bytes);
        left-=int(parsed.decoded.size());
        if(oversized&&key.startsWith("notes/")&&key.endsWith(".txt")&&parsed.decoded.size()>noteBodyBytes&&parsed.decoded.isValidUtf8()){
            large.insert(key,parsed.decoded);continue;
        }
        if(!valid(key,parsed.decoded))return false;
        out.insert(key,parsed.decoded);
    }
    if(!large.isEmpty()){out.clear();*oversized=std::move(large);return fail(Fault::note);}
    return true;
}
inline QString recoverLargeNotes(QString const& directory,QString const& root,Files const& oversized){
    auto parent=QDir(directory).canonicalPath(),profile=QDir(root).canonicalPath();
    if(parent.isEmpty()||profile.isEmpty()||oversized.isEmpty()||(parent+"/").startsWith(profile+"/",Qt::CaseInsensitive))return {};
    QTemporaryDir folder(parent+"/LightBlock-notes-XXXXXX");if(!folder.isValid())return {};
    for(auto it=oversized.cbegin();it!=oversized.cend();++it){
        if(!noteBody(it.key())||it.value().size()<=noteBodyBytes||!it.value().isValidUtf8()||
           !save(folder.filePath(QFileInfo(it.key()).fileName()),it.value()))return {};
    }
    folder.setAutoRemove(false);return folder.path();
}
inline bool stableSnapshot(QString const& root,Files& files){
    // Discard mixed revisions if an editor changed a file while the worker read it.
    Files verify;
    return collect(root,files)&&collect(root,verify)&&(files==verify||fail(Fault::changed));
}
inline bool snapshot(QString const& root,QString const& file){
    Files files;return stableSnapshot(root,files)&&(save(file,encode(files))||fail(Fault::write));
}
inline std::atomic_int backupState{};
inline std::atomic<qint64> lastBackup{};
inline QString statusText(){
    auto stamp=lastBackup.load();
    auto last=stamp?ui::tr("最近备份 · ","Last backup · ")+QDateTime::fromMSecsSinceEpoch(stamp).toString("yyyy-MM-dd HH:mm"):QString{};
    switch(backupState.load()){
    case 1:return last;
    case -1:return ui::tr("自动备份失败 · 目录不可写或不安全。","Backup failed · Cannot access the folder.")+" "+last;
    case -2:return ui::tr("自动备份失败 · ","Backup failed · ")+reason(lastFault.load())+" "+last;
    case -3:return ui::tr("自动备份失败 · 请检查剩余空间和写入权限。","Backup failed · Check disk space and permissions.")+" "+last;
    default:return ui::tr("正在检查自动备份…","Checking daily backup…");
    }
}
inline void daily(QString const& root){
    QDir dir(path(root,"backups"));
    if(!safe(root)||!dir.mkpath(".")){backupState=-1;return;}
    auto file=dir.filePath("daily-"+QDate::currentDate().toString("yyyyMMdd")+".lbbackup");
    auto prior=dir.entryInfoList({"daily-????????.lbbackup"},QDir::Files|QDir::NoSymLinks,QDir::Time);
    for(auto const& info:prior){
        Files validFiles;
        if(decode(read(info.filePath(),MaxEncoded),validFiles)){
            lastBackup=info.lastModified().toMSecsSinceEpoch();break;
        }
    }
    if(QFileInfo::exists(file)){
        Files today;if(!decode(read(file,MaxEncoded),today)){lastFault=fault;backupState=-2;return;}
    }else{
        Files files;if(!stableSnapshot(root,files)){lastFault=fault;backupState=-2;return;}
        if(!save(file,encode(files))){backupState=-3;return;}
    }
    lastBackup=QFileInfo(file).lastModified().toMSecsSinceEpoch();backupState=1;
    auto names=dir.entryList({"daily-????????.lbbackup"},QDir::Files|QDir::NoSymLinks,QDir::Name|QDir::Reversed);
    static QRegularExpression pattern(R"(\Adaily-\d{8}\.lbbackup\z)");
    for(auto const& name:names.mid(3))if(pattern.match(name).hasMatch())QFile::remove(dir.filePath(name));
}
inline bool apply(QString const& root,Files const& files){
    if(!safe(root)||!QDir(root).mkpath("notes"))return false;
    for(auto i=files.cbegin();i!=files.cend();++i)if(!save(path(root,i.key()),i.value()))return false;
    return true;
}
// The journal is durable before the first replacement. Retry an interrupted rollback
// before opening the library or claiming any Windows desktop resources.
inline int restore(QString const& root){
    auto pending=path(root,"pending-restore.lbbackup"),journal=path(root,"restore-journal.lbbackup");
    auto reject=[&]{return QFile::rename(pending,pending+".failed-"+QUuid::createUuid().toString(QUuid::Id128))?0:-1;};
    if(!safe(root))return QFileInfo::exists(journal)?-1:reject();
    Files next,previous;
    bool rollback=QFileInfo::exists(journal);
    if(!decode(read(pending,MaxEncoded),next)){
        if(rollback)return -1;
        return QFile::rename(pending,pending+".invalid-"+QUuid::createUuid().toString(QUuid::Id128))?0:-1;
    }
    if(rollback){
        if(!decode(read(journal,MaxEncoded),previous))return -1;
    }else{
        if(!collect(root,previous)||!QDir(root).mkpath("backups"))return reject();
        for(auto i=next.cbegin();i!=next.cend();++i){
            auto target=path(root,i.key());
            if(!plain(target)||(QFileInfo::exists(target)&&!previous.contains(i.key())))return reject();
        }
        auto archive=encode(previous);
        auto copy=path(root,"backups/before-"+QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")+".lbbackup");
        if(!save(copy,archive)||!save(journal,archive))return reject();
        if(apply(root,next)){
            if(!QFile::remove(journal))return -1;
            return QFile::remove(pending)?1:-1;
        }
    }
    if(!apply(root,previous))return -1;
    for(auto i=next.cbegin();i!=next.cend();++i){
        if(previous.contains(i.key()))continue;
        auto file=path(root,i.key());
        if(QFileInfo::exists(file)&&(!plain(file)||read(file,MaxBytes)!=i.value()||!QFile::remove(file)))return -1;
    }
    if(!QFile::remove(journal))return -1;
    return reject();
}
template<class Work> auto processFiles(QWidget* owner,Work job){
    QProgressDialog progress(ui::tr("正在校验备份…","Checking backup…"),{},0,0,owner);
    progress.setCancelButton(nullptr);progress.setWindowModality(Qt::ApplicationModal);
    QEventLoop loop;QFutureWatcher<decltype(job())> watcher;
    QObject::connect(&watcher,&QFutureWatcherBase::finished,&loop,&QEventLoop::quit);
    watcher.setFuture(QtConcurrent::run(job));progress.show();
    if(!watcher.isFinished())loop.exec(QEventLoop::ExcludeUserInputEvents);
    return watcher.result();
}
inline void export_profile(QWidget* owner,std::function<bool()> flush){
    auto root=s(state.data);QPointer<QWidget> guard(owner);
    auto dest=dialogs::save(owner,ui::tr("导出备份","Export backup"),"LightBlock-"+QDate::currentDate().toString("yyyyMMdd")+".lbbackup","Light Block (*.lbbackup)");
    if(!guard||dest.isEmpty())return;
    if(!dest.endsWith(".lbbackup",Qt::CaseInsensitive))dest+=".lbbackup";
    if(!flush())return;
    auto ok=processFiles(owner,[root,dest]{return snapshot(root,dest)?Fault::none:fault;});
    if(!guard)return;
    if(ok!=Fault::none)QMessageBox::warning(owner,ui::tr("备份失败","Backup failed"),reason(ok));
    else QMessageBox::information(owner,ui::tr("备份已保存","Backup saved"),QDir::toNativeSeparators(dest));
}
inline void import_profile(QWidget* owner,std::function<bool()> flush){
    QPointer<QWidget> guard(owner);auto root=s(state.data);
    auto file=dialogs::open(owner,ui::tr("导入备份","Import backup"),path(root,"backups"),"Light Block (*.lbbackup)");
    if(!guard||file.isEmpty())return;
    if(!flush())return;
    auto result=processFiles(owner,[file,root]{
        struct Preview{QByteArray bytes;int created{},changed{},unchanged{},notes{};Fault error{};Files large;} out;
        Files files;auto bytes=read(file,MaxEncoded);
        if(!decode(bytes,files,&out.large)){out.error=fault;return out;}
        for(auto it=files.cbegin();it!=files.cend();++it){
            auto target=path(root,it.key());
            if(noteBody(it.key()))++out.notes;
            if(!QFileInfo::exists(target))++out.created;
            else if(read(target,MaxBytes)!=it.value())++out.changed;
            else ++out.unchanged;
        }
        out.bytes=std::move(bytes);return out;
    });
    if(!guard)return;
    auto& [bytes,created,changed,unchanged,notes,error,large]=result;
    if(!large.isEmpty()){
        auto title=ui::tr("超长便签","Oversized notes");
        auto msg=ui::tr("%1 条便签超过 1 MiB，未恢复任何数据。要将这些正文原样另存为文本吗？原备份会保留。",
                        "%1 notes exceed 1 MiB. Nothing was restored. Save these texts separately? The original backup is retained.").arg(large.size());
        if(QMessageBox::question(owner,title,msg,QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes||!guard)return;
        auto dest=dialogs::folder(owner,title);if(dest.isEmpty()||!guard)return;
        auto folder=processFiles(owner,[dest,root,large]{return recoverLargeNotes(dest,root,large);});
        if(!guard)return;
        if(folder.isEmpty())QMessageBox::warning(owner,title,ui::tr("另存失败，请选择数据目录以外的可写位置。","Choose a writable folder outside the application data directory."));
        else QMessageBox::information(owner,title,QDir::toNativeSeparators(folder));
        return;
    }
    if(bytes.isEmpty()){
        QMessageBox::warning(owner,ui::tr("无法恢复","Cannot restore"),reason(error));return;
    }
    auto title=ui::tr("导入备份","Import backup");
    auto summary=ui::tr("恢复预览 · %1 条便签\n文件新增 %2 · 替换 %3 · 不变 %4\n不含壁纸原件和剪贴板历史。\n\n","Restore preview · %1 notes\nFiles added %2 · replaced %3 · unchanged %4\nOriginal media and clipboard history are excluded.\n\n").arg(notes).arg(created).arg(changed).arg(unchanged);
    if(QMessageBox::question(owner,title,summary+ui::tr("请仅导入可信备份。下次启动时先备份当前数据，再替换设置、分组和同名便签。其他便签保留。继续吗？","Use trusted backups only. On restart, save current data, then replace settings, groups and matching notes. Other notes stay. Continue?"),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes||!guard)return;
    if(!safe(root)||QFileInfo::exists(path(root,"restore-journal.lbbackup"))||!save(path(root,"pending-restore.lbbackup"),bytes)){
        QMessageBox::warning(owner,title,ui::tr("无法写入数据目录。","Could not write the data folder."));return;
    }
    QMessageBox::information(owner,title,ui::tr("已验证。请从托盘退出轻块桌面，再重新启动以恢复。","Verified. Quit from the tray and reopen Light Block to restore."));
}
inline bool fixture_tests(){
    QTemporaryDir temp;if(!temp.isValid())return false;
    auto root=temp.path();QDir dir(root);if(!dir.mkpath("notes"))return false;
    // Only note bodies contribute to the restore summary, never style/sidecar files.
    for(int count:{0,1,20}){
        QStringList names{"capture-styles.txt","notes/note-demo.txt.ini"};
        for(int i=0;i<count;++i)names.append("notes/note-"+QString::number(i)+".txt");
        if(std::count_if(names.cbegin(),names.cend(),noteBody)!=count)return false;
    }
    for(int count:{9999,10000,10001,10003,lb::organizer::entry_limit,lb::organizer::entry_limit+1}){
        QByteArray json=R"({"schema":1,"groups":[{"id":"docs"}],"entries":[)";
        for(int i=0;i<count;++i){
            if(i)json+=',';
            json+=R"({"path":"C:/Test/)"+QByteArray::number(i)+R"(.txt","group":"docs"})";
        }
        json+="]}";
        if(valid("organizer.json",json)!=(count<=lb::organizer::entry_limit))return false;
    }
    QString name="notes/note-test.txt";
    QString text="[appearance]\r\ndark=1\r\n[organizer]\r\norganizer_screen=7\r\n";
    QByteArray ini("\xff\xfe",2);ini.append(reinterpret_cast<const char*>(text.utf16()),text.size()*2);
    if(!valid("note-preferences.json",R"({"tone":2,"minimal":true,"tint":"#a6e4ca","accent":"#2288ff"})")||
       valid("note-preferences.json",R"({"tone":9,"minimal":true,"tint":"#a6e4ca","accent":"#2288ff"})"))return false;
    if(!valid(name,QByteArray(noteBodyBytes,'x'))||!valid(name,QByteArray(noteBodyBytes-1,'x'))||
        valid(name,QByteArray(noteBodyBytes+1,'x'))||valid(name,QByteArray(2*noteBodyBytes,'x'))||valid(name,QByteArray("\xff")))return false;
    {
        QTemporaryDir recovery;if(!recovery.isValid())return false;
        Files decoded,large;QByteArray raw(noteBodyBytes+1,'a');
        if(decode(encode({{"settings.ini",ini},{name,raw}}),decoded,&large)||!decoded.isEmpty()||large.size()!=1)return false;
        auto directory=recoverLargeNotes(recovery.path(),root,large);
        if(directory.isEmpty()||read(path(directory,"note-test.txt"),raw.size())!=raw||!recoverLargeNotes(root,root,large).isEmpty())return false;
    }
    QByteArray style;
    for(int v=1;v<=3;v++){
        QByteArray row="123 3 0 24 14 0 0 0 0 0 \"Segoe UI\"";
        if(v>1)row+=" 0 0 2 0 2 0 0 0 0 0";
        if(v>2)row+=" 2 -1 -1 100 5 10";
        style=QByteArray::number(v)+"\n"+(row+"\n").repeated(7);
        Files round;
        QTemporaryDir isolated;auto test=isolated.path();
        if(!isolated.isValid()||!apply(test,{{"settings.ini",ini},{name,"original"},{"capture-styles.txt",style}}))return false;
        daily(test);
        auto dest=path(test,"pending-restore.lbbackup"),source=path(test,"capture-styles.txt");
        if(backupState!=1||!snapshot(test,dest)||!save(path(test,name),"new")||restore(test)!=1||read(source,8192)!=style||
           read(path(test,name),100)!="original"||!snapshot(test,dest))return false;
        auto good=read(dest,MaxEncoded);
        if(!save(source,style.left(15))||snapshot(test,dest)||read(dest,MaxEncoded)!=good)return false;
        if(!decode(encode({{"settings.ini",ini},{"capture-styles.txt",style}}),round)||round.value("capture-styles.txt")!=style||
           valid("capture-styles.txt",style.left(12))||valid("capture-styles.txt",style+"bad"))return false;
    }
    if(valid("capture-styles.txt","1\n")||valid("capture-styles.txt","4"+style.mid(1)))return false;
    Files files{{"capture-styles.txt",style},{"settings.ini",ini},{name,"old"},{"organizer.json",R"({"schema":1,"groups":[{"id":"docs"}],"entries":[]})"}};
    if(!apply(root,files)||!save(dir.filePath("clipboard.dat"),"private"))return false;
    auto file=dir.filePath("pending-restore.lbbackup");Files decoded;
    if(!snapshot(root,file)||!decode(read(file,MaxEncoded),decoded)||decoded!=files)return false;
    auto latest=files;latest[name]="updated";latest["organizer.json"]=R"({"schema":1,"groups":[{"id":"updated"}],"entries":[]})";
    auto exportFile=dir.filePath("manual.lbbackup");
    if(!apply(root,latest)||!snapshot(root,exportFile)||!decode(read(exportFile,MaxEncoded),decoded)||decoded!=latest)return false;
    if(!save(dir.filePath("organizer.json"),"{")||snapshot(root,exportFile)||!decode(read(exportFile,MaxEncoded),decoded)||decoded!=latest||!apply(root,files))return false;
    auto bad=encode(files);bad[bad.size()-2]='!';
    if(decode(bad,decoded))return false;
    auto evil=files;evil["notes/../test.txt"]="bad";if(decode(encode(evil),decoded))return false;
    if(!save(dir.filePath(name),"new")||restore(root)!=1||read(dir.filePath(name),99)!="old")return false;
    auto newer=files;newer[name]="replaced";newer["notes/note-extra.txt"]="extra";
    if(!save(file,encode(newer))||!save(dir.filePath("restore-journal.lbbackup"),encode(files))||!apply(root,newer)||
       restore(root)!=0||read(dir.filePath(name),99)!="old"||dir.exists("notes/note-extra.txt"))return false;
    auto backups=QDir(dir.filePath("backups"));
    for(int n=1;n<=4;++n)if(!save(backups.filePath("daily-2020010"+QString::number(n)+".lbbackup"),encode(files)))return false;
    daily(root);if(backupState.load()!=1)return false;
    auto success=statusText();
    // A regular file in place of the backups directory simulates denied creation.
    QTemporaryDir broken;if(!broken.isValid()||!save(path(broken.path(),"backups"),"block"))return false;
    daily(broken.path());if(backupState.load()>=0||statusText()==success)return false;
    daily(root);if(backupState.load()!=1||statusText()!=success)return false;
    return backups.entryList({"daily-*.lbbackup"},QDir::Files).size()==3&&backups.entryList({"before-*.lbbackup"},QDir::Files).size()==1;
}
}
extern "C" __declspec(dllexport) int LightBlockRestoreProfileV2(wchar_t const* data,UiPlusApi const* backend){
    if(!backend||backend->version!=LB_PLUS_ABI||backend->size<sizeof(UiPlusApi))return -1;
    ui::backup::restoring=backend;
    auto reset=qScopeGuard([]{ui::backup::restoring=nullptr;});
    try{return ui::backup::restore(ui::s(data));}catch(...){return -1;}
}
