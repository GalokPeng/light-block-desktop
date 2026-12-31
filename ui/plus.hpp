#include "../src/asset_id.hpp"
#pragma once
#include "../src/plus_api.h"
#include <QtConcurrent>
#include <psapi.h>

namespace ui::plus {
inline UiPlusApi const* backend(){
    auto p=api.extension?static_cast<UiPlusApi const*>(api.extension(8)):nullptr;
    return p&&p->version==LB_PLUS_ABI&&p->size>=sizeof *p?p:nullptr;
}
inline QJsonObject read(QString root=s(state.data)){
    QFile f(root+"/preferences.json");
    if(!f.open(QIODevice::ReadOnly)||f.size()>1024*1024)return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}
inline QString assetId(QString const& path){return QString::fromStdWString(wallpaper_id(path.toStdWString()));}
inline QStringList selectionIds(QString const& value){
    auto ids=value.split('\n',Qt::SkipEmptyParts);
    for(auto& id:ids)id=assetId(id);
    ids.removeDuplicates();return ids;
}
inline bool save(QJsonObject json,int action=717,bool warn=true){
    auto root=s(state.data);
    for(QString key:{"rotationSet","daySet","nightSet"}){
        auto old=json.value(key).toString();
        if(!old.isEmpty()&&!old.startsWith('@'))json[key]=selectionIds(old).join('\n');
    }
    auto data=QJsonDocument(json).toJson(QJsonDocument::Compact);
    QSaveFile file(root+"/preferences.json");
    QFile current(file.fileName());
    bool safe=backup::readablePreferences(data);
    if(safe&&current.exists()){
        safe=current.open(QIODevice::ReadOnly);
        auto prior=safe?current.read(1024*1024+1):QByteArray{};current.close();
        safe=safe&&backup::readablePreferences(prior)&&
            (prior==data||backup::save(current.fileName()+".previous",prior));
    }
    if(!safe||!file.open(QIODevice::WriteOnly)||file.write(data)!=data.size()||!file.commit()){
        if(warn)QMessageBox::warning(QApplication::activeWindow(),tr("设置","Settings"),tr("未能保存设置，请检查可用空间和写入权限。","Could not save the change. Check free space and write access."));
        return false;
    }
    if(api.action)api.action(action);
    return true;
}
inline bool put(QString key,QJsonValue value,int action=717){
    auto json=read();json[key]=value;return save(json,action);
}
inline QString nameKey(QString path){return QFileInfo(path).fileName().toCaseFolded();}
inline QString displayName(LocalWallpaper const& item,QJsonObject const& names){
    auto title=names[nameKey(item.path)].toString().trimmed();
    if(!title.isEmpty())return title;
    title=item.title;
    if(title.endsWith("."+QFileInfo(item.path).suffix(),Qt::CaseInsensitive))title=QFileInfo(title).completeBaseName();
    static const QRegularExpression id("^(?:[0-9]+-)?lb-([0-9a-f]{32})$",QRegularExpression::CaseInsensitiveOption);
    if(id.match(title).hasMatch())title=tr("压缩副本","Compressed copy")+" · "+title.right(4);
    return title;
}
inline void row(QVBoxLayout* form,QString title,QWidget* widget){
    widget->setAccessibleName(title);form->addWidget(new SettingsRow(title,widget));
}
inline void tip(QVBoxLayout* form,QString text){form->addWidget(label(text,"muted",true));}
inline void toggle(QVBoxLayout* form,QString title,QString key,int fallback=1){
    auto b=new Toggle;b->setChecked(read()[key].toInt(fallback));row(form,title,b);
    QObject::connect(b,&QAbstractButton::toggled,b,[key,b](bool on){if(!put(key,int(on))){QSignalBlocker block(b);b->setChecked(!on);}});
}
inline QSpinBox* spin(QVBoxLayout* form,QString title,QString key,int fallback,int low,int high,QString suffix={},int action=717){
    auto spin=new QSpinBox;spin->setRange(low,high);spin->setValue(read()[key].toInt(fallback));
    spin->setSuffix(suffix);spin->setMinimumHeight(34);spin->setKeyboardTracking(false);row(form,title,spin);
    QObject::connect(spin,&QSpinBox::valueChanged,spin,[=](int n){if(!put(key,n,action)){QSignalBlocker block(spin);spin->setValue(read()[key].toInt(fallback));}});return spin;
}
inline SettingsCombo* choice(QVBoxLayout* form,QString title,QString key,QStringList values,int fallback,int action=717){
    auto combo=new SettingsCombo;combo->addItems(values);combo->setCurrentIndex(read()[key].toInt(fallback));row(form,title,combo);
    QObject::connect(combo,&QComboBox::activated,combo,[=](int n){if(!put(key,n,action)){QSignalBlocker block(combo);combo->setCurrentIndex(read()[key].toInt(fallback));}});return combo;
}
inline void rules(QVBoxLayout* form,QString title,QString key,QString placeholder){
    auto box=new QLineEdit(read()[key].toString());box->setPlaceholderText(placeholder);box->setClearButtonEnabled(true);
    box->setMaxLength(8192);row(form,title,box);
    QObject::connect(box,&QLineEdit::editingFinished,box,[=]{if(box->isModified()){if(!put(key,box->text()))box->setText(read()[key].toString());box->setModified(false);}});
}
inline QVBoxLayout* section(QVBoxLayout* layout,QString heading){
    auto card=new QFrame;card->setObjectName("surface");card->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);
    auto v=new QVBoxLayout(card);v->setContentsMargins(18,14,18,17);auto title=new SectionButton;
    title->setText(heading);title->setAccessibleName(heading);title->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    title->setArrowType(Qt::RightArrow);title->setCheckable(true);v->addWidget(title);
    auto body=new QWidget;auto form=new QVBoxLayout(body);form->setContentsMargins(0,8,0,0);form->setSpacing(4);v->addWidget(body);
    QObject::connect(title,&QToolButton::toggled,body,[=](bool on){title->setArrowType(on?Qt::DownArrow:Qt::RightArrow);body->setVisible(on);});
    title->setChecked(false);layout->addWidget(card);return form;
}
inline void organizer(QVBoxLayout* form){
    auto duration=new SettingsCombo;
    duration->addItems(tr("10 秒|30 秒|1 分钟|5 分钟|自定义","10 seconds|30 seconds|1 minute|5 minutes|Custom").split('|'));
    QList<int> seconds{10,30,60,300};int n=seconds.indexOf(read()["collectSeconds"].toInt(60));
    duration->setCurrentIndex(n<0?4:n);row(form,tr("新增内容保留时间","Collect after"),duration);
    auto editor=spin(form,tr("自定义时长","Custom duration"),"collectSeconds",60,1,86400,tr(" 秒"," seconds"));
    auto custom=form->itemAt(form->count()-1)->widget();custom->setVisible(n<0);
    QObject::connect(duration,&QComboBox::activated,duration,[=](int i){custom->setVisible(i==4);if(i<4)editor->setValue(seconds[i]);else editor->setFocus();});
    rules(form,tr("排除自动收纳","Exclude from collection"),"exclude","*.tmp; report.docx");
    toggle(form,tr("点击文件夹快速预览","Quick folder preview"),"folderPreview");
    tip(form,tr("用分号分隔文件名、完整路径或通配符。Alt 点击直接打开文件夹。Ctrl 多选，按住 Shift 拖动框选，拖入分组，Ctrl+Z 撤销。","Separate names, paths or wildcards with semicolons. Alt-click opens folders. Ctrl-click or Shift-drag to select, drag to a group, Ctrl+Z to undo."));
}
inline void devices(QVBoxLayout* form,QString title,QString key,int input){
    auto list=new SettingsCombo;list->addItem(tr("跟随系统","System default"),QString{});row(form,title,list);
    auto refresh=[=]{
        auto ext=backend();if(!ext)return;
        auto task=new QFutureWatcher<QString>(list);
        QObject::connect(task,&QFutureWatcher<QString>::finished,list,[=]{
            auto value=read()[key].toString();auto items=task->result();task->deleteLater();
            while(list->count()>1)list->removeItem(1);
            for(auto line:items.split('\n',Qt::SkipEmptyParts))list->addItem(line.section('\t',1),line.section('\t',0,0));
            if(list->findData(value)<0&&!value.isEmpty())list->addItem(tr("设备已断开","Disconnected"),value);
            list->setCurrentIndex(qMax(0,list->findData(value)));
        });
        task->setFuture(QtConcurrent::run([=]{wchar_t out[16384]{};return ext->devices(input,out,16384)?s(out):QString();}));
    };
    QObject::connect(list,&QComboBox::activated,list,[=](int){put(key,list->currentData().toString());});
    auto refreshButton=button(tr("刷新设备","Refresh devices"),refresh);form->addWidget(refreshButton,0,Qt::AlignRight);
    // Query WASAPI on the first expansion instead of delaying application startup.
    auto header=form->parentWidget()->parentWidget()->layout()->itemAt(0)->widget();
    QObject::connect(static_cast<SectionButton*>(header),&QToolButton::toggled,list,[=](bool expanded){
        if(expanded&&!list->property("queried").toBool()){list->setProperty("queried",true);refresh();}
    });
}
#include "rotation.inc"
inline void rotation(QWidget* parent){
    QDialog dialog(parent);dialog.setWindowTitle(tr("壁纸自动轮播","Wallpaper rotation"));dialog.resize(560,500);dialog.setObjectName("rotationDialog");
    auto form=new QVBoxLayout(&dialog);form->setContentsMargins(20,16,20,16);
    auto mode=choice(form,tr("播放方式","Playback"),"rotation",tr("关闭|顺序|随机|昼夜切换","Off|In order|Shuffle|Day and night").split('|'),0,718);
    spin(form,tr("切换间隔","Interval"),"interval",30,1,1440,tr(" 分钟"," minutes"),718);
    auto day=spin(form,tr("白天开始","Day starts"),"dayHour",7,0,23,":00",718);
    auto night=spin(form,tr("夜晚开始","Night starts"),"nightHour",19,0,23,":00",718);
    QObject::connect(day,&QSpinBox::valueChanged,night,[=](int hour){if(hour==night->value())night->setValue((hour+12)%24);});
    QObject::connect(night,&QSpinBox::valueChanged,day,[=](int hour){if(hour==day->value())day->setValue((hour+12)%24);});
    for(QString key:{"rotationSet","daySet","nightSet"}){
        auto title=key=="daySet"?tr("白天图库","Day library"):key=="nightSet"?tr("夜晚图库","Night library"):tr("轮播图库","Rotation library");
        auto pick=new QPushButton;
        auto sync=[=]{
            int count=read()[key].toString().split('\n',Qt::SkipEmptyParts).size();
            if(!count&&read()[key+"Empty"].toInt()){pick->setText(tr("列表已空 · 重新选择…","List empty · Select…"));return;}
            pick->setText(count?tr("已选 %1 张…","%1 selected…").arg(count):tr("全部本地壁纸…","All local wallpapers…"));
        };
        sync();row(form,title,pick);
        QObject::connect(pick,&QPushButton::clicked,pick,[=]{
            pickRotation(pick,title,key);sync();
        });
    }
    auto kinds=new QButtonGroup(&dialog);kinds->setExclusive(false);
    auto strip=new QHBoxLayout;strip->setSpacing(8);int mask=std::clamp(read()["rotationKinds"].toInt(7),1,7);
    auto captions=tr("静态图轮播|动态图轮播|视频轮播","Images|Animated GIFs|Videos").split('|');
    form->addWidget(label(tr("轮播类型 · 可多选","Wallpaper types · choose one or more"),"section"));form->addLayout(strip);
    for(int n=0;n<3;++n){
        auto pill=new QPushButton(captions[n]);pill->setObjectName("rotationType");
        pill->setCheckable(true);pill->setChecked(mask&(1<<n));pill->setCursor(Qt::PointingHandCursor);pill->setMinimumHeight(36);
        pill->setStyleSheet("QPushButton{border:1px solid #778899;border-radius:10px;padding:4px 6px;} QPushButton:hover{border-color:#31b396;} QPushButton:checked{background:#9fe3cb;border-color:#59bea2;color:#12362b;font-weight:600;}");
        strip->addWidget(pill,1);kinds->addButton(pill,n);
    }
    QObject::connect(kinds,&QButtonGroup::buttonClicked,kinds,[=](QAbstractButton* clicked){
        int value=0;for(auto b:kinds->buttons())if(b->isChecked())value|=1<<kinds->id(b);
        if(!value||!put("rotationKinds",value,718))clicked->toggle();
    });
    auto next=button(tr("立即切换","Next wallpaper"),[]{api.action(719);});
    form->addWidget(next);
    auto syncNext=[=]{
        bool paused=backend()&&(backend()->status()&1024);
        next->setEnabled(mode->currentIndex()!=0&&!paused);
        next->setText(paused?tr("桌面播放已暂停，请先恢复播放或结束专注","Resume desktop playback or end focus pause first"):tr("立即切换","Next wallpaper"));
    };
    auto timer=new QTimer(next);QObject::connect(timer,&QTimer::timeout,next,syncNext);timer->start(500);
    auto sync=[=](int i){for(int n=1;n<=6;++n)form->itemAt(n)->widget()->setVisible(i==3?(n!=1&&n!=4):(n==1||n==4));syncNext();};
    QObject::connect(mode,&QComboBox::currentIndexChanged,mode,sync);sync(mode->currentIndex());
    tip(form,tr("点亮的类型参与轮播。已勾选壁纸时，仅在勾选范围内播放。","Enabled types apply to your selection or the entire local library."));
    form->addStretch();form->addWidget(button(tr("完成","Done"),[&dialog]{dialog.accept();}));dialog.exec();
}
// A queue stores hashes, not paths. Keep resumable fragments until the queue
// is empty, including during catalog refresh or a corrupt queue recovery.
inline bool transfer_protected(QString const& root,int (*active)()){
    if(active&&active())return true;
    QFile queue(root+"/download-queue.json");
    if(!queue.exists())return false;
    if(!storage::ordinary(queue.fileName())||!queue.open(QIODevice::ReadOnly)||queue.size()>16384)return true;
    auto doc=QJsonDocument::fromJson(queue.readAll());
    return !doc.isArray()||!doc.array().isEmpty();
}
inline qint64 clean(QString root,QJsonObject settings,int category=0,int (*active)()=nullptr){
    // Unverified originals, backups, recordings and clipboard data are never candidates.
    if(!storage::ordinary(root))return 0;
    QList<QFileInfo> list;qint64 total=0,removed=0;
    auto now=QDateTime::currentDateTimeUtc();
    int days=qBound(1,settings["cacheDays"].toInt(14),365);
    qint64 budget=qint64(qBound(32,settings["cacheMiB"].toInt(256),8192))*1048576;
    for(QString folder:{"thumbnails","online/covers","online","previews","conversions"}){
        QDir dir(root+"/"+folder);
        if(!storage::ordinary(dir.path())||!storage::ordinary(dir.absoluteFilePath("..")))continue;
        for(auto const& file:dir.entryInfoList(QDir::Files|QDir::NoSymLinks,QDir::NoSort)){
            auto path=file.absoluteFilePath(),name=file.fileName();
            if(!storage::ordinary(path))continue;
            bool temporary=((folder=="previews"||folder=="online")&&name.endsWith(".partial"))
                ||(folder=="conversions"&&name.startsWith("lb-")&&name.endsWith(".mp4"));
            bool preview=folder=="previews"&&!name.endsWith(".verified")&&QFileInfo::exists(path+".verified");
            bool cover=storage::eligible_cover(folder,file,!category);
            if(name.endsWith(".partial")&&transfer_protected(root,active))continue;
            if(!temporary&&!preview&&!cover)continue;
            int group=temporary?2:preview?1:3;
            if(category&&group!=category)continue;
            auto age=file.lastModified().secsTo(now);
            if(age<(temporary?86400:category?60:3600))continue;
            total+=file.size();list.append(file);
        }
    }
    std::sort(list.begin(),list.end(),[](auto const& a,auto const& b){return a.lastModified()<b.lastModified();});
    for(auto const& file:list){
        if(!category&&total<=budget&&file.lastModified().daysTo(now)<days)continue;
        auto path=file.absoluteFilePath();
        if(!storage::ordinary(path)||QFileInfo(path).lastModified()!=file.lastModified())continue;
        auto folder=QDir(root).relativeFilePath(file.absolutePath());
        if(file.fileName().endsWith(".partial")&&transfer_protected(root,active))continue;
        bool deleted=storage::cache_name(folder,file.fileName())?
            storage::remove_cover(root,{folder,file.fileName(),file.size(),file.lastModified().toMSecsSinceEpoch()}):QFile::remove(path);
        if(deleted){removed+=file.size();total-=file.size();if(path.contains("/previews/"))QFile::remove(path+".verified");}
    }
    return removed;
}
inline void diagnostics(QWidget* parent){
    auto ext=backend();if(!ext)return;
    int flags=ext->status();PROCESS_MEMORY_COUNTERS counters{};DWORD handles{};
    GetProcessMemoryInfo(GetCurrentProcess(),&counters,sizeof counters);GetProcessHandleCount(GetCurrentProcess(),&handles);
    auto os=QOperatingSystemVersion::current();
    auto root=s(state.data);
    QFile log(root+"/native.log");QString code,encoder;
    if(log.open(QIODevice::ReadOnly)){
        log.seek(qMax<qint64>(0,log.size()-65536));
        auto lines=QString::fromUtf8(log.readAll()).remove(QChar(0)).split('\n');
        QRegularExpression error("0x[89A-Fa-f][0-9a-fA-F]{7}\\b");
        for(auto line:lines){
            auto result=error.match(line);if(result.hasMatch())code=result.captured();
            if(line.contains("encoder=h264_mf"))encoder="h264_mf";else if(line.contains("encoder=libx264"))encoder="libx264";
        }
    }
    auto reason=code.isEmpty()?tr("最近日志未找到错误码","No recent error code"):
        code+" · "+[&]{wchar_t buffer[512]{};DWORD hr=code.mid(2).toUInt(nullptr,16);
            FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,HRESULT_FACILITY(hr)==FACILITY_WIN32?HRESULT_CODE(hr):hr,0,buffer,512,nullptr);
            return s(buffer).trimmed();}();
    bool installed=QFileInfo::exists(s(state.directory)+"/runtime/recording/ffmpeg.exe");
    QJsonObject report{{"schema",1},{"windowsBuild",os.microVersion()},{"displays",QGuiApplication::screens().size()},
        {"workingSetMiB",int(counters.WorkingSetSize>>20)},{"handles",int(handles)},
        {"wallpaperWorker",bool(flags&1)},{"shellTray",bool(flags&2)},{"organizerEnabled",bool(flags&4)},
        {"taskbarEnabled",bool(flags&8)},{"organizerSession",bool(flags&32)},{"taskbarSession",bool(flags&64)},{"clipboardEnabled",bool(flags&16)},{"ffmpegPresent",installed},
        {"lastEncoder",encoder},{"lastErrorCode",code}};
    auto value=[](bool on){return on?tr("是","Yes"):tr("否","No");};
    QDialog dialog(parent);dialog.setWindowTitle(tr("故障诊断中心","Diagnostics"));dialog.resize(545,465);
    auto v=new QVBoxLayout(&dialog);auto grid=new QFormLayout;v->addLayout(grid);
    grid->addRow("Windows",label(QString("Build %1  ·  %2 MiB  ·  %3 handles").arg(os.microVersion()).arg(counters.WorkingSetSize>>20).arg(handles)));
    grid->addRow(tr("动态壁纸进程","Wallpaper worker"),label(value(flags&1)));
    grid->addRow(tr("Windows 任务栏可用","Windows taskbar detected"),label(value(flags&2)));
    grid->addRow(tr("收纳 / 任务栏美化 / 剪贴板已启用","Organizer / taskbar / clipboard enabled"),label(value(flags&4)+" / "+value(flags&8)+" / "+value(flags&16)));
    grid->addRow(tr("收纳 / 任务栏会话运行中","Organizer / taskbar sessions"),label(value(flags&32)+" / "+value(flags&64)));
    grid->addRow(tr("录制组件 / 上次编码器","Recorder / last encoder"),label(value(installed)+" / "+(encoder.isEmpty()?"—":encoder)));
    auto restore=button(tr("仅恢复系统任务栏","Restore taskbar only"),[&]{
        if(QMessageBox::question(&dialog,dialog.windowTitle(),tr("关闭任务栏美化并重试恢复系统任务栏？其他桌面设置保持不变。","Disable taskbar styling and retry recovery? Other desktop settings will stay unchanged."))==QMessageBox::Yes)api.action(720);
    });
    auto outcome=label("","muted",true);grid->addRow(restore,outcome);
    auto sync=[=]{
        int result=ext->taskbar_result();restore->setEnabled(result>=0);
        wchar_t reason[220]{};
        if(result>0)FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,DWORD(result),0,reason,220,nullptr);
        outcome->setText(result<0?tr("恢复中…","Restoring…"):result?QString("%1 · %2").arg(result).arg(s(reason).trimmed()):tr("未发现恢复异常","No recovery error"));
    };
    sync();QTimer poll;QObject::connect(&poll,&QTimer::timeout,&dialog,sync);poll.start(800);
    auto events=button(tr("任务栏恢复记录…","Taskbar recovery history…"),[&]{
        QDialog log(&dialog);log.resize(510,380);log.setWindowTitle(tr("任务栏恢复记录","Taskbar recovery history"));
        QVBoxLayout box(&log);QPlainTextEdit text;text.setReadOnly(true);
        auto refresh=[&](int clear){
            wchar_t data[4096]{};
            auto n=ext->taskbar_events(clear,data,4096);
            text.setPlainText(n?s(data):tr("本次运行暂无恢复记录。","No recovery events in this session."));
        };
        refresh(0);box.addWidget(label(tr("仅保留本次运行最近 20 次变化，不写入磁盘。","Last 20 changes in this session only.")));
        box.addWidget(&text);
        auto line=new QHBoxLayout;box.addLayout(line);
        line->addWidget(button(tr("刷新","Refresh"),[&]{refresh(0);}));
        line->addWidget(button(tr("清空记录","Clear history"),[&]{refresh(1);}));
        line->addWidget(button(tr("返回诊断","Back"),[&]{log.accept();}));log.exec();
    });
    grid->addRow(events);
    grid->addRow(tr("最近的异常","Recent issue"),label(reason,"muted",true));
    v->addStretch();tip(v,tr("报告仅含上方状态、错误码和显示器数量，不含原始日志、设备名、文件路径、截图或剪贴板内容。","Only status, codes and screen count are exported. No raw logs, device names, paths, captures or clipboard content."));
    v->addWidget(button(tr("导出脱敏报告…","Export sanitized report…"),[&,report]{
        auto path=QFileDialog::getSaveFileName(&dialog,dialog.windowTitle(),"LightBlock-diagnostics.json","JSON (*.json)");
        if(path.isEmpty())return;
        QSaveFile file(path);auto bytes=QJsonDocument(report).toJson();
        if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())QMessageBox::warning(&dialog,dialog.windowTitle(),file.errorString());
    }));dialog.exec();
}
inline void settings(QVBoxLayout* layout,QWidget* parent){
    auto form=section(layout,tr("动态壁纸与轮播","Playback and rotation"));
    choice(form,tr("性能模式","Performance mode"),"power",tr("低功耗|均衡|高画质","Low power|Balanced|High quality").split('|'),1);
    toggle(form,tr("桌面完全被遮挡时暂停","Pause when fully covered"),"coverPause");
    tip(form,tr("低功耗降低进程调度优先级及 GIF 刷新频率。高画质使用原始帧率。","Low power reduces scheduling priority and GIF paints. High quality follows the original frame rate."));
    auto rotationLink=button("",[=]{rotation(parent);});
    auto summary=[=]{
        auto modes=tr("关闭|顺序|随机|昼夜","Off|Sequential|Shuffle|Day/night").split('|');
        auto text=tr("壁纸轮播 · %1  ›","Wallpaper rotation · %1  ›").arg(modes.value(backend()?((backend()->status()>>11)&3):0));
        if(text!=rotationLink->text())rotationLink->setText(text);
    };
    summary();auto watch=new QTimer(rotationLink);QObject::connect(watch,&QTimer::timeout,rotationLink,[=]{if(rotationLink->isVisible())summary();});watch->start(1200);
    form->addWidget(rotationLink);
    form=section(layout,tr("剪贴板隐私","Clipboard privacy"));
    toggle(form,tr("严格隐私 · 跳过来源不明的内容","Strict privacy · Skip unknown sources"),"clipStrict",0);
    rules(form,tr("不记录以下应用","Ignore applications"),"clipExclude","KeePass.exe; KeePassXC.exe");
    auto historyLimit=spin(form,tr("历史记录上限","History limit"),"clipCount",80,10,500);
    spin(form,tr("过期时间","Expiration"),"clipDays",0,0,365,tr(" 天"," days"))->setSpecialValueText(tr("不按时间清除","No expiry"));
    tip(form,tr("使用分号分隔程序文件名。置顶项目不自动清除。暂停期间不会写入历史。","Separate executable names with semicolons. Pinned items are retained. Pause stops new history entries."));
    auto budget=label("","muted",true);form->addWidget(budget);
    auto capacity=[=]{
        int count=0,bytes=0;auto p=backend();if(!p)return;
        auto pinned=p->clipboard_usage(&count,&bytes);int limit=historyLimit->value();
        auto message=pinned<0?tr("开启历史记录后显示容量","Capacity available when recording history"):
            tr("已用 %1 / %2 条 · 固定 %3 条 · 可滚动更新 %4 条 · %5 / 32 MiB","%1 / %2 used · %3 pinned · %4 rotating slots · %5 / 32 MiB")
            .arg(count).arg(limit).arg(pinned).arg(qMax(0,limit-pinned)).arg(bytes/1048576.,0,'f',1);
        if(pinned>=limit)message+=tr("。固定项已占满，请提高上限或取消固定。"," · Unpin an item or raise the limit to resume.");
        budget->setText(message);
    };
    QObject::connect(historyLimit,&QSpinBox::valueChanged,budget,[capacity](int){capacity();});capacity();
    auto stats=new QTimer(budget);QObject::connect(stats,&QTimer::timeout,budget,[=]{if(budget->isVisible())capacity();});stats->start(2000);
    if(auto p=backend();p&&!p->validate_preferences(nullptr,0)){
        tip(form,tr("设置文件异常，剪贴板记录已暂停。可恢复上一份设置或导入备份。","Preferences unreadable. History paused. Recover previous settings or import a backup."));
        form->addWidget(button(tr("恢复上次设置","Recover previous settings"),[=]{
            auto path=s(state.data)+"/preferences.json";auto prev=backup::read(path+".previous",1024*1024);
            if(!backup::readablePreferences(prev)){
                auto selected=dialogs::open(parent,tr("从备份恢复偏好设置","Recover preferences from backup"),s(state.data)+"/backups","Light Block (*.lbbackup)");
                if(selected.isEmpty())return;
                prev=backup::processFiles(parent,[selected]{
                    backup::Files files;
                    if(!backup::decode(backup::read(selected,backup::MaxEncoded),files))return QByteArray{};
                    return files.value("preferences.json");
                });
            }
            if(!backup::readablePreferences(prev)||!backup::plain(path)||
               (QFileInfo::exists(path)&&!QFile::copy(path,path+".invalid-"+QString::number(QDateTime::currentMSecsSinceEpoch())))||
               !backup::save(path,prev)){QMessageBox::warning(parent,tr("设置","Settings"),tr("无法恢复，请导入备份。","Recovery failed. Import a backup."));return;}
            api.action(717);
            QMessageBox::information(parent,tr("设置","Settings"),tr("已恢复上次设置，请重新启动以刷新所有选项。","Restored. Restart to refresh all controls."));
        }));
    }
    auto pause=new QPushButton;
    auto update=[=]{pause->setText(read()["pauseUntil"].toInt()>QDateTime::currentSecsSinceEpoch()?tr("继续记录","Resume history"):tr("暂停记录 15 分钟","Pause for 15 minutes"));};
    QObject::connect(pause,&QPushButton::clicked,pause,[=]{auto now=int(QDateTime::currentSecsSinceEpoch());put("pauseUntil",read()["pauseUntil"].toInt()>now?0:now+900);update();});
    update();form->addWidget(pause);auto timer=new QTimer(pause);QObject::connect(timer,&QTimer::timeout,pause,[=]{if(pause->isVisible())update();});timer->start(15000);
    form=section(layout,tr("存储空间与自动回收","Storage and cleanup"));form->addWidget(new storage::Panel);toggle(form,tr("每小时检查可清理缓存","Check caches hourly"),"autoClean");
    spin(form,tr("缓存预算","Cache budget"),"cacheMiB",256,32,8192," MiB");spin(form,tr("保留时间","Retention"),"cacheDays",14,1,365,tr(" 天"," days"));
    tip(form,tr("保护最近使用的缓存。临时文件至少保留 24 小时，下载队列未清空时保留续传文件。原始壁纸和录屏不参与清理。","Recent caches are protected. Temporary files are kept for at least 24 hours for resumption. Originals and recordings are excluded."));
    auto status=label("","muted",true);
    for(int group:{1,2})form->addWidget(button(group==1?tr("清理预览缓存","Clear previews"):tr("清理过期临时文件","Clear stale temporary files"),[=]{
        auto task=new QFutureWatcher<qint64>(status);auto root=s(state.data);
        QObject::connect(task,&QFutureWatcher<qint64>::finished,status,[=]{status->setText(tr("已释放 %1 MiB","Freed %1 MiB").arg(task->result()/1048576.,0,'f',1));task->deleteLater();});
        auto active=backend()?backend()->transfer_active:nullptr;
        task->setFuture(QtConcurrent::run([=]{return clean(root,read(root),group,active);}));
    }));
    form->addWidget(status);section(layout,tr("诊断与修复","Diagnostics and repair"))->addWidget(button(tr("故障诊断中心","Diagnostics"),[=]{diagnostics(parent);}));
}
inline QString probe(QString file);
#include "privacy_boxes.inc"
inline bool fixtures(QJsonObject& report){
    auto boxes=privateBoxes("10\t6\t40\t16\t138\n42\t6\t72\t16\t1234\n73\t6\t95\t16\t5678\n\n0\t36\t60\t47\tdemo@sample.org\n\n4\t50\t30\t59\t123456",
        {100,60},{200,120});
    bool masked=boxes.size()==2&&boxes.first().bounds==QRect(14,6,182,32)&&boxes.last().bounds.x()==0;
    auto extra=privateBoxes("2\t2\t50\t14\thttps://\n50\t2\t152\t14\texample.org/a?q=1\n\n5\t25\t44\t40\t192.168.\n44\t25\t100\t40\t1.1,\n\n0\t51\t100\t64\t256.0.0.1\n\nQR\t0\t74\t40\t100\n\nQR\t0\t74\t40\t100\n\n",{160,100},{320,200});
    bool network=extra.size()==3&&extra[0].bounds.contains(QPoint(302,16))&&extra[1].bounds.contains(QPoint(190,70))&&extra[2].bounds.contains(QPoint(0,199));
    report["privacy_url_ipv4_qr_bounds"]=network;masked=masked&&network;
    report["redaction_split_words_and_scaling"]=masked;if(!masked)return false;
    auto ext=backend();if(!ext)return false;
    QTemporaryDir temp;if(!temp.isValid())return false;
    auto root=temp.path();auto dir=QDir(root);
    for(auto folder:{"thumbnails","online","previews","recordings","media"})if(!dir.mkdir(folder))return false;
    for(auto path:{"previews/item.mp4","previews/item.mp4.verified","previews/private.mp4","thumbnails/123.png","online/test.mp4.partial","online/active.mp4.partial","recordings/clip.mp4","media/keep.gif"}){
        QFile file(dir.filePath(path));if(!file.open(QIODevice::WriteOnly)||file.write("test")!=4||!file.flush())return false;
        if(!file.fileName().endsWith("active.mp4.partial")&&!file.setFileTime(QDateTime::currentDateTimeUtc().addDays(-15),QFileDevice::FileModificationTime))return false;
    }
    if(!backup::save(root+"/download-queue.json",R"(["pending"])")||clean(root,{},2)!=0||
       !backup::save(root+"/download-queue.json","invalid")||clean(root,{},2)!=0||
       !backup::save(root+"/download-queue.json","[]")||clean(root,{},2,[]{return 1;})!=0)return false;
    report["queued_and_active_partial_files_kept"]=dir.exists("online/test.mp4.partial");
    bool cleanup=clean(root,{},1)==4&&dir.exists("thumbnails/123.png")&&clean(root,{},2)==4&&clean(root,{})==4
        &&dir.exists("previews/private.mp4")&&dir.exists("online/active.mp4.partial")&&dir.exists("recordings/clip.mp4")&&dir.exists("media/keep.gif")&&!dir.exists("previews/item.mp4.verified");
    report["safe_cache_expiration_and_categories"]=cleanup;
    auto video=probe(s(state.directory)+"/assets/motion.mp4");
    report["media_probe"]=video;
    // Version 1 QR fixture generated from LB-QR-TEST. No external data or clipboard writes.
    constexpr uint32_t rows[]={0x0,0x0,0x0,0x0,0x1fd97f0,0x1046410,0x17545d0,0x174b5d0,0x17535d0,0x104f410,0x1fd57f0,0x19000,0x13efd10,0x1a1b310,0x1fcc680,0x1f64340,0xf72f80,0x275000,0x5b37f0,0xb1a410,0x13cd5d0,0x19985d0,0x7cc5d0,0x1362410,0x19757f0,0x0,0x0,0x0,0x0};
    unsigned char code[174*174]{};
    for(int y=0;y<174;++y)for(int x=0;x<174;++x)code[174*y+x]=(rows[y/6]>>(x/6)&1)?0:255;
    wchar_t text[4096]{};
    bool qr=ext->recognize(code,174,174,3,text,4096)==1&&s(text).contains("LB-QR-TEST");
    report["offline_qr_payload"]=qr;
    auto qrGuard=QtConcurrent::run([&]{
        unsigned char rotated[174*174]{};
        for(int y=0;y<174;++y)for(int x=0;x<174;++x)rotated[y*174+x]=code[(173-x)*174+y];
        wchar_t regions[4096]{};
        if(ext->recognize(rotated,174,174,4,regions,4096)<=0||s(regions).contains("LB-QR-TEST"))return false;
        auto candidates=privateBoxes(s(regions),{174,174},{174,174});
        if(candidates.isEmpty()||!candidates.first().bounds.contains(QRect(25,25,124,124)))return false;
        auto box=candidates.first().bounds;
        for(int y=box.top();y<=box.bottom();++y)memset(rotated+y*174+box.left(),0,box.width());
        return ext->recognize(rotated,174,174,3,regions,4096)==1&&s(regions).isEmpty();
    });
    qrGuard.waitForFinished();qr=qr&&qrGuard.result();report["rotated_qr_mask_no_payload"]=qr;
    for(int lang:{1,2}){
        QImage image(640,120,QImage::Format_Grayscale8);image.fill(Qt::white);
        QPainter p(&image);QFont f("Microsoft YaHei");f.setPixelSize(54);p.setFont(f);p.setPen(Qt::black);
        p.drawText(image.rect(),Qt::AlignCenter,lang==1?"桌面测试":"Light Block 123");p.end();
        auto result=QtConcurrent::run([=]{
            wchar_t recognized[1024]{};
            auto status=ext->recognize(image.constBits(),640,120,lang,recognized,1024);
            return qMakePair(status,s(recognized).trimmed());
        });
        result.waitForFinished();auto value=result.result();
        report[lang==1?"ocr_zh_status":"ocr_en_status"]=value.first;
        report[lang==1?"offline_ocr_zh":"offline_ocr_en"]=value.first>0?value.second:value.first==0?"unavailable":"failed";
    }
    {
        QImage page(840,164,QImage::Format_Grayscale8);page.fill(Qt::white);QPainter pen(&page);
        QFont f("Arial");f.setPixelSize(46);pen.setFont(f);pen.setPen(Qt::black);
        pen.drawText(32,60,"138 1234 5678");pen.drawText(32,134,"sample@example.com");pen.end();
        auto task=QtConcurrent::run([=]{
            wchar_t data[8192]{};int status=ext->recognize(page.constBits(),840,164,4,data,8192);
            return qMakePair(status,privateBoxes(s(data),page.size(),page.size()));
        });
        task.waitForFinished();auto pair=task.result();report["local_redaction_ocr_available"]=pair.first>0;
        report["local_redaction_ocr_count"]=pair.second.size();
        if(pair.first>0&&pair.second.size()<2)report["local_redaction_ocr_review"]=true;
    }
    wchar_t devicesOut[16384]{};
    report["audio_device_query"]=bool(ext->devices(0,devicesOut,16384)&&ext->devices(1,devicesOut,16384));
    return cleanup&&qr&&video.contains("fps");
}
inline void recording(QVBoxLayout* layout){
    auto form=section(layout,tr("录屏编码与音频","Encoder and audio"));
    toggle(form,tr("优先使用硬件 H.264","Prefer hardware H.264"),"hardware");
    tip(form,tr("通过 Windows 检测硬件编码器，不支持时使用软件编码。无损录制仍使用 FFV1。","Windows probes hardware support and falls back to software. Lossless recording uses FFV1."));
    devices(form,tr("系统声音设备","System output"),"outputDevice",0);
    spin(form,tr("系统声音音量","System volume"),"systemGain",100,0,200,"%");
    devices(form,tr("录音设备","Microphone"),"inputDevice",1);
    spin(form,tr("麦克风音量","Mic volume"),"micGain",100,0,200,"%");
    toggle(form,tr("麦克风降噪（噪声门）","Microphone noise gate"),"gate",0);
    tip(form,tr("下次录制时生效。开始录制前选择音源，录制时显示各自的峰值电平。","Applied to the next recording. Select audio sources before starting. Peak levels appear during capture."));
}
inline QString verified(){
    auto ext=backend();wchar_t path[4096]{};return ext&&ext->runtime(path,4096)?s(path):QString{};
}
inline QString probe(QString file){
    auto exe=verified();if(exe.isEmpty())return {};
    QProcess process;process.setProgram(exe);process.setArguments({"-nostdin","-hide_banner","-protocol_whitelist","file,pipe","-probesize","4194304","-analyzeduration","3000000","-i",file});
    process.start();if(!process.waitForFinished(7000)){process.kill();process.waitForFinished();return {};}
    for(auto line:QString::fromUtf8(process.readAllStandardError()).split('\n')){
        auto codec=QRegularExpression("Video: ([\\w-]+)").match(line);
        if(!codec.hasMatch()||line.contains("attached pic"))continue;
        auto size=QRegularExpression("\\b([1-9]\\d{1,4}x[1-9]\\d{1,4})\\b").match(line);
        auto rate=QRegularExpression("([\\d.]+) (?:fps|tbr)\\b").match(line);
        auto result=codec.captured(1).toUpper()+"  "+size.captured(1);
        if(rate.hasMatch())result+="  "+rate.captured(1)+" fps";
        return result;
    }
    return {};
}
#include "compression.inc"
}

extern "C" __declspec(dllexport) int LightBlockFolderPreview(wchar_t const* path){
    using namespace ui;
    QString folder=s(path);
    auto popup=new QFrame(nullptr,Qt::Popup);popup->setAttribute(Qt::WA_DeleteOnClose);popup->setObjectName("surface");
    auto layout=new QVBoxLayout(popup);auto title=label(QFileInfo(folder).fileName(),"section");
    layout->addWidget(title);
    auto model=new QFileSystemModel(popup);model->setReadOnly(true);
    model->setFilter(QDir::AllEntries|QDir::NoDotAndDotDot);model->setOption(QFileSystemModel::DontUseCustomDirectoryIcons);
    auto list=new QListView;list->setUniformItemSizes(true);list->setSpacing(3);list->setIconSize({28,28});
    list->setEditTriggers(QAbstractItemView::NoEditTriggers);list->setModel(model);list->setRootIndex(model->setRootPath(folder));
    layout->addWidget(list,1);
    auto open=[=](QString file){popup->close();QDesktopServices::openUrl(QUrl::fromLocalFile(file));};
    layout->addWidget(button(ui::tr("打开文件夹","Open folder"),[=]{open(folder);}));
    QObject::connect(list,&QListView::activated,popup,[=](QModelIndex index){open(model->filePath(index));});
    auto cursor=QCursor::pos();auto screen=QGuiApplication::screenAt(cursor);if(!screen)screen=QGuiApplication::primaryScreen();
    auto area=screen->availableGeometry();popup->resize(QSize(350,370).boundedTo(area.size()));
    popup->move(qBound(area.left(),cursor.x()-100,area.right()-popup->width()+1),qBound(area.top(),cursor.y()-popup->height(),area.bottom()-popup->height()+1));
    popup->show();list->setFocus();return 1;
}
extern "C" __declspec(dllexport) int LightBlockRecognizeV2(uintptr_t handle,uint64_t ticket,int smart){
    using namespace ui;
    auto ext=plus::backend();if(!ext)return 0;
    auto image=bitmap(handle);if(image.isNull())return 0;
    auto original=image.size();
    if(image.width()>4096||image.height()>4096)image=image.scaled(4096,4096,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    image=image.convertToFormat(QImage::Format_Grayscale8);
    auto dialog=new QDialog(nullptr,Qt::Dialog|Qt::WindowStaysOnTopHint);dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(ui::tr("本地识别","Offline recognition"));dialog->resize(510,380);
    auto layout=new QVBoxLayout(dialog);auto lang=new SettingsCombo;
    lang->addItems(ui::tr("系统语言与二维码|中文|英文|仅二维码|智能打码","System language + QR|Chinese|English|QR only|Smart redaction").split('|'));layout->addWidget(lang);
    auto output=new QPlainTextEdit;layout->addWidget(output,1);auto info=label("","muted",true);layout->addWidget(info);
    auto copy=button(ui::tr("复制文字","Copy text"),[=]{QApplication::clipboard()->setText(output->toPlainText());});
    layout->addWidget(copy);
    auto choices=new QListWidget;layout->insertWidget(1,choices,1);
    auto cover=button(ui::tr("遮挡勾选内容","Mask selected items"),[=]{
        QVector<int> boxes;
        for(int i=0;i<choices->count();++i){
            auto item=choices->item(i);if(item->checkState()!=Qt::Checked)continue;
            auto r=item->data(Qt::UserRole).toRect();boxes<<r.x()<<r.y()<<r.right()+1<<r.bottom()+1;
        }
        if(boxes.isEmpty()){info->setText(ui::tr("请先勾选需要遮挡的内容。","Select at least one item."));return;}
        if(ext->redact(ticket,boxes.constData(),int(boxes.size()/4)))dialog->close();
        else info->setText(ui::tr("画面已变化或超出标注上限，请重新识别。","The image changed or the annotation limit was reached. Scan again."));
    },nullptr,"primary");layout->addWidget(cover);
    auto run=[=](int mode){
        choices->clear();choices->setVisible(mode==4);cover->setVisible(mode==4);cover->setEnabled(false);
        output->setVisible(mode!=4);copy->setVisible(mode!=4);output->clear();
        info->setText(ui::tr("正在本地识别…","Recognizing locally…"));lang->setEnabled(false);copy->setEnabled(false);
        auto task=new QFutureWatcher<QPair<int,QString>>(dialog);
        QObject::connect(task,&QFutureWatcherBase::finished,dialog,[=]{
            auto result=task->result();task->deleteLater();lang->setEnabled(true);
            if(mode==4){
                if(result.first<=0){info->setText(ui::tr("识别不可用，请检查 Windows OCR 语言组件或缩小选区。","Check Windows OCR language packs or try a smaller capture."));return;}
                for(auto const& match:plus::privateBoxes(result.second,image.size(),original)){
                    auto item=new QListWidgetItem(match.caption,choices);item->setData(Qt::UserRole,match.bounds);item->setCheckState(Qt::Checked);
                    auto thumb=image.copy(int(match.bounds.x()*double(image.width())/original.width()),int(match.bounds.y()*double(image.height())/original.height()),
                        std::max(1,int(match.bounds.width()*double(image.width())/original.width())),std::max(1,int(match.bounds.height()*double(image.height())/original.height())));
                    item->setIcon(QPixmap::fromImage(thumb.scaled(168,36,Qt::KeepAspectRatio,Qt::SmoothTransformation)));choices->setIconSize({168,36});
                }
                cover->setEnabled(choices->count()>0);
                info->setText(result.first==3?ui::tr("仅检出二维码，文字识别不可用，请人工检查。","QR only. Text recognition unavailable. Check manually."):choices->count()?ui::tr("识别可能遗漏或扩大范围。确认后请检查遮挡效果，Ctrl+Z 可撤销。","Review the result for missed or oversized masks. Ctrl+Z undoes the batch."):
                    ui::tr("未匹配到敏感文字、网址、IP 或二维码。分享前请人工核对。","No sensitive text, URL, IP or QR found. Check manually before sharing."));return;
            }
            output->setPlainText(result.second);
            copy->setEnabled(!result.second.isEmpty());
            info->setText(result.first<=0?ui::tr("Windows OCR 不可用，请在语言设置中安装对应的文字识别组件。","Install the matching Windows OCR language feature in Language settings."):
                result.first==2?ui::tr("已使用本机默认语言包识别英文，请核对结果。","Using the installed default OCR language for English. Please check the result."):
                result.second.isEmpty()?ui::tr("未检测到内容，试试缩小选区或切换语言。","No result. Try a smaller region or switch languages."):ui::tr("可校对后复制，二维码链接不会自动打开。","Review before copying. QR links are never opened automatically."));
        });
        task->setFuture(QtConcurrent::run([=]{
            QByteArray pixels(image.width()*image.height(),Qt::Uninitialized);
            for(int y=0;y<image.height();++y)memcpy(pixels.data()+image.width()*y,image.constScanLine(y),image.width());
            QVector<wchar_t> out(mode==4?512*1024:65536);
            auto status=ext->recognize(reinterpret_cast<unsigned char const*>(pixels.constData()),image.width(),image.height(),mode,out.data(),unsigned(out.size()));
            return qMakePair(status,s(out.constData()).trimmed());
        }));
    };
    QObject::connect(lang,&QComboBox::activated,dialog,run);dialog->show();dialog->raise();dialog->activateWindow();lang->setCurrentIndex(smart?4:0);run(lang->currentIndex());return 1;
}
