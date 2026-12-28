// Backgrounds never share names or deletion semantics with inline attachments.
QString backgroundFile(QString file={}){
    return file.isEmpty()?preferenceHome()+"/note-background.jpg":file+".background.jpg";
}
QSet<QString> pendingBackgrounds;
QThreadPool* backgroundWorkers(){
    static auto workers=[]{
        auto p=new QThreadPool(qApp);p->setMaxThreadCount(2);p->setExpiryTimeout(8000);return p;
    }();
    return workers;
}
QByteArray encodeBackground(QString path){
    auto image=boundedImage(path,1600);if(image.isNull())return {};
    if(image.hasAlphaChannel()){
        QImage flat(image.size(),QImage::Format_RGB32);flat.fill(QColor("#243444"));
        QPainter painter(&flat);painter.drawImage(0,0,image);painter.end();image=flat;
    }
    QByteArray bytes;QBuffer stream(&bytes);stream.open(QIODevice::WriteOnly);
    return image.save(&stream,"JPEG",89)&&bytes.size()<=4*1024*1024?bytes:QByteArray{};
}
QByteArray backgroundBytes(QString path){
    QFile f(path);
    if(QFileInfo(path).isSymLink()||!f.open(QIODevice::ReadOnly)||f.size()>4*1024*1024)return {};
    return f.read(4*1024*1024);
}
bool inheritBackground(QString path){
    if(!safeBase(path)||!QFileInfo::exists(path)||QFileInfo::exists(backgroundFile(path)))return false;
    auto bytes=backgroundBytes(backgroundFile());
    return !bytes.isEmpty()&&storeBytes(backgroundFile(path),bytes);
}
QImage backgroundPreview(QString path,int edge){
    auto bytes=backgroundBytes(path);
    if(bytes.isEmpty())return {};
    // Copies of the same default picture use the same decoded pixels.
    static QMutex lock;static QCache<QByteArray,QImage> shared(12*1024);
    auto key=QCryptographicHash::hash(bytes,QCryptographicHash::Sha256)+QByteArray::number(edge);
    {QMutexLocker guard(&lock);if(auto img=shared.object(key))return *img;}
    QBuffer input(&bytes);input.open(QIODevice::ReadOnly);
    QImageReader decoder(&input,"JPEG");auto size=decoder.size();
    if(size.isEmpty()||size.width()>1600||size.height()>1600)return {};
    if(std::max(size.width(),size.height())>edge)decoder.setScaledSize(size.scaled(edge,edge,Qt::KeepAspectRatio));
    auto image=decoder.read();if(image.isNull())return {};
    QMutexLocker guard(&lock);
    if(auto existing=shared.object(key))return *existing;
    shared.insert(key,new QImage(image),int(image.sizeInBytes()/1024)+1);return image;
}
void changedBackground(QString file);
void chooseBackground(QWidget* owner,QString file={},std::function<void()> refresh={}){
    auto dest=backgroundFile(file);
    if(pendingBackgrounds.contains(dest))return;
    QPointer<QWidget> guard(owner);
    auto name=QFileDialog::getOpenFileName(owner,ui::tr("设置便签背景图","Choose a note background"),{},
        ui::tr("静态图片 (*.png *.jpg *.jpeg *.bmp *.webp)","Still images (*.png *.jpg *.jpeg *.bmp *.webp)"));
    if(!guard||name.isEmpty()||pendingBackgrounds.contains(dest))return;
    pendingBackgrounds.insert(dest);
    auto watcher=new QFutureWatcher<QByteArray>(qApp);
    QObject::connect(watcher,&QFutureWatcherBase::finished,qApp,[=]{
        pendingBackgrounds.remove(dest);
        auto bytes=watcher->result();watcher->deleteLater();
        if(!file.isEmpty()&&(!safeBase(file)||!QFileInfo::exists(file)||QSettings(metadata(file),QSettings::IniFormat).value("note/deleted").toBool()))return;
        if(bytes.isEmpty()||!storeBytes(dest,bytes)){
            if(guard)QMessageBox::warning(guard,ui::tr("背景图未更改","Background unchanged"),
                ui::tr("无法保存，请检查目录或改用 24 MiB、2400 万像素以内的静态图片。","Check folder access or use a still image under 24 MiB and 24 MP."));
            return;
        }
        changedBackground(file);if(guard&&refresh)refresh();
    });
    watcher->setFuture(QtConcurrent::run(backgroundWorkers(),encodeBackground,name));
}
bool clearBackground(QWidget* owner,QString file={}){
    auto path=backgroundFile(file);
    if(pendingBackgrounds.contains(path))return false;
    if(QFileInfo::exists(path)&&!QFile::remove(path)){
        QMessageBox::warning(owner,ui::tr("便签背景","Note background"),ui::tr("无法移除背景副本。","Could not remove the local background copy."));return false;
    }
    changedBackground(file);return true;
}
