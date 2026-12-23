#include "ui.hpp"
#include "capture_style.hpp"
#include "../src/capture_ui_api.h"
#include <array>
#include <map>

namespace {
using namespace capture_ui;
QString translated(UiCaptureState const& s,char const* zh,char const* en) { return QString::fromUtf8(s.english?en:zh); }
QString tool_key(int tool) { static char const* keys[]={"move","rect","ellipse","line","arrow","pen","highlight","text","number","mosaic","mosaic_brush","erase"};return keys[std::clamp(tool,0,11)]; }
QString tool_name(int tool,bool english) { static char const* zh[]={"选择与移动","矩形","圆形","直线","箭头","画笔","高亮笔","文字","序号","框选马赛克","涂鸦马赛克","橡皮擦"};static char const* en[]={"Select and move","Rectangle","Ellipse","Line","Arrow","Pen","Highlighter","Text","Number","Mosaic region","Mosaic brush","Eraser"};return QString::fromUtf8(english?en[std::clamp(tool,0,11)]:zh[std::clamp(tool,0,11)]); }
bool native_fixture=false,native_fixture_cloaked=true;
QPoint logical_point(POINT point,RECT native,QRect logical,qreal ratio){return logical.topLeft()+QPoint(qRound((point.x-native.left)/ratio),qRound((point.y-native.top)/ratio));}
QPoint pin_menu_position(int x,int y){POINT point{LONG(x),LONG(y)};MONITORINFOEXW monitor{};monitor.cbSize=sizeof monitor;GetMonitorInfoW(MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST),&monitor);for(auto screen:qApp->screens())if(screen->name().compare(ui::s(monitor.szDevice),Qt::CaseInsensitive)==0)return logical_point(point,monitor.rcMonitor,screen->geometry(),screen->devicePixelRatio());auto screen=qApp->screenAt(QCursor::pos());if(!screen)screen=qApp->primaryScreen();return logical_point(point,monitor.rcMonitor,screen->geometry(),screen->devicePixelRatio());}
void populate_pin_menu(QMenu& menu,int flags){bool en=flags&1;auto t=[&](char const* zh,char const* english){return QString::fromUtf8(en?english:zh);};auto add=[&](int id,QString key,QString title){auto a=menu.addAction(capture_ui::icon(key),title);a->setData(id);return a;};add(1,"pen",flags&2?t("完成编辑","Finish editing"):t("编辑","Edit"));add(2,"copy",t("复制","Copy"));add(3,"save",t("保存 PNG","Save PNG"));menu.addSeparator();add(4,"rect",flags&4?t("隐藏边框","Hide border"):t("显示边框","Show border"));add(6,"reset",t("恢复不透明","Restore opacity"));menu.addSeparator();add(5,"cancel",t("关闭","Close"));}
int menu_fixture_choice{};QString menu_fixture_output;bool menu_fixture_rendered{true},menu_fixture_owner{true};
int pin_menu(uintptr_t owner,int flags,int x,int y){
    if(!qApp||!IsWindow(HWND(owner)))return 0;
    // A native pin is not a QWidget. Give Qt the real transient-parent chain
    // instead of letting an unrelated settings/tool window own the popup.
    std::unique_ptr<QWindow> native_parent(QWindow::fromWinId(WId(owner)));
    QMenu menu;capture_ui::apply(&menu);menu.setWindowFlag(Qt::WindowStaysOnTopHint);
    populate_pin_menu(menu,flags);menu.winId();
    if(native_parent)menu.windowHandle()->setTransientParent(native_parent.get());
    else SetWindowLongPtrW(HWND(menu.winId()),GWLP_HWNDPARENT,LONG_PTR(owner));
    QTimer lifetime;QObject::connect(&lifetime,&QTimer::timeout,&menu,[&]{if(!IsWindow(HWND(owner)))menu.close();});lifetime.start(50);
    if(menu_fixture_choice)menu.setAttribute(Qt::WA_DontShowOnScreen);
    const int choice=menu_fixture_choice;
    QTimer::singleShot(0,&menu,[&,choice]{
        if(!IsWindow(HWND(owner))){menu.close();return;}
        // QMenu's native popup creation can replace the transient HWND owner.
        // Rebind after the show operation, before the nested loop accepts input.
        SetWindowLongPtrW(HWND(menu.winId()),GWLP_HWNDPARENT,LONG_PTR(owner));
        if(!choice)return;
        menu_fixture_owner=menu_fixture_owner&&GetWindow(HWND(menu.winId()),GW_OWNER)==HWND(owner);
        if(choice==-1){DestroyWindow(HWND(owner));return;}
        if(!menu_fixture_output.isEmpty()){auto image=menu.grab().toImage();menu_fixture_rendered=menu_fixture_rendered&&!image.isNull()&&qAlpha(image.pixel(image.width()/2,image.height()/2))>0&&image.save(menu_fixture_output);}
        for(auto action:menu.actions())if(action->data().toInt()==choice){menu.setActiveAction(action);QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);qApp->sendEvent(&menu,&enter);return;}
        menu.close();
    });
    auto chosen=menu.exec(pin_menu_position(x,y));return IsWindow(HWND(owner))&&chosen?chosen->data().toInt():0;
}

class NumberChoice final:public capture_ui::ComboBox {bool loaded_{};public:void populate(){if(loaded_)return;loaded_=true;int current=currentData().toInt();QSignalBlocker block(this);clear();for(int n=1;n<=9999;++n)addItem(QString::number(n),n);setCurrentIndex(std::clamp(current,1,9999)-1);}protected:void showPopup()override{populate();capture_ui::ComboBox::showPopup();}};
bool cloak_fixture(QWidget* widget){BOOL cloak=TRUE;DWORD observed=0;auto handle=HWND(widget->winId());bool ok=SUCCEEDED(DwmSetWindowAttribute(handle,DWMWA_CLOAK,&cloak,sizeof cloak))&&SUCCEEDED(DwmGetWindowAttribute(handle,DWMWA_CLOAKED,&observed,sizeof observed))&&observed;if(!ok)widget->setAttribute(Qt::WA_DontShowOnScreen);return ok;}
class CaptureTools final:public QWidget {
    uintptr_t owner_;UiCaptureCallback callback_;UiCaptureState state_{};bool updating_{};
    QVBoxLayout* bars_;QFrame* picker_;QFrame* actions_;QFrame* crop_bar_;QToolButton* crop_;QWidget* side_;QStackedWidget* panels_;
    std::map<int,QToolButton*> tools_;std::map<int,QWidget*> fields_;std::vector<QToolButton*> color_buttons_;
    std::array<int,7> choices_{1,5,4,7,8,9,11};QToolButton *move_{},*undo_{},*redo_{},*pin_{},*record_{},*longshot_{},*copy_{},*save_{},*smart_{},*manual_{};
    int parameter_group_{-1};
    QString t(char const* zh,char const* en)const{return translated(state_,zh,en);}
    void send(int command,int value=0,QString const& text={}) { if(updating_)return;if(state_.cropping){if(command==CaptureClose)command=CaptureCropCancel;else if(command!=CaptureCropApply&&command!=CaptureCropCancel)return;}auto callback=callback_;auto owner=owner_;if(callback) callback(owner,command,value,ui::w(text)); }
    QToolButton* action(QHBoxLayout* layout,QString key,QString tip,int command,int value=0) { auto b=button(key,tip);layout->addWidget(b);connect(b,&QToolButton::clicked,this,[this,command,value]{send(command,value);});return b; }
    QComboBox* choice(QHBoxLayout* layout,int command,QString title,std::initializer_list<int> values,int width=74) {
        auto label=new QLabel(title);label->setProperty("captureFieldLabel",command);layout->addWidget(label);capture_ui::ComboBox* box=command==CaptureNumber?new NumberChoice:new capture_ui::ComboBox;box->setEditable(false);box->setProperty("captureField",command);box->setFixedWidth(width);box->setAccessibleName(title);box->setToolTip(title);box->setMaxVisibleItems(12);for(int v:values)box->addItem(QString::number(v),v);layout->addWidget(box);label->setBuddy(box);fields_[command]=box;connect(box,&QComboBox::currentIndexChanged,this,[this,box,command]{send(command,box->currentData().toInt());});return box;
    }
    void palette(QHBoxLayout* layout) {
        layout->addWidget(divider());auto custom=button("",t("自定义颜色","Custom color"));custom->setFixedSize(28,28);custom->setProperty("captureCustom",true);layout->addWidget(custom);color_buttons_.push_back(custom);
        connect(custom,&QToolButton::clicked,this,[this]{QPointer<QWidget> owner(this);QColor initial=ui::color(state_.color);QColorDialog dialog(initial);capture_ui::apply(&dialog);dialog.setWindowFlag(Qt::WindowStaysOnTopHint);dialog.setOption(QColorDialog::DontUseNativeDialog);dialog.setWindowTitle(t("标注颜色","Annotation color"));if(dialog.exec()==QDialog::Accepted&&owner)send(CaptureColor,ui::rgb(dialog.selectedColor()));});
        static char const* colors[]={"#ff6868","#ffd382","#a6e4ca","#68adff","#151515","#ffffff"};
        for(auto value:colors) { QColor color(value);auto swatch=button("",QString(value));swatch->setFixedSize(22,22);swatch->setStyleSheet(QString("QToolButton{background:%1;border:1px solid #596472;border-radius:5px;}QToolButton:hover{border:2px solid #d8e8ff;}").arg(value));layout->addWidget(swatch);connect(swatch,&QToolButton::clicked,this,[this,color]{send(CaptureColor,ui::rgb(color));}); }
    }
    void select_button(QHBoxLayout* row,int tool) { auto b=action(row,tool_key(tool),tool_name(tool,state_.english),CaptureSelectTool,tool);b->setCheckable(true);b->setProperty("captureTool",tool); }
    QFrame* make_panel(int group) {
        auto panel=strip();auto row=capture_ui::row(panel);panel->setProperty("captureGroup",group);
        if(group==0) { select_button(row,1);select_button(row,2);row->addWidget(divider());auto fill=new QCheckBox(t("填充","Fill"));row->addWidget(fill);fields_[CaptureFill]=fill;connect(fill,&QCheckBox::toggled,this,[this](bool v){send(CaptureFill,v);}); }
        if(group==1) {select_button(row,5);select_button(row,6);row->addWidget(divider());}
        if(group==2) {select_button(row,4);select_button(row,3);row->addWidget(divider());}
        if(group==5) {auto label=new QLabel(t("模式","Mode"));row->addWidget(label);auto mode=new capture_ui::ComboBox;mode->setEditable(false);mode->setProperty("captureMode",true);mode->setFixedWidth(100);mode->setAccessibleName(t("马赛克模式","Mosaic mode"));mode->addItem(t("框选","Region"),9);mode->addItem(t("涂抹","Brush"),10);row->addWidget(mode);label->setBuddy(mode);
            auto smart=action(row,"mosaic",t("仅在本机识别手机号、邮箱和身份证号","Detect phone numbers, emails and ID numbers locally"),CaptureOcr,1);
            smart->setToolButtonStyle(Qt::ToolButtonTextOnly);smart->setText(t("智能打码","Redact"));smart->setFixedWidth(82);
            connect(mode,&QComboBox::currentIndexChanged,this,[this,mode]{send(CaptureSelectTool,mode->currentData().toInt());});row->addWidget(divider());}
        if(group==0||group==2) {auto line=new capture_ui::ComboBox;line->setEditable(false);line->setFixedWidth(82);line->addItem(t("实线","Solid"),0);line->addItem(t("虚线","Dashed"),1);line->setAccessibleName(t("线型","Line style"));line->setProperty("captureField",CaptureDash);row->addWidget(line);connect(line,&QComboBox::currentIndexChanged,this,[this,line]{send(CaptureDash,line->currentData().toInt());});}
        if(group==0||group==1||group==2||group==5) {auto width=choice(row,CaptureWidth,t("粗细","Width"),{1,2,3,4,6,8,10,12,16,20,24,32,36,48,64,80});width->setProperty("captureField",CaptureWidth);}
        if(group==0||group==5) {auto radius=choice(row,CaptureRadius,t("圆角","Radius"),{0,4,8,12,16,24,32,48,64,80});radius->setProperty("captureField",CaptureRadius);}
        if(group==5) choice(row,CaptureBlockSize,t("像素块","Pixel size"),{6,8,10,12,14,16,24,32,48,64});
        if(group==6){choice(row,CaptureWidth,t("橡皮大小","Eraser size"),{1,2,4,8,12,16,24,32,48,64,80,120,160});row->addWidget(new QLabel(t("滚轮调节 · 仅擦除标注","Scroll to resize · Annotations only")));}
        if(group==3) {
            auto fonts=new capture_ui::FontComboBox;fonts->setEditable(false);fonts->setFixedWidth(150);fonts->setMaxVisibleItems(12);fonts->setAccessibleName(t("字体","Font"));row->addWidget(fonts);fields_[CaptureFont]=fonts;connect(fonts,&QFontComboBox::currentFontChanged,this,[this](QFont const& f){send(CaptureFont,0,f.family());});
            choice(row,CaptureFontSize,t("字号","Size"),{8,10,12,14,16,18,20,22,24,28,32,36,40,48,56,64,80,96,120,160},74);
            for(auto [cmd,text]:{std::pair{CaptureBold,"B"},std::pair{CaptureItalic,"I"},std::pair{CaptureUnderline,"U"}}) {auto b=button("",cmd==CaptureBold?t("加粗","Bold"):cmd==CaptureItalic?t("斜体","Italic"):t("下划线","Underline"));b->setText(text);b->setToolButtonStyle(Qt::ToolButtonTextOnly);b->setCheckable(true);b->setFont(QFont("Segoe UI",11,cmd==CaptureBold?QFont::Bold:QFont::Normal,cmd==CaptureItalic));row->addWidget(b);fields_[cmd]=b;connect(b,&QToolButton::toggled,this,[this,cmd](bool value){send(cmd,value);});}
        }
        if(group==4) {auto size=choice(row,CaptureFontSize,t("大小","Size"),{12,16,20,22,26,32,40,48,60,72,90,120,160});size->setProperty("captureField",CaptureFontSize);choice(row,CaptureNumber,t("序号","Start"),{1,2,3,4,5,6,7,8,9,10,20,50,100},74);action(row,"reset",t("从 1 重新计数","Restart from 1"),CaptureNumber,1);}
        if(group!=5&&group!=6)palette(row);row->addStretch();return panel;
    }
    void place() {
        if(state_.mode<0)return;
        bars_->activate();adjustSize();QRect target(state_.left,state_.top,state_.right-state_.left,state_.bottom-state_.top);RECT native{target.left(),target.top(),target.x()+target.width(),target.y()+target.height()};MONITORINFO mi{};mi.cbSize=sizeof mi;GetMonitorInfoW(MonitorFromRect(&native,MONITOR_DEFAULTTONEAREST),&mi);
        double scale=devicePixelRatioF();int width=qRound(sizeHint().width()*scale),height=qRound(sizeHint().height()*scale);width=std::min(width,int(mi.rcWork.right-mi.rcWork.left)-16);
        int x=state_.mode==0?(mi.rcWork.left+mi.rcWork.right-width)/2:state_.right-width,y=state_.mode==0?mi.rcWork.top+16:state_.bottom+10;
        if(y+height>mi.rcWork.bottom-6)y=state_.top-height-10;if(y<mi.rcWork.top+6)y=std::max(int(mi.rcWork.top+6),state_.bottom-height-10);
        x=std::clamp(x,int(mi.rcWork.left)+6,std::max(int(mi.rcWork.left)+6,int(mi.rcWork.right)-width-6));
        // Win32 can hide an owned HWND without changing QWidget::isVisible().
        // A same-geometry refresh must therefore repair native visibility too.
        auto hwnd=HWND(winId());if(owner_&&IsWindow(HWND(owner_))&&GetWindow(hwnd,GW_OWNER)!=HWND(owner_))SetWindowLongPtrW(hwnd,GWLP_HWNDPARENT,LONG_PTR(owner_));bool reveal=!testAttribute(Qt::WA_DontShowOnScreen)&&!IsWindowVisible(hwnd);RECT before{};GetWindowRect(hwnd,&before);if(reveal||before.left!=x||before.top!=y||before.right-before.left!=width||before.bottom-before.top!=height)SetWindowPos(hwnd,HWND_TOPMOST,x,y,width,height,SWP_NOACTIVATE|(reveal?SWP_SHOWWINDOW:0));
        if(state_.mode==1){side_->adjustSize();int sw=qRound(side_->width()*scale),sh=qRound(side_->height()*scale),sx=state_.right+10,sy=state_.top;if(sx+sw>mi.rcWork.right-6)sx=state_.left-sw-10;if(sx<mi.rcWork.left+6)sx=state_.right-sw-10;sy=std::clamp(sy,int(mi.rcWork.top)+6,std::max(int(mi.rcWork.top)+6,int(mi.rcWork.bottom)-sh-6));side_->show();auto side=HWND(side_->winId());bool revealSide=!side_->testAttribute(Qt::WA_DontShowOnScreen)&&!IsWindowVisible(side);RECT beforeSide{};GetWindowRect(side,&beforeSide);if(revealSide||beforeSide.left!=sx||beforeSide.top!=sy||beforeSide.right-beforeSide.left!=sw||beforeSide.bottom-beforeSide.top!=sh)SetWindowPos(side,HWND_TOPMOST,sx,sy,sw,sh,SWP_NOACTIVATE|(revealSide?SWP_SHOWWINDOW:0));}else side_->hide();
    }
public:
    CaptureTools(uintptr_t owner,UiCaptureCallback callback,UiCaptureState const& state):QWidget(nullptr,Qt::Tool|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint),owner_(owner),callback_(callback),state_(state) {
        if(!owner)setAttribute(Qt::WA_DontShowOnScreen);
        setWindowTitle(t("截屏工具栏","Capture toolbar"));setAttribute(Qt::WA_TranslucentBackground);setAttribute(Qt::WA_ShowWithoutActivating);capture_ui::apply(this);setFont(QFont("Microsoft YaHei UI",9));bars_=new QVBoxLayout(this);bars_->setContentsMargins(0,0,0,0);bars_->setSpacing(4);
        picker_=strip();auto picker=capture_ui::row(picker_);smart_=action(picker,"smart",t("智能窗口","Smart window selection"),CaptureSmart,1);smart_->setCheckable(true);manual_=action(picker,"rect",t("手动框选","Manual region"),CaptureSmart,0);manual_->setCheckable(true);action(picker,"full",t("当前屏幕","Current screen"),CaptureFull);action(picker,"cancel",t("取消 · Esc","Cancel · Esc"),CaptureClose);bars_->addWidget(picker_);
        actions_=strip();auto actions=capture_ui::row(actions_);move_=action(actions,"move",t("选择与移动 · 方向键微调，Shift 加速，Alt 取消吸附","Move · Arrow keys to nudge, Shift for 10 px, Alt to bypass snapping"),CaptureSelectTool,0);move_->setCheckable(true);for(int group=0;group<7;++group){int tool=choices_[group];auto b=button(tool_key(tool),tool_name(tool,state.english),nullptr,group==0||group==1||group==2||group==5);b->setProperty("captureMainGroup",group);b->setCheckable(true);tools_[group]=b;actions->addWidget(b);connect(b,&QToolButton::clicked,this,[this,group]{send(CaptureSelectTool,choices_[group]);});}actions->addWidget(divider());undo_=action(actions,"undo",t("撤销 · Ctrl+Z","Undo · Ctrl+Z"),CaptureUndo);redo_=action(actions,"redo",t("重做 · Ctrl+Y","Redo · Ctrl+Y"),CaptureRedo);actions->addWidget(divider());longshot_=action(actions,"longshot",t("滚动长截图","Scrolling capture"),CaptureLongshot);record_=action(actions,"record",t("开始录屏","Record screen"),CaptureRecord);auto ocr=action(actions,"text",t("本地文字与二维码识别 · Ctrl+R","Offline OCR & QR · Ctrl+R"),CaptureOcr);
        ocr->setObjectName("recognizeText");ocr->setToolButtonStyle(Qt::ToolButtonTextOnly);ocr->setText("OCR");ocr->setFixedWidth(40);
        pin_=action(actions,"pin",t("贴到屏幕","Pin to screen"),CapturePin);save_=action(actions,"save",t("保存 PNG","Save PNG"),CaptureSave);action(actions,"cancel",t("关闭 · Esc","Close · Esc"),CaptureClose);copy_=action(actions,"copy",t("复制 · Ctrl+C","Copy · Ctrl+C"),CaptureCopy);copy_->setObjectName("confirmCapture");bars_->addWidget(actions_);
        crop_=action(actions,"crop",t("裁剪图片","Crop image"),CaptureCrop);crop_->setObjectName("cropImage");
        crop_bar_=strip();auto cropActions=capture_ui::row(crop_bar_);cropActions->addWidget(new QLabel(t("拖动边框调整裁剪区域","Drag the edges to crop")));auto acceptCrop=action(cropActions,"done",t("确认裁剪 · Enter","Apply crop · Enter"),CaptureCropApply);acceptCrop->setObjectName("applyImageCrop");auto cancelCrop=action(cropActions,"cancel",t("取消裁剪 · Esc","Cancel crop · Esc"),CaptureCropCancel);cancelCrop->setObjectName("cancelImageCrop");bars_->addWidget(crop_bar_);
        panels_=new QStackedWidget;panels_->setStyleSheet("QStackedWidget{background:transparent;border:0;}");for(int group=0;group<7;++group)panels_->addWidget(make_panel(group));bars_->addWidget(panels_);
        side_=new QWidget(this,Qt::Tool|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint);if(!owner)side_->setAttribute(Qt::WA_DontShowOnScreen);side_->setWindowTitle(t("选区操作","Selection controls"));side_->setAttribute(Qt::WA_TranslucentBackground);side_->setAttribute(Qt::WA_ShowWithoutActivating);auto sideLayout=new QVBoxLayout(side_);sideLayout->setContentsMargins(0,0,0,0);sideLayout->setSpacing(5);for(auto [key,cmd,value]:{std::tuple{"move",CaptureSelectTool,0},std::tuple{"full",CaptureFull,0},std::tuple{"reset",CaptureReset,0}}){auto b=button(key,QString(key)=="move"?t("拖动选区","Move selection"):QString(key)=="full"?t("当前屏幕","Current screen"):t("重新选区","Reselect"),side_);b->setProperty("captureCommand",cmd);b->setFixedSize(34,34);b->setStyleSheet("QToolButton{background:#1d2939;border:1px solid #465365;border-radius:17px;}QToolButton:hover{background:#34465c;}");sideLayout->addWidget(b);connect(b,&QToolButton::clicked,this,[this,cmd,value]{send(cmd,value);});}
        for(auto [key,cmd]:std::initializer_list<std::pair<QKeySequence,int>>{{QKeySequence(Qt::Key_Escape),CaptureClose},{QKeySequence(QKeySequence::Undo),CaptureUndo},{QKeySequence(QKeySequence::Redo),CaptureRedo},{QKeySequence(QKeySequence::Copy),CaptureCopy},{QKeySequence(QKeySequence::Save),CaptureSave},{QKeySequence("Ctrl+R"),CaptureOcr}}){auto shortcut=new QShortcut(key,this);connect(shortcut,&QShortcut::activated,this,[this,cmd]{send(cmd);});}
        for(auto key:{Qt::Key_Return,Qt::Key_Enter}){auto shortcut=new QShortcut(QKeySequence(key),this);connect(shortcut,&QShortcut::activated,this,[this]{if(state_.cropping)send(CaptureCropApply);else if(state_.mode==1)send(CaptureCopy);});}
        qApp->installEventFilter(this);if(owner)SetWindowLongPtrW(HWND(winId()),GWLP_HWNDPARENT,LONG_PTR(owner));if(native_fixture){bool main=cloak_fixture(this),side=cloak_fixture(side_);native_fixture_cloaked=main&&side;if(!native_fixture_cloaked){setAttribute(Qt::WA_DontShowOnScreen);side_->setAttribute(Qt::WA_DontShowOnScreen);}}refresh(state);show();place();
    }
    bool eventFilter(QObject* object,QEvent* event)override {
        if((state_.mode==0||state_.mode==1)&&event->type()==QEvent::MouseButtonRelease){auto mouse=static_cast<QMouseEvent*>(event);auto widget=qobject_cast<QWidget*>(object);if(mouse->button()==Qt::RightButton&&widget&&(widget->window()==this||widget->window()==side_)){send(state_.mode==0?CaptureClose:CaptureReset);return true;}}
        return QWidget::eventFilter(object,event);
    }
    void refresh(UiCaptureState const& next) {
        if(next.mode<0){state_.mode=-1;side_->hide();hide();return;}
        updating_=true;state_=next;int group=state_.tool==1||state_.tool==2?0:state_.tool==5||state_.tool==6?1:state_.tool==3||state_.tool==4?2:state_.tool==7?3:state_.tool==8?4:state_.tool==9||state_.tool==10?5:state_.tool==11?6:-1;parameter_group_=group;
        for(auto [g,b]:tools_){b->setChecked(group==g);if(g==group){choices_[g]=state_.tool;b->setIcon(icon(tool_key(state_.tool),g==0||g==1||g==2||g==5));auto name=tool_name(state_.tool,state_.english);b->setToolTip(name);b->setAccessibleName(name);}b->setEnabled(!(state_.mode==3&&g==5));if(g==5)b->setToolTip(state_.mode==3?t("视频标注暂不支持马赛克（截图可用）","Mosaic is available for screenshots, not video annotations"):tool_name(choices_[g],state_.english));}
        tools_.at(3)->setToolTip(t("文字 · 单击空白处输入，拖动已有文字，双击编辑","Text · Click to add, drag to move, double-click to edit"));
        move_->setToolTip(t("选择与移动 · 拖动标注，双击文字编辑","Select and move · Drag annotations, double-click text to edit"));
        picker_->setVisible(state_.mode==0);actions_->setVisible(state_.mode!=0&&!state_.cropping);crop_bar_->setVisible(state_.cropping);crop_->setVisible(state_.mode==2);panels_->setVisible(state_.mode!=0&&!state_.cropping&&group>=0&&group<7);if(group>=0&&group<7)panels_->setCurrentIndex(group);
        if(auto ocr=findChild<QToolButton*>("recognizeText"))ocr->setVisible(state_.mode==1||state_.mode==2);
        move_->setVisible(state_.mode==2||state_.mode==3);move_->setChecked(state_.tool==0);smart_->setChecked(state_.smart);manual_->setChecked(!state_.smart);undo_->setEnabled(state_.can_undo);redo_->setEnabled(state_.can_redo);record_->setVisible(state_.mode==1);longshot_->setVisible(state_.mode==1);copy_->setVisible(state_.mode!=3);save_->setVisible(state_.mode!=3);pin_->setIcon(icon(state_.mode==3?"done":"pin"));pin_->setToolTip(state_.mode==3?t("完成标注","Finish annotations"):t("贴到屏幕\n滚轮缩放 · Ctrl+滚轮调整透明度","Pin to screen\nWheel to zoom · Ctrl+wheel for opacity"));
        auto value=[&](int field){switch(field){case CaptureWidth:return state_.width;case CaptureRadius:return state_.radius;case CaptureDash:return state_.dashed;case CaptureFontSize:return state_.font_size;case CaptureNumber:return state_.number;case CaptureBlockSize:return state_.block_size;default:return 0;}};
        for(auto box:findChildren<QComboBox*>()){if(qobject_cast<QFontComboBox*>(box))continue;if(box->property("captureMode").toBool()){QSignalBlocker block(box);box->setCurrentIndex(box->findData(state_.tool));continue;}int key=box->property("captureField").toInt();if(!key)for(auto [k,f]:fields_)if(f==box)key=k;int val=value(key);int index=box->findData(val);if(index<0){box->addItem(QString::number(val),val);index=box->count()-1;}QSignalBlocker block(box);box->setCurrentIndex(index);}
        for(auto [key,field]:fields_){QSignalBlocker block(field);if(key==CaptureFill)static_cast<QCheckBox*>(field)->setChecked(state_.filled);else if(key==CaptureFont)static_cast<QFontComboBox*>(field)->setCurrentFont(QFont(ui::s(state_.font)));else if(key==CaptureBold||key==CaptureItalic||key==CaptureUnderline)static_cast<QToolButton*>(field)->setChecked(key==CaptureBold?state_.bold:key==CaptureItalic?state_.italic:state_.underline);}
        for(auto b:findChildren<QToolButton*>()){auto v=b->property("captureTool");if(v.isValid())b->setChecked(v.toInt()==state_.tool);}
        for(auto b:color_buttons_)capture_ui::customSwatch(b,ui::color(state_.color));
        if(group>=0&&group<7){auto panel=panels_->widget(group);for(auto widget:panel->findChildren<QWidget*>()){int field=widget->property("captureField").toInt();if(!field)field=widget->property("captureFieldLabel").toInt();if(field==CaptureRadius)widget->setVisible(state_.tool==1||state_.tool==9);else if(field==CaptureWidth&&group==5)widget->setVisible(state_.tool==10);}}updating_=false;show();place();
    }
    void retire(){callback_=nullptr;qApp->removeEventFilter(this);side_->hide();hide();SetWindowLongPtrW(HWND(winId()),GWLP_HWNDPARENT,0);deleteLater();}
    bool owns(HWND focus){auto root=GetAncestor(focus,GA_ROOT);for(int n=0;root&&n<12;++n){if(root==HWND(winId())||root==HWND(side_->winId()))return true;root=GetWindow(root,GW_OWNER);}return false;}
    bool snapshot(QString const& path){ensurePolished();layout()->activate();QImage frame(size()*devicePixelRatioF(),QImage::Format_ARGB32_Premultiplied);frame.setDevicePixelRatio(devicePixelRatioF());frame.fill(Qt::transparent);render(&frame);return frame.save(path)&&capture_ui::transparent_corners(frame);}
    bool checks()const{if(!tools_.at(3)->toolTip().contains(state_.english?"double-click":"双击"))return false;for(auto wheel:color_buttons_)if(wheel->icon().isNull()||wheel->property("wheelColor")!=ui::color(state_.color))return false;for(auto box:findChildren<QComboBox*>())if(box->isEditable())return false;return !tools_.empty()&&undo_->isEnabled()==bool(state_.can_undo)&&redo_->isEnabled()==bool(state_.can_redo)&&(state_.mode<=0||(state_.cropping?(!crop_bar_->isHidden()&&actions_->isHidden()&&panels_->isHidden()&&rect().contains(crop_bar_->geometry())):(!actions_->isHidden()&&rect().contains(actions_->geometry()))))&&(state_.tool!=11||(!tools_.at(6)->isHidden()&&tools_.at(6)->isChecked()));}
};
std::map<uintptr_t,QPointer<CaptureTools>> instances;
uintptr_t create(uintptr_t owner,UiCaptureCallback cb,UiCaptureState const* state){if(!qApp||!state)return 0;auto panel=new CaptureTools(owner,cb,*state);uintptr_t id=panel->winId();instances[id]=panel;return id;}
void update(uintptr_t id,UiCaptureState const* state){auto it=instances.find(id);if(it!=instances.end()&&it->second&&state)it->second->refresh(*state);}
void destroy(uintptr_t id){auto it=instances.find(id);if(it==instances.end())return;auto panel=it->second;instances.erase(it);if(panel)panel->retire();}
int owns(uintptr_t id,uintptr_t focus){auto it=instances.find(id);return it!=instances.end()&&it->second&&it->second->owns(HWND(focus));}
struct Fixture { uintptr_t id{};UiCaptureState state{};std::vector<int> commands; };
Fixture* active_fixture{};
void fixture_callback(uintptr_t,int command,int value,wchar_t const*) {
    if(!active_fixture)return;auto& f=*active_fixture;f.commands.push_back(command);
    if(command==CaptureSelectTool)f.state.tool=value;
    else if(command==CaptureReset){f.state.mode=0;f.state.tool=0;}
    else if(command==CaptureWidth)f.state.width=value;
    else if(command==CaptureUnderline)f.state.underline=value;
    else if(command==CaptureNumber)f.state.number=value;
    else if(command==CaptureCrop)f.state.cropping=1;
    else if(command==CaptureCropApply||command==CaptureCropCancel)f.state.cropping=0;
    if(command!=CaptureClose)update(f.id,&f.state);
}
int tests(wchar_t const* directory){
    QString dir=ui::s(directory);QDir().mkpath(dir);Fixture fixture;auto& s=fixture.state;s.mode=1;s.tool=1;s.color=0x6868ff;s.width=4;s.font_size=24;s.number=1;s.block_size=14;s.can_undo=1;s.left=100;s.top=100;s.right=1000;s.bottom=540;wcscpy_s(s.font,L"Microsoft YaHei UI");
    QScopedValueRollback<Fixture*> test_scope(active_fixture,&fixture);fixture.id=create(0,fixture_callback,&s);auto id=fixture.id;bool ok=id!=0;auto p=instances[id];if(!p)return false;
    auto click_tool=[&](char const* property,int number,int expected) {
        for(auto b:p->findChildren<QToolButton*>()){
            auto v=b->property(property);
            if(!v.isValid()||v.toInt()!=number||!b->isVisible())continue;
            b->click();
            return s.tool==expected&&b->isChecked()&&b->accessibleName()==tool_name(expected,s.english);
        }
        return false;
    };
    ok=click_tool("captureMainGroup",1,5)&&p->snapshot(dir+"/capture-pencil.png")&&
       click_tool("captureMainGroup",2,4)&&p->snapshot(dir+"/capture-arrow.png")&&
       click_tool("captureTool",3,3)&&click_tool("captureMainGroup",1,5)&&click_tool("captureMainGroup",2,3)&&
       click_tool("captureTool",4,4)&&ok;
    for(auto [tool,name]:{std::pair{1,"shapes"},std::pair{7,"text"},std::pair{9,"mosaic"},std::pair{8,"numbers"},std::pair{11,"eraser"},std::pair{0,"selection"}}){s.tool=tool;update(id,&s);qApp->processEvents();ok=p->snapshot(dir+"/capture-"+name+".png")&&p->checks()&&ok;}
    QComboBox *mosaic_mode=nullptr,*eraser_size=nullptr;QWidget *mosaic_width=nullptr,*mosaic_radius=nullptr;
    for(auto box:p->findChildren<QComboBox*>()){int group=box->parentWidget()->property("captureGroup").toInt();if(box->property("captureMode").toBool())mosaic_mode=box;if(group==6&&box->property("captureField").toInt()==CaptureWidth)eraser_size=box;if(group==5&&box->property("captureField").toInt()==CaptureWidth)mosaic_width=box;if(group==5&&box->property("captureField").toInt()==CaptureRadius)mosaic_radius=box;}
    s.tool=11;update(id,&s);bool eraser_controls=eraser_size&&!eraser_size->isEditable()&&eraser_size->isVisible();if(eraser_controls){eraser_size->setCurrentIndex(eraser_size->findData(64));eraser_controls=s.width==64&&p->checks();}p->snapshot(dir+"/capture-eraser-size.png");
    s.tool=9;update(id,&s);bool mosaic_controls=mosaic_mode&&mosaic_width&&mosaic_radius&&!mosaic_mode->isEditable()&&mosaic_radius->isVisible()&&!mosaic_width->isVisible();if(mosaic_controls){mosaic_mode->setCurrentIndex(mosaic_mode->findData(10));mosaic_controls=s.tool==10&&mosaic_width->isVisible()&&!mosaic_radius->isVisible()&&p->checks();}p->snapshot(dir+"/capture-mosaic-brush.png");ok=ok&&eraser_controls&&mosaic_controls;
    s.tool=8;update(id,&s);bool numbers=false;for(auto box:p->findChildren<QComboBox*>())if(auto number=dynamic_cast<NumberChoice*>(box)){number->populate();number->setCurrentIndex(9875);numbers=number->count()==9999&&s.number==9876&&!number->isEditable();}s.tool=7;update(id,&s);bool underline=false;for(auto b:p->findChildren<QToolButton*>())if(b->text()=="U"){b->click();underline=s.underline==1&&b->isChecked();}p->snapshot(dir+"/capture-text-underline.png");ok=ok&&numbers&&underline;
    QToolButton *eraser=nullptr,*reset=nullptr;for(auto button:p->findChildren<QToolButton*>()){auto group=button->property("captureMainGroup");if(group.isValid()&&group.toInt()==6)eraser=button;if(button->property("captureCommand").toInt()==CaptureReset)reset=button;}
    bool interactions=eraser&&reset;for(int n=0;n<24&&interactions;++n){s.mode=1;s.tool=1;update(id,&s);eraser->click();interactions=s.tool==11&&p->checks()&&p->isVisible()&&!eraser->isHidden();reset->click();interactions=interactions&&s.mode==0&&p->checks()&&p->isVisible()&&instances[id]==p;UiCaptureState hidden=s;hidden.mode=-1;update(id,&hidden);interactions=interactions&&!p->isVisible();update(id,&s);interactions=interactions&&p->isVisible();}
    s.mode=1;update(id,&s);QMouseEvent right(QEvent::MouseButtonRelease,QPointF(4,4),QPointF(4,4),Qt::RightButton,Qt::NoButton,Qt::NoModifier);qApp->sendEvent(eraser,&right);interactions=interactions&&s.mode==0&&!fixture.commands.empty()&&fixture.commands.back()==CaptureReset;qApp->sendEvent(p,&right);interactions=interactions&&fixture.commands.back()==CaptureClose;ok=interactions&&ok;
    s.mode=2;s.tool=1;update(id,&s);auto crop=p->findChild<QToolButton*>("cropImage"),applyCrop=p->findChild<QToolButton*>("applyImageCrop"),cancelCrop=p->findChild<QToolButton*>("cancelImageCrop");bool image_crop=crop&&applyCrop&&cancelCrop&&crop->isVisible();
    if(image_crop){crop->click();image_crop=s.cropping&&p->checks()&&applyCrop->isVisible();ok=p->snapshot(dir+"/capture-image-crop.png")&&ok;cancelCrop->click();image_crop=image_crop&&!s.cropping&&p->checks();crop->click();for(auto shortcut:p->findChildren<QShortcut*>())if(shortcut->key()==QKeySequence(Qt::Key_Return))QMetaObject::invokeMethod(shortcut,"activated");image_crop=image_crop&&!s.cropping&&fixture.commands.back()==CaptureCropApply;crop->click();for(auto shortcut:p->findChildren<QShortcut*>())if(shortcut->key()==QKeySequence(Qt::Key_Escape))QMetaObject::invokeMethod(shortcut,"activated");image_crop=image_crop&&!s.cropping&&fixture.commands.back()==CaptureCropCancel;}
    s.mode=0;update(id,&s);ok=p->snapshot(dir+"/capture-picker.png")&&ok;s.mode=3;s.tool=5;update(id,&s);image_crop=image_crop&&crop->isHidden();ok=p->snapshot(dir+"/capture-video-annotations.png")&&image_crop&&ok;destroy(id);qApp->sendPostedEvents(nullptr,QEvent::DeferredDelete);
    // Real HWND ownership/visibility, hidden by DWM rather than Qt's offscreen
    // shortcut. No window appears on the user's desktop or takes activation.
    QJsonArray native_details;bool native_alive=true,native_recovered=true,native_text=true;auto owner=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"cloaked capture owner fixture",WS_POPUP,0,0,1100,680,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);BOOL cloak=TRUE;DWORD cloaked=0;bool owner_safe=owner&&SUCCEEDED(DwmSetWindowAttribute(owner,DWMWA_CLOAK,&cloak,sizeof cloak))&&SUCCEEDED(DwmGetWindowAttribute(owner,DWMWA_CLOAKED,&cloaked,sizeof cloaked))&&cloaked;
    if(owner_safe){QScopedValueRollback<bool> native_scope(native_fixture,true);s.mode=1;s.tool=1;fixture.id=create(uintptr_t(owner),fixture_callback,&s);auto panel=instances[fixture.id];native_alive=panel&&native_fixture_cloaked;if(native_alive){auto handle=HWND(panel->winId());HWND text=CreateWindowExW(0,L"EDIT",L"inline text before erasing",WS_CHILD,0,0,180,40,owner,nullptr,GetModuleHandleW(nullptr),nullptr);auto button=panel->findChildren<QToolButton*>();QToolButton* erase=nullptr;for(auto b:button)if(b->property("captureMainGroup").isValid()&&b->property("captureMainGroup").toInt()==6)erase=b;
            for(int n=0;n<16&&native_alive;++n){s.mode=n%3==0?3:1;s.tool=n%2?7:1;s.can_undo=n%2;update(fixture.id,&s);qApp->processEvents();if(s.tool==7)SendMessageW(text,WM_KILLFOCUS,WPARAM(handle),0);native_text=native_text&&IsWindow(text);QPointF point=erase->rect().center();QMouseEvent press(QEvent::MouseButtonPress,point,point,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier),release(QEvent::MouseButtonRelease,point,point,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);qApp->sendEvent(erase,&press);qApp->sendEvent(erase,&release);qApp->processEvents();native_details.push_back(QJsonObject{{"cycle",n},{"tool",s.tool},{"checks",panel->checks()},{"window",bool(IsWindow(handle))},{"visible",bool(IsWindowVisible(handle))},{"owner",GetWindow(handle,GW_OWNER)==owner}});native_alive=native_alive&&s.tool==11&&panel->checks()&&IsWindow(handle)&&IsWindowVisible(handle)&&GetWindow(handle,GW_OWNER)==owner;
                ShowWindow(handle,SW_HIDE);bool qt_native_split=panel->isVisible()&&!IsWindowVisible(handle);update(fixture.id,&s);qApp->processEvents();native_recovered=native_recovered&&qt_native_split&&IsWindowVisible(handle)&&panel->checks();DWORD hidden=0;native_alive=native_alive&&SUCCEEDED(DwmGetWindowAttribute(handle,DWMWA_CLOAKED,&hidden,sizeof hidden))&&hidden;
            }panel->snapshot(dir+"/capture-native-eraser.png");DestroyWindow(text);}
        destroy(fixture.id);qApp->sendPostedEvents(nullptr,QEvent::DeferredDelete);
    }else native_alive=native_recovered=native_text=false;if(owner)DestroyWindow(owner);ok=ok&&native_alive&&native_recovered&&native_text;
    auto menuOwner=CreateWindowExW(0,L"STATIC",L"hidden pin menu fixture",WS_POPUP,0,0,120,100,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);bool pin_context=menuOwner!=nullptr;menu_fixture_rendered=menu_fixture_owner=true;for(int flags:{0,1,2,4,7})for(int choice:{1,2,3,4,6,5}){menu_fixture_choice=choice;menu_fixture_output=choice==1?dir+QString("/pin-menu-%1.png").arg(flags):QString();pin_context=pin_menu(uintptr_t(menuOwner),flags,100,100)==choice&&pin_context;}menu_fixture_output.clear();menu_fixture_choice=-1;pin_context=pin_menu(uintptr_t(menuOwner),0,100,100)==0&&!IsWindow(menuOwner)&&pin_context;menu_fixture_choice=0;pin_context=pin_context&&pin_menu(uintptr_t(menuOwner),0,100,100)==0;bool menu_coordinates=logical_point({-1800,300},{-1920,0,0,1080},QRect(-1920,0,1280,720),1.5)==QPoint(-1840,200)&&logical_point({2000,-900},{1920,-1080,3840,0},QRect(1920,-1080,960,540),2)==QPoint(1960,-990);ok=ok&&pin_context&&menu_coordinates&&menu_fixture_rendered&&menu_fixture_owner;
    QJsonObject result{{"passed",ok},{"pin_context_dark_menu_actions",pin_context},{"pin_popup_native_owner",menu_fixture_owner},{"pin_menu_nonempty_render",menu_fixture_rendered},{"pin_menu_native_to_logical_negative_mixed_dpi",menu_coordinates},{"image_crop_apply_cancel_enter_escape",image_crop},{"number_1_to_9999",numbers},{"underline_keeps_editor_style",underline},{"noneditable_choices",ok},{"parameter_panels",7},{"eraser_size_menu",eraser_controls},{"mosaic_modes_radius_brush_size",mosaic_controls},{"reselect_eraser_24_cycles",interactions},{"toolbar_right_click",interactions},{"native_owner_main_toolbar_survives_eraser",native_alive},{"native_hide_same_geometry_recovers",native_recovered},{"native_text_owner_alive",native_text},{"native_details",native_details},{"effective_dpr",qApp->primaryScreen()->devicePixelRatio()},{"python_runtime",false}};QSaveFile f(dir+"/capture-ui-checks.json");if(!f.open(QIODevice::WriteOnly))return false;auto bytes=QJsonDocument(result).toJson();return f.write(bytes)==bytes.size()&&f.commit()&&ok;
}
}
extern "C" __declspec(dllexport) UiCaptureExports const* LightBlockCaptureUiExports(){static UiCaptureExports api{LB_CAPTURE_UI_ABI,sizeof(UiCaptureExports),create,update,destroy,owns,tests,pin_menu};return &api;}
