// Included inside ui::plus. Decoding and encoder verification stay off the UI thread.
inline QString convertWallpaper(QString source,int kind,QString prefix,std::shared_ptr<std::atomic_bool> stop){
    if(stop->load())return {};
    if(!kind){
        QImageReader reader(source);reader.setAutoTransform(true);
        auto size=reader.size();
        if(!size.isValid()||qint64(size.width())*size.height()>64000000)return {};
        auto image=reader.read();if(image.isNull()||stop->load())return {};
        if(image.width()>3840||image.height()>2160)
            image=image.scaled(3840,2160,Qt::KeepAspectRatio,Qt::SmoothTransformation);
        auto png=image.hasAlphaChannel();
        auto out=prefix+(png?".png":".jpg");
        if(image.save(out,png?"PNG":"JPEG",png?10:86)&&!stop->load()&&QImageReader(out).read().size()==image.size())return out;
        QFile::remove(out);return {};
    }
    auto exe=verified();if(exe.isEmpty()||stop->load())return {};
    auto out=prefix+".mp4";
    QProcess process;process.setProgram(exe);
    process.setArguments({"-nostdin","-hide_banner","-loglevel","error","-xerror","-n","-protocol_whitelist","file,pipe","-threads","2","-i",source,
        "-map","0:v:0","-map","0:a:0?","-filter_threads","2","-vf","scale=w='min(1280,iw)':h='min(720,ih)':force_original_aspect_ratio=decrease:force_divisible_by=2",
        "-fpsmax","24","-threads","2","-c:v","libx264","-preset","veryfast","-crf","20","-pix_fmt","yuv420p","-c:a","aac","-b:a","128k","-movflags","+faststart",out});
    process.start();
    if(!process.waitForStarted(5000))return {};
    while(!process.waitForFinished(150)&&process.state()!=QProcess::NotRunning){
        if(stop->load()){process.kill();process.waitForFinished();break;}
        process.readAllStandardError();
    }
    if(!stop->load()&&process.exitStatus()==QProcess::NormalExit&&!process.exitCode()&&QFileInfo(out).size()>0&&!probe(out).isEmpty())return out;
    QFile::remove(out);return {};
}
inline QJsonObject relinkAlbums(QJsonObject data,QString const& from,QString const& to){
    for(auto key:data.keys()){
        auto ids=data[key].toString().split('\n',Qt::SkipEmptyParts);
        if(!ids.contains(from))continue;
        ids[ids.indexOf(from)]=to;ids.removeDuplicates();data[key]=ids.join('\n');
    }
    return data;
}
inline bool commitConversion(QString const& source,QString const& dest,QString const& oldTitle,QString const& title,
                             QString const& safe,bool replace,int ready,bool& rolledBack,std::function<int(int)> retire){
    auto previous=read();auto json=previous;auto names=json["wallpaperNames"].toObject();
    if(replace){
        names.remove(nameKey(source));
        for(QString key:{"rotationSet","daySet","nightSet"}){
            auto ids=selectionIds(json[key].toString());
            int n=ids.indexOf(assetId(source));
            if(n>=0){ids[n]=assetId(dest);ids.removeDuplicates();json[key]=ids.join('\n');}
        }
    }
    if(title!=safe||(replace&&oldTitle!=title))names[nameKey(dest)]=replace?oldTitle:title;
    if(!names.isEmpty()||json.contains("wallpaperNames"))json["wallpaperNames"]=names;
    QFile settings(s(state.data)+"/preferences.json");
    bool readable=!settings.exists()||(settings.open(QIODevice::ReadOnly)&&settings.size()<=1024*1024&&QJsonDocument::fromJson(settings.readAll()).isObject());
    settings.close();
    const auto albumPath=sets::path("albums");
    const bool hasAlbums=replace&&QFileInfo::exists(albumPath);
    const auto oldData=hasAlbums?backup::read(albumPath,8*1024*1024):QByteArray{};
    if(hasAlbums&&!backup::valid("albums.json",oldData))readable=false;
    auto albums=QJsonDocument::fromJson(oldData).object();
    auto migrated=relinkAlbums(albums,assetId(source),assetId(dest));
    const bool changed=albums!=migrated;
    auto data=QJsonDocument(migrated).toJson(QJsonDocument::Compact);
    bool albumOK=ready>0&&readable&&(!changed||(backup::valid("albums.json",data)&&backup::save(albumPath,data)));
    bool saved=albumOK&&(json==previous||save(json,717,false));
    bool ok=replace?retire(saved?1:-1)>0:saved;
    bool rollback=true;
    if(!ok&&saved&&json!=previous)rollback=save(previous,717,false);
    if(!ok&&albumOK&&changed)rollback=backup::save(albumPath,oldData)&&rollback;
    rolledBack=rollback;
    return ok;
}
inline void optimize(QWidget* parent,LocalWallpaper item,bool replace,std::function<void(QString)> reveal){
    auto source=item.path;
    auto caption=tr("压缩壁纸","Compress wallpaper");
    auto root=s(state.data)+"/conversions";
    if(!backend()||!backend()->finish_conversion||!QFileInfo(source).isFile()||!QDir().mkpath(root)||!storage::ordinary(root)){
        QMessageBox::warning(parent,caption,tr("无法读取壁纸或创建工作目录。","Cannot access the wallpaper or the working directory."));return;
    }
    auto format=item.kind?tr("MP4 视频，最高 720p / 24 fps","MP4 video, up to 720p at 24 fps"):tr("静态图片，最高 3840 × 2160","Still image, up to 3840 × 2160");
    if(replace&&QMessageBox::question(parent,caption,tr("压缩后将替换图库中的「%1」。\n%2，画质可能降低。图库外的原文件不受影响。","Replace “%1” in your library?\n%2. Quality may decrease. Files outside your library are untouched.").arg(item.title,format),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
    auto prefix=root+"/lb-"+QUuid::createUuid().toString(QUuid::Id128);
    auto dialog=new QProgressDialog(tr("正在压缩 · %1","Compressing · %1").arg(format),tr("取消","Cancel"),0,0,parent);
    dialog->setWindowModality(Qt::WindowModal);dialog->setMinimumDuration(0);dialog->setWindowTitle(caption);dialog->show();
    auto task=new QFutureWatcher<QString>(dialog);
    auto stop=std::make_shared<std::atomic_bool>(false);
    QObject::connect(dialog,&QProgressDialog::canceled,dialog,[stop]{stop->store(true);});
    QObject::connect(dialog,&QObject::destroyed,[stop]{stop->store(true);});
    QObject::connect(task,&QFutureWatcher<QString>::finished,dialog,[=]{
        auto out=task->result();bool cancelled=dialog->wasCanceled()||stop->load();dialog->hide();dialog->deleteLater();
        if(cancelled){if(!out.isEmpty())QFile::remove(out);return;}
        if(out.isEmpty()){QMessageBox::warning(parent,caption,tr("转换或校验失败，原壁纸已保留。请检查文件格式和可用空间。","Conversion or verification failed. The original is intact. Check the format and available storage."));return;}
        if(replace&&QFileInfo(out).size()>=QFileInfo(source).size()&&QMessageBox::question(parent,caption,tr("转换后文件没有变小，仍要替换吗？","The converted file is not smaller. Replace anyway?"),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes){QFile::remove(out);return;}
        auto title=item.title.left(70)+(replace?QString{}:tr(" · 压缩副本"," · Compressed copy"));
        auto safe=title;safe.replace(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1f]"),"_");
        auto dest=QDir::toNativeSeparators(s(state.data)+"/media/"+QString::number(QDateTime::currentMSecsSinceEpoch())+"-"+safe+"."+QFileInfo(out).suffix());
        auto temp=QDir::toNativeSeparators(out);
        if(!backend()->finish_conversion(w(source),w(temp),w(dest),replace)){
            QFile::remove(out);QMessageBox::warning(parent,caption,tr("未能加入图库。请确认图库未满且没有正在进行的导入或删除。","Could not add the file. Check library capacity and pending imports or deletions."));return;
        }
        auto timer=new QTimer(parent);timer->setInterval(150);
        auto start=QDateTime::currentMSecsSinceEpoch();
        QObject::connect(timer,&QObject::destroyed,[source,replace]{if(replace&&backend())backend()->retire(w(source),-1);});
        auto finish=[=]{
            int ready=replace?backend()->retire(w(source),0):1;
            if(!ready&&QDateTime::currentMSecsSinceEpoch()-start<15000)return;
            timer->stop();timer->deleteLater();
            bool rollback=true;
            bool ok=commitConversion(source,dest,item.title,title,safe,replace,ready,rollback,
                                     [&](int phase){return backend()->retire(w(source),phase);});
            reveal(dest);
            if(!ok)QMessageBox::warning(parent,caption,rollback?
                tr("副本已加入图库，原壁纸已保留。请检查占用、可用空间或配置写入权限。","Copy added. Original kept. Check file locks, free space and write permissions."):
                tr("两个文件都已保留，但未能恢复名称和轮播设置，请检查图库。","Both files kept. Review titles and rotation settings because rollback failed."));
        };
        QObject::connect(timer,&QTimer::timeout,parent,finish);
        timer->start();finish();
    });
    task->setFuture(QtConcurrent::run([=]{return convertWallpaper(source,item.kind,prefix,stop);}));
}
