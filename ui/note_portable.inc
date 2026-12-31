// Length-prefixed records. File paths are never taken from a portable note.
namespace portable_notes {
constexpr qint64 maxSize=96*1024*1024;
constexpr int maxNotes=128;
struct Bundle {
    std::shared_ptr<QTemporaryDir> temp;
    QList<QPair<QString,QString>> files;
    QStringList titles;
    int pictures{},missing{},duplicates{};qint64 bytes{};
    bool valid{};
};
bool regular(QString const& path){
    auto attr=GetFileAttributesW(w(QDir::toNativeSeparators(path)));
    return attr!=INVALID_FILE_ATTRIBUTES&&!(attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY));
}
bool stream(QIODevice& io,QByteArray& data,int limit,bool writing){
    if(writing){
        if(data.size()>limit||io.pos()+data.size()+36>maxSize)return false;
        quint32 n=quint32(data.size());
        if(io.write(reinterpret_cast<const char*>(&n),4)!=4||io.write(data)!=data.size())return false;
        return io.write(QCryptographicHash::hash(data,QCryptographicHash::Sha256))==32;
    }
    quint32 n{};if(io.read(reinterpret_cast<char*>(&n),4)!=4||n>quint32(limit))return false;
    data=io.read(n);
    return data.size()==n&&io.read(32)==QCryptographicHash::hash(data,QCryptographicHash::Sha256);
}
bool imageOk(QByteArray& bytes,bool bg){
    QBuffer buffer(&bytes);buffer.open(QIODevice::ReadOnly);
    QImageReader im(&buffer,bg?"jpeg":"png");im.setAutoDetectImageFormat(false);
    const auto size=im.size();
    if(size.isEmpty()||size.width()>24000||size.height()>24000||qint64(size.width())*size.height()>24000000)return false;
    im.setScaledSize(size.scaled(128,128,Qt::KeepAspectRatio));return !im.read().isNull();
}
bool assets(const QJsonObject& obj,QStringList& ids){
    if(!validSnapshot(obj)||obj.value("title").toString().size()>4096||obj.value("category").toString().size()>128)return false;
    static const QRegularExpression id(R"(\A[a-f0-9]{32}\z)");
    const auto text=obj.value("text").toString();int last=0;
    for(auto row:obj.value("runs").toArray()){
        auto a=row.toArray();if(a.size()!=6&&a.size()!=9)return false;
        int pos=a.at(0).toInt(-1),len=a.at(1).toInt();
        if(pos<last||len<1||pos>text.size()||len>text.size()-pos)return false;
        last=pos+len;
        if(a.size()!=9)continue;
        auto key=a.at(6).toString();
        if(len!=1||text[pos]!=QChar::ObjectReplacementCharacter||!id.match(key).hasMatch())return false;
        auto suffix=".img-"+key+".png";
        if(!ids.contains(suffix))ids<<suffix;
        if(ids.size()>12)return false;
    }
    if(obj["background"].toBool())ids<<".background.jpg";
    return true;
}
Bundle build(const QStringList& paths,const QString& root){
    Bundle b;if(paths.empty()||paths.size()>maxNotes)return b;
    b.temp=std::make_shared<QTemporaryDir>();if(!b.temp->isValid())return b;
    QFile file(b.temp->filePath("notes"));if(!file.open(QIODevice::WriteOnly)||file.write("LBNotes/1\n")!=10)return b;
    for(const auto& path:paths){
        if(!safeBase(path,root)||!regular(path))return b;
        bool ok{};auto text=read(path,&ok);if(!ok)return b;
        if(QFileInfo::exists(metadata(path))&&!regular(metadata(path)))return b;
        QSettings meta(metadata(path),QSettings::IniFormat);
        if(meta.value("note/deleted").toBool())return b;
        auto title=meta.value("note/title").toString();
        auto rich=path+".rich";
        if(QFileInfo::exists(rich)&&!regular(rich))return b;
        auto styles=loadObject(rich);
        if(QFileInfo::exists(rich)&&styles["hash"].toString()!=digest(text))return b;
        auto runs=styles["runs"].toArray();
        if(!styles["inline"].toBool()&&!text.contains(QChar::ObjectReplacementCharacter)){
            for(const auto& photo:images(path).mid(0,12)){
                text.append('\n');runs.append(QJsonArray{int(text.size()),1,0,0,"","",imageId(photo),180,120});
                text.append(QChar::ObjectReplacementCharacter);
            }
        }
        auto obj=snapshot(title,text,runs);
        obj["category"]=meta.value("note/category").toString();
        obj["color"]=meta.value("note/color",16771992).toInt()&0xffffff;
        obj["done"]=meta.value("note/done").toBool();
        obj["background"]=QFileInfo::exists(backgroundFile(path));
        QStringList ids;auto record=encode(obj);
        if(meta.status()!=QSettings::NoError||!assets(obj,ids)||!stream(file,record,ui::noteRichBytes,true))return b;
        for(const auto& suffix:ids){
            QFile pic(path+suffix);
            if(!regular(pic.fileName())||!pic.open(QIODevice::ReadOnly)||pic.size()>24*1024*1024){++b.missing;continue;}
            auto data=pic.read(24*1024*1024+1);
            if(data.size()!=pic.size()||!imageOk(data,suffix.endsWith(".jpg"))){++b.missing;continue;}
            if(!stream(file,data,24*1024*1024,true))return b;
            ++b.pictures;
        }
        b.titles<<title;
    }
    QByteArray end;
    if(b.missing||!stream(file,end,0,true)||!file.flush())return b;
    b.bytes=file.size();b.valid=true;return b;
}
bool publish(const Bundle& b,QString dest,QString root){
    if(!b.valid||!b.temp||QFileInfo(dest).isSymLink())return false;
    auto target=QFileInfo(dest).dir().canonicalPath();
    if(target.isEmpty()||(target+"/").startsWith(QDir(root).canonicalPath()+"/",Qt::CaseInsensitive))return false;
    QFile src(b.temp->filePath("notes"));QSaveFile out(dest);
    if(!src.open(QIODevice::ReadOnly)||!out.open(QIODevice::WriteOnly))return false;
    while(!src.atEnd()){
        auto chunk=src.read(256*1024);
        if(chunk.isEmpty()||out.write(chunk)!=chunk.size())return false;
    }
    return out.pos()==b.bytes&&out.commit();
}
Bundle inspect(QString source,QString root,QSet<QString> titles){
    Bundle b;QFile f(source);
    if(!regular(source)||!f.open(QIODevice::ReadOnly)||f.size()>maxSize||f.read(10)!="LBNotes/1\n")return b;
    b.bytes=f.size();if(!QDir().mkpath(root)||!safeBase(root+"/note-check.txt",root))return b;
    b.temp=std::make_shared<QTemporaryDir>(root+"/.transfer-XXXXXX");if(!b.temp->isValid())return b;
    while(true){
        QByteArray record;if(!stream(f,record,ui::noteRichBytes,false))return b;
        if(record.isEmpty())break;
        if(b.titles.size()>=maxNotes)return b;
        const auto obj=QJsonDocument::fromJson(record).object();
        QStringList ids;if(!assets(obj,ids))return b;
        auto title=obj["title"].toString(),text=obj["text"].toString();
        if(titles.contains(title))++b.duplicates;
        titles.insert(title);b.titles<<title;
        auto base="note-"+QUuid::createUuid().toString(QUuid::Id128)+".txt";
        auto stage=b.temp->filePath(base),dest=root+"/"+base;
        auto add=[&](QString suffix,const QByteArray& bytes){
            if(!storeBytes(stage+suffix,bytes))return false;
            b.files.append({stage+suffix,dest+suffix});return true;
        };
        for(const auto& suffix:ids){
            QByteArray data;
            if(!stream(f,data,24*1024*1024,false)||!imageOk(data,suffix.endsWith(".jpg"))||!add(suffix,data))return b;
            ++b.pictures;
        }
        {
            QSettings m(metadata(stage),QSettings::IniFormat);
            m.setValue("note/title",title);m.setValue("note/category",obj["category"].toString());
            m.setValue("note/done",obj["done"].toBool());m.setValue("note/color",obj["color"].toInt()&0xffffff);
            m.setValue("note/pinned",false);m.sync();if(m.status()!=QSettings::NoError)return b;
        }
        b.files.append({metadata(stage),metadata(dest)});
        if(!add(".rich",encode({{"hash",digest(text)},{"runs",obj["runs"]},{"inline",true}}))||!add("",text.toUtf8()))return b;
    }
    b.valid=!b.titles.isEmpty()&&f.atEnd()&&f.pos()==b.bytes;return b;
}
bool commit(const Bundle& b){
    if(!b.valid||!b.temp)return false;
    int n=0;
    for(const auto& pair:b.files){
        if(!regular(pair.first)||!QFile::rename(pair.first,pair.second)){
            while(n>0){const auto& old=b.files[--n];QFile::rename(old.second,old.first);}
            return false;
        }
        ++n;
    }
    return true;
}

template<class Fn> auto run(QWidget* owner,Fn fn){
    QProgressDialog progress(ui::tr("正在校验图文便签…","Checking notes…"),{},0,0,owner);
    progress.setCancelButton(nullptr);progress.setWindowModality(Qt::ApplicationModal);
    QFutureWatcher<decltype(fn())> watcher;QEventLoop loop;
    QObject::connect(&watcher,&QFutureWatcherBase::finished,&loop,&QEventLoop::quit);
    watcher.setFuture(QtConcurrent::run(fn));progress.show();
    if(!watcher.isFinished())loop.exec(QEventLoop::ExcludeUserInputEvents);
    return watcher.result();
}
void transfer(QStringList paths,bool importing){
    QPointer<QWidget> owner=page.window;
    auto root=notesRoot(),title=ui::tr("图文便签包","Portable notes");
    if(!notes_flush_all()){if(owner)page.status->setText(save_error());return;}
    auto file=importing?dialogs::open(owner,title,{},"Light Block (*.lbnotes)"):dialogs::save(owner,title,"LightBlock.lbnotes","Light Block (*.lbnotes)");
    if(!owner||file.isEmpty())return;
    if(!importing&&!file.endsWith(".lbnotes",Qt::CaseInsensitive)){
        file+=".lbnotes";
        if(QFileInfo::exists(file)&&QMessageBox::question(owner,title,ui::tr("文件已存在，确认替换？","The file exists. Replace it?"),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
        if(!owner)return;
    }
    QSet<QString> titles;
    for(const auto& item:std::as_const(page.index))titles.insert(item.title);
    auto b=run(owner,[=]{return importing?inspect(file,root,titles):build(paths,root);});
    if(!owner)return;
    if(!b.valid){
        auto msg=b.missing?ui::tr("有 %1 张图片缺失或不可读，请检查后重试。","%1 missing or unreadable images.").arg(b.missing):
            ui::tr("无法校验文件。请检查格式、剩余空间和上限（128 条，96 MiB）。","Check format, disk space and limits (128 notes, 96 MiB).");
        QMessageBox::warning(owner,title,msg);return;
    }
    auto detail=ui::tr("%1 条便签 · %2 张图片（含背景） · %3 MiB\n","%1 notes · %2 images including backgrounds · %3 MiB\n")
        .arg(b.titles.size()).arg(b.pictures).arg(double(b.bytes)/1048576,0,'f',2);
    detail+=importing?ui::tr("同名 %1 条。全部创建为新便签，不覆盖已有内容，不启用提醒或桌面显示。","%1 matching titles. Create new unpinned notes without reminders. Originals stay unchanged.").arg(b.duplicates):
        ui::tr("仅导出所选便签和引用图片，不含历史版本。文件未加密，请妥善保管。","Only selected notes and linked images. No history. Keep this unencrypted file private.");
    if(QMessageBox::question(owner,title,detail,QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes||!owner)return;
    bool ok=run(owner,[=]{return importing?commit(b):publish(b,file,root);});
    if(!owner)return;
    if(ok&&importing){page.query->clear();page.filter->setCurrentIndex(0);page.category->setCurrentIndex(0);list_notes();}
    if(ok)QMessageBox::information(owner,title,importing?ui::tr("已导入便签。","Notes imported."):ui::tr("已导出便签。","Notes exported."));
    else QMessageBox::warning(owner,title,ui::tr("未能完成，请检查文件位置、权限和磁盘空间。","Could not finish. Check location, permissions and free space."));
}
}
