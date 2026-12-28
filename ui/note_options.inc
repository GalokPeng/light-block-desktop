QString themedSheet(QString sheet){
    QColor a=notePrefs().accent;
    if(a.name()=="#a6e4ca")return sheet;
    auto mix=[&](QColor base,int percent){
        auto f=[&](int x,int y){return (x*percent+y*(100-percent))/100;};
        return QColor(f(a.red(),base.red()),f(a.green(),base.green()),f(a.blue(),base.blue())).name();
    };
    auto dark=state.dark!=0;
    auto foreground=(299*a.red()+587*a.green()+114*a.blue()>144000)?"#101821":"#ffffff";
    sheet.replace("#a6e4ca",a.name()).replace("#132b24",foreground);
    sheet.replace("#bcf1db",a.lighter(108).name()).replace("#88c7ad",a.darker(112).name());
    auto fill=mix(dark?Qt::black:Qt::white,dark?30:20),ink=mix(dark?Qt::white:Qt::black,40);
    for(auto from:{"#273b37","#2b3a37","#d9ece2"})sheet.replace(from,fill);
    for(auto from:{"#b8eed8","#b6ead6","#214e3f","#86b8a5","#376c5b"})sheet.replace(from,ink);
    return sheet;
}
void noteSettings(QVBoxLayout* form,std::function<void()> restyle){
    auto owner=form->parentWidget();
    auto row=[&](QString text){
        auto l=new QHBoxLayout;l->setSpacing(10);l->setContentsMargins(0,6,0,6);
        l->addWidget(label(text,nullptr,true),1);form->addLayout(l);return l;
    };
    auto failed=[owner]{QMessageBox::warning(owner,ui::tr("便签设置","Note settings"),ui::tr("设置未保存，请检查数据目录。","Settings could not be saved."));};
    auto pick=[&](QString text,bool theme){
        auto layout=row(text);
        auto b=new QPushButton;b->setMinimumWidth(134);b->setCursor(Qt::PointingHandCursor);
        auto paint=[=]{
            auto c=theme?notePrefs().accent:notePrefs().tint;
            b->setText(c.name().toUpper());b->setIcon(note_swatch(c));b->setIconSize({18,18});
        };
        auto apply=[=](QColor c){
            if(!c.isValid())return;
            auto next=notePrefs();(theme?next.accent:next.tint)=QColor(c.name());
            if(!writePrefs(next)){failed();return;}paint();
            if(theme){restyle();if(page.window)static_cast<NotesRoot*>(page.window.data())->accentChanged();}
        };
        paint();QObject::connect(b,&QPushButton::clicked,b,[=]{
            QPointer<QWidget> guard(b);auto c=dialogs::color(theme?notePrefs().accent:notePrefs().tint,b,text);
            if(guard)apply(c);
        });
        layout->addWidget(b);layout->addWidget(button(ui::tr("重置","Reset"),[=]{apply(QColor("#a6e4ca"));}));
    };
    pick(ui::tr("界面主题色","Interface accent"),true);
    pick(ui::tr("新建便签的颜色","New note color"),false);
    auto picture=row(ui::tr("新建便签背景图","Default note background"));
    auto preview=new QLabel;preview->setFixedSize(70,40);preview->setAlignment(Qt::AlignCenter);picture->addWidget(preview);
    auto browse=new QPushButton(ui::tr("选择图片…","Choose image…"));browse->setCursor(Qt::PointingHandCursor);picture->addWidget(browse);
    auto reset=new QPushButton(ui::tr("移除","Remove"));reset->setCursor(Qt::PointingHandCursor);picture->addWidget(reset);
    auto showPicture=[=]{
        auto path=backgroundFile();auto available=QFileInfo::exists(path);
        reset->setEnabled(available);preview->clear();
        int token=preview->property("pending").toInt()+1;preview->setProperty("pending",token);
        if(!available)return;
        auto job=new QFutureWatcher<QImage>(preview);
        QObject::connect(job,&QFutureWatcherBase::finished,preview,[=]{
            job->deleteLater();if(token!=preview->property("pending").toInt())return;
            auto img=job->result();if(img.isNull())return;
            auto pix=QPixmap::fromImage(img).scaled(140,80,Qt::KeepAspectRatioByExpanding,Qt::SmoothTransformation);
            pix=pix.copy((pix.width()-140)/2,(pix.height()-80)/2,140,80);pix.setDevicePixelRatio(2);
            preview->setPixmap(pix);
        });
        job->setFuture(QtConcurrent::run(backgroundWorkers(),backgroundPreview,path,200));
    };
    showPicture();
    QObject::connect(browse,&QPushButton::clicked,owner,[=]{chooseBackground(owner,{},showPicture);});
    QObject::connect(reset,&QPushButton::clicked,owner,[=]{if(clearBackground(owner))showPicture();});
    form->addWidget(label(ui::tr("只用于新建便签。单张便签可在标题栏右键 → 便签外观中更换背景和调节遮罩。","New notes only. Right-click a note title and choose Appearance to change its image and shade."),"muted",true));
    auto quiet=new NoteCheck(ui::tr("鼠标移开时只显示标题和正文","Only show title and content when idle"));
    quiet->setObjectName("noteMinimal");quiet->setChecked(notePrefs().minimal);
    form->addSpacing(6);form->addWidget(quiet);form->addSpacing(6);
    QObject::connect(quiet,&QCheckBox::toggled,owner,[=](bool on){
        auto next=notePrefs();next.minimal=on;
        if(!writePrefs(next)){QSignalBlocker guard(quiet);quiet->setChecked(!on);failed();return;}
        for(auto const& [_,item]:pins)item->applyPrefs();
    });
    auto tones=row(ui::tr("便签提醒声音","Reminder sound"));
    auto choice=new QComboBox;choice->setMinimumWidth(140);choice->setObjectName("noteTone");
    choice->addItems({ui::tr("静音","Silent"),ui::tr("Windows 通知","Windows"),ui::tr("轻叩","Tap"),ui::tr("风铃","Chime"),ui::tr("水滴","Drop"),ui::tr("自定义","Custom")});
    choice->setCurrentIndex(notePrefs().tone);tones->addWidget(choice);
    auto custom=button(ui::tr("选择 WAV…","Choose WAV…"),[=]{
        QPointer<QWidget> guard(owner);auto path=QFileDialog::getOpenFileName(owner,ui::tr("选择本地提示音","Choose sound"),{},"WAV (*.wav)");
        if(!guard||path.isEmpty())return;
        auto bytes=pcmClip(path);
        if(bytes.isEmpty()){
            QMessageBox::warning(owner,ui::tr("提示音不可用","Unsupported audio"),ui::tr("请选择 10 秒内、4 MiB 以内的 8/16 位 PCM WAV。","Choose an 8/16-bit PCM WAV up to 10 seconds and 4 MiB."));return;
        }
        if(!storeBytes(preferenceHome()+"/note-tone-5.wav",bytes)){failed();return;}
        choice->setCurrentIndex(5);
    });
    auto play=button(ui::tr("试听","Preview"),[=]{
        if(!playNoteTone(choice->currentIndex()))QMessageBox::information(owner,ui::tr("试听","Preview"),ui::tr("无法播放，请检查声音文件和音频设备。","Check the sound file and audio output."));
    });
    tones->addWidget(custom);tones->addWidget(play);play->setEnabled(choice->currentIndex()!=0);
    QObject::connect(choice,&QComboBox::currentIndexChanged,owner,[=](int i){
        if(i==5&&pcmClip(preferenceHome()+"/note-tone-5.wav").isEmpty()){
            {QSignalBlocker block(choice);choice->setCurrentIndex(notePrefs().tone);}custom->click();return;
        }
        auto next=notePrefs();next.tone=i;
        if(!writePrefs(next)){QSignalBlocker block(choice);choice->setCurrentIndex(notePrefs().tone);failed();return;}
        play->setEnabled(i!=0);
    });
    form->addWidget(label(ui::tr("自定义声音会复制到本机。支持最长 10 秒、4 MiB 内的 PCM WAV。","A copy stays on this device. PCM WAV up to 10 seconds and 4 MiB."),"muted",true));
}
