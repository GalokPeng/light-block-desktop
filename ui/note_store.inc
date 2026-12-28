// Included in notes.cpp. TXT remains a portable, readable source of truth.
// Styles are ranges over that exact body, never HTML or external resources.
QString fixture_notes_root;
QString noteKey(QString file){
    QFileInfo info(QDir::fromNativeSeparators(file));
    auto real=info.canonicalFilePath();
    return QDir::cleanPath(real.isEmpty()||info.isSymLink()?info.absoluteFilePath():real);
}
QString notesRoot(){return fixture_notes_root.isEmpty()?noteKey(s(state.data)+"/notes"):fixture_notes_root;}
QString newFile(){return notesRoot()+"/note-"+QUuid::createUuid().toString(QUuid::Id128)+".txt";}
bool storeBytes(QString path,QByteArray const& bytes){
    QSaveFile out(path);
    return out.open(QIODevice::WriteOnly)&&out.write(bytes)==bytes.size()&&out.commit();
}
QJsonObject loadObject(QString path){
    QFile f(path);if(!f.open(QIODevice::ReadOnly)||f.size()>9*1024*1024)return {};
    return QJsonDocument::fromJson(f.read(9*1024*1024)).object();
}
QByteArray encode(QJsonObject const& data){return QJsonDocument(data).toJson(QJsonDocument::Compact);}
QString digest(QString const& body){return QString::fromLatin1(QCryptographicHash::hash(body.toUtf8(),QCryptographicHash::Sha256).toHex());}
QImage boundedImage(QString path,int edge);
QStringList images(QString const& path);
QString imageId(QString const& path){
    static const QRegularExpression pattern(R"(\.img-([a-f0-9]{32})\.png$)");
    return pattern.match(path).captured(1);
}
QString imagePath(QTextDocument* doc,QString id){
    static const QRegularExpression valid(R"(\A[a-f0-9]{32}\z)");
    auto name=doc->property("noteFile").toString();
    return valid.match(id).hasMatch()&&!name.isEmpty()?name+".img-"+id+".png":QString();
}
QString imageUri(QString id){return "lbnote:/"+id;}
QString displayText(QString t){
    return t.replace(QChar::ObjectReplacementCharacter,ui::tr("〔图片〕","[Image]"));
}
// An image reference is a per-note UUID, never a pasted URL or file path.
QTextImageFormat photoFormat(QTextDocument* doc,QString id,QSize intrinsic,QImage initial={}){
    QTextImageFormat fmt;auto path=imagePath(doc,id);
    QFileInfo file(path);
    if(path.isEmpty()||!file.isFile()||file.isSymLink())return fmt;
    if(!intrinsic.isValid()||intrinsic.isEmpty())intrinsic=QImageReader(path).size();
    if(intrinsic.isEmpty()||qint64(intrinsic.width())*intrinsic.height()>24000000)return fmt;
    auto size=intrinsic.boundedTo({204,148});
    if(size!=intrinsic)size=intrinsic.scaled(204,148,Qt::KeepAspectRatio);
    fmt.setName(imageUri(id));fmt.setWidth(std::max(1,size.width()));fmt.setHeight(std::max(1,size.height()));
    fmt.setProperty(QTextFormat::ImageAltText,ui::tr("附图","Image"));
    QUrl uri(fmt.name());
    if(!initial.isNull()){
        doc->addResource(QTextDocument::ImageResource,uri,initial.scaled(408,296,Qt::KeepAspectRatio,Qt::SmoothTransformation));
    }else{
        QImage blank(1,1,QImage::Format_RGB32);blank.fill(QColor("#527270"));
        doc->addResource(QTextDocument::ImageResource,uri,blank);
        auto watcher=new QFutureWatcher<QImage>(doc);
        QObject::connect(watcher,&QFutureWatcherBase::finished,doc,[doc,watcher,uri]{
            auto pic=watcher->result();watcher->deleteLater();if(pic.isNull())return;
            doc->addResource(QTextDocument::ImageResource,uri,pic);
            doc->markContentsDirty(0,doc->characterCount());
        });
        watcher->setFuture(QtConcurrent::run(boundedImage,path,408));
    }
    return fmt;
}
bool putPhoto(QTextCursor c,QString path,QImage img={}){
    auto doc=c.document();if(!doc)return false;
    auto fmt=photoFormat(doc,imageId(path),img.size(),img);
    if(fmt.name().isEmpty())return false;
    c.beginEditBlock();c.clearSelection();
    if(!c.atBlockStart())c.insertBlock(QTextBlockFormat{},QTextCharFormat{});
    c.insertImage(fmt);
    c.insertBlock(QTextBlockFormat{},QTextCharFormat{});c.endEditBlock();return true;
}
QJsonArray styles(QTextDocument* doc){
    QJsonArray runs;
    for(auto b=doc->begin();b.isValid();b=b.next())for(auto it=b.begin();!it.atEnd();++it){
        auto span=it.fragment();auto fmt=span.charFormat();
        int bits=(fmt.fontWeight()>=QFont::DemiBold?1:0)|(fmt.fontItalic()?2:0)|(fmt.fontStrikeOut()?4:0);
        auto color=[](QBrush brush){return brush.style()==Qt::SolidPattern?brush.color().name():QString();};
        auto ink=color(fmt.foreground()),bg=color(fmt.background());int pt=qRound(fmt.fontPointSize());
        if(fmt.isImageFormat()){
            auto im=fmt.toImageFormat();
            runs.append(QJsonArray{span.position(),span.length(),0,0,"","",QUrl(im.name()).path().mid(1),qRound(im.width()),qRound(im.height())});
        }else if(bits||pt||!ink.isEmpty()||!bg.isEmpty())runs.append(QJsonArray{span.position(),span.length(),bits,pt,ink,bg});
        if(runs.size()>32768)return runs;
    }
    return runs;
}
void applyStyles(QTextDocument* doc,QJsonArray const& rows){
    if(rows.size()>32768)return;
    QTextCursor c(doc);c.beginEditBlock();int last=0;
    for(auto row:rows){
        auto a=row.toArray();if(a.size()!=6&&a.size()!=9)continue;
        int at=a.at(0).toInt(-1),len=a.at(1).toInt(),flags=a.at(2).toInt(),sz=a.at(3).toInt();
        if(at<last||len<=0||at>=doc->characterCount()||len>doc->characterCount()-1-at)continue;
        last=at+len;QTextCharFormat fmt;
        if(flags&1)fmt.setFontWeight(QFont::Bold);
        if(flags&2)fmt.setFontItalic(true);
        if(flags&4)fmt.setFontStrikeOut(true);
        if(sz>=8&&sz<=48)fmt.setFontPointSize(sz);
        QColor ink(a.at(4).toString()),bg(a.at(5).toString());
        if(ink.isValid())fmt.setForeground(ink);
        if(bg.isValid())fmt.setBackground(bg);
        if(a.size()==9){
            if(len!=1||doc->characterAt(at)!=QChar::ObjectReplacementCharacter)continue;
            auto img=photoFormat(doc,a.at(6).toString(),QSize(a.at(7).toInt(),a.at(8).toInt()));
            if(img.name().isEmpty())continue;
            fmt=img;
        }
        c.setPosition(at);c.setPosition(last,QTextCursor::KeepAnchor);c.setCharFormat(fmt);
    }
    c.endEditBlock();
}
QJsonObject snapshot(QString title,QString text,QJsonArray runs){
    return {{"version",1},{"title",title},{"text",text},{"runs",runs}};
}
bool validSnapshot(QJsonObject const& data){
    return data["version"].toInt()==1&&data["text"].isString()&&data["text"].toString().toUtf8().size()<=note_limit&&
        data["title"].isString()&&data["runs"].isArray()&&data["runs"].toArray().size()<=32768;
}
QJsonArray savedStyles(QString path,QString const& body){
    auto data=loadObject(path+".rich");
    return data.value("hash").toString()==digest(body)?data.value("runs").toArray():QJsonArray{};
}
QStringList sidecars(QString path,QString suffix){
    QFileInfo f(path);return f.dir().entryList({f.fileName()+suffix},QDir::Files|QDir::NoSymLinks,QDir::Name|QDir::Reversed);
}
bool safeBase(QString const& path,QString const& root=notesRoot()){
    static QRegularExpression pattern(R"(^note-[a-zA-Z0-9_-]{1,128}\.txt$)");
    QFileInfo file(path);
    return pattern.match(file.fileName()).hasMatch()&&file.absolutePath()==root&&!file.isSymLink()&&
        !(GetFileAttributesW(w(QDir::toNativeSeparators(file.absolutePath())))&FILE_ATTRIBUTE_REPARSE_POINT);
}
bool history(QString const& file,QJsonObject previous){
    auto bytes=encode(previous);
    if(bytes.size()>9*1024*1024)return false;
    auto dir=QFileInfo(file).dir();
    auto entries=sidecars(file,".rev-*");
    static QRegularExpression versionName(R"(\.rev-[0-9]+-[a-f0-9]{32}$)");
    entries.removeIf([](QString const& s){return !versionName.match(s).hasMatch();});
    if(!entries.isEmpty()&&loadObject(dir.filePath(entries.first()))==previous)return true;
    if(!storeBytes(file+".rev-"+QString::number(QDateTime::currentMSecsSinceEpoch())+"-"+QUuid::createUuid().toString(QUuid::Id128),bytes))return false;
    qint64 size=bytes.size();int count=1;
    for(auto name:entries){
        auto path=dir.filePath(name);
        size+=QFileInfo(path).size();
        if(++count>12||size>12*1024*1024)QFile::remove(path);
    }
    return true;
}
std::map<QString,QPointer<QTextDocument>> documents;
void release_idle_documents();
void loadDoc(QTextDocument* doc,QString file,QString body){
    doc->setProperty("noteFile",file);doc->setUndoRedoEnabled(false);doc->setPlainText(body);
    auto rich=loadObject(file+".rich");auto hash=digest(body);
    if(rich["hash"].toString()==hash)applyStyles(doc,rich["runs"].toArray());
    // Upgrade legacy attachments in the view. Loading alone never rewrites the source.
    if(!body.contains(QChar::ObjectReplacementCharacter)&&!rich["inline"].toBool()){
        QTextCursor end(doc);end.movePosition(QTextCursor::End);
        for(auto const& path:images(file).mid(0,12))putPhoto(end,path);
    }
    doc->setUndoRedoEnabled(true);doc->setModified(false);
    doc->setProperty("disk",hash);doc->setProperty("noteFile",file);
}
QTextDocument* document(QString const& path){
    auto file=noteKey(path);auto& value=documents[file];
    if(!value){
        value=new QTextDocument(qApp);value->setDocumentMargin(0);
        loadDoc(value,file,read(file));
    }
    return value;
}
QString storedTitle(QString const& file){return QSettings(metadata(file),QSettings::IniFormat).value("note/title").toString();}
bool draft(QString const& file,QTextDocument* doc,QString const& title){
    auto record=snapshot(title,doc->toPlainText(),styles(doc));
    record["base"]=doc->property("disk").toString();
    auto bytes=encode(record);
    return validSnapshot(record)&&bytes.size()<=9*1024*1024&&storeBytes(file+".draft",bytes);
}
bool persist(QString const& file,QTextDocument* doc,QString title){
    bool valid=false;auto old=read(file,&valid);
    auto text=doc->toPlainText();auto runs=styles(doc);
    if(!valid||text.toUtf8().size()>note_limit||runs.size()>32768)return false;
    auto base=doc->property("disk").toString();
    auto hash=digest(text);
    if(base!=digest(old)&&text!=old){draft(file,doc,title);return false;}
    auto priorTitle=storedTitle(file);auto prev=savedStyles(file,old);
    bool change=old!=text||prev!=runs||priorTitle!=title;
    if(change){
        auto record=snapshot(title,text,runs);record["base"]=base;
        auto bytes=encode(record);
        if(bytes.size()>9*1024*1024||!storeBytes(file+".draft",bytes))return false;
        if((!old.isEmpty()||!priorTitle.isEmpty())&&!history(file,snapshot(priorTitle,old,prev)))return false;
        if(old!=text&&!write(file,text))return false;
        doc->setProperty("disk",hash);
        if(!runs.isEmpty()||QFileInfo::exists(file+".rich")||!images(file).isEmpty()){
            if(!storeBytes(file+".rich",encode({{"hash",hash},{"runs",runs},{"inline",true}})))return false;
        }
        if(priorTitle!=title){
            QSettings m(metadata(file),QSettings::IniFormat);m.setValue("note/title",title);m.sync();
            if(m.status()!=QSettings::NoError)return false;
        }
    }
    doc->setModified(false);QFile::remove(file+".draft");return true;
}
// Recover a separate copy if the disk body changed, never overwrite either edit.
bool recoverDraft(QString const& file){
    if(!QFileInfo::exists(file+".draft"))return true;
    auto data=loadObject(file+".draft");if(!validSnapshot(data))return false;
    bool valid=false;auto old=read(file,&valid);if(!valid)return false;
    auto body=data["text"].toString(),title=data["title"].toString();
    bool conflict=digest(old)!=data["base"].toString()&&body!=old;
    auto dest=conflict?newFile():file;
    if(!conflict&&body==old&&title==storedTitle(file)&&savedStyles(file,old)==data["runs"].toArray())
        return QFile::remove(file+".draft");
    if(!conflict&&!history(file,snapshot(storedTitle(file),old,savedStyles(file,old))))return false;
    auto rich=encode({{"hash",digest(body)},{"runs",data["runs"]},{"inline",true}});
    if(rich.size()>9*1024*1024)return false;
    auto saveMeta=[&]{
        QSettings meta(metadata(dest),QSettings::IniFormat);
        meta.setValue("note/title",conflict?ui::tr("恢复副本 · ","Recovered · ")+title:title);
        meta.setValue("note/recovered",1);meta.sync();
        return meta.status()==QSettings::NoError;
    };
    if(conflict){
        // The TXT file is what the index discovers. Publish it last, after all
        // media, formatting and metadata are durable. Roll back our own copies only.
        QStringList created;
        auto copy=[&](QString const& suffix){
            auto src=file+suffix;QFileInfo info(src);
            if(!info.exists())return true;
            if(info.isSymLink()||!info.isFile()||info.size()>24*1024*1024||!QFile::copy(src,dest+suffix))return false;
            created<<dest+suffix;return true;
        };
        if(QFileInfo::exists(dest)||QFileInfo::exists(dest+".rich")||QFileInfo::exists(metadata(dest)))return false;
        auto photos=images(file);
        bool ok=photos.size()<=12&&copy(".background.jpg");
        for(auto const& picture:photos){
            if(!ok||imageId(picture).isEmpty()||!copy(picture.mid(file.size()))){ok=false;break;}
        }
        if(!ok||!storeBytes(dest+".rich",rich)||!saveMeta()||!write(dest,body)){
            for(auto const& path:created)QFile::remove(path);
            QFile::remove(dest+".rich");QFile::remove(metadata(dest));
            return false;
        }
    }else if(!write(dest,body)||!storeBytes(dest+".rich",rich)||!saveMeta())return false;
    return QFile::remove(file+".draft");
}
bool purge(QString const& file){
    if(!safeBase(file)||!QSettings(metadata(file),QSettings::IniFormat).value("note/deleted").toBool())return false;
    auto dir=QFileInfo(file).dir();
    static QRegularExpression owned(R"(^\.(?:background\.jpg|rich|draft|rev-[0-9]+-[a-f0-9]{32}|img-[a-f0-9]{32}\.png)$)");
    for(auto suffix:{".background.jpg",".rev-*",".img-*.png",".rich",".draft"})
        for(auto name:sidecars(file,suffix))if(owned.match(name.mid(QFileInfo(file).fileName().size())).hasMatch()&&!QFile::remove(dir.filePath(name)))return false;
    if(QFile::exists(file)&&!QFile::remove(file))return false;
    return QFile::remove(metadata(file));
}
