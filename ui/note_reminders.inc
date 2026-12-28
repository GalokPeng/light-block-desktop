bool restoreDesktopNotes{};
using Deliver=int(*)(wchar_t const*,wchar_t const*);
constexpr quint64 epochOffset=116444736000000000ULL;
qint64 dueMs(QSettings& meta){
    auto t=meta.value("note/due").toULongLong();
    return t>epochOffset?qint64((t-epochOffset)/10000):0;
}
QDateTime nextDue(QDateTime original,int repeat,int interval,int day,QDateTime now){
    if(repeat<1||repeat>5||!original.isValid())return {};
    auto index=std::max<qint64>(0,original.date().daysTo(now.date()));
    if(repeat==4){
        auto months=(now.date().year()-original.date().year())*12+now.date().month()-original.date().month();
        for(int n=std::max(0,months);n<=std::max(0,months)+2;n++){
            auto d=original.date().addMonths(n);
            auto t=QDateTime(QDate(d.year(),d.month(),std::min(d.daysInMonth(),std::clamp(day,1,31))),original.time());
            if(t>now&&t>original)return t;
        }
        return {};
    }
    auto days=repeat==3?7:repeat==5?std::clamp(interval,1,365):1;
    auto next=original.addDays((index/days)*days);
    if(next<=now||next==original)next=next.addDays(days);
    if(repeat==2)while(next.date().dayOfWeek()>5)next=next.addDays(1);
    return next;
}
constexpr qint64 trashLife=30LL*24*3600*1000;
struct Agenda:QObject{
    QTimer timer;
    QMultiMap<qint64,QString> queue;
    QHash<QString,qint64> times;
    Deliver deliver{};
    bool started{};
    explicit Agenda(QObject* parent):QObject(parent){
        timer.setSingleShot(true);timer.setTimerType(Qt::PreciseTimer);
        connect(&timer,&QTimer::timeout,this,[this]{run();});
    }
    void arm(){
        if(queue.isEmpty()){timer.stop();return;}
        timer.start(int(std::clamp<qint64>(queue.firstKey()-QDateTime::currentMSecsSinceEpoch(),100,INT_MAX-1000)));
    }
    void schedule(QString file,qint64 next){
        if(auto old=times.take(file))queue.remove(old,file);
        if(next>0){times[file]=next;queue.insert(next,file);}
    }
    void refresh(QString const& file,bool rearm=true){
        QSettings m(metadata(file),QSettings::IniFormat);
        auto deleted=m.value("note/deletedAt").toLongLong();
        qint64 next=0;
        if(m.value("note/deleted").toBool()){
            if(deleted>0&&deleted<=QDateTime::currentMSecsSinceEpoch())next=deleted+trashLife;
        }else if(!m.value("note/done").toBool()&&!m.value("note/archived").toBool()&&!m.value("note/notified").toBool())next=dueMs(m);
        schedule(file,next);if(rearm)arm();
    }
    void run(){
        auto now=QDateTime::currentMSecsSinceEpoch();bool changed=false;
        for(int n=0;n<12&&!queue.isEmpty()&&queue.firstKey()<=now;++n){
            auto file=queue.first();schedule(file,0);
            if(!safeBase(file)||!QFileInfo::exists(file))continue;
            QSettings m(metadata(file),QSettings::IniFormat);
            if(m.value("note/deleted").toBool()){
                auto at=m.value("note/deletedAt").toLongLong();
                if(at>0&&at<=now-trashLife){
                    if(purge(file))changed=true;else schedule(file,now+3600000);
                }else refresh(file,false);
                continue;
            }
            auto due=dueMs(m);
            if(!due||due>now||m.value("note/archived").toBool()||m.value("note/done").toBool()||m.value("note/notified").toBool()){
                refresh(file,false);continue;
            }
            auto title=m.value("note/title").toString();
            auto text=displayText(read(file).left(245));
            if(!deliver||!deliver(w(title),w(text))){schedule(file,now+60000);continue;}
            if(fixture_notes_root.isEmpty()&&!playNoteTone(notePrefs().tone))playNoteTone(1);
            auto repeat=m.value("note/repeat").toInt();
            auto original=QDateTime::fromMSecsSinceEpoch(due);
            auto next=nextDue(original,repeat,m.value("note/interval",1).toInt(),
                m.value("note/monthDay",original.date().day()).toInt(),QDateTime::fromMSecsSinceEpoch(now));
            if(next.isValid())m.setValue("note/due",QString::number(quint64(next.toMSecsSinceEpoch())*10000+epochOffset));
            m.setValue("note/notified",int(!next.isValid()));m.sync();changed=true;
            if(m.status()!=QSettings::NoError)schedule(file,now+60000);else refresh(file,false);
            // Windows queues tray notifications. Space out a burst after resume.
            if(!queue.isEmpty()&&queue.firstKey()<=now){timer.start(3500);notes_refresh_page();return;}
        }
        arm();if(changed)notes_refresh_page();
    }
    void index(QStringList files){
        QElapsedTimer budget;budget.start();
        for(int n=0;n<24&&!files.isEmpty()&&budget.elapsed()<8;n++){
            auto path=files.takeLast();if(safeBase(path)&&QFileInfo::exists(path)){
                if(!documents.contains(path)&&QFileInfo::exists(path+".draft"))recoverDraft(path);
                refresh(path,false);
                if(restoreDesktopNotes&&fixture_notes_root.isEmpty()){
                    QSettings m(metadata(path),QSettings::IniFormat);
                    if(m.value("note/pinned").toBool()&&!m.value("note/archived").toBool()&&!m.value("note/deleted").toBool())
                        note_open(w(path),0);
                }
            }
        }
        arm();
        if(!files.isEmpty())QTimer::singleShot(10,this,[this,files=std::move(files)]()mutable{index(std::move(files));});
        else {restoreDesktopNotes=false;notes_refresh_page();}
    }
    void start(Deliver notify){
        deliver=notify;if(started)return;started=true;
        auto watch=new QFutureWatcher<QStringList>(this);
        connect(watch,&QFutureWatcherBase::finished,this,[this,watch]{auto paths=watch->result();watch->deleteLater();index(std::move(paths));});
        watch->setFuture(QtConcurrent::run([root=notesRoot()]{
            QStringList result;for(auto f:QDir(root).entryInfoList({"note-*.txt"},QDir::Files|QDir::NoSymLinks))
                result<<f.absoluteFilePath();
            return result;
        }));
    }
};
QPointer<Agenda> agenda;
void scheduleNote(QString const& path){if(agenda&&fixture_notes_root.isEmpty())agenda->refresh(path);}
