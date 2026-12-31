class Note:public QWidget {
    QString file_,cachedTitle_,subtitle_,feedback_;NoteEdit* body_{};
    QTimer save_,draft_,temporary_,feedbackTimer_;
    QPoint drag_;bool editing_{},dragging_{},loading_{true},quiet_{},hovered_{},menuOpen_{},collapsed_{},locked_{},placed_{},geometryDirty_{true};
    int layer_{},opacity_{92},appearance_{},normalHeight_{272},fontSize_{11};
    QImage background_;int shade_{48},backgroundTicket_{};
    QColor tint_;QToolButton *menu_{},*collapse_{},*pin_{},*close_{};
    QLineEdit* titleEdit_{};QFrame* bar_{};Gallery* gallery_{};QPushButton* add_{};QLabel* status_{};
    QString title()const{
        auto name=cachedTitle_.trimmed();
        if(name.isEmpty())name=body_->document()->firstBlock().text().left(160).trimmed();
        return name.isEmpty()?ui::tr("未命名便签","Untitled note"):displayText(name);
    }
    bool darkInk_{};
    int photoFloor_{};
    // At most 256 samples once per decoded photo. No image reads during paint,
    // scrolling or slider movement. Use dark text only on consistently pale photos.
    void photoChanged(QImage image){
        background_=std::move(image);
        photoFloor_=255;
        if(!background_.isNull()){
            for(int y=0;y<16;++y)for(int x=0;x<16;++x){
                const auto rgb=background_.pixel(x*background_.width()/16,y*background_.height()/16);
                photoFloor_=std::min(photoFloor_,qGray(rgb));
            }
        }
        scheme();
    }
    void refreshInk(){
        if(prefersDarkInk()!=darkInk_)scheme();
        else update();
    }
    bool prefersDarkInk()const{
        if(!background_.isNull())
            return ((photoFloor_*(100-shade_)+19*shade_)*opacity_)/10000>=128;
        if(appearance_!=1)return false;
        // Compare relative luminance rather than HSL lightness (e.g. yellow vs blue).
        auto linear=[](double v){return v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4);};
        return .2126*linear(tint_.redF())+.7152*linear(tint_.greenF())+.0722*linear(tint_.blueF())>.20;
    }
    void scheme(){
        const bool light=darkInk_=prefersDarkInk();
        auto ink=light?"#182733":"#f1f6fb";
        auto hover=light?"rgba(0,0,0,24)":"rgba(255,255,255,32)";
        setStyleSheet(QString("QTextEdit,QLineEdit,QLabel,QPushButton,QToolButton {background:transparent;color:%1;border:none;padding:0;min-height:0;}"
            "QTextEdit{font:%2pt 'Microsoft YaHei UI';selection-background-color:#387d92;selection-color:white;}"
            "QLineEdit{font:600 11pt 'Microsoft YaHei UI';border-bottom:1px solid #92daba;}"
            "QToolButton,QPushButton{border-radius:6px;font-size:14px;}QToolButton:hover,QPushButton:hover,QToolButton:checked{background:%3;}"
            "QFrame#noteFormat{background:%3;border-radius:8px;}QToolButton:disabled{color:#98a3ad;}"
            "QMenu{color:#f1f6fb;background:#202b37;padding:4px;border:1px solid #4c606b;}QMenu::item{padding:6px 16px;}QMenu::item:selected{background:#345b59;}").arg(ink).arg(fontSize_).arg(hover));
        update();
    }
    void notify(QString text){
        feedback_=text;status_->setToolTip(text);feedbackTimer_.start(3800);layoutBody();
        if(!text.isEmpty())setToolTip(text);
        if(text==save_error()){feedbackTimer_.stop();status_->setText(ui::tr("未保存 · 点击重试","Unsaved · retry"));}
    }
    void updateChrome(){
        if(!body_||!titleEdit_)return;
        const bool next=notePrefs().minimal&&!hovered_&&!menuOpen_&&!dragging_&&titleEdit_->isHidden();
        if(next==quiet_)return;
        quiet_=next;layoutBody();
    }
    void enterEvent(QEnterEvent* e)override{hovered_=true;updateChrome();QWidget::enterEvent(e);}
    void leaveEvent(QEvent* e)override{hovered_=false;updateChrome();QWidget::leaveEvent(e);}
    void layoutBody(){
        if(!body_||!gallery_||!add_||!status_)return;
        int w=width(),right=w-36;
        for(auto b:{close_,menu_,collapse_,pin_}){
            b->setVisible(!quiet_);b->move(right,9);right-=28;
        }
        titleEdit_->setGeometry(16,8,std::max(35,w-144),30);
        body_->setVisible(!collapsed_);add_->setVisible(!quiet_&&!collapsed_&&!locked_);
        status_->setVisible(!quiet_&&!collapsed_);
        bool editing=!quiet_&&!collapsed_&&!locked_&&editing_;

        int bottom=height()-12;
        if(!collapsed_&&!quiet_){
            bottom-=23;
            add_->setGeometry(12,bottom,66,23);
            int x=locked_?15:83;
            status_->setGeometry(x,bottom,w-x-19,23);
            const auto message=feedback_.isEmpty()?subtitle_:feedback_;
            status_->setToolTip(message);
            status_->setText(status_->fontMetrics().elidedText(message,Qt::ElideRight,status_->width()));
        }

        bool format=editing&&bottom>115;
        if(format&&!bar_)bar_=formatBar(body_,this,true);
        if(bar_)bar_->setVisible(format);
        if(format){bottom-=36;bar_->setGeometry(12,bottom,w-24,33);}
        body_->setGeometry(14,50,w-28,std::max(20,bottom-55));
        update();
    }
    void overview(){
        auto [done,total]=progress(body_->document());QStringList parts;
        if(total)parts<<QString("%1 / %2").arg(done).arg(total);
        QSettings m(metadata(file_),QSettings::IniFormat);
        if(m.value("note/done").toBool())parts<<ui::tr("已完成","Done");
        else if(auto due=dueMs(m))parts<<QDateTime::fromMSecsSinceEpoch(due).toString("MM-dd HH:mm");
        if(locked_)parts<<ui::tr("已锁定","Locked");
        subtitle_=parts.join("  ·  ");layoutBody();
    }
    void changeLayer(int layer){
        layer_=layer;temporary_.stop();
        auto hwnd=HWND(winId());
        RemovePropW(hwnd,lb::desktop_layer::yielding_property);
        if(layer){
            SetPropW(hwnd,lb::desktop_layer::pinned_property,HANDLE(1));
            SetWindowLongPtrW(hwnd,GWLP_HWNDPARENT,0);
            SetWindowPos(hwnd,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
            lb::desktop_layer::sync_note(hwnd);
            if(layer==2)temporary_.start(15*60*1000);
        }else{
            RemovePropW(hwnd,lb::desktop_layer::pinned_property);
            SetWindowPos(hwnd,HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
            desktop_layer(hwnd);
        }
        pin_->setChecked(layer!=0);changedLayout();
    }
    void changedLayout(){if(!loading_){geometryDirty_=true;save_.start();}}
    void editTitle(){
        if(locked_||!titleEdit_->isHidden())return;
        dragging_=false;titleEdit_->setText(title());titleEdit_->show();updateChrome();
        titleEdit_->raise();titleEdit_->setFocus(Qt::MouseFocusReason);titleEdit_->selectAll();update();
        QTimer::singleShot(0,this,[this]{
            if(!titleEdit_->isHidden()&&isActiveWindow()&&!titleEdit_->hasFocus()){
                titleEdit_->setFocus(Qt::MouseFocusReason);titleEdit_->selectAll();
            }
        });
    }
    void commitTitle(){
        if(titleEdit_->isHidden())return;
        auto name=titleEdit_->text().trimmed();
        auto doc=body_->document();bool edited=doc->isModified();
        if(!persist(file_,doc,name)){notify(save_error());return;}
        if(edited){syncTasks(file_,doc);overview();}
        QSignalBlocker blocker(titleEdit_);titleEdit_->hide();updateChrome();cachedTitle_=name;updateTitle(file_,name);update();notes_refresh_page();
    }
    void fold(bool on){
        if(on==collapsed_)return;
        if(on)normalHeight_=height();
        collapsed_=on;collapse_->setText(on?"⌄":"−");
        setMinimumHeight(on?46:156);setMaximumHeight(on?46:QWIDGETSIZE_MAX);
        resize(width(),on?46:normalHeight_);

        if(!on){auto r=screen()->availableGeometry();if(geometry().bottom()>r.bottom())move(x(),std::max(r.top(),r.bottom()-height()+1));}
        layoutBody();changedLayout();
    }
    void setLock(bool lock){
        locked_=lock;body_->setReadOnly(lock);gallery_->setLocked(lock);
        close_->setEnabled(!lock);pin_->setEnabled(!lock);collapse_->setEnabled(!lock);
        changedLayout();overview();
    }
    void popup(QPoint pos){
        QPointer<Note> self(this);QMenu menu(this);
        auto manage=menu.addAction(ui::tr("在便签管理中打开","Open in notes"));
        auto done=menu.addAction(ui::tr("标记完成","Completed"));done->setCheckable(true);
        done->setChecked(QSettings(metadata(file_),QSettings::IniFormat).value("note/done").toBool());
        auto lock=menu.addAction(locked_?ui::tr("解锁便签","Unlock"):ui::tr("锁定便签","Lock"));
        auto rename=menu.addAction(ui::tr("修改标题","Rename"));
        auto layer=menu.addMenu(ui::tr("显示层级","Layer"));
        for(int i=0;i<3;i++){auto a=layer->addAction(i==0?ui::tr("贴在桌面","Desktop"):i==1?ui::tr("始终置顶","Always on top"):ui::tr("置顶 15 分钟","On top for 15 min"));
            a->setCheckable(true);a->setChecked(i==layer_);connect(a,&QAction::triggered,this,[this,i]{changeLayer(i);});}
        auto style=menu.addMenu(ui::tr("便签外观","Appearance"));
        auto custom=style->addAction(ui::tr("选择颜色…","Color…"));
        for(int i=0;i<3;i++){
            auto a=style->addAction(i==0?ui::tr("柔和渐变","Soft"):i==1?ui::tr("纯色","Solid"):ui::tr("磨砂质感","Frosted texture"));
            a->setCheckable(true);a->setChecked(appearance_==i);connect(a,&QAction::triggered,this,[this,i]{appearance_=i;scheme();changedLayout();});
        }
        style->addSeparator();
        auto picture=style->addAction(ui::tr("自定义背景图…","Custom background…"));
        auto clear=style->addAction(ui::tr("移除背景图","Remove background"));
        clear->setEnabled(QFileInfo::exists(backgroundFile(file_)));
        if(!background_.isNull()){
            auto mask=new QWidgetAction(style);auto line=new QWidget;auto l=new QHBoxLayout(line);
            auto caption=new QLabel;caption->setStyleSheet("color:#edf3fa;");caption->setFixedWidth(100);
            auto slider=new QSlider(Qt::Horizontal);slider->setRange(20,85);slider->setValue(shade_);slider->setMinimumWidth(98);
            l->addWidget(caption);l->addWidget(slider);mask->setDefaultWidget(line);style->addAction(mask);
            auto updateMask=[this,caption](int v){caption->setText(ui::tr("遮罩 %1%","Shade %1%").arg(v));shade_=v;refreshInk();};
            updateMask(shade_);connect(slider,&QSlider::valueChanged,this,[this,updateMask](int v){updateMask(v);changedLayout();});
        }
        auto control=new QWidgetAction(style);auto box=new QWidget;auto row=new QHBoxLayout(box);
        auto label=new QLabel;auto slider=new QSlider(Qt::Horizontal);slider->setRange(20,100);slider->setValue(opacity_);slider->setMinimumWidth(98);
        label->setStyleSheet("color:#edf3fa;");label->setFixedWidth(100);row->addWidget(label);row->addWidget(slider);
        auto opacity=[this,label](int n){label->setText(ui::tr("背景 %1%","Fill %1%").arg(n));opacity_=n;refreshInk();};
        opacity(opacity_);connect(slider,&QSlider::valueChanged,this,[this,opacity](int n){opacity(n);changedLayout();});
        control->setDefaultWidget(box);style->addAction(control);
        menu.addSeparator();auto organize=menu.addAction(ui::tr("排列桌面便签","Arrange desktop notes"));
        auto hideAll=menu.addAction(ui::tr("隐藏全部便签    Ctrl+Alt+H","Hide all    Ctrl+Alt+H"));
        menu.addSeparator();auto archive=menu.addAction(ui::tr("归档","Archive"));
        auto trash=menu.addAction(ui::tr("删除 · 移到回收站","Move to trash"));
        for(auto a:{done,rename,archive,trash})a->setEnabled(!locked_);
        layer->setEnabled(!locked_);style->setEnabled(!locked_);
        menuOpen_=true;updateChrome();
        auto chosen=menu.exec(pos);if(!self)return;
        menuOpen_=false;hovered_=rect().contains(mapFromGlobal(QCursor::pos()));updateChrome();if(!chosen)return;
        if(chosen==manage){if(save())followNote(file_);}
        else if(chosen==picture)chooseBackground(this,file_);
        else if(chosen==clear)clearBackground(this,file_);
        else if(chosen==custom){
            auto c=dialogs::color(tint_,this,ui::tr("便签颜色","Note color"));if(self&&c.isValid()){tint_=c;changedLayout();scheme();if(save())notes_refresh_page();}
        }else if(chosen==lock)setLock(!locked_);
        else if(chosen==rename)editTitle();
        else if(chosen==organize)arrangePins();
        else if(chosen==hideAll)togglePins();
        else if(chosen==trash){if(save())removeNote(file_);}
        else if(chosen==done||chosen==archive){
            if(chosen==done)markTasks(body_->document(),done->isChecked());
            if(!save())return;QSettings m(metadata(file_),QSettings::IniFormat);
            m.setValue(chosen==done?"note/done":"note/archived",chosen==done?int(done->isChecked()):1);m.sync();
            if(m.status()!=QSettings::NoError){notify(save_error());return;}
            if(chosen==archive||done->isChecked())task_link::stop(file_);
            scheduleNote(file_);overview();notes_refresh_page();if(chosen==archive)close();
        }
    }
public:
    QString home_;
    static QString displayKey(QScreen* screen){
        auto id=screen->manufacturer()+"|"+screen->model()+"|"+screen->serialNumber();
        if(screen->serialNumber().isEmpty())id+="|"+screen->name();
        return QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(),QCryptographicHash::Sha256).toHex().left(24));
    }
    void fitOnDisplay(){
        QSettings m(metadata(file_),QSettings::IniFormat);
        if(home_.isEmpty())home_=m.value("note/display").toString();
        auto screen=QGuiApplication::screenAt(geometry().center());
        for(auto candidate:QGuiApplication::screens())if(displayKey(candidate)==home_){screen=candidate;break;}
        if(!screen)screen=QGuiApplication::primaryScreen();if(!screen)return;
        auto area=screen->availableGeometry();if(area.isEmpty())return;
        auto key="layout/"+displayKey(screen)+"/";
        bool was=loading_;loading_=true;
        auto w=std::clamp(m.value(key+"width",width()).toInt(),minimumWidth(),std::max(minimumWidth(),area.width()));
        auto h=std::clamp(m.value(key+"height",height()).toInt(),minimumHeight(),std::max(minimumHeight(),area.height()));
        auto dx=std::max(0,area.width()-w),dy=std::max(0,area.height()-h);
        auto offset=[&](QString axis,int space,int current){
            return m.contains(key+axis)?qRound(std::clamp(m.value(key+axis).toDouble(),0.,1.)*space):std::clamp(current,0,space);
        };
        if(collapsed_)normalHeight_=std::max(h,156);
        setGeometry(area.x()+offset("x",dx,x()-area.x()),area.y()+offset("y",dy,y()-area.y()),w,h);
        loading_=was;
    }
    void storeDisplay(QSettings& meta){
        auto screen=QGuiApplication::screenAt(geometry().center());if(!screen)return;
        auto id=displayKey(screen);auto area=screen->availableGeometry();
        if(area.isEmpty())return;
        if(home_.isEmpty()||dragging_)home_=id;
        meta.setValue("note/display",home_);
        auto key="layout/"+id+"/";
        meta.setValue(key+"width",width());meta.setValue(key+"height",collapsed_?normalHeight_:height());
        meta.setValue(key+"x",std::clamp(double(x()-area.x())/std::max(1,area.width()-width()),0.,1.));
        meta.setValue(key+"y",std::clamp(double(y()-area.y())/std::max(1,area.height()-(collapsed_?normalHeight_:height())),0.,1.));
    }
    Note(QString file):QWidget(nullptr,Qt::Tool|Qt::FramelessWindowHint),file_(noteKey(file)),tint_(note_color(file_)){
        setWindowTitle(ui::tr("轻块桌面 · 桌面便签","Light Block · Desktop note"));
        setAttribute(Qt::WA_TranslucentBackground);setAttribute(Qt::WA_ShowWithoutActivating);
        setMinimumSize(276,156);setMouseTracking(true);
        body_=new NoteEdit(this);body_->setFrameShape(QFrame::NoFrame);
        body_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);body_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        body_->setDocument(document(file_));body_->setPlaceholderText(ui::tr("记下想法，或粘贴图片…","Write or paste an image…"));
        connect(this,&QObject::destroyed,qApp,[]{QTimer::singleShot(0,qApp,release_idle_documents);});
        gallery_=new Gallery(body_,this);gallery_->load(file_);
        add_=button(ui::tr("＋ 待办","+ Task"),[this]{body_->addTask();},this);
        status_=new QLabel(this);status_->installEventFilter(this);status_->setAlignment(Qt::AlignVCenter|Qt::AlignRight);status_->setStyleSheet("font-size:12px;");
        titleEdit_=new QLineEdit(this);titleEdit_->installEventFilter(this);titleEdit_->hide();titleEdit_->setMaxLength(160);
        connect(titleEdit_,&QLineEdit::editingFinished,this,[this]{commitTitle();});
        menu_=tool(this,"•••",ui::tr("外观、锁定、提醒与删除","Appearance, lock, reminders and delete"));
        collapse_=tool(this,"−",ui::tr("折叠或展开","Fold or expand"));
        pin_=tool(this,"◇",ui::tr("切换置顶","Toggle always on top"));pin_->setCheckable(true);
        close_=tool(this,"×",ui::tr("从桌面移除，内容保留","Unpin and keep content"));
        connect(menu_,&QToolButton::clicked,this,[this]{popup(menu_->mapToGlobal(QPoint(0,menu_->height())));});
        connect(close_,&QToolButton::clicked,this,[this]{close();});
        connect(collapse_,&QToolButton::clicked,this,[this]{fold(!collapsed_);});
        connect(pin_,&QToolButton::clicked,this,[this]{changeLayer(layer_?0:1);});
        connect(&temporary_,&QTimer::timeout,this,[this]{changeLayer(0);});
        temporary_.setSingleShot(true);feedbackTimer_.setSingleShot(true);
        connect(&feedbackTimer_,&QTimer::timeout,this,[this]{feedback_.clear();layoutBody();});
        body_->zoom=[this](int delta){if(!locked_){fontSize_=std::clamp(fontSize_+delta,8,28);scheme();changedLayout();}};
        body_->message=[this](QString s){notify(s);};body_->editing=[this](bool on){
            if(on){editing_=true;updateChrome();layoutBody();return;}
            QTimer::singleShot(0,this,[this]{
                editing_=body_->hasFocus()||(bar_&&QApplication::activePopupWidget()&&bar_->isAncestorOf(QApplication::activePopupWidget()));
                updateChrome();layoutBody();
            });
        };
        save_.setSingleShot(true);save_.setInterval(300);connect(&save_,&QTimer::timeout,this,[this]{save(false);});
        draft_.setSingleShot(true);draft_.setInterval(110);
        connect(&draft_,&QTimer::timeout,this,[this]{if(body_->document()->isModified())draft(file_,body_->document(),pendingTitle(file_));});
        connect(body_,&QTextEdit::textChanged,this,[this]{if(!loading_){
            if(!draft_.isActive())draft_.start();save_.start();if(cachedTitle_.isEmpty())update(0,0,width(),46);
        }});
        QSettings meta(metadata(file_),QSettings::IniFormat);
        cachedTitle_=meta.value("note/title").toString();
        fontSize_=std::clamp(meta.value("note/fontSize",11).toInt(),8,28);
        opacity_=std::clamp(meta.value("note/opacity",92).toInt(),20,100);
        shade_=std::clamp(meta.value("note/backgroundShade",48).toInt(),20,85);
        appearance_=std::clamp(meta.value("note/appearance").toInt(),0,2);
        resize(std::clamp(meta.value("note/width",340).toInt(),276,1400),std::clamp(meta.value("note/height",272).toInt(),156,1400));
        placed_=meta.contains("note/x");
        if(placed_)move(meta.value("note/x").toInt(),meta.value("note/y").toInt());
        else{
            auto pt=QCursor::pos();auto screen=QGuiApplication::screenAt(pt);if(!screen)screen=QGuiApplication::primaryScreen();
            auto r=screen->availableGeometry();QPoint p=pt+QPoint(12,12);
            for(size_t i=0;i<=pins.size();++i){
                p.setX(std::clamp(p.x(),r.left(),std::max(r.left(),r.right()-width()+1)));
                p.setY(std::clamp(p.y(),r.top(),std::max(r.top(),r.bottom()-height()+1)));
                move(p);bool overlap=false;
                for(auto const& [_,note]:pins)if((note->pos()-p).manhattanLength()<36){overlap=true;break;}
                if(!overlap)break;p+=QPoint(32,38);
                if(p.y()+height()>r.bottom())p.setY(r.y()+20);
                if(p.x()+width()>r.right())p.setX(r.x()+20);
            }
        }
        auto check=[this]{QTimer::singleShot(120,this,[this]{if(!dragging_){if(geometryDirty_)save(false);fitOnDisplay();}});};
        auto watch=[this,check](QScreen* screen){connect(screen,&QScreen::availableGeometryChanged,this,check);connect(screen,&QScreen::geometryChanged,this,check);connect(screen,&QScreen::logicalDotsPerInchChanged,this,check);};
        for(auto screen:QGuiApplication::screens())watch(screen);
        connect(qApp,&QGuiApplication::screenAdded,this,[watch,check](QScreen* s){watch(s);check();});
        connect(qApp,&QGuiApplication::screenRemoved,this,check);
        fitOnDisplay();normalHeight_=height();
        if(meta.value("note/fold").toBool())fold(true);
        setLock(meta.value("note/locked").toBool());
        layer_=meta.value("note/onTop").toBool()?1:0;pin_->setChecked(layer_);
        scheme();auto hwnd=HWND(winId());lb::desktop_layer::mark(hwnd);
        SetWindowLongPtrW(hwnd,GWL_STYLE,GetWindowLongPtrW(hwnd,GWL_STYLE)|WS_THICKFRAME);
        SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_NOSIZE|SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
        lb::window_shape::own_frame(hwnd);loading_=false;updateChrome();layoutBody();
        setToolTip(ui::tr("双击标题改名 · 右键管理 · Ctrl + 滚轮调字号","Double-click title to rename · Right click for options · Ctrl + wheel for font size"));
        if(!placed_)changedLayout();
        loadBackground();
    }
    void loadBackground(){
        const int ticket=++backgroundTicket_;
        auto path=backgroundFile(file_);
        if(!QFileInfo::exists(path)){
            if(!background_.isNull()){background_={};scheme();}
            return;
        }
        auto watcher=new QFutureWatcher<QImage>(this);
        connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,ticket]{
            auto img=watcher->result();watcher->deleteLater();
            if(ticket!=backgroundTicket_)return;
            photoChanged(std::move(img));
        });
        int edge=std::max(width(),height())*devicePixelRatioF()>850?1440:840;
        watcher->setFuture(QtConcurrent::run(backgroundWorkers(),backgroundPreview,path,edge));
    }
    bool locked()const{return locked_;}
    void refreshGallery(){gallery_->load(file_,true);layoutBody();}
    void saveWarning(){notify(save_error());}
    void applyPrefs(){updateChrome();layoutBody();}
    bool eventFilter(QObject* obj,QEvent* event)override{
        if(obj==titleEdit_&&event->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape){
            QSignalBlocker blocker(titleEdit_);titleEdit_->hide();updateChrome();update();return true;
        }
        if(obj==status_&&event->type()==QEvent::MouseButtonRelease&&feedback_==save_error()){
            if(save())notify(ui::tr("已保存","Saved"));return true;
        }
        return QWidget::eventFilter(obj,event);
    }
    bool event(QEvent* e)override{
        if(e->type()==QEvent::WindowDeactivate||e->type()==QEvent::WindowActivate)
            QTimer::singleShot(0,this,[this]{
                if(layer_&&isVisible())lb::desktop_layer::sync_note(HWND(winId()));
                if(!isActiveWindow()&&!layer_&&isVisible())lb::desktop_layer::maintain(HWND(winId()));
                updateChrome();
            });
        return QWidget::event(e);
    }
    bool save(bool finishTitle=true){
        if(loading_)return true;
        if(finishTitle&&!titleEdit_->isHidden()){commitTitle();if(!titleEdit_->isHidden())return false;}
        save_.stop();draft_.stop();auto doc=body_->document();
        if(doc->isModified()){
            if(!persist(file_,doc,pendingTitle(file_))){notify(save_error());return false;}
            syncTasks(file_,doc);overview();notify(ui::tr("已保存","Saved"));refreshPin(file_);
        }
        if(!geometryDirty_)return true;
        QSettings meta(metadata(file_),QSettings::IniFormat);storeDisplay(meta);
        meta.setValue("note/color",rgb(tint_));meta.setValue("note/x",x());meta.setValue("note/y",y());
        meta.setValue("note/width",width());meta.setValue("note/height",collapsed_?normalHeight_:height());
        meta.setValue("note/pinned",1);meta.setValue("note/locked",int(locked_));
        meta.setValue("note/fold",int(collapsed_));meta.setValue("note/onTop",int(layer_==1));
        meta.setValue("note/backgroundShade",shade_);
        meta.setValue("note/fontSize",fontSize_);meta.setValue("note/opacity",opacity_);meta.setValue("note/appearance",appearance_);
        meta.sync();geometryDirty_=meta.status()!=QSettings::NoError;
        if(geometryDirty_)notify(save_error());return !geometryDirty_;
    }
    void reload(){
        cachedTitle_=storedTitle(file_);auto color=note_color(file_);
        if(color!=tint_){tint_=color;scheme();}
        overview();update();
    }
    bool layerPending_{};
    void checkOverlap(){
        if(!layer_||layerPending_||!isVisible())return;
        layerPending_=true;
        QTimer::singleShot(60,this,[this]{layerPending_=false;if(layer_&&isVisible())lb::desktop_layer::sync_note(HWND(winId()));});
    }
    void resizeEvent(QResizeEvent*)override{layoutBody();changedLayout();checkOverlap();}
    void moveEvent(QMoveEvent*)override{changedLayout();checkOverlap();}
    void showEvent(QShowEvent*)override{
        lb::desktop_layer::mark(HWND(winId()));if(layer_)changeLayer(layer_);
        else desktop_layer(HWND(winId()));
    }
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);auto r=QRectF(rect()).adjusted(.5,.5,-.5,-.5);
        auto tint=[this](QColor base){
            if(appearance_==1)base=tint_;
            else base=QColor((base.red()*3+tint_.red())/4,(base.green()*3+tint_.green())/4,(base.blue()*3+tint_.blue())/4);
            base.setAlphaF(opacity_/100.);return base;
        };
        QLinearGradient fill(0,0,0,height());fill.setColorAt(0,tint(QColor("#263546")));fill.setColorAt(1,tint(QColor("#101b29")));
        auto edge=tint_;edge.setAlpha(115);
        if(background_.isNull()){
            p.setPen(QPen(edge,1));p.setBrush(fill);p.drawRoundedRect(r,14,14);
        }else{
            // One opacity pass for the photo and its tint. Text remains fully opaque.
            auto source=QRectF(background_.rect());
            auto crop=size().scaled(background_.size(),Qt::KeepAspectRatio);
            QRectF center(QPointF{},crop);center.moveCenter(source.center());
            QPainterPath path;path.addRoundedRect(r,14,14);
            p.save();p.setClipPath(path);p.setRenderHint(QPainter::SmoothPixmapTransform,true);
            p.setOpacity(opacity_/100.);p.drawImage(r,background_,center);
            p.setOpacity(shade_/100.);p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
            p.fillRect(r,QColor("#071624"));p.restore();
            p.setPen(QPen(edge,1));p.setBrush(Qt::NoBrush);p.drawPath(path);
        }
        if(appearance_==2){p.setBrush(QBrush(QColor(245,255,255,18),Qt::Dense6Pattern));p.setPen(Qt::NoPen);p.drawRoundedRect(r,14,14);}
        auto ink=darkInk_?QColor("#182733"):QColor("#f2f7fa");
        p.setPen(Qt::NoPen);p.setBrush(tint_);if(!quiet_)p.drawEllipse(QPoint(16,23),4,4);p.setPen(ink);
        QFont font("Microsoft YaHei UI",11,QFont::DemiBold);p.setFont(font);auto w=width()-(quiet_?30:152);
        if(titleEdit_->isHidden())p.drawText(QRect(quiet_?14:28,6,w,35),Qt::AlignVCenter,p.fontMetrics().elidedText(title(),Qt::ElideRight,w));
        if(!quiet_&&!collapsed_){
            ink.setAlpha(50);p.setPen(ink);p.drawLine(14,44,width()-14,44);
            if(!locked_)for(int n:{0,5})p.drawLine(width()-17+n,height()-8,width()-8,height()-17+n);
        }
    }
    void mouseDoubleClickEvent(QMouseEvent* e)override{dragging_=false;if(e->button()==Qt::LeftButton&&e->position().y()<44)editTitle();}
    void mousePressEvent(QMouseEvent* e)override{if(!locked_&&e->button()==Qt::LeftButton&&e->position().y()<44){drag_=e->globalPosition().toPoint()-pos();dragging_=true;}}
    void mouseMoveEvent(QMouseEvent* e)override{
        if(!dragging_)return;auto pt=e->globalPosition().toPoint()-drag_;
        auto screen=QGuiApplication::screenAt(e->globalPosition().toPoint());if(!screen)return;
        auto area=screen->availableGeometry();int dx=11,dy=11;QPoint best=pt;
        auto snap=[&](int x,int y){if(std::abs(x-pt.x())<dx){dx=std::abs(x-pt.x());best.setX(x);}if(std::abs(y-pt.y())<dy){dy=std::abs(y-pt.y());best.setY(y);}};
        snap(area.left(),area.top());snap(area.right()+1-width(),area.bottom()+1-height());
        for(auto& [_,n]:pins)if(n!=this&&n->isVisible()&&n->geometry().adjusted(-width()-16,-height()-16,width()+16,height()+16).contains(pt)){
            snap(n->x(),n->y());snap(n->x()+n->width()+8,n->y()+n->height()+8);snap(n->x()-width()-8,n->y()-height()-8);
        }
        best.setY(std::clamp(best.y(),area.top(),std::max(area.top(),area.bottom()-38)));
        best.setX(std::clamp(best.x(),area.left()-width()+100,area.right()-100));
        if(pos()!=best)move(best);
    }
    void mouseReleaseEvent(QMouseEvent*)override{
        if(!dragging_)return;dragging_=false;updateChrome();if(auto screen=QGuiApplication::screenAt(geometry().center()))home_=displayKey(screen);changedLayout();
    }
    void wheelEvent(QWheelEvent* e)override{
        if(!locked_&&e->modifiers().testFlag(Qt::ControlModifier)){fontSize_=std::clamp(fontSize_+(e->angleDelta().y()>0?1:-1),8,28);scheme();changedLayout();e->accept();}
        else QWidget::wheelEvent(e);
    }
    void contextMenuEvent(QContextMenuEvent* e)override{popup(e->globalPos());}
    bool nativeEvent(QByteArray const&,void* event,qintptr* result) override { auto msg=static_cast<MSG*>(event);if(msg->message==WM_DESTROY)RemovePropW(msg->hwnd,lb::desktop_layer::surface_property);if(msg->message==WM_WINDOWPOSCHANGING&&(!layer_||GetPropW(msg->hwnd,lb::desktop_layer::yielding_property))){
            auto& pos=*reinterpret_cast<WINDOWPOS*>(msg->lParam);
            if(!(pos.flags&SWP_NOZORDER)||(pos.flags&SWP_SHOWWINDOW))lb::desktop_layer::protect_position(pos,lb::desktop_layer::host());
        }if(msg->message==WM_NCCALCSIZE) { *result=0;return true; }if(msg->message==WM_NCHITTEST) { if(locked_||collapsed_){*result=HTCLIENT;return true;} RECT r{};GetWindowRect(msg->hwnd,&r);int x=short(LOWORD(msg->lParam)),y=short(HIWORD(msg->lParam));int grip=qRound(8*devicePixelRatioF());bool left=x<r.left+grip,right=x>=r.right-grip,top=y<r.top+grip,bottom=y>=r.bottom-grip;int hit=top&&left?HTTOPLEFT:top&&right?HTTOPRIGHT:bottom&&left?HTBOTTOMLEFT:bottom&&right?HTBOTTOMRIGHT:left?HTLEFT:right?HTRIGHT:top?HTTOP:bottom?HTBOTTOM:0;if(hit) { *result=hit;return true; } }return false; }
