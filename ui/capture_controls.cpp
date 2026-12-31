#include "ui.hpp"
#include <functional>
#include <QLineEdit>
#include <QWidgetAction>
#include "capture_style.hpp"
#include "../src/capture_ui_api.h"
#include <array>
#include <map>
#include <tuple>

namespace {
using namespace capture_ui;
QString translated(UiCaptureState const& s,char const* zh,char const* en) { return QString::fromUtf8(s.english?en:zh); }
QString tool_key(int tool) {
    if(tool==15)return "spotlight";if(tool==16)return "watermark";if(tool==17)return "magnify"; static char const* keys[]={"move","rect","ellipse","line","arrow","pen","highlight","text","number","mosaic","mosaic_brush","erase"};return keys[std::clamp(tool,0,11)]; }
QString tool_name(int tool,bool english) {
    if(tool==15)return english?"Spotlight":"聚光灯";
    if(tool==16)return english?"Watermark":"水印";
    if(tool==17)return english?"Magnifier":"局部放大"; static char const* zh[]={"选择与移动","矩形","椭圆","直线","箭头","铅笔","荧光笔","文字","序号","框选马赛克","涂鸦马赛克","橡皮擦"};static char const* en[]={"Select and move","Rectangle","Ellipse","Line","Arrow","Pen","Highlighter","Text","Number","Mosaic region","Mosaic brush","Eraser"};return QString::fromUtf8(english?en[std::clamp(tool,0,11)]:zh[std::clamp(tool,0,11)]); }
bool native_fixture=false,native_fixture_cloaked=true;
QPoint logical_point(POINT point,RECT native,QRect logical,qreal ratio){return logical.topLeft()+QPoint(qRound((point.x-native.left)/ratio),qRound((point.y-native.top)/ratio));}
QPoint pin_menu_position(int x,int y){POINT point{LONG(x),LONG(y)};MONITORINFOEXW monitor{};monitor.cbSize=sizeof monitor;GetMonitorInfoW(MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST),&monitor);for(auto screen:qApp->screens())if(screen->name().compare(ui::s(monitor.szDevice),Qt::CaseInsensitive)==0)return logical_point(point,monitor.rcMonitor,screen->geometry(),screen->devicePixelRatio());auto screen=qApp->screenAt(QCursor::pos());if(!screen)screen=qApp->primaryScreen();return logical_point(point,monitor.rcMonitor,screen->geometry(),screen->devicePixelRatio());}
void populate_pin_menu(QMenu& menu,int flags){bool en=flags&1;auto t=[&](char const* zh,char const* english){return QString::fromUtf8(en?english:zh);};auto add=[&](int id,QString key,QString title){auto a=menu.addAction(capture_ui::icon(key),title);a->setData(id);return a;};add(1,"pen",flags&2?t("完成编辑","Finish editing"):t("编辑","Edit"));add(2,"copy",t("复制","Copy"));add(3,"save",t("保存 PNG","Save PNG"));menu.addSeparator();add(4,"rect",flags&4?t("隐藏边框","Hide border"):t("显示边框","Show border"));add(6,"reset",t("恢复不透明","Restore opacity"));
    if(!(flags&16)){
        menu.addSeparator();add(7,"full",flags&8?t("恢复原尺寸","Restore size"):t("缩为小图","Thumbnail"));
        add(8,"move",t("隐藏全部贴图 · 托盘可恢复","Hide all pins · Restore from tray"));
    }menu.addSeparator();add(5,"cancel",t("关闭","Close"));}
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

// A virtual sequence keeps opening and synchronizing the number picker independent
// of how high the counter has advanced. The model owns no per-number objects.
class NumberModel final : public QAbstractListModel {
public:
    using QAbstractListModel::QAbstractListModel;
    static constexpr int last=9999;
    int rowCount(QModelIndex const& parent={})const override{return parent.isValid()?0:last;}
    QVariant data(QModelIndex const& index,int role)const override{
        if(!index.isValid()||index.row()<0||index.row()>=last)return {};
        if(role==Qt::UserRole)return index.row()+1;
        if(role==Qt::DisplayRole||role==Qt::EditRole)return QString::number(index.row()+1);
        return {};
    }
};
// Normal list search treats repeated digits as cycling through prefixes.
// Here 77 must jump to 77, even if 7000 was previously selected.
class NumberList final : public QListView {
    QElapsedTimer last_digit_;
    int typed_{};
protected:
    void showEvent(QShowEvent* event) override {
        last_digit_.invalidate();
        QListView::showEvent(event);
    }
    void keyPressEvent(QKeyEvent* event) override {
        auto key=event->key();
        if(key>=Qt::Key_0&&key<=Qt::Key_9&&!(event->modifiers()&~Qt::KeypadModifier)){
            if(!last_digit_.isValid()||last_digit_.elapsed()>QApplication::keyboardInputInterval()||typed_>=1000)typed_=0;
            typed_=typed_*10+key-Qt::Key_0;
            last_digit_.start();
            if(typed_>0){
                auto index=model()->index(typed_-1,0);
                setCurrentIndex(index);
                scrollTo(index,QAbstractItemView::PositionAtCenter);
            }
            event->accept();
            return;
        }
        last_digit_.invalidate();
        QListView::keyPressEvent(event);
    }
};
class NumberChoice final : public capture_ui::ComboBox {
public:
    static constexpr int rows=6;
    NumberChoice(){
        setModel(new NumberModel(this));
        auto list=new NumberList;
        setView(list);
        list->setUniformItemSizes(true);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
        list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        setMaxVisibleItems(rows);
        setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        setMinimumContentsLength(4);
        // Menu-style Qt popups can ignore maxVisibleItems and fill the screen.
        setStyleSheet(R"(
            QComboBox { combobox-popup: 0; }
            QScrollBar:vertical { width:7px; background:transparent; margin:0; }
            QScrollBar::handle:vertical { background:#75879f; border-radius:3px; min-height:20px; }
            QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }
            QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; }
        )");
    }
    void showPopup() override{
        auto list=view();
        list->ensurePolished();
        int height=std::max(1,list->sizeHintForRow(0))*rows+2*list->frameWidth();
        list->setMaximumHeight(height);
        capture_ui::ComboBox::showPopup();
        if(list->isVisible())list->scrollTo(model()->index(currentIndex(),0),QAbstractItemView::PositionAtCenter);
    }
};
bool cloak_fixture(QWidget* widget){BOOL cloak=TRUE;DWORD observed=0;auto handle=HWND(widget->winId());bool ok=SUCCEEDED(DwmSetWindowAttribute(handle,DWMWA_CLOAK,&cloak,sizeof cloak))&&SUCCEEDED(DwmGetWindowAttribute(handle,DWMWA_CLOAKED,&observed,sizeof observed))&&observed;if(!ok)widget->setAttribute(Qt::WA_DontShowOnScreen);return ok;}
class ActiveStack final:public QStackedWidget{
public:
    QSize sizeHint()const override{return currentWidget()?currentWidget()->sizeHint():QSize(0,0);}
    QSize minimumSizeHint()const override{return currentWidget()?currentWidget()->minimumSizeHint():QSize(0,0);}
};
class CaptureTools final:public QWidget {
    uintptr_t owner_;UiCaptureCallback callback_;UiCaptureState state_{};bool updating_{},syncSelection_{};
    QVBoxLayout* bars_;QFrame* picker_;QFrame* actions_;QFrame* crop_bar_;QToolButton* crop_;QFrame* outputStrip_{};QWidget* outputs_{};QStackedWidget* panels_;
    std::map<int,QToolButton*> tools_;std::map<int,QWidget*> fields_;std::vector<QToolButton*> color_buttons_;
    std::array<int,7> choices_{1,5,4,7,8,9,11};QToolButton *move_{},*undo_{},*redo_{},*pin_{},*record_{},*longshot_{},*copy_{},*save_{},*smart_{},*manual_{};
    QToolButton* note_{};
    QLabel* grip_{};QMenu* layoutMenu_{};
    QToolButton *full_{},*reset_{},*saveMenu_{},*wmOutline_{},*wmColor_{},*removeSpot_{};
    QLineEdit* wmInput_{};
    QComboBox *wmPosition_{},*wmSize_{},*spotStrength_{};
    QFontComboBox* wmFont_{};
    QSlider* wmAlpha_{};QLabel *wmPercent_{},*wmAlphaLabel_{};
    std::map<int,QToolButton*> arrows_;
    std::vector<QAction*> imageOnly_;
    bool dragging_{},moved_{},gripMoved_{},wrapped_{},initialized_{},placementPending_{};
    // The editor sends a complete snapshot even for a single point or slider tick.
    // Keep document changes, control changes and native window placement separate.
    static auto layoutKey(UiCaptureState const& s){
        return std::tuple{s.mode,s.cropping,s.tool,s.tool==6&&s.marker==2,
            (s.tool==3||s.tool==4)&&s.path!=0,s.tool==11&&s.box_erase,
            (s.tool==9||s.tool==10)&&s.solid_mask};
    }
    static auto controlKey(UiCaptureState const& s){
        return std::tuple{layoutKey(s),s.smart,s.color,s.width,s.radius,s.filled,s.dashed,
            s.font_size,s.bold,s.italic,s.underline,s.number,s.block_size,s.loupe,s.recall,
            s.numbering,s.path,s.tips,s.marker,s.multiply,s.outline,s.background,s.box_erase,
            s.solid_mask,s.zoom,s.spot_opacity,s.has_spot,std::wstring_view(s.font)};
    }
    void syncHistory(){
        undo_->setEnabled(state_.can_undo);redo_->setEnabled(state_.can_redo);
        pathDone_->setEnabled(state_.path_count>=2);
        pathDone_->setText(state_.path_count>=2?t("收笔 ↵","Finish ↵"):state_.path_count?t("继续加点","Next point"):t("逐点单击","Click points"));
        undo_->setToolTip(state_.path_count?t("撤回上个点 · 退格 / Ctrl+Z","Remove last point · Backspace / Ctrl+Z"):t("撤销 · Ctrl+Z","Undo · Ctrl+Z"));
    }
    void queuePlacement(){
        if(placementPending_)return;
        placementPending_=true;
        QTimer::singleShot(0,this,[this]{
            placementPending_=false;
            if(callback_&&isVisible()&&state_.mode>=0)place();
        });
    }
    QFrame* colors_{};QWidget* detachedPalette_{};QHBoxLayout* paletteHome_{};
    QPoint drag_at_,origin_,manual_pos_;
    QSlider* block_slider_{};
    QLabel* block_label_{};
    std::vector<QToolButton*> highlight_colors_;
    QComboBox* labeled(QHBoxLayout* row,int key,QString name,QStringList labels,int width=104){
        auto box=new capture_ui::ComboBox;
        box->setAccessibleName(name);box->setToolTip(name);box->setFixedWidth(width);
        box->setProperty("captureField",key);box->setMaxVisibleItems(6);
        for(int i=0;i<labels.size();++i)box->addItem(labels[i],i);
        row->addWidget(box);
        connect(box,&QComboBox::currentIndexChanged,this,[this,key,box]{send(key,box->currentData().toInt());});
        return box;
    }
    struct EffectPanel {
        QToolButton *toggle{},*wheel{},*automatic{};
        QMenu* menu{};
        std::map<int,std::pair<QSlider*,QLabel*>> sliders;
        std::vector<QToolButton*> swatches;
    };
    EffectPanel stroke_,back_;
    QToolButton* pathDone_{};
    int lastPath_{};
    QColor effectColor(bool stroke)const{
        int value=stroke?state_.outline_color:state_.back_color;
        if(value>=0)return ui::color(value);
        auto ink=ui::color(state_.color);
        return ink.red()*3+ink.green()*6+ink.blue()<1280?QColor(255,255,255):QColor(12,22,36);
    }
    void refreshEffect(EffectPanel& effect,bool stroke){
        effect.toggle->setChecked(stroke?state_.outline:state_.background);
        for(auto const& [cmd,pair]:effect.sliders){
            auto [slider,label]=pair;
            if(slider->isSliderDown())continue;
            int v=cmd==CaptureOutlineWidth?state_.outline_width:cmd==CaptureBackRadius?state_.back_radius:
                  cmd==CaptureBackPadding?state_.back_padding:state_.back_opacity;
            QSignalBlocker block(slider);
            slider->setValue(v);label->setText(QString::number(v)+(cmd==CaptureBackOpacity?"%":""));
        }
        capture_ui::customSwatch(effect.wheel,effectColor(stroke));
        int value=stroke?state_.outline_color:state_.back_color;
        effect.automatic->setChecked(value<0);
        for(auto b:effect.swatches){
            bool selected=value==b->property("effectRgb").toInt();
            if(!b->property("effectSelected").isValid()||selected!=b->property("effectSelected").toBool()){
                b->setProperty("effectSelected",selected);
                setSwatch(b,QColor(b->toolTip()),selected);
            }
        }
    }
    static void styleSlider(QSlider* slider){
        slider->setFixedHeight(21);
        slider->setStyleSheet("QSlider::groove:horizontal{border:0;height:5px;background:#394250;border-radius:2px;}"
                "QSlider::sub-page:horizontal{background:#488dff;border-radius:2px;}"
                "QSlider::handle:horizontal{width:13px;margin:-5px 0;background:#f2f7ff;border:1px solid #548be3;border-radius:7px;}");
    }
    void textEffect(QHBoxLayout* row,EffectPanel& effect,bool stroke){
        int enable=stroke?CaptureOutline:CaptureBackground;
        int colorCmd=stroke?CaptureOutlineColor:CaptureBackColor;
        auto title=stroke?t("文字描边","Text outline"):t("文字底色","Text background");
        auto toggle=effect.toggle=button(stroke?"outline":"textBackground",title);
        toggle->setCheckable(true);toggle->setFixedWidth(29);row->addWidget(toggle);
        connect(toggle,&QToolButton::clicked,this,[this,enable](bool on){send(enable,on);});
        auto menu=effect.menu=new QMenu(this);
        dropdown(row,title+t("设置"," settings"),menu);
        auto control=new QWidget;auto layout=new QVBoxLayout(control);
        layout->setContentsMargins(9,8,9,8);layout->setSpacing(9);
        auto makeSlider=[&](int cmd,QString name,int lo,int hi){
            auto line=new QHBoxLayout;line->setSpacing(8);layout->addLayout(line);
            auto label=new QLabel(name);label->setFixedWidth(state_.english?76:60);line->addWidget(label);
            auto slider=new QSlider(Qt::Horizontal);slider->setRange(lo,hi);slider->setAccessibleName(name);
            slider->setMinimumWidth(124);label->setBuddy(slider);
            styleSlider(slider);
            line->addWidget(slider,1);auto value=new QLabel;value->setFixedWidth(42);
            value->setAlignment(Qt::AlignRight|Qt::AlignVCenter);line->addWidget(value);
            effect.sliders[cmd]={slider,value};
            auto timer=new QTimer(slider);timer->setSingleShot(true);timer->setInterval(32);
            connect(timer,&QTimer::timeout,this,[this,slider,cmd]{if(state_.tool==7&&slider->isSliderDown())send(cmd,slider->value());});
            connect(slider,&QSlider::sliderPressed,this,[this]{send(CaptureStyleDrag,1);});
            connect(slider,&QSlider::valueChanged,this,[this,slider,cmd,value,timer](int v){
                value->setText(QString::number(v)+(cmd==CaptureBackOpacity?"%":""));
                if(!slider->isSliderDown())send(cmd,v);
                else if(!timer->isActive())timer->start();
            });
            connect(slider,&QSlider::sliderReleased,this,[this,slider,cmd,timer]{
                timer->stop();if(state_.tool==7)send(cmd,slider->value());send(CaptureStyleDrag,0);
            });
        };
        if(stroke)makeSlider(CaptureOutlineWidth,t("描边大小","Width"),1,20);
        else{
            makeSlider(CaptureBackOpacity,t("不透明度","Opacity"),0,100);
            makeSlider(CaptureBackRadius,t("圆角","Corners"),0,64);
            makeSlider(CaptureBackPadding,t("内边距","Padding"),0,64);
        }
        auto paletteRow=new QHBoxLayout;layout->addLayout(paletteRow);paletteRow->setSpacing(6);
        auto wheel=effect.wheel=button("",t("自定义颜色","Custom color"));wheel->setFixedSize(28,28);paletteRow->addWidget(wheel);
        connect(wheel,&QToolButton::clicked,this,[this,menu,stroke,colorCmd]{
            menu->hide();auto picker=new QColorDialog(effectColor(stroke),this);
            picker->setAttribute(Qt::WA_DeleteOnClose);picker->setOption(QColorDialog::DontUseNativeDialog);
            capture_ui::apply(picker);picker->setWindowFlag(Qt::WindowStaysOnTopHint);
            connect(picker,&QColorDialog::colorSelected,this,[this,colorCmd](QColor c){if(state_.tool==7)send(colorCmd,ui::rgb(c));});
            picker->open();
        });
        for(auto const& hex:capture_ui::colors()){
            auto b=colorButton(QColor(hex),hex);auto rgb=int(ui::rgb(QColor(hex)));
            b->setProperty("effectRgb",rgb);
            paletteRow->addWidget(b);effect.swatches.push_back(b);
            connect(b,&QToolButton::clicked,this,[this,colorCmd,rgb]{send(colorCmd,rgb);});
        }
        auto automatic=effect.automatic=button("",t("自动对比色","Automatic contrast"));
        automatic->setToolButtonStyle(Qt::ToolButtonTextOnly);automatic->setText(t("自动","Auto"));
        automatic->setFixedSize(43,26);automatic->setCheckable(true);paletteRow->addWidget(automatic);
        connect(automatic,&QToolButton::clicked,this,[this,colorCmd]{send(colorCmd,-1);});
        auto action=new QWidgetAction(menu);action->setDefaultWidget(control);menu->addAction(action);
    }
    void confirmClear(){
        auto prompt=new QMessageBox(QMessageBox::Question,t("清除绘制内容","Clear drawings"),
            t("清除本次绘制的标注？保留裁剪、马赛克和隐私遮挡。清除后可撤销。","Clear drawings? Crops, mosaic and privacy masks stay. You can undo this."),
            QMessageBox::Yes|QMessageBox::Cancel,this);
        prompt->setDefaultButton(QMessageBox::Cancel);prompt->setAttribute(Qt::WA_DeleteOnClose);
        prompt->setWindowFlag(Qt::WindowStaysOnTopHint);
        connect(prompt,&QMessageBox::finished,this,[this](int result){if(result==QMessageBox::Yes)send(CaptureClear);});
        prompt->open();
    }
    void changePalette(bool neon){
        static char const* normal[]={"#ff6868","#ffd382","#a6e4ca","#68adff","#151515","#ffffff"};
        static char const* bright[]={"#ffed37","#71fc8a","#ffae30","#50f4fc","#b0a6ff","#fca3fc"};
        int n=0;for(auto b:highlight_colors_){
            auto value=QString(neon?bright[n]:normal[n]);++n;
            if(b->toolTip()==value)continue;
            b->setToolTip(value);b->setAccessibleName(value);
            b->setStyleSheet(QString("QToolButton{background:%1;border:1px solid #596472;border-radius:6px;}QToolButton:hover{border:2px solid white;}").arg(value));
        }
    }
    QString t(char const* zh,char const* en)const{return translated(state_,zh,en);}
    void send(int command,int value=0,QString const& text={}) {
        if(updating_)return;
        // Clicking an active checkable tool toggles it off before the callback.
        // Reconcile the pressed button even if the document did not change.
        QScopedValueRollback<bool> selecting(syncSelection_,command==CaptureSelectTool||
            command==CaptureLineTool||command==CaptureSmart||command==CaptureMagnifier||
            command==CaptureSpot||command==CaptureOutlineColor||command==CaptureBackColor);
        if(state_.cropping){if(command==CaptureClose)command=CaptureCropCancel;else if(command!=CaptureCropApply&&command!=CaptureCropCancel)return;}auto callback=callback_;auto owner=owner_;if(callback) callback(owner,command,value,ui::w(text),nullptr); }
    QToolButton *last_{},*loupe_{};
    void syncWatermark(){
        QScopedValueRollback<bool> guard(updating_,true);
        auto& m=state_.watermark;
        if(!m.font[0])wcscpy_s(m.font,L"Microsoft YaHei UI");
        auto text=QString::fromWCharArray(m.text);
        if(wmInput_->text()!=text)wmInput_->setText(text);
        wmPosition_->setCurrentIndex(std::clamp(m.position,0,7));
        auto family=QString::fromWCharArray(m.font);
        if(wmFont_->currentFont().family()!=family)wmFont_->setCurrentFont(QFont(family));
        wmFont_->setToolTip(family);
        wmSize_->setCurrentIndex(std::max(0,wmSize_->findData(m.pixels)));
        wmOutline_->setChecked(m.outline!=0);
        capture_ui::customSwatch(wmColor_,ui::color(m.color));
        if(!wmAlpha_->isSliderDown()){
            wmAlpha_->setValue(m.opacity?m.opacity:30);
            wmPercent_->setText(QString::number(wmAlpha_->value())+"%");
        }
    }
    void writeMark(bool typing=false){
        if(updating_||!callback_||state_.tool!=16||state_.mode<1||state_.mode>2||state_.cropping)return;
        auto mark=state_.watermark;
        mark.position=wmPosition_->currentIndex();mark.opacity=wmAlpha_->value();
        mark.outline=wmOutline_->isChecked();mark.pixels=wmSize_->currentData().toInt();
        auto text=wmInput_->text().left(64);
        if(!text.isEmpty()&&text.back().isHighSurrogate())text.chop(1);
        mark.text[text.toWCharArray(mark.text)]=0;
        auto family=wmFont_->currentFont().family().left(63);
        mark.font[family.toWCharArray(mark.font)]=0;
        callback_(owner_,CaptureWatermark,int(typing),nullptr,&mark);
    }
    void choosePath(int path,bool arrow=false){
        if(path&&state_.tool==4&&state_.tips)arrow=true;
        if(path&&state_.path_count){
            send(CapturePath,path);
            return;
        }
        send(CaptureSelectTool,arrow?4:3);
        send(CapturePath,path);
        if(arrow&&!state_.tips)send(CaptureTips,2);
    }
    void chooseTool(int tool){
        if(tool==17){send(CaptureMagnifier);return;}
        if(tool==15){send(CaptureSpot,state_.has_spot?state_.spot_opacity:50);return;}
        if(tool==16&&state_.mode==3)return;
        send(CaptureSelectTool,tool);
        if(tool==16)QTimer::singleShot(0,this,[this]{
            if(!callback_||state_.tool!=16||!wmInput_->isVisible())return;
            if(owner_&&!native_fixture){activateWindow();SetForegroundWindow(HWND(winId()));}
            wmInput_->setFocus(Qt::ShortcutFocusReason);wmInput_->end(false);
        });
    }
    QToolButton* dropdown(QHBoxLayout* row,QString label,QMenu* menu){
        menu->setWindowFlag(Qt::WindowStaysOnTopHint);
        auto b=button("down",label);b->setIconSize({13,13});b->setFixedSize(15,32);
        b->setPopupMode(QToolButton::InstantPopup);b->setMenu(menu);
        b->setStyleSheet("QToolButton{padding:0;border-radius:4px;}QToolButton::menu-indicator{image:none}");
        row->addWidget(b);return b;
    }
    void createTools(QHBoxLayout* row){
        layoutMenu_=new QMenu(this);layoutMenu_->setWindowFlag(Qt::WindowStaysOnTopHint);
        auto first=layoutMenu_->addMenu(t("常用组移到首位","Move group to front"));
        layoutMenu_->addAction(t("恢复工具栏位置","Reset toolbar position"),this,[this]{moved_=false;place();});
        layoutMenu_->addAction(t("快捷键\tF1","Shortcuts\tF1"),this,[this]{send(CaptureHelp);});
        const std::array<QString,7> labels{t("图形与强调","Shapes & emphasis"),t("画笔","Brushes"),t("线条与箭头","Lines & arrows"),
            t("文字与水印","Text & watermark"),t("序号","Number"),t("打码","Redaction"),t("擦除","Eraser")};
        for(int g=0;g<7;++g){
            auto pack=new QWidget;auto pair=new QHBoxLayout(pack);pair->setContentsMargins(0,0,0,0);pair->setSpacing(0);
            auto b=button(tool_key(choices_[g]),tool_name(choices_[g],state_.english));
            b->setProperty("captureMainGroup",g);b->setCheckable(true);b->setFixedWidth(30);
            tools_[g]=b;pair->addWidget(b);row->addWidget(pack);
            connect(b,&QToolButton::clicked,this,[this,g]{chooseTool(choices_[g]);});
            first->addAction(labels[g],this,[this,row,pack]{
                row->removeWidget(pack);row->insertWidget(row->indexOf(reset_)+2,pack);place();
            });
            if(g==4||g==6)continue;
            auto menu=new QMenu(pack);
            arrows_[g]=dropdown(pair,labels[g],menu);
            auto add=[&](int tool,QString key){
                auto a=menu->addAction(icon(tool_key(tool)),tool_name(tool,state_.english)+"\t"+key,this,[this,tool]{
                    if(tool==3||tool==4)choosePath(0,tool==4);
                    else chooseTool(tool);
                });
                a->setProperty("pickTool",tool);if(tool>=15)imageOnly_.push_back(a);
            };
            if(g==0){add(1,"R");add(2,"O");menu->addSeparator();add(15,"Shift+0");add(17,"Shift+=");}
            if(g==1){add(5,"P");add(6,"H");}
            if(g==2){
                add(4,"A");add(3,"L");
                menu->addAction(icon("polyline"),t("折线\tShift+2","Polyline\tShift+2"),this,[this]{choosePath(1);});
                menu->addAction(icon("curve"),t("曲线","Curve"),this,[this]{choosePath(2);});
            }
            if(g==3){add(7,"T");add(16,"Shift+-");}
            if(g==5){
                add(9,"M");add(10,"");
                menu->addAction(icon("smart"),t("智能打码\tShift+[","Auto redact\tShift+["),this,[this]{send(CaptureOcr,1);});
                menu->addAction(icon("copy"),t("隐私复制 · 检查成品…","Private copy · Review…"),this,[this]{send(CapturePrivacyCopy);});
            }
        }
    }
    void makeWatermarkPanel(QHBoxLayout* row){
        auto back=button("text",t("切换到文字","Text"));row->addWidget(back);
        connect(back,&QToolButton::clicked,this,[this]{chooseTool(7);});
        wmInput_=new QLineEdit;wmInput_->setObjectName("watermarkText");wmInput_->setMaxLength(64);
        wmInput_->setPlaceholderText(t("输入水印","Watermark text"));wmInput_->setClearButtonEnabled(true);wmInput_->setFixedWidth(148);
        wmInput_->setAccessibleName(wmInput_->placeholderText());row->addWidget(wmInput_);
        wmPosition_=new capture_ui::ComboBox;wmPosition_->setObjectName("watermarkPosition");
        wmPosition_->addItems({t("平铺","Tile"),t("右下角","Bottom right"),t("左下角","Bottom left"),t("右上角","Top right"),
            t("左上角","Top left"),t("顶部居中","Top center"),t("底部居中","Bottom center"),t("居中","Center")});
        wmPosition_->setFixedWidth(state_.english?130:106);wmPosition_->setAccessibleName(t("水印位置","Placement"));
        wmPosition_->setMaxVisibleItems(8);row->addWidget(wmPosition_);row->addWidget(divider());
        wmFont_=new capture_ui::FontComboBox;wmFont_->setProperty("localizedFont",!state_.english);wmFont_->setEditable(false);wmFont_->setMaxVisibleItems(9);
        wmFont_->setFixedWidth(132);wmFont_->setAccessibleName(t("水印字体","Font"));row->addWidget(wmFont_);
        wmSize_=new capture_ui::ComboBox;wmSize_->setFixedWidth(75);wmSize_->addItem(t("自动","Auto"),0);
        for(int size:{10,12,14,16,18,20,24,28,32,36,40,48,60,72,96,120,160})wmSize_->addItem(QString::number(size),size);
        wmSize_->setMaxVisibleItems(7);wmSize_->setAccessibleName(t("水印字号","Size"));row->addWidget(wmSize_);
        wmOutline_=button("outline",t("对比描边","Contrast outline"));wmOutline_->setCheckable(true);row->addWidget(wmOutline_);
        wmColor_=button("",t("水印颜色","Watermark color"));wmColor_->setFixedSize(28,28);row->addWidget(wmColor_);
        row->addWidget(divider());wmAlpha_=new QSlider(Qt::Horizontal);
        styleSlider(wmAlpha_);wmAlpha_->setFixedWidth(78);wmAlpha_->setRange(5,100);wmAlpha_->setSingleStep(5);wmAlpha_->setTracking(false);
        wmAlpha_->setToolTip(t("水印不透明度","Watermark opacity"));wmAlpha_->setAccessibleName(wmAlpha_->toolTip());
        wmAlphaLabel_=new QLabel(t("不透明度","Opacity"));row->addWidget(wmAlphaLabel_);
        row->addWidget(wmAlpha_);wmPercent_=new QLabel;wmPercent_->setFixedWidth(42);row->addWidget(wmPercent_);
        connect(wmAlpha_,&QSlider::sliderMoved,this,[this](int v){wmPercent_->setText(QString::number(v)+"%");});
        connect(wmAlpha_,&QSlider::valueChanged,this,[this]{writeMark();});
        connect(wmInput_,&QLineEdit::textEdited,this,[this]{writeMark(true);});
        connect(wmInput_,&QLineEdit::returnPressed,this,[this]{send(CaptureSelectTool,0);});
        for(auto b:{wmSize_,wmPosition_})connect(b,&QComboBox::currentIndexChanged,this,[this]{writeMark();});
        connect(wmFont_,&QFontComboBox::currentFontChanged,this,[this]{writeMark();});
        connect(wmOutline_,&QToolButton::clicked,this,[this]{writeMark();});
        connect(wmColor_,&QToolButton::clicked,this,[this]{
            auto picker=new QColorDialog(ui::color(state_.watermark.color),this);
            picker->setAttribute(Qt::WA_DeleteOnClose);picker->setOption(QColorDialog::DontUseNativeDialog);
            capture_ui::apply(picker);picker->setWindowFlag(Qt::WindowStaysOnTopHint);
            connect(picker,&QColorDialog::colorSelected,this,[this](QColor c){state_.watermark.color=ui::rgb(c);writeMark();});
            picker->open();
        });
    }
    QToolButton* action(QHBoxLayout* layout,QString key,QString tip,int command,int value=0) { auto b=button(key,tip);layout->addWidget(b);connect(b,&QToolButton::clicked,this,[this,command,value]{send(command,value);});return b; }
    QComboBox* choice(QHBoxLayout* layout,int command,QString title,std::initializer_list<int> values,int width=74) {
        auto label=new QLabel(title);label->setProperty("captureFieldLabel",command);layout->addWidget(label);capture_ui::ComboBox* box=command==CaptureNumber?new NumberChoice:new capture_ui::ComboBox;box->setEditable(false);box->setProperty("captureField",command);box->setFixedWidth(width);box->setAccessibleName(title);box->setToolTip(title);if(command!=CaptureNumber)box->setMaxVisibleItems(12);for(int v:values)box->addItem(QString::number(v),v);layout->addWidget(box);label->setBuddy(box);fields_[command]=box;connect(box,&QComboBox::currentIndexChanged,this,[this,box,command]{send(command,box->currentData().toInt());});return box;
    }
    void palette(QHBoxLayout* parent,bool pens) {
        auto tray=new QWidget;tray->setObjectName("capturePalette");auto layout=new QHBoxLayout(tray);layout->setContentsMargins(0,0,0,0);layout->setSpacing(4);
        parent->addWidget(tray);
        layout->addWidget(divider());auto custom=button("",t("自定义颜色","Custom color"));custom->setFixedSize(28,28);custom->setProperty("captureCustom",true);layout->addWidget(custom);color_buttons_.push_back(custom);
        connect(custom,&QToolButton::clicked,this,[this]{QPointer<QWidget> owner(this);QColor initial=ui::color(state_.color);QColorDialog dialog(initial);capture_ui::apply(&dialog);dialog.setWindowFlag(Qt::WindowStaysOnTopHint);dialog.setOption(QColorDialog::DontUseNativeDialog);dialog.setWindowTitle(t("标注颜色","Annotation color"));if(dialog.exec()==QDialog::Accepted&&owner)send(CaptureColor,ui::rgb(dialog.selectedColor()));});
        static char const* colors[]={"#ff6868","#ffd382","#a6e4ca","#68adff","#151515","#ffffff"};
        for(auto value:colors) { auto swatch=button("",QString(value));swatch->setFixedSize(22,22);swatch->setStyleSheet(QString("QToolButton{background:%1;border:1px solid #596472;border-radius:5px;}QToolButton:hover{border:2px solid #d8e8ff;}").arg(value));layout->addWidget(swatch);if(pens)highlight_colors_.push_back(swatch);
            connect(swatch,&QToolButton::clicked,this,[this,swatch]{send(CaptureColor,ui::rgb(QColor(swatch->toolTip())));}); }
    }
    void select_button(QHBoxLayout* row,int tool) { auto b=action(row,tool_key(tool),tool_name(tool,state_.english),tool==3||tool==4?CaptureLineTool:CaptureSelectTool,tool);b->setCheckable(true);b->setProperty("captureTool",tool); }
    QFrame* make_panel(int group) {
        auto panel=strip();auto row=capture_ui::row(panel);panel->setProperty("captureGroup",group);
        auto link=[&](int id){
            auto b=button(tool_key(id),tool_name(id,state_.english));b->setProperty("imageLink",true);
            b->setProperty("captureTool",id);b->setCheckable(true);row->addWidget(b);
            connect(b,&QToolButton::clicked,this,[this,id]{chooseTool(id);});
        };
        if(group==0||group==7||group==8){
            select_button(row,1);select_button(row,2);link(15);link(17);
        }
        if(group==0){
            row->addWidget(divider());auto fill=new QCheckBox(t("填充","Fill"));row->addWidget(fill);fields_[CaptureFill]=fill;connect(fill,&QCheckBox::toggled,this,[this](bool v){send(CaptureFill,v);}); }
        if(group==1) {
            select_button(row,5);select_button(row,6);row->addWidget(divider());
            labeled(row,CaptureMarker,t("高亮方式","Highlight shape"),{t("自由笔","Freehand"),t("直线","Straight"),t("框选","Region")},96);
            labeled(row,CaptureMultiply,t("混合模式","Blend"),{t("半透明","Normal"),t("正片叠底","Multiply")});
        }
        if(group==2) {
            select_button(row,4);select_button(row,3);row->addWidget(divider());
            auto path=labeled(row,CapturePath,t("单击加点 · 双击、右键或回车收笔 · 退格撤点 · Esc 取消本条","Click to add points · Double-click, right-click or Enter to finish · Backspace to undo a point · Esc to cancel"),{t("直线","Line"),t("折线","Polyline"),t("曲线","Curve")},86);
            pathDone_=action(row,"done",path->toolTip(),CaptureEndPath);
            pathDone_->setToolButtonStyle(Qt::ToolButtonTextOnly);pathDone_->setFixedWidth(state_.english?85:68);
            pathDone_->setStyleSheet("QToolButton{background:#233e60;color:#acd4ff;font-size:12px;}"
                "QToolButton:hover{background:#305784;}QToolButton:disabled{background:transparent;color:#aebed3;}");
            labeled(row,CaptureTips,t("端点样式","Arrowheads"),{t("无箭头","Neither"),t("起点","Start"),t("终点","End"),t("双向","Both")},91);
        }
        if(group==5) {auto label=new QLabel(t("模式","Mode"));row->addWidget(label);auto mode=new capture_ui::ComboBox;mode->setEditable(false);mode->setProperty("captureMode",true);mode->setFixedWidth(100);mode->setAccessibleName(t("马赛克模式","Mosaic mode"));mode->addItem(t("框选","Region"),9);mode->addItem(t("涂抹","Brush"),10);row->addWidget(mode);label->setBuddy(mode);
            auto smart=action(row,"mosaic",t("本机识别手机、邮箱、证件、网址、IPv4 和二维码","Detect phones, emails, IDs, URLs, IPv4 and QR codes locally"),CaptureOcr,1);
            smart->setToolButtonStyle(Qt::ToolButtonTextOnly);smart->setText(t("智能打码","Redact"));smart->setFixedWidth(82);
            connect(mode,&QComboBox::currentIndexChanged,this,[this,mode]{send(CaptureSelectTool,mode->currentData().toInt());});row->addWidget(divider());}
        if(group==0||group==2) {auto line=new capture_ui::ComboBox;line->setEditable(false);line->setFixedWidth(82);line->addItem(t("实线","Solid"),0);line->addItem(t("虚线","Dashed"),1);line->setAccessibleName(t("线型","Line style"));line->setProperty("captureField",CaptureDash);row->addWidget(line);connect(line,&QComboBox::currentIndexChanged,this,[this,line]{send(CaptureDash,line->currentData().toInt());});}
        if(group==0||group==1||group==2||group==5) {auto width=choice(row,CaptureWidth,t("粗细","Width"),{1,2,3,4,6,8,10,12,16,20,24,32,36,48,64,80});width->setProperty("captureField",CaptureWidth);}
        if(group==0||group==5) {auto radius=choice(row,CaptureRadius,t("圆角","Radius"),{0,4,8,12,16,24,32,48,64,80});radius->setProperty("captureField",CaptureRadius);}
        if(group==5){
            labeled(row,CaptureSolidMask,t("效果","Effect"),{t("马赛克","Pixelate"),t("色块","Opaque")},93);
            block_slider_=new QSlider(Qt::Horizontal);styleSlider(block_slider_);block_slider_->setFixedWidth(87);block_slider_->setRange(6,64);
            block_slider_->setTracking(false);block_slider_->setAccessibleName(t("像素块大小","Pixel block size"));
            block_label_=new QLabel;block_label_->setFixedWidth(46);
            auto display=[this](int v){block_label_->setText(QString::number(v)+" px");};
            connect(block_slider_,&QSlider::sliderMoved,this,display);
            connect(block_slider_,&QSlider::valueChanged,this,[this,display](int v){display(v);send(CaptureBlockSize,v);});
            row->addWidget(block_slider_);row->addWidget(block_label_);
        }
        if(group==6){
            labeled(row,CaptureEraseMode,t("擦除范围","Eraser mode"),{t("自由擦除","Freehand"),t("框选擦除","Region")});
            choice(row,CaptureWidth,t("橡皮大小","Eraser size"),{1,2,4,8,12,16,24,32,48,64,80,120,160});auto clear=new QPushButton(t("清除绘制…","Clear drawings…"));clear->setObjectName("eraseAll");
            clear->setStyleSheet("QPushButton{color:#ff9992;border:1px solid #724341;background:#32242a;border-radius:5px;padding:5px 9px;}QPushButton:hover{background:#583034;}");
            row->addWidget(clear);connect(clear,&QPushButton::clicked,this,[this]{confirmClear();});}
        if(group==3) {
            link(16);
            textEffect(row,stroke_,true);textEffect(row,back_,false);
            auto fonts=new capture_ui::FontComboBox;fonts->setProperty("localizedFont",!state_.english);fonts->setEditable(false);fonts->setFixedWidth(150);fonts->setMaxVisibleItems(12);fonts->setAccessibleName(t("字体","Font"));row->addWidget(fonts);fields_[CaptureFont]=fonts;connect(fonts,&QFontComboBox::currentFontChanged,this,[this](QFont const& f){send(CaptureFont,0,f.family());});
            choice(row,CaptureFontSize,t("字号","Size"),{8,10,12,14,16,18,20,22,24,28,32,36,40,48,56,64,80,96,120,160},74);
            for(auto [cmd,text]:{std::pair{CaptureBold,"B"},std::pair{CaptureItalic,"I"},std::pair{CaptureUnderline,"U"}}) {auto b=button("",cmd==CaptureBold?t("加粗","Bold"):cmd==CaptureItalic?t("斜体","Italic"):t("下划线","Underline"));b->setText(text);b->setToolButtonStyle(Qt::ToolButtonTextOnly);b->setCheckable(true);b->setFont(QFont("Segoe UI",11,cmd==CaptureBold?QFont::Bold:QFont::Normal,cmd==CaptureItalic));row->addWidget(b);fields_[cmd]=b;connect(b,&QToolButton::toggled,this,[this,cmd](bool value){send(cmd,value);});}
        }
        if(group==4) {
            labeled(row,CaptureNumbering,t("编号格式","Sequence"),{"1  2  3","I  II  III","a  b  c","A  B  C",t("一 二 三","一 二 三")},96);
            auto size=choice(row,CaptureFontSize,t("大小","Size"),{12,16,20,22,26,32,40,48,60,72,90,120,160});size->setProperty("captureField",CaptureFontSize);auto step=[&](int delta){
                auto b=button("",delta>0?t("下一个序号","Increase"):t("上一个序号","Decrease"));
                b->setToolButtonStyle(Qt::ToolButtonTextOnly);b->setText(delta>0?"+":"−");b->setFixedSize(24,26);row->addWidget(b);
                connect(b,&QToolButton::clicked,this,[this,delta]{send(CaptureNumber,std::clamp(state_.number+delta,1,9999));});
            };step(-1);
            choice(row,CaptureNumber,t("序号","Start"),{},82)->setToolTip(t("展开后滚动选择或键入数字，回车确认 · 1–9999","Open and scroll or type, then press Enter · 1–9999"));step(1);action(row,"reset",t("从 1 重新计数","Restart from 1"),CaptureNumber,1);}
        if(group==7){choice(row,CaptureZoom,t("放大倍数","Zoom"),{2,3,4,5});palette(row,false);}
        if(group==8){
            row->addWidget(divider());row->addWidget(new QLabel(t("背景暗度","Dimming")));
            spotStrength_=new capture_ui::ComboBox;spotStrength_->setFixedWidth(92);
            for(auto amount:{10,30,50,70,90})spotStrength_->addItem(QString::number(amount)+"%",amount);
            row->addWidget(spotStrength_);
            connect(spotStrength_,&QComboBox::currentIndexChanged,this,[this]{send(CaptureSpot,spotStrength_->currentData().toInt());});
            removeSpot_=button("",t("移除聚光灯","Remove spotlights"));removeSpot_->setToolButtonStyle(Qt::ToolButtonTextOnly);
            removeSpot_->setText(removeSpot_->toolTip());removeSpot_->setFixedWidth(state_.english?154:104);row->addWidget(removeSpot_);
            connect(removeSpot_,&QToolButton::clicked,this,[this]{send(CaptureSpot);});
        }
        if(group==9)makeWatermarkPanel(row);
        if(group<5)palette(row,group==1);row->addStretch();return panel;
    }
    // All rows share a single window and coordinate system. Move whole
    // groups to a second horizontal row only on genuinely narrow monitors.
    void fitRows(int available){
        bool wrap=available<850&&state_.mode>0;
        if(wrap!=wrapped_){
            wrapped_=wrap;
            auto row=capture_ui::row(wrap?outputStrip_:actions_);
            row->addWidget(outputs_);outputs_->show();
        }
        outputStrip_->setVisible(wrap&&!state_.cropping);
        auto pane=panels_->currentWidget();
        if(detachedPalette_&&(!panels_->isVisible()||available>=775||paletteHome_!=pane->layout())){
            paletteHome_->insertWidget(paletteHome_->count()-1,detachedPalette_);detachedPalette_->show();
            detachedPalette_=nullptr;paletteHome_=nullptr;
        }
        if(!detachedPalette_&&available<775&&!panels_->isHidden()){
            if(auto tray=pane->findChild<QWidget*>("capturePalette")){
                paletteHome_=static_cast<QHBoxLayout*>(pane->layout());detachedPalette_=tray;
                capture_ui::row(colors_)->addWidget(tray);tray->show();
            }
        }
        colors_->setVisible(detachedPalette_&&!panels_->isHidden());
        bool small=available<755;wmAlphaLabel_->setVisible(!small);
        // The native clear action reserves a full icon gutter even on short strings.
        // Keep all 64 characters editable, reclaim the gutter in the compact strip.
        if(wmInput_->isClearButtonEnabled()==small)wmInput_->setClearButtonEnabled(!small);
        wmInput_->setFixedWidth(small?(state_.english?100:106):148);
        wmAlpha_->setFixedWidth(small?48:78);
        wmFont_->setFixedWidth(small?(state_.english?84:109):132);
        // Reparenting a group queues a layout request. Refresh the nested
        // hints now, before the native popup is sized on this same frame.
        for(QWidget* w:{outputs_,static_cast<QWidget*>(actions_),static_cast<QWidget*>(outputStrip_),
                        static_cast<QWidget*>(colors_),pane,static_cast<QWidget*>(panels_)}){
            if(w->isHidden())continue;
            w->layout()->activate();
            w->updateGeometry();
        }
        bars_->invalidate();
    }
    RECT workArea()const{
        RECT native{state_.left,state_.top,state_.right,state_.bottom};
        MONITORINFO mi{};mi.cbSize=sizeof mi;
        GetMonitorInfoW(MonitorFromRect(&native,MONITOR_DEFAULTTONEAREST),&mi);
        return mi.rcWork;
    }
    void moveToolbar(){
        const RECT work=workArea();
        auto hwnd=HWND(winId());
        RECT r{};if(!GetWindowRect(hwnd,&r))return;
        int x=std::clamp(manual_pos_.x(),int(work.left)+6,std::max(int(work.left)+6,int(work.right-r.right+r.left)-6));
        int y=std::clamp(manual_pos_.y(),int(work.top)+6,std::max(int(work.top)+6,int(work.bottom-r.bottom+r.top)-6));
        if(x!=r.left||y!=r.top)SetWindowPos(hwnd,nullptr,x,y,0,0,
            SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_NOZORDER);
    }
    int rowWidth_{};
    QSize barHint_;
    void place() {positionBar(true);}
    void positionBar(bool reflow){
        if(state_.mode<0)return;
        const RECT work=workArea();
        double scale=devicePixelRatioF();
        int available=int((work.right-work.left-16)/scale);
        // Pin movements must not measure the nested tool strips on every pixel.
        // Reflow only for a new layout or a different monitor work width/DPI.
        if(reflow||available!=rowWidth_||!barHint_.isValid()){
            rowWidth_=available;
            fitRows(available);
            panels_->updateGeometry();bars_->activate();
            barHint_=sizeHint();
        }
        const auto hint=barHint_;
        if(!isVisible())resize(hint); // Prevent first-show auto-sizing to 100 DIP.
        int width=std::min(qRound(hint.width()*scale),std::max(1,int(work.right-work.left)-16));
        int height=qRound(hint.height()*scale);
        int x=state_.mode==0?(work.left+work.right-width)/2:(state_.left+state_.right-width)/2;
        int gap=qRound(7*scale),y=state_.mode==0?work.top+16:state_.bottom+gap;
        bool above=false;
        if(state_.mode!=0&&!moved_){
            int preferred=std::max(height,qRound((wrapped_?182:104)*scale));
            if(y+preferred>work.bottom-6&&state_.top-gap-preferred>=work.top+6)above=true;
            if(y+height>work.bottom-6&&state_.top-gap-height>=work.top+6)above=true;
            if(above)y=state_.top-height-gap;
        }
        if(!moved_||!state_.mode)bars_->setDirection(above?QBoxLayout::BottomToTop:QBoxLayout::TopToBottom);
        bars_->activate();
        y=std::clamp(y,int(work.top)+6,std::max(int(work.top)+6,int(work.bottom)-height-6));
        if(moved_&&state_.mode>0){
            x=manual_pos_.x();y=std::clamp(manual_pos_.y(),int(work.top)+6,std::max(int(work.top)+6,int(work.bottom)-height-6));
        }
        x=std::clamp(x,int(work.left)+6,std::max(int(work.left)+6,int(work.right)-width-6));
        // Never call adjustSize() on the visible tool window. Qt's preferred
        // size and Win32 physical pixels can differ, especially at fractional DPI.
        // A resize followed by another topmost placement also buries open menus.
        if(testAttribute(Qt::WA_DontShowOnScreen)){
            if(size()!=hint)resize(hint);
            bars_->activate();return;
        }
        auto hwnd=HWND(winId());
        restoreOwner(hwnd);
        RECT before{};GetWindowRect(hwnd,&before);
        bool resizeNeeded=before.right-before.left!=width||before.bottom-before.top!=height;
        bool moveNeeded=before.left!=x||before.top!=y;
        bool reveal=isVisible()&&!IsWindowVisible(hwnd);
        UINT flags=SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOOWNERZORDER;
        if(!resizeNeeded)flags|=SWP_NOSIZE;
        if(!moveNeeded)flags|=SWP_NOMOVE;
        if(reveal)flags|=SWP_SHOWWINDOW;
        if(resizeNeeded||moveNeeded||reveal)SetWindowPos(hwnd,nullptr,x,y,width,height,flags);
        bars_->activate();
    }
    void restoreOwner(HWND hwnd){
        if(owner_&&IsWindow(HWND(owner_))&&GetWindow(hwnd,GW_OWNER)!=HWND(owner_))
            SetWindowLongPtrW(hwnd,GWLP_HWNDPARENT,LONG_PTR(owner_));
    }
    void ensureVisible(){
        if(testAttribute(Qt::WA_DontShowOnScreen))return;
        auto hwnd=HWND(winId());restoreOwner(hwnd);
        if(!IsWindowVisible(hwnd))
            SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_NOACTIVATE|SWP_SHOWWINDOW|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_NOMOVE|SWP_NOSIZE);
    }
public:
    CaptureTools(uintptr_t owner,UiCaptureCallback callback,UiCaptureState const& state):QWidget(nullptr,Qt::Tool|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint),owner_(owner),callback_(callback),state_(state) {
        if(!owner)setAttribute(Qt::WA_DontShowOnScreen);
        setWindowTitle(t("截屏工具栏","Capture toolbar"));setAttribute(Qt::WA_TranslucentBackground);setAttribute(Qt::WA_ShowWithoutActivating);capture_ui::apply(this);setFont(QFont("Microsoft YaHei UI",9));bars_=new QVBoxLayout(this);bars_->setSizeConstraint(QLayout::SetNoConstraint);bars_->setContentsMargins(0,0,0,0);bars_->setSpacing(4);
        picker_=strip();auto picker=capture_ui::row(picker_);smart_=action(picker,"smart",t("智能窗口","Smart window selection"),CaptureSmart,1);smart_->setCheckable(true);manual_=action(picker,"rect",t("手动框选","Manual region"),CaptureSmart,0);manual_->setCheckable(true);action(picker,"full",t("当前屏幕","Current screen"),CaptureFull);last_=action(picker,"reset",t("上次选区 · R","Last selection · R"),CaptureRecall);
        loupe_=action(picker,"move",t("放大镜 · M","Loupe · M"),CaptureLoupe);loupe_->setCheckable(true);
        for(auto b:{last_,loupe_}){b->setToolButtonStyle(Qt::ToolButtonTextOnly);b->setFixedWidth(state.english?106:76);}
        last_->setText(t("上次选区","Last area"));loupe_->setText(t("放大镜","Loupe"));
        action(picker,"cancel",t("取消 · Esc","Cancel · Esc"),CaptureClose);bars_->addWidget(picker_);
        actions_=strip();auto actions=capture_ui::row(actions_);
        grip_=new QLabel("⠿");grip_->setFixedWidth(16);grip_->setCursor(Qt::SizeAllCursor);
        grip_->setStyleSheet("color:#9fb3c9;font-size:16px");grip_->setToolTip(t("拖动工具栏 · 单击调整顺序或查看快捷键 · 双击还原","Drag · Click to reorder or view shortcuts · Double click to reset"));actions->addWidget(grip_);
        move_=action(actions,"move",t("选择与移动 · 方向键微调，Shift 加速，Alt 取消吸附","Move · Arrow keys to nudge, Shift for 10 px, Alt to bypass snapping"),CaptureSelectTool,0);move_->setCheckable(true);
        full_=action(actions,"full",t("选中当前屏幕","Select current screen"),CaptureFull);
        reset_=action(actions,"reset",t("重新框选","Reselect"),CaptureReset);reset_->setProperty("captureCommand",CaptureReset);
        crop_=action(actions,"crop",t("裁剪图片","Crop image"),CaptureCrop);crop_->setObjectName("cropImage");
        actions->addWidget(divider());createTools(actions);
        outputs_=new QWidget;auto out=new QHBoxLayout(outputs_);out->setSpacing(2);out->setContentsMargins(0,0,0,0);
        out->addWidget(divider());
        undo_=action(out,"undo",t("撤销 · Ctrl+Z","Undo · Ctrl+Z"),CaptureUndo);
        redo_=action(out,"redo",t("重做 · Ctrl+Y","Redo · Ctrl+Y"),CaptureRedo);
        out->addWidget(divider());
        longshot_=action(out,"longshot",t("滚动长截图","Scrolling capture"),CaptureLongshot);
        record_=action(out,"record",t("开始录屏","Record screen"),CaptureRecord);
        auto ocr=action(out,"text",t("本地文字与二维码识别 · Ctrl+R","Offline OCR & QR · Ctrl+R"),CaptureOcr);
        ocr->setObjectName("recognizeText");ocr->setToolButtonStyle(Qt::ToolButtonTextOnly);ocr->setText("OCR");ocr->setFixedWidth(36);
        note_=action(out,"",t("保存为图片便签 · 可提取文字","Save as image note · OCR available"),CaptureNote);
        note_->setText(t("便签","Note"));note_->setToolButtonStyle(Qt::ToolButtonTextOnly);note_->setFixedWidth(44);
        out->addWidget(divider());pin_=action(out,"pin",t("贴到屏幕","Pin to screen"),CapturePin);
        save_=action(out,"save",t("保存 PNG · Ctrl+S","Save PNG · Ctrl+S"),CaptureSave);
        auto files=new QMenu(this);
        files->addAction(t("保存 PNG…\tCtrl+S","Save PNG…\tCtrl+S"),this,[this]{send(CaptureSave);});
        files->addAction(t("快速保存 PNG\tCtrl+Shift+S","Quick save PNG\tCtrl+Shift+S"),this,[this]{send(CaptureQuickSave);});
        files->addSeparator();
        for(int level:{75,90,100})files->addAction(t("保存 JPEG · ","Save JPEG · ")+QString::number(level)+"%…",this,[this,level]{send(CaptureJPEG,level);});
        saveMenu_=dropdown(out,t("保存格式与质量","Save format and quality"),files);
        action(out,"cancel",t("关闭 · Esc","Close · Esc"),CaptureClose);
        copy_=action(out,"copy",t("复制 · Ctrl+C","Copy · Ctrl+C"),CaptureCopy);copy_->setObjectName("confirmCapture");
        copy_->setToolTip(t("复制 · Ctrl+C   隐私复制 · Ctrl+Shift+C","Copy · Ctrl+C   Review · Ctrl+Shift+C"));
        new QShortcut(QKeySequence("Ctrl+Shift+C"),this,[this]{send(CapturePrivacyCopy);});
        actions->addWidget(outputs_);bars_->addWidget(actions_);
        outputStrip_=strip();bars_->addWidget(outputStrip_);outputStrip_->hide();
        crop_bar_=strip();auto cropActions=capture_ui::row(crop_bar_);cropActions->addWidget(new QLabel(t("拖动边框调整裁剪区域","Drag the edges to crop")));auto acceptCrop=action(cropActions,"done",t("确认裁剪 · Enter","Apply crop · Enter"),CaptureCropApply);acceptCrop->setObjectName("applyImageCrop");auto cancelCrop=action(cropActions,"cancel",t("取消裁剪 · Esc","Cancel crop · Esc"),CaptureCropCancel);cancelCrop->setObjectName("cancelImageCrop");bars_->addWidget(crop_bar_);
        panels_=new ActiveStack;panels_->setStyleSheet("QStackedWidget{background:transparent;border:0;}");for(int group=0;group<10;++group)panels_->addWidget(make_panel(group));bars_->addWidget(panels_);
        colors_=strip();bars_->addWidget(colors_);colors_->hide();
        for(auto [key,cmd]:std::initializer_list<std::pair<QKeySequence,int>>{{QKeySequence(Qt::Key_Escape),CaptureClose},{QKeySequence(QKeySequence::Undo),CaptureUndo},{QKeySequence(QKeySequence::Redo),CaptureRedo},{QKeySequence(QKeySequence::Copy),CaptureCopy},{QKeySequence(QKeySequence::Save),CaptureSave},{QKeySequence("Ctrl+R"),CaptureOcr}}){auto shortcut=new QShortcut(key,this);connect(shortcut,&QShortcut::activated,this,[this,cmd]{send(cmd);});}
        for(auto const& k:capture_keys){
            auto shortcut=new QShortcut(QKeySequence(k.key),this);
            connect(shortcut,&QShortcut::activated,this,[this,k]{
                if(state_.cropping||state_.mode<0||state_.mode==3||QApplication::activePopupWidget()||qobject_cast<QLineEdit*>(QApplication::focusWidget()))return;
                if(state_.mode!=0){
                    if(k.tool==3||k.tool==4)choosePath(0,k.tool==4);
                    else send(CaptureSelectTool,k.tool);
                }
                else if(k.key=='R')send(CaptureRecall);else if(k.key=='M')send(CaptureLoupe);
            });
        }
        for(auto [key,command]:{std::pair{"Ctrl+Shift+S",CaptureQuickSave},std::pair{"F1",CaptureHelp}}){
            auto shortcut=new QShortcut(QKeySequence(key),this);
            connect(shortcut,&QShortcut::activated,this,[this,command]{if(state_.mode>=0&&state_.mode!=3)send(command);});
        }
        for(auto key:{Qt::Key_Return,Qt::Key_Enter}){auto shortcut=new QShortcut(QKeySequence(key),this);connect(shortcut,&QShortcut::activated,this,[this]{if(state_.path_count)send(CaptureEndPath);else if(state_.cropping)send(CaptureCropApply);else if(state_.mode==1)send(CaptureCopy);});}
        qApp->installEventFilter(this);if(owner)SetWindowLongPtrW(HWND(winId()),GWLP_HWNDPARENT,LONG_PTR(owner));if(native_fixture){native_fixture_cloaked=cloak_fixture(this);if(!native_fixture_cloaked)setAttribute(Qt::WA_DontShowOnScreen);}refresh(state);
    }
    bool shiftTool(int vk){
        if((state_.mode!=1&&state_.mode!=2)||state_.cropping||updating_||QApplication::activePopupWidget())return false;
        switch(vk){
        case '0':chooseTool(15);break;
        case '1':send(CaptureSelectTool,1);break;
        case '2':choosePath(1);break;
        case '3':choosePath(0,true);break;
        case '4':send(CaptureSelectTool,8);break;
        case '5':send(CaptureSelectTool,5);break;
        case '6':send(CaptureSelectTool,6);break;
        case '7':send(CaptureSelectTool,9);break;
        case '8':send(CaptureSelectTool,7);break;
        case VK_OEM_MINUS:chooseTool(16);break;
        case VK_OEM_PLUS:send(CaptureMagnifier);break;
        case VK_OEM_4:send(CaptureOcr,1);break;
        default:return false;
        }
        return true;
    }
    bool eventFilter(QObject* object,QEvent* event)override {
        if(object==this&&event->type()==QEvent::DevicePixelRatioChange)queuePlacement();
        if(event->type()==QEvent::Show&&object!=this){
            auto popup=qobject_cast<QWidget*>(object);
            if(popup&&popup->windowType()==Qt::Popup&&popup->isWindow()&&
               !popup->testAttribute(Qt::WA_DontShowOnScreen)){
                auto parent=popup->parentWidget();
                if(parent&&parent->window()==this){
                    // Qt can replace the transient owner when creating a native
                    // popup. Bind once after Show, never during pointer movement.
                    QTimer::singleShot(0,popup,[bar=QPointer<CaptureTools>(this),popup]{
                        if(!bar||!bar->isVisible()||!popup->isVisible()||!bar->callback_)return;
                        auto child=HWND(popup->winId()),parent=HWND(bar->winId());
                        if(GetWindow(child,GW_OWNER)!=parent)
                            SetWindowLongPtrW(child,GWLP_HWNDPARENT,LONG_PTR(parent));
                        SetWindowPos(child,HWND_TOPMOST,0,0,0,0,SWP_NOACTIVATE|SWP_NOSIZE|SWP_NOMOVE|SWP_NOOWNERZORDER);
                    });
                }
            }
        }
        if(object==wmInput_){
            if(event->type()==QEvent::ShortcutOverride){event->accept();return true;}
            if(event->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape){
                send(CaptureSelectTool,0);return true;
            }
        }
        if(event->type()==QEvent::KeyPress){
            auto key=static_cast<QKeyEvent*>(event);auto w=qobject_cast<QWidget*>(object);
            if(state_.path_count&&w&&w->window()==this&&!QApplication::activePopupWidget()&&key->key()==Qt::Key_Backspace){
                send(CaptureStepBack);return true;
            }
            if(w&&w->window()==this&&
               key->modifiers()==Qt::ShiftModifier&&!key->isAutoRepeat()&&!qobject_cast<QLineEdit*>(w)&&
               shiftTool(int(key->nativeVirtualKey())))return true;
        }
        if(object==grip_&&state_.mode>0){
            if(event->type()==QEvent::MouseButtonDblClick){dragging_=moved_=false;place();return true;}
            if(event->type()==QEvent::MouseButtonPress&&static_cast<QMouseEvent*>(event)->button()==Qt::LeftButton){
                POINT pt{};GetCursorPos(&pt);drag_at_={pt.x,pt.y};RECT r{};GetWindowRect(HWND(winId()),&r);origin_={r.left,r.top};dragging_=true;gripMoved_=false;return true;
            }
            if(dragging_&&event->type()==QEvent::MouseMove){
                POINT pt{};GetCursorPos(&pt);auto delta=QPoint(pt.x,pt.y)-drag_at_;if(!gripMoved_&&delta.manhattanLength()<4)return true;
                manual_pos_=origin_+delta;moved_=gripMoved_=true;moveToolbar();return true;
            }
            if(event->type()==QEvent::MouseButtonRelease&&dragging_){
                dragging_=false;if(!gripMoved_)layoutMenu_->popup(grip_->mapToGlobal(QPoint(0,grip_->height())));return true;
            }
            if(event->type()==QEvent::UngrabMouse)dragging_=false;
        }
        if((state_.mode==0||state_.mode==1)&&event->type()==QEvent::MouseButtonRelease){auto mouse=static_cast<QMouseEvent*>(event);auto widget=qobject_cast<QWidget*>(object);if(mouse->button()==Qt::RightButton&&widget&&widget->window()==this&&widget!=wmInput_&&!qobject_cast<QLineEdit*>(widget)){send(state_.mode==0?CaptureClose:CaptureReset);return true;}}
        return QWidget::eventFilter(object,event);
    }
    void refresh(UiCaptureState const& next) {
        if(next.mode<0){initialized_=false;state_.mode=-1;hide();return;}
        const bool first=!initialized_||isHidden();
        const bool needsPlacement=first||layoutKey(next)!=layoutKey(state_)||
            next.left!=state_.left||next.top!=state_.top||next.right!=state_.right||next.bottom!=state_.bottom;
        if(!first&&!syncSelection_&&controlKey(next)==controlKey(state_)){
            const bool history=next.can_undo!=state_.can_undo||next.can_redo!=state_.can_redo||
                std::min(next.path_count,2)!=std::min(state_.path_count,2);
            const bool effects=next.tool==7&&std::tie(next.outline_width,next.outline_color,next.back_color,
                next.back_opacity,next.back_radius,next.back_padding)!=std::tie(state_.outline_width,
                state_.outline_color,state_.back_color,state_.back_opacity,state_.back_radius,state_.back_padding);
            state_=next;
            if(history)syncHistory();
            if(next.tool==16)syncWatermark();
            if(effects){refreshEffect(stroke_,true);refreshEffect(back_,false);}
            if(needsPlacement)positionBar(false);else ensureVisible();
            return;
        }
        if(next.mode!=state_.mode)moved_=dragging_=false;
        updating_=true;state_=next;int group=state_.tool==1||state_.tool==2?0:state_.tool==5||state_.tool==6?1:state_.tool==3||state_.tool==4?2:state_.tool==7?3:state_.tool==8?4:state_.tool==9||state_.tool==10?5:state_.tool==11?6:state_.tool==17?7:state_.tool==15?8:state_.tool==16?9:-1;
        int active=group==7||group==8?0:group==9?3:group;
        if(group==2)lastPath_=state_.path;
        if(state_.mode==3){if(choices_[0]>=15)choices_[0]=1;choices_[3]=7;}
        for(auto [g,b]:tools_){
            b->setChecked(active==g);
            if(g==active)choices_[g]=state_.tool;
            auto tool=choices_[g];QString key=tool_key(tool);
            if(g==2&&lastPath_)key=lastPath_==1?"polyline":"curve";
            if(b->property("iconKey").toString()!=key){b->setIcon(icon(key));b->setProperty("iconKey",key);}
            auto name=tool_name(tool,state_.english);
            if(key=="polyline")name=t("折线","Polyline");
            else if(key=="curve")name=t("曲线","Curve");
            if(key=="polyline"||key=="curve"){
                if(tool==4)name+=t("箭头"," arrow");
                name+=t(" · 单击加点，双击、右键或回车收笔"," · Click to add points, double-click, right-click or Enter to finish");
            }
            b->setToolTip(name);b->setAccessibleName(name);
            b->setEnabled(!(state_.mode==3&&g==5));
            if(g==5&&!b->isEnabled())b->setToolTip(t("视频标注暂不支持马赛克","Mosaic is unavailable for video annotations"));
        }
        for(auto [g,b]:arrows_){
            b->setEnabled(tools_.at(g)->isEnabled());b->setVisible(!(g==3&&state_.mode==3));
        }
        for(auto a:imageOnly_)a->setVisible(state_.mode!=3);
        for(auto b:panels_->findChildren<QToolButton*>())if(b->property("imageLink").toBool())b->setVisible(state_.mode!=3);
        if(choices_[3]==7)tools_.at(3)->setToolTip(t("文字 · 单击空白处输入，拖动已有文字，双击编辑","Text · Click to add, drag to move, double-click to edit"));
        if(group==9)syncWatermark();
        spotStrength_->setCurrentIndex(spotStrength_->findData(state_.spot_opacity?state_.spot_opacity:50));
        removeSpot_->setEnabled(state_.has_spot);
        move_->setToolTip(t("选择与移动 · 拖动标注，双击文字编辑","Select and move · Drag annotations, double-click text to edit"));
        note_->setVisible(state_.mode==1||state_.mode==2);
        last_->setEnabled(state_.recall);loupe_->setChecked(state_.loupe);
        full_->setVisible(state_.mode==1);reset_->setVisible(state_.mode==1);saveMenu_->setVisible(state_.mode==1||state_.mode==2);
        for(auto [g,b]:tools_)for(auto const& k:capture_keys)if(state_.mode!=3&&k.tool==choices_[g]&&!(g==2&&lastPath_)){
            auto tip=b->toolTip().section("  [",0,0);b->setToolTip(tip+"  ["+QChar(k.key)+"]");
        }
        picker_->setVisible(state_.mode==0);actions_->setVisible(state_.mode!=0&&!state_.cropping);crop_bar_->setVisible(state_.cropping);crop_->setVisible(state_.mode==2);panels_->setVisible(state_.mode!=0&&!state_.cropping&&group>=0&&group<10);if(group>=0&&group<10)panels_->setCurrentIndex(group);
        if(auto ocr=findChild<QToolButton*>("recognizeText"))ocr->setVisible(state_.mode==1||state_.mode==2);
        move_->setVisible(state_.mode>0);move_->setChecked(state_.tool==0);smart_->setChecked(state_.smart);manual_->setChecked(!state_.smart);record_->setVisible(state_.mode==1);longshot_->setVisible(state_.mode==1);copy_->setVisible(state_.mode!=3);save_->setVisible(state_.mode!=3);pin_->setIcon(icon(state_.mode==3?"done":"pin"));pin_->setToolTip(state_.mode==3?t("完成标注","Finish annotations"):t("贴到屏幕\n滚轮缩放 · Ctrl+滚轮调整透明度","Pin to screen\nWheel to zoom · Ctrl+wheel for opacity"));
        auto value=[&](int field){switch(field){
            case CaptureNumbering:return state_.numbering;case CapturePath:return state_.path;
            case CaptureTips:return state_.tips;case CaptureMarker:return state_.marker;
            case CaptureMultiply:return state_.multiply;case CaptureEraseMode:return state_.box_erase;
            case CaptureSolidMask:return state_.solid_mask;case CaptureZoom:return state_.zoom;
            case CaptureWidth:return state_.width;case CaptureRadius:return state_.radius;case CaptureDash:return state_.dashed;case CaptureFontSize:return state_.font_size;case CaptureNumber:return state_.number;case CaptureBlockSize:return state_.block_size;default:return 0;}};
        for(auto box:findChildren<QComboBox*>()){if(qobject_cast<QFontComboBox*>(box))continue;if(box->property("captureMode").toBool()){QSignalBlocker block(box);box->setCurrentIndex(box->findData(state_.tool));continue;}int key=box->property("captureField").toInt();if(!key)for(auto [k,f]:fields_)if(f==box)key=k;if(!key)continue;int val=value(key);
            if(key==CaptureNumber){
                QSignalBlocker block(box);
                box->setCurrentIndex(std::clamp(val,1,NumberModel::last)-1);
                continue;
            }
            int index=box->findData(val);if(index<0){box->addItem(QString::number(val),val);index=box->count()-1;}QSignalBlocker block(box);box->setCurrentIndex(index);}
        for(auto [key,field]:fields_){QSignalBlocker block(field);if(key==CaptureFill)static_cast<QCheckBox*>(field)->setChecked(state_.filled);else if(key==CaptureFont)static_cast<QFontComboBox*>(field)->setCurrentFont(QFont(ui::s(state_.font)));else if(key==CaptureBold||key==CaptureItalic||key==CaptureUnderline)static_cast<QToolButton*>(field)->setChecked(key==CaptureBold?state_.bold:key==CaptureItalic?state_.italic:state_.underline);}
        for(auto b:findChildren<QToolButton*>()){auto v=b->property("captureTool");if(v.isValid())b->setChecked(v.toInt()==state_.tool);}
        changePalette(state_.tool==6);
        if(group==3){refreshEffect(stroke_,true);refreshEffect(back_,false);}
        pathDone_->setVisible(group==2&&state_.path);
        syncHistory();
        if(!block_slider_->isSliderDown()){
            QSignalBlocker block(block_slider_);block_slider_->setValue(state_.block_size);block_label_->setText(QString::number(block_slider_->value())+" px");
        }
        block_slider_->setVisible(!state_.solid_mask);block_label_->setVisible(!state_.solid_mask);
        for(auto b:color_buttons_)capture_ui::customSwatch(b,ui::color(state_.color));
        if(group>=0&&group<10){auto panel=panels_->widget(group);for(auto widget:panel->findChildren<QWidget*>()){int field=widget->property("captureField").toInt();if(!field)field=widget->property("captureFieldLabel").toInt();if(field==CaptureRadius)widget->setVisible(state_.tool==1||state_.tool==9);else if(field==CaptureWidth&&group==5)widget->setVisible(state_.tool==10);
            else if(field==CaptureWidth&&group==6)widget->setVisible(!state_.box_erase);
            else if(field==CaptureWidth&&group==1)widget->setVisible(state_.tool!=6||state_.marker!=2);
            else if(field==CaptureTips)widget->setVisible(state_.tool==4);
            else if(field==CaptureMultiply||field==CaptureMarker)widget->setVisible(state_.tool==6&&(field!=CaptureMultiply||state_.mode!=3));}}
        updating_=false;initialized_=true;
        if(first){ensurePolished();place();show();ensureVisible();}
        else if(needsPlacement)place();
        else ensureVisible();
    }
    void retire(){callback_=nullptr;qApp->removeEventFilter(this);hide();SetWindowLongPtrW(HWND(winId()),GWLP_HWNDPARENT,0);deleteLater();}
    bool owns(HWND focus){auto root=GetAncestor(focus,GA_ROOT);for(int n=0;root&&n<12;++n){if(root==HWND(winId()))return true;root=GetWindow(root,GW_OWNER);}return false;}
    bool snapshot(QString const& path){ensurePolished();layout()->activate();QImage frame(size()*devicePixelRatioF(),QImage::Format_ARGB32_Premultiplied);frame.setDevicePixelRatio(devicePixelRatioF());frame.fill(Qt::transparent);render(&frame);return frame.save(path)&&capture_ui::transparent_corners(frame);}
    bool bottomRow()const{
        if(actions_->window()!=this||panels_->window()!=this||!actions_->isVisible()||!panels_->isVisible())return false;
        if(!full_->isVisible()||!reset_->isVisible()||!move_->isVisible()||!rect().contains(panels_->geometry()))return false;
        for(auto [_,b]:tools_)if(b->window()!=this||!b->isVisible())return false;
        return !panels_->geometry().intersects(actions_->geometry());
    }
    // Exercise the native window throughout an interaction, including intermediate
    // slider previews. A snapshot after mouse-up won't catch transient occlusion.
    bool testMotion(UiCaptureState& s,QJsonObject& result){
        struct Trace final:QAbstractNativeEventFilter{
            HWND bar{},popup{};
            int resizes{},moves{},hides{};
            Trace(){qApp->installNativeEventFilter(this);}
            ~Trace()override{qApp->removeNativeEventFilter(this);}
            bool nativeEventFilter(const QByteArray&,void* raw,qintptr*)override{
                auto m=static_cast<MSG*>(raw);
                if(m->message==WM_WINDOWPOSCHANGED&&m->hwnd&&(m->hwnd==bar||m->hwnd==popup)){
                    auto flags=reinterpret_cast<WINDOWPOS*>(m->lParam)->flags;
                    resizes+=!(flags&SWP_NOSIZE);moves+=!(flags&SWP_NOMOVE);
                    hides+=bool(flags&SWP_HIDEWINDOW);
                }
                return false;
            }
            int total()const{return resizes+moves+hides;}
            void reset(){resizes=moves=hides=0;}
        } trace;
        trace.bar=HWND(winId());
        auto pump=[](){for(int i=0;i<3;i++)qApp->processEvents();};
        auto sync=[&](){refresh(s);pump();};
        s.mode=1;s.cropping=0;s.tool=7;s.path=s.path_count=0;s.solid_mask=0;sync();
        tools_.at(3)->click();pump();
        bool ok=tools_.at(3)->isChecked()&&s.tool==7;
        result.insert("active_tool_retained",ok);
        trace.reset();
        for(int i=0;i<40;i++)sync();
        result.insert("idle_window_changes",trace.total());
        ok=ok&&trace.total()==0;
        QJsonObject cases;
        for(int k:{1,2,3,4,5,6,7,8,9,10,11,15,16,17}){
            s.tool=k;s.path=k==3?1:k==4?2:0;s.path_count=0;sync();
            trace.reset();
            for(int i=0;i<20;i++){
                s.can_undo=i>1;s.can_redo=i%2;
                if(s.path)s.path_count=i;
                if(k==8)s.number=96+i;
                if(k==15)s.spot_opacity=20+(i%6)*10;
                if(k==16)s.watermark.position=i%8;
                if(k==17)s.zoom=2+i%3;
                sync();
            }
            cases.insert(QString::number(k),trace.total());
            ok=ok&&trace.total()==0&&IsWindowVisible(trace.bar)&&bottomRow();
        }
        result.insert("actions_window_changes",cases);
        s.tool=7;s.background=s.outline=0;sync();
        int samples=0,covered=0,changes=0,gestures=0;
        for(auto effect:{&stroke_,&back_}){
            auto menu=effect->menu;menu->setAttribute(Qt::WA_ShowWithoutActivating);
            if(!cloak_fixture(menu))return false;
            menu->popup(mapToGlobal(QPoint(10,10)));pump();trace.popup=HWND(menu->winId());
            for(auto [cmd,widgets]:effect->sliders){
                auto slider=widgets.first;
                trace.reset();slider->setSliderDown(true);pump();
                for(int n=0;n<16;n++){
                    slider->setValue(slider->minimum()+(slider->maximum()-slider->minimum())*n/15);
                    for(auto timer:slider->findChildren<QTimer*>())if(timer->isActive()){
                        timer->stop();QMetaObject::invokeMethod(timer,"timeout");
                    }
                    pump();samples++;
                    bool above=false;
                    for(HWND w=GetWindow(trace.bar,GW_HWNDPREV);w;w=GetWindow(w,GW_HWNDPREV))
                        if(w==trace.popup){above=true;break;}
                    if(!above||!slider->isVisible()||!IsWindowVisible(trace.popup)||!IsWindowVisible(trace.bar))covered++;
                }
                slider->setSliderDown(false);pump();changes+=trace.total();
                int value=cmd==CaptureOutlineWidth?s.outline_width:cmd==CaptureBackRadius?s.back_radius:
                    cmd==CaptureBackPadding?s.back_padding:s.back_opacity;
                ok=ok&&value==slider->maximum();

                // Use the real Qt thumb hit test as well, without moving the system pointer.
                auto sendMouse=[&](QEvent::Type type,int x){
                    QPoint p(x,slider->height()/2);
                    QMouseEvent mouse(type,p,slider->mapToGlobal(p),
                        type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                    qApp->sendEvent(slider,&mouse);pump();
                };
                trace.reset();
                sendMouse(QEvent::MouseButtonPress,slider->width()-8);
                bool grabbed=slider->isSliderDown();
                for(int i=7;i>=0;i--){
                    sendMouse(QEvent::MouseMove,3+((slider->width()-12)*i)/8);
                    grabbed=grabbed&&slider->isSliderDown()&&slider->isVisible();
                }
                sendMouse(QEvent::MouseButtonRelease,3);
                if(grabbed&&!slider->isSliderDown()&&slider->value()==slider->minimum())gestures++;
                changes+=trace.total();
            }
            trace.popup=nullptr;menu->hide();pump();
        }
        result.insert("mouse_gestures",gestures);
        result.insert("text_drag_samples",samples);
        result.insert("popup_obscured",covered);
        result.insert("drag_window_changes",changes);
        for(int k:{9,10,16}){
            s.tool=k;sync();trace.reset();
            auto slider=k==16?wmAlpha_:block_slider_;
            slider->setSliderDown(true);
            for(int n=0;n<16;n++){
                slider->setSliderPosition(slider->minimum()+(slider->maximum()-slider->minimum())*n/15);
                pump();
            }
            slider->setSliderDown(false);pump();
            bool stable=trace.total()==0&&slider->isVisible()&&
                (k==16?s.watermark.opacity:s.block_size)==slider->maximum();
            result.insert(QString("inline_slider_%1").arg(k),stable);ok=ok&&stable;
        }
        // A pin may move every frame while the active tool remains unchanged.
        const RECT work=workArea();
        s.mode=2;s.tool=7;s.left=work.left+120;s.right=s.left+420;
        s.top=work.bottom-280;s.bottom=work.bottom-8;sync();
        auto direction=bars_->direction();
        trace.reset();
        for(int n=0;n<60;n++){
            s.left+=2;s.right+=2;s.top--;s.bottom--;sync();
            ok=ok&&bars_->direction()==direction;
        }
        result.insert("pin_follow_resizes",trace.resizes);
        result.insert("pin_follow_hides",trace.hides);
        return ok&&samples==64&&gestures==4&&!covered&&!changes&&!trace.resizes&&!trace.hides;
    }
    bool testEffects(QString const& dir){
        if(state_.tool!=7)return false;
        for(auto ptr:{&stroke_,&back_}){
            auto& effect=*ptr;
            effect.toggle->click();if(!effect.toggle->isChecked())return false;
            auto menu=effect.menu;menu->setAttribute(Qt::WA_DontShowOnScreen);menu->popup({100,100});qApp->processEvents();
            bool stroke=ptr==&stroke_;
            for(auto [cmd,pair]:effect.sliders){
                auto slider=pair.first;
                slider->setSliderDown(true);
                slider->setValue(cmd==CaptureBackOpacity?100:cmd==CaptureBackRadius?5:10);
                slider->setSliderDown(false);
            }
            effect.swatches.at(stroke?5:4)->click();
            qApp->processEvents();
            bool ok=menu->isVisible()&&menu->grab().save(dir+(stroke?"/capture-outline-menu.png":"/capture-background-menu.png"));
            menu->hide();if(!ok)return false;
        }
        return state_.outline_width==10&&state_.outline_color==0xffffff&&state_.back_color==0x151515&&
            state_.back_opacity==100&&state_.back_padding==10&&state_.back_radius==5&&state_.color==0x6868ff&&
            snapshot(dir+"/capture-text-effects.png");
    }
    bool testPath(QString const& dir){
        if(!pathDone_->isVisible()||!pathDone_->isEnabled()||!snapshot(dir+"/capture-nodes.png"))return false;
        auto paths=arrows_.at(2)->menu()->actions();
        paths.at(2)->trigger();
        if(state_.tool!=4||state_.path!=1||state_.path_count!=4)return false;
        paths.at(3)->trigger();
        if(state_.tool!=4||state_.path!=2||state_.path_count!=4)return false;
        pathDone_->click();return !state_.path_count;
    }
    bool testInline(QString const& dir){
        auto paths=arrows_.at(2)->menu()->actions();
        if(paths.size()!=4)return false;
        for(int i:{2,1,3,0}){
            paths[i]->trigger();
            if(state_.path!=std::max(0,i-1)||state_.tool!=(i?3:4))return false;
        }
        if(!arrows_.at(3)->menu()||!saveMenu_->menu()||arrows_.at(0)->menu()->actions().size()!=5)return false;
        auto opts=arrows_.at(3)->menu()->actions();if(opts.size()!=2)return false;
        auto groupMenu=arrows_.at(3)->menu();
        groupMenu->setAttribute(Qt::WA_DontShowOnScreen);
        groupMenu->popup({100,100});qApp->processEvents();
        auto grouped=groupMenu->grab().save(dir+"/capture-text-menu.png");groupMenu->hide();
        if(!grouped)return false;
        opts.last()->trigger();qApp->processEvents();
        if(!bottomRow()||!wmInput_->isVisible()||wmPosition_->count()!=8)return false;
        wmInput_->setFocus();
        for(auto c:QString("Light Block")){
            QKeyEvent input(QEvent::KeyPress,c.toUpper().unicode(),Qt::NoModifier,QString(c));
            qApp->sendEvent(wmInput_,&input);
        }
        if(QString::fromWCharArray(state_.watermark.text)!="Light Block")return false;
        for(int i:{1,2,3,4,5,6,7,0}){
            wmPosition_->setCurrentIndex(i);
            if(state_.watermark.position!=i||state_.tool!=16)return false;
        }
        auto popup=wmPosition_->view()->window();popup->setAttribute(Qt::WA_DontShowOnScreen);
        wmPosition_->showPopup();qApp->processEvents();
        bool eight=wmPosition_->view()->isVisible()&&popup->grab().save(dir+"/capture-watermark-menu.png");
        wmPosition_->hidePopup();if(!eight)return false;
        wmOutline_->click();wmAlpha_->setValue(45);
        if(!state_.watermark.outline||state_.watermark.opacity!=45||!snapshot(dir+"/capture-watermark.png"))return false;
        for(int tool:{16,7,2,6,4,8,9,11}){
            chooseTool(tool);qApp->processEvents();fitRows(624);
            panels_->updateGeometry();layout()->invalidate();layout()->activate();resize(sizeHint());
            if(!wrapped_||!outputStrip_->isVisible()||!bottomRow()||sizeHint().width()>624){
                QFile f(dir+"/capture-narrow-error.txt");if(f.open(QIODevice::WriteOnly)){
                    QTextStream log(&f);log<<tool<<" "<<sizeHint().width()<<" wrapped "<<wrapped_<<" bottom "<<bottomRow()<<"\n";
                    for(auto w:findChildren<QWidget*>())if(w->isVisible()&&w->width()>=400)
                        log<<w->metaObject()->className()<<" "<<w->objectName()<<" "<<w->width()<<" hint "<<w->sizeHint().width()<<" min "<<w->minimumSizeHint().width()<<"\n";
                }
                return false;
            }
            if(tool==16){
                if(wmInput_->isClearButtonEnabled()||
                   wmInput_->fontMetrics().horizontalAdvance("Light Block")+20>wmInput_->width())return false;
                if(!snapshot(dir+"/capture-watermark-narrow.png"))return false;
            }
        }
        place();opts.first()->trigger();qApp->processEvents();
        return state_.tool==7&&!wmInput_->isVisible();
    }
    bool checks()const{if(choices_[3]==7&&!tools_.at(3)->toolTip().contains(state_.english?"double-click":"双击"))return false;for(auto wheel:color_buttons_)if(wheel->icon().isNull()||wheel->property("wheelColor")!=ui::color(state_.color))return false;for(auto box:findChildren<QComboBox*>())if(box->isEditable())return false;return !tools_.empty()&&undo_->isEnabled()==bool(state_.can_undo)&&redo_->isEnabled()==bool(state_.can_redo)&&(state_.mode<=0||(state_.cropping?(!crop_bar_->isHidden()&&actions_->isHidden()&&panels_->isHidden()&&rect().contains(crop_bar_->geometry())):(!actions_->isHidden()&&rect().contains(actions_->geometry()))))&&(state_.tool!=11||(!tools_.at(6)->isHidden()&&tools_.at(6)->isChecked()));}
};
std::map<uintptr_t,QPointer<CaptureTools>> instances;
uintptr_t create(uintptr_t owner,UiCaptureCallback cb,UiCaptureState const* state){if(!qApp||!state)return 0;auto panel=new CaptureTools(owner,cb,*state);uintptr_t id=panel->winId();instances[id]=panel;return id;}
void update(uintptr_t id,UiCaptureState const* state){auto it=instances.find(id);if(it!=instances.end()&&it->second&&state)it->second->refresh(*state);}
void destroy(uintptr_t id){auto it=instances.find(id);if(it==instances.end())return;auto panel=it->second;instances.erase(it);if(panel)panel->retire();}
int shift_tool(uintptr_t id,int key){auto it=instances.find(id);return it!=instances.end()&&it->second&&it->second->shiftTool(key);}
int owns(uintptr_t id,uintptr_t focus){auto it=instances.find(id);return it!=instances.end()&&it->second&&it->second->owns(HWND(focus));}
struct Fixture { uintptr_t id{};UiCaptureState state{};std::vector<int> commands; };
Fixture* active_fixture{};
void fixture_callback(uintptr_t,int command,int value,wchar_t const*,UiWatermark const* mark) {
    if(!active_fixture)return;auto& f=*active_fixture;f.commands.push_back(command);
    if(command==CaptureWatermark&&mark)f.state.watermark=*mark;
    else if(command==CaptureSelectTool||command==CaptureLineTool)f.state.tool=value;
    else if(command==CaptureOutline)f.state.outline=value;
    else if(command==CaptureBackground)f.state.background=value;
    else if(command==CaptureOutlineWidth){f.state.outline_width=value;f.state.outline=true;}
    else if(command==CaptureOutlineColor){f.state.outline_color=value;f.state.outline=true;}
    else if(command==CaptureBackColor){f.state.back_color=value;f.state.background=true;}
    else if(command==CaptureBackRadius){f.state.back_radius=value;f.state.background=1;}
    else if(command==CaptureBackPadding){f.state.back_padding=value;f.state.background=1;}
    else if(command==CaptureBackOpacity){f.state.back_opacity=value;f.state.background=1;}
    else if(command==CaptureEndPath||command==CaptureCancelPath)f.state.path_count=0;
    else if(command==CaptureReset){f.state.mode=0;f.state.tool=0;}
    else if(command==CapturePath)f.state.path=value;
    else if(command==CaptureMarker)f.state.marker=value;
    else if(command==CaptureMultiply)f.state.multiply=value;
    else if(command==CaptureSolidMask)f.state.solid_mask=value;
    else if(command==CaptureEraseMode)f.state.box_erase=value;
    else if(command==CaptureZoom)f.state.zoom=value;
    else if(command==CaptureTips)f.state.tips=value;
    else if(command==CaptureNumbering)f.state.numbering=value;
    else if(command==CaptureMagnifier)f.state.tool=17;
    else if(command==CaptureBlockSize)f.state.block_size=value;
    else if(command==CaptureWidth)f.state.width=value;
    else if(command==CaptureUnderline)f.state.underline=value;
    else if(command==CaptureNumber)f.state.number=value;
    else if(command==CaptureCrop)f.state.cropping=1;
    else if(command==CaptureCropApply||command==CaptureCropCancel)f.state.cropping=0;
    if(command!=CaptureClose)update(f.id,&f.state);
}
#include "privacy_review.inc"
int tests(wchar_t const* directory){
    PrivacyCanvas review;review.source=QImage(400,1200,QImage::Format_RGB32);
    review.resize(100,300);review.first=review.pixel({5,25});review.tip=review.pixel({99,299});
    if(review.first!=QPoint(20,100)||review.tip!=QPoint(396,1196)||!review.box().contains(review.first))return 0;
    review.masks.append(review.box());review.undo();if(!review.masks.isEmpty())return 0;
    QString dir=ui::s(directory);QDir().mkpath(dir);Fixture fixture;auto& s=fixture.state;s.mode=1;s.tool=1;s.watermark={0,30,0,0xffffff,0,L"Microsoft YaHei UI",L""};s.tips=2;s.zoom=2;s.color=0x6868ff;s.width=4;s.font_size=24;s.number=1;s.block_size=14;s.can_undo=1;s.left=100;s.top=100;s.right=1000;s.bottom=540;wcscpy_s(s.font,L"Microsoft YaHei UI");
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
    s.tool=8;update(id,&s);
    bool numbers=false,compact=false,number_keys=false;
    for(auto box:p->findChildren<QComboBox*>())if(auto number=dynamic_cast<NumberChoice*>(box)){
        numbers=number->count()==NumberModel::last&&!number->isEditable();
        compact=number->maxVisibleItems()==NumberChoice::rows;
        auto popup=number->view()->window();
        popup->setAttribute(Qt::WA_DontShowOnScreen);
        for(int n:{1,7,9876,9999,1}){
            number->setCurrentIndex(n-1);
            auto sent=fixture.commands.size();
            number->showPopup();qApp->processEvents();
            auto list=number->view();
            auto current=list->visualRect(number->model()->index(n-1,0));
            int row=list->sizeHintForRow(0);
            numbers=numbers&&s.number==n&&number->currentData().toInt()==n&&sent==fixture.commands.size();
            compact=compact&&row>0&&list->isVisible()&&
                popup->height()<=row*NumberChoice::rows+24&&list->viewport()->height()>=row*4&&
                list->viewport()->rect().contains(current);
            if(n==7||n==9876)compact=popup->grab().save(dir+QString("/capture-number-menu-%1.png").arg(n))&&compact;
            number->hidePopup();
        }
        auto list=number->view();
        auto key=[&](int code){
            QKeyEvent event(QEvent::KeyPress,code,Qt::NoModifier,code<128?QString(QChar(code)):QString{});
            qApp->sendEvent(list,&event);
        };
        auto sent=fixture.commands.size();
        number->showPopup();
        for(auto digit:QString("777"))key(digit.unicode());
        number_keys=list->currentIndex().row()==776&&s.number==1;
        key(Qt::Key_Escape);
        number_keys=number_keys&&!popup->isVisible()&&fixture.commands.size()==sent;
        number->showPopup();
        for(auto digit:QString("1000"))key(digit.unicode());
        key(Qt::Key_Return);
        number_keys=number_keys&&!popup->isVisible()&&s.number==1000&&fixture.commands.size()==sent+1&&fixture.commands.back()==CaptureNumber;
        number->hidePopup();
    }
    ok=ok&&compact&&number_keys;
    s.tool=7;update(id,&s);bool underline=false;for(auto b:p->findChildren<QToolButton*>())if(b->text()=="U"){b->click();underline=s.underline==1&&b->isChecked();}p->snapshot(dir+"/capture-text-underline.png");ok=ok&&numbers&&underline;
    s.outline_color=s.back_color=-1;s.outline_width=2;s.back_opacity=85;update(id,&s);
    bool effects=p->testEffects(dir);ok=ok&&effects;
    s.width=4;auto before=s;
    bool keys=shift_tool(id,'2')&&s.tool==3&&s.path==1&&shift_tool(id,'3')&&s.tool==4&&s.path==0&&shift_tool(id,VK_OEM_PLUS)&&s.tool==17;
    keys=keys&&shift_tool(id,'6')&&s.tool==6;
    auto choose=[&](int field,int value){
        for(auto box:p->findChildren<QComboBox*>()){
            if(box->isVisible()&&box->property("captureField").toInt()==field){
                auto ix=box->findData(value);if(ix<0)return false;
                box->setCurrentIndex(ix);
                return !fixture.commands.empty()&&fixture.commands.back()==field;
            }
        }
        return false;
    };
    bool extra=choose(CaptureMarker,2)&&s.marker==2&&choose(CaptureMultiply,1)&&s.multiply;
    p->snapshot(dir+"/capture-highlight.png");
    extra=extra&&shift_tool(id,'4')&&choose(CaptureNumbering,1)&&s.numbering==1;
    for(int fmt:{2,3,4,0})extra=extra&&choose(CaptureNumbering,fmt)&&s.numbering==fmt;
    extra=extra&&shift_tool(id,'7')&&choose(CaptureSolidMask,1)&&s.solid_mask;
    s.tool=11;update(id,&s);extra=extra&&choose(CaptureEraseMode,1)&&s.box_erase;
    extra=extra&&shift_tool(id,'3')&&choose(CapturePath,2)&&s.path==2&&choose(CaptureTips,3)&&s.tips==3;
    p->snapshot(dir+"/capture-curve.png");
    s.path_count=4;update(id,&s);bool nodes=p->testPath(dir);ok=ok&&nodes;
    s=before;update(id,&s);
    ok=ok&&extra;
    MONITORINFO mi{};mi.cbSize=sizeof mi;GetMonitorInfoW(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&mi);
    auto r=mi.rcWork;auto dpi=p->devicePixelRatioF();
    bool wide=(r.right-r.left)>700*dpi&&(r.bottom-r.top)>=575*dpi;
    bool bottom=true;
    for(int cycle=0;cycle<12;++cycle){
        s.left=(r.left+r.right-164)/2;s.top=(r.top+r.bottom-179)/2;s.right=s.left+164;s.bottom=s.top+179;
        if(cycle==10){s.left=r.left+1;s.right=s.left+164;s.bottom=r.bottom-2;s.top=s.bottom-179;}
        if(cycle==11){s.right=r.right-1;s.left=s.right-164;s.top=r.top+1;s.bottom=s.top+179;}
        s.tool=1+cycle%8;update(id,&s);qApp->processEvents();
        bottom=bottom&&p->bottomRow()&&p->checks();
    }
    s=before;update(id,&s);bool inlineMark=p->testInline(dir);
    s=before;update(id,&s);ok=ok&&keys&&bottom&&inlineMark;
    QToolButton *eraser=nullptr,*reset=nullptr;for(auto button:p->findChildren<QToolButton*>()){auto group=button->property("captureMainGroup");if(group.isValid()&&group.toInt()==6)eraser=button;if(button->property("captureCommand").toInt()==CaptureReset)reset=button;}
    bool interactions=eraser&&reset;for(int n=0;n<24&&interactions;++n){s.mode=1;s.tool=1;update(id,&s);eraser->click();interactions=s.tool==11&&p->checks()&&p->isVisible()&&!eraser->isHidden();reset->click();interactions=interactions&&s.mode==0&&p->checks()&&p->isVisible()&&instances[id]==p;UiCaptureState hidden=s;hidden.mode=-1;update(id,&hidden);interactions=interactions&&!p->isVisible();update(id,&s);interactions=interactions&&p->isVisible();}
    s.mode=1;update(id,&s);QMouseEvent right(QEvent::MouseButtonRelease,QPointF(4,4),QPointF(4,4),Qt::RightButton,Qt::NoButton,Qt::NoModifier);qApp->sendEvent(eraser,&right);interactions=interactions&&s.mode==0&&!fixture.commands.empty()&&fixture.commands.back()==CaptureReset;qApp->sendEvent(p,&right);interactions=interactions&&fixture.commands.back()==CaptureClose;ok=interactions&&ok;
    s.mode=2;s.tool=1;update(id,&s);auto crop=p->findChild<QToolButton*>("cropImage"),applyCrop=p->findChild<QToolButton*>("applyImageCrop"),cancelCrop=p->findChild<QToolButton*>("cancelImageCrop");bool image_crop=crop&&applyCrop&&cancelCrop&&crop->isVisible();
    if(image_crop){crop->click();image_crop=s.cropping&&p->checks()&&applyCrop->isVisible();ok=p->snapshot(dir+"/capture-image-crop.png")&&ok;cancelCrop->click();image_crop=image_crop&&!s.cropping&&p->checks();crop->click();for(auto shortcut:p->findChildren<QShortcut*>())if(shortcut->key()==QKeySequence(Qt::Key_Return))QMetaObject::invokeMethod(shortcut,"activated");image_crop=image_crop&&!s.cropping&&fixture.commands.back()==CaptureCropApply;crop->click();for(auto shortcut:p->findChildren<QShortcut*>())if(shortcut->key()==QKeySequence(Qt::Key_Escape))QMetaObject::invokeMethod(shortcut,"activated");image_crop=image_crop&&!s.cropping&&fixture.commands.back()==CaptureCropCancel;}
    s.mode=0;update(id,&s);ok=p->snapshot(dir+"/capture-picker.png")&&ok;s.mode=3;s.tool=5;update(id,&s);image_crop=image_crop&&crop->isHidden();ok=p->snapshot(dir+"/capture-video-annotations.png")&&image_crop&&ok;destroy(id);qApp->sendPostedEvents(nullptr,QEvent::DeferredDelete);
    // Real HWND ownership/visibility, hidden by DWM rather than Qt's offscreen
    // shortcut. No window appears on the user's desktop or takes activation.
    QJsonObject motionDetails;bool steady=false;
    QJsonArray native_details;bool native_alive=true,native_recovered=true,native_text=true;auto owner=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"cloaked capture owner fixture",WS_POPUP,0,0,1100,680,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);BOOL cloak=TRUE;DWORD cloaked=0;bool owner_safe=owner&&SUCCEEDED(DwmSetWindowAttribute(owner,DWMWA_CLOAK,&cloak,sizeof cloak))&&SUCCEEDED(DwmGetWindowAttribute(owner,DWMWA_CLOAKED,&cloaked,sizeof cloaked))&&cloaked;
    if(owner_safe){QScopedValueRollback<bool> native_scope(native_fixture,true);s.mode=1;s.tool=1;fixture.id=create(uintptr_t(owner),fixture_callback,&s);auto panel=instances[fixture.id];native_alive=panel&&native_fixture_cloaked;if(native_alive){auto handle=HWND(panel->winId());HWND text=CreateWindowExW(0,L"EDIT",L"inline text before erasing",WS_CHILD,0,0,180,40,owner,nullptr,GetModuleHandleW(nullptr),nullptr);auto button=panel->findChildren<QToolButton*>();QToolButton* erase=nullptr;for(auto b:button)if(b->property("captureMainGroup").isValid()&&b->property("captureMainGroup").toInt()==6)erase=b;
            for(int n=0;n<16&&native_alive;++n){s.mode=n%3==0?3:1;s.tool=n%2?7:1;s.can_undo=n%2;update(fixture.id,&s);qApp->processEvents();if(s.tool==7)SendMessageW(text,WM_KILLFOCUS,WPARAM(handle),0);native_text=native_text&&IsWindow(text);QPointF point=erase->rect().center();QMouseEvent press(QEvent::MouseButtonPress,point,point,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier),release(QEvent::MouseButtonRelease,point,point,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);qApp->sendEvent(erase,&press);qApp->sendEvent(erase,&release);qApp->processEvents();native_details.push_back(QJsonObject{{"cycle",n},{"tool",s.tool},{"checks",panel->checks()},{"window",bool(IsWindow(handle))},{"visible",bool(IsWindowVisible(handle))},{"owner",GetWindow(handle,GW_OWNER)==owner}});native_alive=native_alive&&s.tool==11&&panel->checks()&&IsWindow(handle)&&IsWindowVisible(handle)&&GetWindow(handle,GW_OWNER)==owner;
                ShowWindow(handle,SW_HIDE);bool qt_native_split=panel->isVisible()&&!IsWindowVisible(handle);update(fixture.id,&s);qApp->processEvents();native_recovered=native_recovered&&qt_native_split&&IsWindowVisible(handle)&&panel->checks();DWORD hidden=0;native_alive=native_alive&&SUCCEEDED(DwmGetWindowAttribute(handle,DWMWA_CLOAKED,&hidden,sizeof hidden))&&hidden;
            }panel->snapshot(dir+"/capture-native-eraser.png");DestroyWindow(text);
            steady=panel->testMotion(s,motionDetails);}
        destroy(fixture.id);qApp->sendPostedEvents(nullptr,QEvent::DeferredDelete);
    }else native_alive=native_recovered=native_text=false;if(owner)DestroyWindow(owner);ok=ok&&native_alive&&native_recovered&&native_text&&steady;
    auto menuOwner=CreateWindowExW(0,L"STATIC",L"hidden pin menu fixture",WS_POPUP,0,0,120,100,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);bool pin_context=menuOwner!=nullptr;menu_fixture_rendered=menu_fixture_owner=true;for(int flags:{0,1,2,4,7})for(int choice:{1,2,3,4,6,7,8,5}){menu_fixture_choice=choice;menu_fixture_output=choice==1?dir+QString("/pin-menu-%1.png").arg(flags):QString();pin_context=pin_menu(uintptr_t(menuOwner),flags,100,100)==choice&&pin_context;}menu_fixture_output.clear();menu_fixture_choice=-1;pin_context=pin_menu(uintptr_t(menuOwner),0,100,100)==0&&!IsWindow(menuOwner)&&pin_context;menu_fixture_choice=0;pin_context=pin_context&&pin_menu(uintptr_t(menuOwner),0,100,100)==0;bool menu_coordinates=logical_point({-1800,300},{-1920,0,0,1080},QRect(-1920,0,1280,720),1.5)==QPoint(-1840,200)&&logical_point({2000,-900},{1920,-1080,3840,0},QRect(1920,-1080,960,540),2)==QPoint(1960,-990);ok=ok&&pin_context&&menu_coordinates&&menu_fixture_rendered&&menu_fixture_owner;
    QJsonObject result{{"passed",ok},{"steady_toolbar",steady},{"motion_details",motionDetails},{"path_toolbar",nodes},{"text_effects",effects},{"style_commands",extra},{"shift_tools",keys},{"wide_screen",wide},{"single_bottom_toolbar",bottom},{"watermark_inline_and_8_positions",inlineMark},{"narrow_624_toolbar",inlineMark},{"pin_context_dark_menu_actions",pin_context},{"pin_popup_native_owner",menu_fixture_owner},{"pin_menu_nonempty_render",menu_fixture_rendered},{"pin_menu_native_to_logical_negative_mixed_dpi",menu_coordinates},{"image_crop_apply_cancel_enter_escape",image_crop},{"number_1_to_9999",numbers},{"compact_number_popup",compact},{"number_type_enter_escape",number_keys},{"underline_keeps_editor_style",underline},{"noneditable_choices",ok},{"parameter_panels",10},{"eraser_size_menu",eraser_controls},{"mosaic_modes_radius_brush_size",mosaic_controls},{"reselect_eraser_24_cycles",interactions},{"toolbar_right_click",interactions},{"native_owner_main_toolbar_survives_eraser",native_alive},{"native_hide_same_geometry_recovers",native_recovered},{"native_text_owner_alive",native_text},{"native_details",native_details},{"effective_dpr",qApp->primaryScreen()->devicePixelRatio()},{"python_runtime",false}};QSaveFile f(dir+"/capture-ui-checks.json");if(!f.open(QIODevice::WriteOnly))return false;auto bytes=QJsonDocument(result).toJson();return f.write(bytes)==bytes.size()&&f.commit()&&ok;
}
}
extern "C" __declspec(dllexport) UiCaptureExports const* LightBlockCaptureUiExports(){static UiCaptureExports api{LB_CAPTURE_UI_ABI,sizeof(UiCaptureExports),create,update,destroy,owns,tests,shift_tool,pin_menu,review_copy};return &api;}
