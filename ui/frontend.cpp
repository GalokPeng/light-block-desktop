#include <QMenu>
#include "ui.hpp"
#include "dialogs.hpp"
#include "updates.hpp"
#include <QtConcurrent>
#include "online.hpp"
#include "pointer_settings.hpp"
#include "group_settings.hpp"
#include "storage.hpp"
#include "profile_backup.hpp"
#include "focus.hpp"
#include "file_tools.hpp"
#include "clipboard.hpp"
#include "launcher.hpp"
#include "local_library.hpp"
#include "preview.hpp"
#include "image_loader.hpp"
#include "settings_widgets.hpp"
#include "media_studio.hpp"
#include "../src/system_appearance_ui_api.h"
#include <map>
#include <QAbstractNativeEventFilter>
#include <psapi.h>
#include "shortcut_check.inc"
#include "../src/ui_motion.hpp"
#include "../src/capture_ui_api.h"
#include "../src/recording_ui_api.h"
#include "../src/scroll_ui_api.h"
extern "C" UiCaptureExports const* LightBlockCaptureUiExports();
extern "C" UiRecordingExports const* LightBlockRecordingUiExports();
extern "C" UiScrollExports const* LightBlockScrollUiExports();
namespace ui {
UiApi api{};UiState state{};
QPushButton* button(QString text,std::function<void()> action,QWidget* owner,char const* name) { auto b=new QPushButton(text,owner);if(name) b->setObjectName(name);b->setCursor(Qt::PointingHandCursor);QObject::connect(b,&QPushButton::clicked,b,[action]{action();});return b; }
QLabel* label(QString text,char const* name,bool wrap) { auto value=new QLabel(text);if(name) value->setObjectName(name);value->setWordWrap(wrap);return value; }
QIcon icon(int index,bool light) {
    QPixmap image(40,40);image.fill(Qt::transparent);QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);p.scale(2,2);p.setPen(QPen(QColor(light?"#486e62":"#a2b8b0"),1.35,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    if(index==0) { p.drawRoundedRect(QRectF(2,3,16,14),2,2);p.drawEllipse(QRectF(11,6,3,3));p.drawPolyline(QPolygonF{{3,14},{7,10},{11,14},{14,11},{17,14}}); }
    else if(index==1) for(int x:{3,11}) for(int y:{3,11}) p.drawRoundedRect(QRectF(x,y,6,6),1.3,1.3);
    else if(index==2) { for(auto pair:{QPoint(3,3),QPoint(17,3),QPoint(3,17),QPoint(17,17)}) { p.drawLine(pair,pair+QPoint(pair.x()==3?5:-5,0));p.drawLine(pair,pair+QPoint(0,pair.y()==3?5:-5)); }p.drawEllipse(QRectF(7,7,6,6)); }
    else if(index==3) for(int x:{4,10,16}) for(int y:{4,10,16}) p.drawEllipse(QRectF(x-1,y-1,2,2));
    else if(index==4) for(auto point:{QPoint(7,5),QPoint(13,10),QPoint(8,15)}) { p.drawLine(3,point.y(),17,point.y());p.setBrush(QColor(light?"#edf3f0":"#151b24"));p.drawEllipse(QRectF(point.x()-2,point.y()-2,4,4)); }
    else if(index==6&&!light) { QPainterPath moon,cut;moon.addEllipse(QRectF(3,3,14,14));cut.addEllipse(QRectF(8.4,1,11,11));p.fillPath(moon.subtracted(cut),QColor("#c5d9e8")); } else if(index==6) { p.drawEllipse(QRectF(6.3,6.3,7.4,7.4));for(auto point:{QPointF(1,0),QPointF(0,1),QPointF(1,1),QPointF(1,-1),QPointF(-1,0),QPointF(0,-1),QPointF(-1,1),QPointF(-1,-1)}) { auto direction=point*(point.x()&&point.y()?.707:1);p.drawLine(QPointF(10,10)+direction*6.5,QPointF(10,10)+direction*8.3); } }
    else { p.drawEllipse(QRectF(2.5,2.5,15,15));p.drawLine(10,9,10,14);p.drawPoint(10,6); }p.end();image.setDevicePixelRatio(2);return QIcon(image);
}
QImage bitmap(uintptr_t handle) { auto source=reinterpret_cast<HBITMAP>(handle);BITMAP metadata{};if(!source||!GetObjectW(source,sizeof metadata,&metadata)||metadata.bmWidth<1||metadata.bmHeight<1) return {};QImage image(metadata.bmWidth,metadata.bmHeight,QImage::Format_RGB32);BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),metadata.bmWidth,-metadata.bmHeight,1,32,BI_RGB,0,0,0,0,0};HDC dc=GetDC(nullptr);bool ok=GetDIBits(dc,source,0,metadata.bmHeight,image.bits(),&info,DIB_RGB_COLORS)!=0;ReleaseDC(nullptr,dc);return ok?image:QImage{}; }
class Toggle:public QCheckBox {
    lb::motion::Spring position_;QTimer timer_;QElapsedTimer elapsed_;
    static bool reduced_motion(){BOOL enabled=TRUE;return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0)&&!enabled;}
    void sync(){double target=isChecked()?16.:0.;if(!isVisible()||reduced_motion()){position_.reset(target);timer_.stop();update();return;}if(position_.target==target)return;position_.aim(target);elapsed_.restart();timer_.start();}
    void checkStateSet() override {QCheckBox::checkStateSet();sync();}
public:
    Toggle() { setFixedSize(38,23);setCursor(Qt::PointingHandCursor);setFocusPolicy(Qt::StrongFocus);timer_.setInterval(16);connect(this,&QCheckBox::toggled,this,[this]{sync();});connect(&timer_,&QTimer::timeout,this,[this]{bool active=position_.step(elapsed_.restart()/1000.,reduced_motion());update();if(!active)timer_.stop();}); }
    void hideEvent(QHideEvent* event) override {timer_.stop();position_.reset(isChecked()?16:0);QCheckBox::hideEvent(event);}
    bool hitButton(QPoint const& point) const override { return rect().contains(point); }
    static bool fixture_tests(){Toggle toggle;toggle.setAttribute(Qt::WA_DontShowOnScreen);auto off=toggle.grab().toImage();{QSignalBlocker blocked(&toggle);toggle.setChecked(true);}auto on=toggle.grab().toImage();if(off==on||!toggle.isChecked()||toggle.timer_.isActive())return false;toggle.show();toggle.setChecked(false);toggle.setChecked(true);toggle.setChecked(false);QElapsedTimer clock;clock.start();while(toggle.timer_.isActive()&&clock.elapsed()<900){qApp->processEvents(QEventLoop::AllEvents,15);QThread::msleep(4);}bool settled=!toggle.isChecked()&&!toggle.timer_.isActive()&&toggle.position_.value==0;toggle.hide();return settled;}
    void paintEvent(QPaintEvent*) override { QPainter p(this);p.setRenderHint(QPainter::Antialiasing);if(!isEnabled())p.setOpacity(.45);auto mix=[this](QColor from,QColor to){double t=std::clamp(position_.value/16.,0.,1.);return QColor::fromRgbF(from.redF()+(to.redF()-from.redF())*t,from.greenF()+(to.greenF()-from.greenF())*t,from.blueF()+(to.blueF()-from.blueF())*t);};p.setPen(hasFocus()?QPen(QColor("#ceeedd"),1):QPen(Qt::NoPen));p.setBrush(mix(QColor("#3b4756"),QColor("#a6e4ca")));p.drawRoundedRect(QRectF(1,2,36,20),10,10);p.setPen(Qt::NoPen);p.setBrush(mix(QColor("#b3beca"),QColor("#18392b")));p.drawEllipse(QRectF(4+position_.value,5,14,14)); }
};
}
#include "plus.hpp"
namespace ui {
class NativePane:public QWidget {
    int action_{};uintptr_t child_{};
public:
    explicit NativePane(int action,QWidget* parent=nullptr):QWidget(parent),action_(action) { setAttribute(Qt::WA_NativeWindow); }
    void showEvent(QShowEvent*) override { if(!child_) child_=api.tool(action_,uintptr_t(winId()));if(child_) { ShowWindow(reinterpret_cast<HWND>(child_),SW_SHOWNOACTIVATE);resize_native(); } }
    void resizeEvent(QResizeEvent*) override { resize_native(); }
    void resize_native() { if(child_) { RECT client{};GetClientRect(reinterpret_cast<HWND>(winId()),&client);api.tool_size(action_,client.right,client.bottom); } }
};
class Main; extern std::unique_ptr<Main> main_window;
static int native_modifiers(Qt::KeyboardModifiers modifiers) {
    return (modifiers.testFlag(Qt::ControlModifier)?MOD_CONTROL:0)|(modifiers.testFlag(Qt::AltModifier)?MOD_ALT:0)|(modifiers.testFlag(Qt::ShiftModifier)?MOD_SHIFT:0)|(modifiers.testFlag(Qt::MetaModifier)?MOD_WIN:0);
}
static Qt::KeyboardModifiers qt_modifiers(int modifiers) {
    Qt::KeyboardModifiers result;if(modifiers&MOD_CONTROL)result|=Qt::ControlModifier;if(modifiers&MOD_ALT)result|=Qt::AltModifier;if(modifiers&MOD_SHIFT)result|=Qt::ShiftModifier;if(modifiers&MOD_WIN)result|=Qt::MetaModifier;return result;
}
static int virtual_key(Qt::Key key) {
    if(key>=Qt::Key_F1&&key<=Qt::Key_F24) return VK_F1+int(key)-int(Qt::Key_F1);
    switch(key) { case Qt::Key_Space:return VK_SPACE;case Qt::Key_Tab:return VK_TAB;case Qt::Key_Backspace:return VK_BACK;case Qt::Key_Return:case Qt::Key_Enter:return VK_RETURN;case Qt::Key_Escape:return VK_ESCAPE;case Qt::Key_Insert:return VK_INSERT;case Qt::Key_Delete:return VK_DELETE;case Qt::Key_Home:return VK_HOME;case Qt::Key_End:return VK_END;case Qt::Key_PageUp:return VK_PRIOR;case Qt::Key_PageDown:return VK_NEXT;case Qt::Key_Left:return VK_LEFT;case Qt::Key_Up:return VK_UP;case Qt::Key_Right:return VK_RIGHT;case Qt::Key_Down:return VK_DOWN;case Qt::Key_Print:return VK_SNAPSHOT;default:break; }
    if((key>=Qt::Key_A&&key<=Qt::Key_Z)||(key>=Qt::Key_0&&key<=Qt::Key_9)) return int(key);
    if(int(key)>0&&int(key)<0x10000) { SHORT mapped=VkKeyScanW(wchar_t(key));if(mapped!=-1) return mapped&255; }return 0;
}
static int native_combination(QKeyCombination combination) {
    auto key=combination.key();auto modifiers=combination.keyboardModifiers();int flags=native_modifiers(modifiers),vk{};
    if(modifiers.testFlag(Qt::KeypadModifier)) {
        if(key>=Qt::Key_0&&key<=Qt::Key_9)vk=VK_NUMPAD0+int(key)-int(Qt::Key_0);
        else switch(key){case Qt::Key_Plus:vk=VK_ADD;break;case Qt::Key_Minus:vk=VK_SUBTRACT;break;case Qt::Key_Asterisk:vk=VK_MULTIPLY;break;case Qt::Key_Slash:vk=VK_DIVIDE;break;case Qt::Key_Period:vk=VK_DECIMAL;break;case Qt::Key_Comma:vk=VK_SEPARATOR;break;case Qt::Key_Enter:case Qt::Key_Return:vk=VK_RETURN;break;default:return 0;}
    } else {
        vk=virtual_key(key);
        if(vk&&int(key)>32&&int(key)<0x10000&&!((key>=Qt::Key_A&&key<=Qt::Key_Z)||(key>=Qt::Key_0&&key<=Qt::Key_9))) {
            SHORT translated=VkKeyScanW(wchar_t(key));if(translated!=-1){auto shift=(translated>>8)&255;flags|=(shift&1?MOD_SHIFT:0)|(shift&2?MOD_CONTROL:0)|(shift&4?MOD_ALT:0);}
        }
    }
    return vk?vk|(flags<<16):0;
}
static Qt::Key keypad_key(int vk) {
    if(vk>=VK_NUMPAD0&&vk<=VK_NUMPAD9)return Qt::Key(int(Qt::Key_0)+vk-VK_NUMPAD0);
    switch(vk){case VK_ADD:return Qt::Key_Plus;case VK_SUBTRACT:return Qt::Key_Minus;case VK_MULTIPLY:return Qt::Key_Asterisk;case VK_DIVIDE:return Qt::Key_Slash;case VK_DECIMAL:return Qt::Key_Period;case VK_SEPARATOR:return Qt::Key_Comma;default:return Qt::Key_unknown;}
}
static Qt::Key qt_key(int vk) {
    if(vk>=VK_F1&&vk<=VK_F24) return Qt::Key(int(Qt::Key_F1)+vk-VK_F1);
    switch(vk) { case VK_SPACE:return Qt::Key_Space;case VK_TAB:return Qt::Key_Tab;case VK_BACK:return Qt::Key_Backspace;case VK_RETURN:return Qt::Key_Return;case VK_ESCAPE:return Qt::Key_Escape;case VK_INSERT:return Qt::Key_Insert;case VK_DELETE:return Qt::Key_Delete;case VK_HOME:return Qt::Key_Home;case VK_END:return Qt::Key_End;case VK_PRIOR:return Qt::Key_PageUp;case VK_NEXT:return Qt::Key_PageDown;case VK_LEFT:return Qt::Key_Left;case VK_UP:return Qt::Key_Up;case VK_RIGHT:return Qt::Key_Right;case VK_DOWN:return Qt::Key_Down;case VK_SNAPSHOT:return Qt::Key_Print;default:break; }
    return Qt::Key(MapVirtualKeyW(UINT(vk),MAPVK_VK_TO_CHAR)&0xffff);
}
class Main:public QMainWindow {
    bool release_after_close_{};
    QStackedWidget *pages_{},*tools_{},*library_stack_{};QWidget *root_{};QFrame* sidebar_{};LocalLibraryView* local_grid_{};Preview* preview_{};QLineEdit *search_{};QPushButton* importDetails_{};QLabel *meta_{},*item_title_{},*status_{},*heading_{},*eyebrow_{};QPushButton* nav_[6]{};QPushButton* library_tabs_[2]{};QPushButton *theme_{},*language_{},*import_{},*github_{},*apply_wallpaper_{},*rotation_{};QButtonGroup* filter_group_{};QComboBox *fit_{},*monitor_{};QTimer refresh_;std::map<int,QWidget*> fields_;std::map<int,QTimer*> pending_;std::map<int,int> values_;int selected_{-1},filter_{-1};uint32_t revision_{};bool rebuilding_{};QList<LocalWallpaper> items_;uint32_t thumbnail_revision_{};int page_{},rendered_language_{-1};std::map<int,QPointer<QWidget>> tool_pages_;uint64_t image_generation_{};ImageLoader* metadata_loader_{};QString blocked_preview_path_;OnlinePage* online_{};PointerSettings* pointer_settings_{};GroupSettings* group_settings_{};
    QString t(char const* zh,char const* en) { return ui::tr(zh,en); }
    QString setting_value(int id,int value) { if(id==8){QStringList names{t("小","Small"),t("中","Medium"),t("大","Large")};return names[std::clamp(value,0,2)];}if(id==11)return QString::number(qRound(value*100./255))+"%";UiSetting descriptor{};if(id==16||(api.setting(id,&descriptor)&&descriptor.section==1&&descriptor.kind==2&&descriptor.high==100))return QString::number(value)+"%";if(id==15)return QString::number(value)+" px";return QString::number(value); }
#include "personalization.inc"
    QLabel *monitorCaption_{},*playbackCaption_{};
    QPushButton *playControl_{},*soundControl_{};
    QLabel* emptyLibrary_{};
    QString lastNotice_;int noticePage_{};QElapsedTimer noticeAge_;
    void update_context(){
        auto backend=plus::backend();int flags=backend?backend->status():0;
        bool dynamic=selected_>=0&&selected_<items_.size()&&items_[selected_].kind!=0;
        monitorCaption_->setVisible(dynamic);monitor_->setVisible(dynamic);
        bool playing=(flags&128)!=0;
        playbackCaption_->setVisible(playing);playControl_->setVisible(playing);
        soundControl_->setVisible(playing&&(flags&256));
        playbackCaption_->setText((flags&512)?t("当前桌面","Current desktop"):t("正在预览","Current preview"));
        playControl_->setText(state.paused?t("播放","Play"):t("暂停","Pause"));
        soundControl_->setText(state.muted?t("开启声音","Unmute"):t("静音","Mute"));
        auto msg=s(state.status);
        bool prompt=msg==QStringLiteral("选择壁纸，预览或应用到桌面")||msg=="Choose a wallpaper to preview or apply to your desktop.";
        if(lastNotice_!=msg){
            lastNotice_=msg;noticeAge_.restart();
            noticePage_=prompt||msg.contains("壁纸")||msg.contains("wallpaper",Qt::CaseInsensitive)?0:page_;
        }
        const bool problem=msg.contains(QRegularExpression("未能|失败|错误|无法|异常|暂停记录|failed|cannot|could not|error",QRegularExpression::CaseInsensitiveOption));
        bool privacy=backend&&!backend->validate_preferences(nullptr,0);
        status_->setVisible(privacy||(!msg.isEmpty()&&page_==noticePage_&&(problem||prompt||noticeAge_.elapsed()<6500)));
        status_->setText(privacy?t("设置读取异常，已暂停剪贴板记录。请在设置中恢复。","Preferences unreadable. History paused. Recover in Settings."):msg);
    }
    bool flush_backup(){
        auto backend=plus::backend();
        int code=!flush_pending()||!notes_flush_all()?1:backend?backend->flush_profile():3;
        if(!code)return true;
        QMessageBox::warning(this,t("无法保存当前配置","Cannot save profile"),
            code==1?t("待处理的设置或便签未保存，请重试。","Pending settings or notes were not saved. Retry."):
            code==2?t("桌面收纳尚未保存，请重试。","Organizer changes were not saved. Retry."):
                    t("系统设置尚未保存，请检查写入权限。","Settings were not saved. Check write access."));
        return false;
    }
    bool flush_pending() { if(!notes_flush()||(pointer_settings_&&!pointer_settings_->flush())) return false; for(auto const& entry:pending_) if(entry.second->isActive()) { entry.second->stop();auto slider=qobject_cast<QSlider*>(fields_[entry.first]->property("slider").value<QObject*>());if(slider&&!api.change(entry.first,slider->value())) { entry.second->start();return false; } }return true; }
    QScrollArea* scroll(QWidget* body) { auto area=new QScrollArea;area->setWidgetResizable(true);area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);area->setWidget(body);return area; }
    QPushButton* night_light_button(){
        auto service=api.extension?static_cast<SystemAppearanceUiApi const*>(api.extension(7)):nullptr;
        if(service&&(service->version!=LB_APPEARANCE_ABI||service->size!=sizeof(SystemAppearanceUiApi)))service=nullptr;
        int reason=service?service->night_light():LB_NIGHTLIGHT_OS;
        auto control=button(t("Windows 护眼设置 ↗","Windows night light ↗"),[this,service]{if(service&&service->night_light()==LB_NIGHTLIGHT_AVAILABLE)QDesktopServices::openUrl(QUrl("ms-settings:nightlight"));},nullptr,"text");
        control->setProperty("nightLightAction",true);control->setEnabled(reason==LB_NIGHTLIGHT_AVAILABLE);
        char const* zh[]={"由 Windows 管理暖色强度和时间计划。","此 Windows 版本不提供系统夜间模式。","系统策略未开放夜间模式设置。","远程显示环境不提供本机夜间模式。","当前显示驱动不支持系统夜间模式。"};
        char const* en[]={"Windows manages warmth and scheduling.","This Windows version does not provide Night light.","System policy does not expose Night light settings.","Night light is unavailable in a remote display session.","The display driver does not support Night light."};
        reason=std::clamp(reason,0,4);control->setToolTip(t(zh[reason],en[reason]));control->setAccessibleDescription(control->toolTip());return control;
    }
    void settings_finder(QVBoxLayout* layout) {
        auto query=new QLineEdit;query->setObjectName("settingsFinder");query->setClearButtonEnabled(true);
        query->setPlaceholderText(t("搜索设置、桌面美化和录屏选项","Search settings, appearance and capture"));
        query->setAccessibleName(query->placeholderText());layout->addWidget(query);
        auto results=new QListWidget;results->setObjectName("settingMatches");results->setMaximumHeight(206);
        results->hide();layout->addWidget(results);
        auto empty=label(t("没有匹配的设置，试试其他关键词。","No settings match. Try another keyword."),"muted");
        empty->hide();layout->addWidget(empty);
        connect(query,&QLineEdit::textChanged,results,[this,results,empty](QString text){
            results->clear();text=text.simplified();
            if(!text.isEmpty())for(int page:{4,1,2}){
                auto root=pages_->widget(page);if(!root)continue;
                auto prefix=page==4?t("设置","Settings"):page==1?t("美化","Appearance"):t("截屏与录屏","Capture and recording");
                for(auto button:root->findChildren<QToolButton*>()){
                    auto title=dynamic_cast<SectionButton*>(button);if(!title)continue;
                    auto card=title->parentWidget();
                    while(card&&card!=root&&card->objectName()!="surface")card=card->parentWidget();
                    if(!card||card==root)continue;
                    auto path=prefix+"  /  "+title->text();
                    auto add=[=](QString caption,QWidget* target){
                        if(!caption.contains(text,Qt::CaseInsensitive))return;
                        auto entry=new QListWidgetItem(caption,results);
                        entry->setData(Qt::UserRole,page);
                        entry->setData(Qt::UserRole+1,QVariant::fromValue(static_cast<QObject*>(title)));
                        entry->setData(Qt::UserRole+2,QVariant::fromValue(static_cast<QObject*>(target)));
                    };
                    if(title->text().contains(text,Qt::CaseInsensitive)){add(path,title);continue;}
                    QSet<QString> seen;
                    for(auto widget:card->findChildren<QWidget*>()){
                        QString name;
                        if(auto row=dynamic_cast<SettingsRow*>(widget))name=row->name->text();
                        else if(auto b=qobject_cast<QPushButton*>(widget))name=b->text();
                        else if(auto l=qobject_cast<QLabel*>(widget);l&&l->objectName()=="section")name=l->text();
                        if(name.isEmpty()||seen.contains(name)||!name.contains(text,Qt::CaseInsensitive))continue;
                        seen.insert(name);add(path+"  /  "+name,widget);
                    }
                }
            }
            empty->setVisible(!text.isEmpty()&&!results->count());
            results->setVisible(results->count()>0);
            if(results->count())results->setCurrentRow(0);
        });
        auto jump=[this,query](QListWidgetItem* item){
            if(!item)return;
            int page=item->data(Qt::UserRole).toInt();
            QPointer<QToolButton> title=qobject_cast<QToolButton*>(item->data(Qt::UserRole+1).value<QObject*>());
            QPointer<QWidget> target=qobject_cast<QWidget*>(item->data(Qt::UserRole+2).value<QObject*>());
            if(!title||!target)return;
            query->clear();navigate(page);
            if(page_!=page||!title||!target)return;
            title->setChecked(true);
            QTimer::singleShot(0,title,[this,page,title,target]{
                auto area=qobject_cast<QScrollArea*>(pages_->widget(page));
                if(!area||!title||!target||page_!=page)return;
                auto widget=target->isVisibleTo(area)?target.data():title.data();
                area->ensureWidgetVisible(widget,12,65);
                if(auto row=dynamic_cast<SettingsRow*>(widget))widget=row->value;
                if(widget->focusPolicy()!=Qt::NoFocus)widget->setFocus(Qt::ShortcutFocusReason);
            });
        };
        connect(results,&QListWidget::itemClicked,query,jump);
        connect(results,&QListWidget::itemActivated,query,jump);
        connect(query,&QLineEdit::returnPressed,results,[results,jump]{jump(results->currentItem());});
    }
    QWidget* settings_page(std::initializer_list<int> groups) {
        auto body=new QWidget;auto layout=new QVBoxLayout(body);layout->setContentsMargins(0,0,6,0);layout->setSpacing(12);
        if(*groups.begin()==0)settings_finder(layout);
        char const* zh[]={"播放与系统","桌面收纳","原生任务栏","鼠标与指针","截屏与录屏","工具偏好"};char const* en[]={"Playback and system","Desktop organizer","Native taskbar","Pointer","Capture and recording","Tool preferences"};
        if(std::find(groups.begin(),groups.end(),4)!=groups.end()){auto actions=new QHBoxLayout;actions->addWidget(button(t("开始截屏 / 录屏","Capture / record"),[]{api.action(701);},nullptr,"primary"));auto delay=button(t("延时截屏","Delay"),[]{});
            auto timing=new QMenu(delay);
            for(auto [seconds,id]:{std::pair{3,721},std::pair{5,722},std::pair{10,723}})
                timing->addAction(QString::number(seconds)+t(" 秒"," s"),delay,[id]{api.action(id);});
            delay->setMenu(timing);actions->addWidget(delay);
            actions->addWidget(button(t("媒体工作台","Media studio"),[this]{show_tool_page(710);}));actions->addWidget(button(t("编辑剪贴板图片","Edit clipboard image"),[]{api.action(711);}));layout->addLayout(actions);layout->addWidget(label(t("框选后标注、贴图、滚动长截图或录屏；视频预览中拖动两端逐帧裁剪。","Select a region to annotate, pin, scroll-capture or record. Drag trim handles in the video preview to edit frame by frame."),"muted",true));}
        if(*groups.begin()==1){
            auto line=new QHBoxLayout;line->addWidget(label(t("个性化方案","Appearance presets"),"section"));line->addStretch();
            auto presets=button(t("管理方案 ▾","Manage presets ▾"),[this]{appearance_menu();});
            line->addWidget(presets);layout->addLayout(line);
        }
        for(int section:groups) {
            auto card=new QFrame;card->setObjectName("surface");card->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);auto v=new QVBoxLayout(card);v->setContentsMargins(18,14,18,17);v->setSpacing(10);auto title=new SectionButton;title->setText(t(zh[section],en[section]));title->setAccessibleName(title->text());title->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);title->setArrowType(Qt::DownArrow);title->setCheckable(true);title->setChecked(true);v->addWidget(title);auto fields=new QWidget;auto form=new QVBoxLayout(fields);form->setContentsMargins(0,8,0,0);form->setSpacing(0);
            if(section==3){pointer_settings_=new PointerSettings;form->addWidget(pointer_settings_);}for(int id=0;section!=3;++id) { UiSetting d{};if(!api.setting(id,&d)) break;if(d.section!=section||(section==0&&(id==0||id==1))) continue;if((section==1&&id==5)||(section==2&&id==14)){auto enabled=new Toggle;enabled->setChecked(d.value);enabled->setAccessibleName(s(d.label));auto header=new QWidget;auto headerLayout=new QHBoxLayout(header);headerLayout->setContentsMargins(0,0,0,0);v->removeWidget(title);headerLayout->addWidget(title,1);headerLayout->addWidget(enabled,0,Qt::AlignVCenter);v->insertWidget(0,header);fields_[id]=enabled;values_[id]=d.value;connect(enabled,&QCheckBox::toggled,this,[this,id](bool on){commit(id,on);});continue;}if(id==8){d.kind=2;d.low=0;d.high=2;}QWidget* control=nullptr;
                if(d.kind==0) { auto check=new Toggle;check->setChecked(d.value);connect(check,&QCheckBox::toggled,this,[this,id](bool on){commit(id,on);});control=check; }
                else if(d.kind==1) { auto combo=new SettingsCombo;auto choices=s(d.choices).split('|');for(int n=0;n<choices.size();++n) combo->addItem(choices[n],d.choice_values[n]);combo->setCurrentIndex(combo->findData(d.value));combo->setMinimumWidth(id==1?360:180);connect(combo,&QComboBox::currentIndexChanged,this,[this,combo,id](int){commit(id,combo->currentData().toInt());});control=combo; }
                else if(d.kind==2) { auto wrapper=new QWidget;auto line=new QHBoxLayout(wrapper);line->setContentsMargins(0,0,0,0);line->setSpacing(9);auto slider=new QSlider(Qt::Horizontal);slider->setRange(d.low,d.high);slider->setValue(d.value);slider->setMinimumWidth(130);auto value=label(setting_value(id,d.value),"muted");value->setMinimumWidth(id==8?62:38);line->addWidget(slider,1);line->addWidget(value);if(id==8){slider->setSingleStep(1);slider->setPageStep(1);slider->setTickPosition(QSlider::TicksBelow);slider->setTickInterval(1);slider->setAccessibleName(t("图标大小，小、中、大","Icon size: small, medium, large"));wrapper->setMinimumWidth(264);}auto timer=new QTimer(slider);timer->setSingleShot(true);timer->setInterval(180);pending_[id]=timer;connect(slider,&QSlider::valueChanged,this,[this,id,timer,value](int n){value->setText(setting_value(id,n));timer->start();});connect(timer,&QTimer::timeout,this,[this,id,slider]{commit(id,slider->value());});control=wrapper;wrapper->setProperty("slider",QVariant::fromValue<QObject*>(slider));wrapper->setProperty("valueLabel",QVariant::fromValue<QObject*>(value)); }
                else if(d.kind==3) { auto b=new QPushButton;set_color(b,d.value);b->setMinimumWidth(140);connect(b,&QPushButton::clicked,this,[this,id,b]{QPointer<Main> self(this);QPointer<QPushButton> buttonGuard(b);UiSetting current{};api.setting(id,&current);auto chosen=ui::dialogs::color(color(current.value),this,t("选择颜色","Choose color"));if(self&&buttonGuard&&chosen.isValid()) { set_color(b,rgb(chosen));commit(id,rgb(chosen)); }});control=b; }
                else if(d.kind==5) { auto edit=new QKeySequenceEdit(sequence(d.value));edit->setMaximumSequenceLength(1);edit->setMinimumWidth(180);connect(edit,&QKeySequenceEdit::editingFinished,this,[this,id,edit]{auto seq=edit->keySequence();if(seq.isEmpty()) return;auto combination=seq[0];int binding=native_combination(combination);if(!binding) { UiSetting prior{};api.setting(id,&prior);edit->setKeySequence(sequence(prior.value));return; }commit(id,binding);});control=edit; }
                if(control) { control->setEnabled(!d.disabled);control->setAccessibleName(s(d.label));control->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);fields_[id]=control;values_[id]=d.value;form->addWidget(new SettingsRow(s(d.label),control)); }
            }
            if(section==1)plus::organizer(form);
            if(section==2){
                plus::rules(form,t("前台时保持显示","Always show for"),"barReveal","app.exe");
                plus::rules(form,t("前台时优先隐藏","Prefer hiding for"),"barHide","game.exe");
                plus::tip(form,t("自动隐藏开启时生效。用分号分隔程序名。两条规则同时匹配时优先显示，隐藏时仍可移到屏幕底边唤出。","When auto-hide is on, separate app names with semicolons. Show takes priority. The bottom edge still reveals the bar."));
            }
            if(section==0) form->addWidget(new SettingsRow(t("系统护眼模式","System night light"),night_light_button()));v->addWidget(fields);connect(title,&QToolButton::toggled,fields,[fields,title](bool open){title->setArrowType(open?Qt::DownArrow:Qt::RightArrow);fields->setVisible(open);});if(section>=1&&section<=3)title->setChecked(false);layout->addWidget(card);
        }
        if(std::find(groups.begin(),groups.end(),4)!=groups.end())plus::recording(layout);
        if(std::find(groups.begin(),groups.end(),0)!=groups.end())plus::settings(layout,this);
        if(std::find(groups.begin(),groups.end(),1)!=groups.end()){auto card=new QFrame;card->setObjectName("surface");card->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Maximum);auto v=new QVBoxLayout(card);v->setContentsMargins(18,14,18,17);auto title=new SectionButton;title->setText(t("分组管理","Group management"));title->setChecked(false);title->setAccessibleName(title->text());title->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);title->setArrowType(Qt::RightArrow);title->setCheckable(true);v->addWidget(title);group_settings_=new GroupSettings;v->addWidget(group_settings_);group_settings_->hide();connect(title,&QToolButton::toggled,group_settings_,[this,title](bool open){title->setArrowType(open?Qt::DownArrow:Qt::RightArrow);group_settings_->setVisible(open);if(open)group_settings_->refresh();});layout->addWidget(card);}
        if(std::find(groups.begin(),groups.end(),0)!=groups.end()){
            noteSettings(plus::section(layout,t("主题与便签","Theme and notes")),[this]{style();});
            auto backupBox=plus::section(layout,t("备份与恢复","Backup and recovery"));
            backupBox->addWidget(label(t("每日自动备份到本机，保留最近 3 份。备份含设置、收纳分组和便签原文，不含剪贴板和媒体文件，请妥善保管。","The last three daily backups stay on this PC. They contain settings, groups and unencrypted notes. Clipboard history and media are excluded."),"muted",true));
            auto last=label(backup::statusText(),"muted",true);backupBox->addWidget(last);
            auto check=new QTimer(last);connect(check,&QTimer::timeout,last,[last]{if(last->isVisible())last->setText(backup::statusText());});check->start(2000);
            auto actions=new QHBoxLayout;
            actions->addWidget(button(t("导出备份…","Export…"),[this]{backup::export_profile(this,[this]{return flush_backup();});}));
            actions->addWidget(button(t("导入备份…","Import…"),[this]{backup::import_profile(this,[this]{return flush_backup();});}));
            actions->addWidget(button(t("备份目录","Backups folder"),[]{auto folder=s(state.data)+"/backups";if(QDir().mkpath(folder))QDesktopServices::openUrl(QUrl::fromLocalFile(folder));}));
            actions->addStretch();backupBox->addLayout(actions);
            auto restoreBox=plus::section(layout,t("恢复系统桌面","Restore system desktop"));
            restoreBox->addWidget(new SettingsRow(t("收纳、任务栏、指针和壁纸","Organizer, taskbar, cursors and wallpaper"),button(t("一键恢复桌面…","Restore desktop…"),[this]{api.action(714);})));

        }
        layout->addWidget(label(t("更改自动保存并生效。","Changes save and apply automatically."),"muted"));layout->addStretch();return scroll(body);
    }
    QKeySequence sequence(int raw) { int vk=raw&0xffff;auto key=keypad_key(vk);auto mods=qt_modifiers(raw>>16);if(key==Qt::Key_unknown)key=qt_key(vk);else mods|=Qt::KeypadModifier;return QKeySequence(QKeyCombination(mods,key)); }
    void set_color(QPushButton* b,int value) { auto c=color(value);QPixmap swatch(36,36);swatch.fill(Qt::transparent);QPainter p(&swatch);p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(QColor("#80958d"),1));p.setBrush(c);p.drawRoundedRect(QRectF(2,2,32,32),8,8);p.end();swatch.setDevicePixelRatio(2);b->setIcon(QIcon(swatch));b->setIconSize(QSize(18,18));b->setText(c.name().toUpper()); }
    void commit(int id,int value) { if(rebuilding_) return;QPointer<Main> self(this);bool changed=api.change(id,value)!=0;if(!self)return;if(changed) values_[id]=value;else values_.erase(id);refresh_state(); }
    QWidget* library() {
        auto page=new QWidget;auto v=new QVBoxLayout(page);v->setContentsMargins(0,0,0,0);v->setSpacing(12);auto tabs=new QHBoxLayout;auto stack=new QStackedWidget;library_stack_=stack;auto group=new QButtonGroup(page);for(int n=0;n<2;++n) { auto b=button(n?t("在线壁纸","Online wallpapers"):t("本地壁纸","Local wallpapers"),[this,stack,n]{suspend_preview();stack->setCurrentIndex(n);if(n==0) resume_gif();},nullptr,"pill");b->setCheckable(true);b->setChecked(n==0);library_tabs_[n]=b;group->addButton(b);tabs->addWidget(b); }tabs->addStretch();v->addLayout(tabs);stack->addWidget(local_library());online_=new OnlinePage;stack->addWidget(online_);v->addWidget(stack,1);return page;
    }
    QWidget* local_library() {
        auto page=new QWidget;auto row=new QHBoxLayout(page);row->setContentsMargins(0,0,0,0);row->setSpacing(20);auto left=new QVBoxLayout;left->setSpacing(13);preview_=new Preview;preview_->setMinimumHeight(136);preview_->start=[this]{play_preview(true);};left->addWidget(preview_,4);auto tools=new QHBoxLayout;tools->addWidget(label(t("我的壁纸","My wallpapers"),"section"));tools->addStretch();auto group=filter_group_=new QButtonGroup(page);char const* zh[]={"全部","静态","GIF","视频"};char const* en[]={"All","Images","GIF","Videos"};for(int n=0;n<4;++n) { auto b=button(t(zh[n],en[n]),[this,n]{filter_=n-1;cards();},nullptr,"pill");b->setCheckable(true);b->setChecked(n-1==filter_);group->addButton(b,n);tools->addWidget(b); }left->addLayout(tools);search_=new QLineEdit;search_->setPlaceholderText(t("搜索壁纸名称，或拖入本地文件…","Search wallpapers, or drop local files…"));search_->setClearButtonEnabled(true);connect(search_,&QLineEdit::textChanged,this,[this]{cards();});auto findRow=new QHBoxLayout;findRow->addWidget(search_,1);
        albums_=button("",[this]{albums_menu();});albums_->setMaximumWidth(170);
        findRow->addWidget(albums_);left->addLayout(findRow);album_label();local_grid_=new LocalLibraryView;local_grid_->setMinimumHeight(122);local_grid_->selected=[this](int n){select(n);};local_grid_->remove=[this](int n){api.delete_item(n);refresh_state();};left->addWidget(local_grid_,5);
        emptyLibrary_=label(t("没有匹配的壁纸。请调整搜索、分类或合集。","No matching wallpapers. Check the search, type or collection."),"muted",true);
        emptyLibrary_->setAlignment(Qt::AlignCenter);emptyLibrary_->hide();left->addWidget(emptyLibrary_,5);row->addLayout(left,1);
        local_grid_->collection_actions=[this](QMenu& menu,QString path){collection_actions(menu,path);};
        local_grid_->rename_item=[this](int n){
            if(n<0||n>=items_.size())return;
            auto item=items_[n];bool ok=false;
            auto title=QInputDialog::getText(this,t("重命名壁纸","Rename wallpaper"),t("图库显示名称（最多 80 个字符）","Library name (up to 80 characters)"),QLineEdit::Normal,item.title,&ok).trimmed();
            if(!ok||title==item.title)return;
            if(title.isEmpty()||title.size()>80||title.contains(QRegularExpression("[\\x00-\\x1f]"))){
                QMessageBox::warning(this,t("重命名","Rename"),t("请输入 1 至 80 个可见字符。","Enter 1 to 80 visible characters."));return;
            }
            if(n>=items_.size()||items_[n].path!=item.path)return;
            auto names=plus::read()["wallpaperNames"].toObject();names[plus::nameKey(item.path)]=title;
            if(!plus::put("wallpaperNames",names))return;
            items_[n].title=title;search_->clear();cards();select(n);local_grid_->reveal_index(n);
        };
        local_grid_->compress=[this](int n,bool replace){
            if(n<0||n>=items_.size())return;
            plus::optimize(this,items_[n],replace,[this](QString path){
                albumsData_=sets::read("albums");
                if(!album_.isEmpty()&&!albumsData_.value(album_).toString().split('\n').contains(plus::assetId(path))){album_.clear();album_label();}
                filter_=-1;filter_group_->button(0)->setChecked(true);search_->clear();refresh_state();cards();
                for(int n=0;n<items_.size();++n)if(items_[n].path==path){
                    if(selected_!=n)select(n);
                    local_grid_->reveal_index(n);break;
                }
            });
        };
        auto inspector=new QFrame;inspector->setObjectName("panel");inspector->setFixedWidth(240);
        auto v=new QVBoxLayout(inspector);v->setContentsMargins(15,15,15,15);v->setSpacing(8);
        v->addWidget(label(t("壁纸设置","Wallpaper settings"),"section"));
        item_title_=label("");meta_=label("","muted");
        for(auto text:{item_title_,meta_}){
            text->setTextFormat(Qt::PlainText);text->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);v->addWidget(text);
        }
        v->addWidget(label(t("显示方式","Fit"),"muted"));
        fit_=new SettingsCombo;UiSetting d{};api.setting(0,&d);for(int n=0;n<s(d.choices).split('|').size();++n) fit_->addItem(s(d.choices).split('|')[n],d.choice_values[n]);fit_->setCurrentIndex(fit_->findData(d.value));connect(fit_,&QComboBox::currentIndexChanged,this,[this](int){commit(0,fit_->currentData().toInt());});v->addWidget(fit_);monitorCaption_=label(t("动态壁纸的显示器","Wallpaper monitor"),"muted");v->addWidget(monitorCaption_);monitor_=new SettingsCombo;api.setting(1,&d);for(int n=0;n<s(d.choices).split('|').size();++n) monitor_->addItem(s(d.choices).split('|')[n],d.choice_values[n]);monitor_->setCurrentIndex(monitor_->findData(d.value));connect(monitor_,&QComboBox::currentIndexChanged,this,[this](int){commit(1,monitor_->currentData().toInt());});v->addWidget(monitor_);
        v->addSpacing(4);
        apply_wallpaper_=button(t("应用到桌面","Apply to desktop"),[this]{if(!local_grid_->contains_index(selected_))return;api.select_item(selected_);blocked_preview_path_=items_[selected_].path;suspend_preview();api.action(501);},nullptr,"primary");apply_wallpaper_->setEnabled(false);v->addWidget(apply_wallpaper_);
        auto playback=new QHBoxLayout;playback->setSpacing(8);
        playbackCaption_=label("","muted");v->addWidget(playbackCaption_);
        auto play=playControl_=button(t("播放 / 暂停","Play / pause"),[]{api.action(503);});
        auto audio=soundControl_=button(t("声音","Audio"),[]{api.action(504);});
        for(auto b:{play,audio}){b->setStyleSheet("padding: 4px 5px;");playback->addWidget(b);}
        v->addLayout(playback);
        rotation_=button(t("自动轮播…","Auto rotation…"),[this]{plus::rotation(this);});
        v->addWidget(rotation_);v->addStretch();
        auto restore=button(t("恢复系统壁纸并停用轮播","Restore & stop rotation"),[]{api.action(505);},nullptr,"link");
        restore->setToolTip(t("停止播放并还原系统壁纸","Stop playback and restore the original wallpaper"));
        v->addWidget(restore);row->addWidget(inspector);return page;
    }
    QWidget* tools() {
        tools_=new QStackedWidget;auto home=new QWidget;auto grid=new QGridLayout(home);grid->setContentsMargins(0,0,0,0);grid->setSpacing(14);char const* zh[]={"快速启动","剪贴板历史","便签与任务","文件工作台","专注与工作区"};char const* en[]={"Quick launcher","Clipboard history","Notes and tasks","File workbench","Focus and workspaces"};char const* hintsZh[]={"搜索应用、桌面内容，或输入算式。","搜索、固定和复制文字与图片历史。","桌面便签、完成状态、归档与提醒。","文件预览、摘要与可撤销的批量改名。","专注计时与桌面布局配置。"};char const* hintsEn[]={"Find apps and desktop items, or calculate.","Find, pin and copy text and image history.","Desktop notes, tasks, archive and reminders.","Preview, hash and safely rename files.","Focus timers and workspace layouts."};
        for(int n=0;n<5;++n) { auto card=new QFrame;card->setObjectName("surface");auto v=new QVBoxLayout(card);v->setContentsMargins(20,20,20,20);v->setSpacing(12);v->addWidget(label(t(zh[n],en[n]),"section"));v->addWidget(label(t(hintsZh[n],hintsEn[n]),"muted",true));v->addStretch();v->addWidget(button(t("打开","Open"),[this,n]{open_tool(n);}));grid->addWidget(card,n/2,n%2); }grid->setRowStretch(3,1);tools_->addWidget(home);return tools_;
    }
    void open_media(){
        navigate(2);if(page_!=2)return;
        if(!tool_pages_[710]){
            auto page=new QWidget;tool_pages_[710]=page;auto layout=new QVBoxLayout(page);
            layout->setContentsMargins(0,0,0,0);layout->setSpacing(18);
            auto back=button(t("←  返回截屏","←  Back to Capture"),[this]{navigate(2);});
            back->setObjectName("toolBack");back->setMinimumSize(170,42);back->setShortcut(QKeySequence(Qt::Key_Escape));
            layout->addWidget(back,0,Qt::AlignLeft);layout->addWidget(scroll(new MediaStudioPage),1);pages_->addWidget(page);
        }
        pages_->setCurrentWidget(tool_pages_[710]);
    }
    void open_tool(int n) { if(n==2) { show_notes();return; }int action=n==0?702:n==1?707:n==3?708:709;if(tool_pages_[action]) { tools_->setCurrentWidget(tool_pages_[action]);return; }auto page=new QWidget;tool_pages_[action]=page;auto v=new QVBoxLayout(page);v->setContentsMargins(0,0,0,0);v->setSpacing(18);auto back=button(t("←  返回工具","←  Back to Tools"),[this]{tools_->setCurrentIndex(0);});back->setObjectName("toolBack");back->setMinimumSize(156,42);back->setToolTip(t("返回工具首页 · Esc","Back to tools · Esc"));v->addWidget(back,0,Qt::AlignLeft);if(action==702){auto launcher=new launcher_detail::Palette(launcher_detail::service(),false,page);launcher->back=[this]{tools_->setCurrentIndex(0);};v->addWidget(launcher,1);QTimer::singleShot(0,launcher,[launcher]{launcher->focus_search();});}else if(action==709)v->addWidget(new FocusPage,1);else if(action==708)v->addWidget(new FileWorkbench,1);else if(action==707)v->addWidget(new ClipboardPage,1);tools_->addWidget(page);tools_->setCurrentWidget(page); }
    void sync_combo(QComboBox* combo,UiSetting const& setting){QSignalBlocker block(combo);auto choices=s(setting.choices).split('|');bool changed=combo->count()!=setting.choice_count;for(int n=0;!changed&&n<setting.choice_count;++n)changed=combo->itemText(n)!=choices.value(n)||combo->itemData(n).toInt()!=setting.choice_values[n];if(changed){combo->clear();for(int n=0;n<setting.choice_count;++n)combo->addItem(choices.value(n),setting.choice_values[n]);}combo->setCurrentIndex(combo->findData(setting.value));combo->setToolTip(combo->currentText());}
    void cards() {
        if(!local_grid_)return;
        if(album_.isEmpty())local_grid_->set_items(items_,filter_,search_->text(),selected_);
        else{
        QHash<QString,int> indices;
        for(int i=0;i<items_.size();++i)indices.insert(plus::assetId(items_[i].path),i);
        QList<LocalWallpaper> subset;
        for(auto id:albumsData_.value(album_).toString().split('\n',Qt::SkipEmptyParts))
            if(indices.contains(id))subset.append(items_.at(indices.value(id)));
        local_grid_->set_items(subset,filter_,search_->text(),selected_);
        }
        auto model=local_grid_->model();bool any=model->rowCount()>0;
        local_grid_->setVisible(any);emptyLibrary_->setVisible(!any);
        if(!any){
            ++image_generation_;if(metadata_loader_)metadata_loader_->cancel();
            if(selected_>=0&&local_visible())api.preview(-1,0);
            selected_=-1;local_grid_->set_selected(-1);preview_->host->hide();preview_->play->hide();
            preview_->image={};preview_->title.clear();preview_->type.clear();preview_->update();
            for(auto info:{meta_,item_title_}){info->clear();info->setToolTip({});}
            apply_wallpaper_->setProperty("metadataPending",false);apply_wallpaper_->setEnabled(false);
            apply_wallpaper_->setToolTip({});update_context();
        }else if(!local_grid_->contains_index(selected_)){
            select(local_grid_->contains_index(state.selected)?state.selected:model->index(0,0).data(Qt::UserRole).toInt());
        }
    }
    void select(int index) {
        if(index<0||index>=items_.size()||!local_grid_->contains_index(index)) return;if(local_visible())api.preview(-1,0);selected_=index;api.select_item(index);update_context();auto item=items_[index];item_title_->setText(item_title_->fontMetrics().elidedText(item.title,Qt::ElideRight,204));item_title_->setToolTip(item.title);local_grid_->set_selected(index);preview_->host->hide();preview_->title=item.title;preview_->type=item.kind==0?t("静态","Image"):item.kind==1?QString("GIF"):t("视频","Video");preview_->image=api.thumbnail?bitmap(api.thumbnail(index)):QImage{};preview_->play->setVisible(item.kind==2||(item.kind==1&&blocked_preview_path_==item.path));preview_->update();meta_->setToolTip({});meta_->setText((item.kind==0?t("静态图片","Still image"):item.kind==1?QString("GIF"):t("视频壁纸","Video wallpaper")));
        if(blocked_preview_path_!=item.path)blocked_preview_path_.clear();load_metadata(item);
        if(item.kind==1&&local_visible()) play_preview();
    }
    void load_metadata(LocalWallpaper const& item){
        if(!metadata_loader_)metadata_loader_=new ImageLoader(this);auto generation=++image_generation_;apply_wallpaper_->setEnabled(false);apply_wallpaper_->setProperty("metadataPending",true);
        metadata_loader_->request(item.path,item.kind,{1280,720},[this,generation,item](ImageMetadata result){if(generation!=image_generation_)return;apply_wallpaper_->setProperty("metadataPending",false);apply_wallpaper_->setEnabled(result.readable);QStringList details;details<<preview_->type;if(result.dimensions.isValid())details<<QString("%1 × %2").arg(result.dimensions.width()).arg(result.dimensions.height());if(result.readable)details<<QString::number(result.bytes/1048576.,'f',2)+" MB"<<result.extension;else details<<t("原文件不存在或无法读取","Original file missing or unreadable");auto desc=details.join(" · ");meta_->setToolTip(desc);meta_->setText(meta_->fontMetrics().elidedText(desc,Qt::ElideRight,204));apply_wallpaper_->setToolTip(result.readable?QString{}:t("请重新导入原文件。","Import the original file again."));if(item.kind!=0&&result.readable){
            QTimer::singleShot(350,this,[this,generation,file=item.path]{
                if(generation!=image_generation_||!local_visible())return;
                auto watcher=new QFutureWatcher<QString>(this);
                connect(watcher,&QFutureWatcher<QString>::finished,this,[=,this]{
                    auto value=watcher->result();watcher->deleteLater();
                    if(generation==image_generation_&&!value.isEmpty()){meta_->setToolTip(meta_->toolTip()+"\n"+value);meta_->setText(meta_->text()+"\n"+meta_->fontMetrics().elidedText(value,Qt::ElideRight,204));}
                });
                watcher->setFuture(QtConcurrent::run([file]{return plus::probe(file);}));
            });
        }
        if(!result.image.isNull()){preview_->image=result.image;preview_->update();}});
    }
    bool local_visible() const { return isVisible()&&page_==0&&library_stack_&&library_stack_->currentIndex()==0; }
    void suspend_preview() { if(metadata_loader_)metadata_loader_->cancel();api.preview(-1,0);if(preview_) { preview_->host->hide();if(selected_>=0&&selected_<items_.size()) preview_->play->setVisible(items_[selected_].kind!=0); }if(online_) online_->suspend(); }
    void resume_gif() { if(local_visible()&&selected_>=0&&selected_<items_.size()){if(apply_wallpaper_->property("metadataPending").toBool())load_metadata(items_[selected_]);if(items_[selected_].kind==1)play_preview();} }
    void play_preview(bool requested=false) { if(selected_<0||selected_>=items_.size()) return;if(requested)blocked_preview_path_.clear();else if(blocked_preview_path_==items_[selected_].path)return;preview_->play->hide();preview_->host->show();api.preview(selected_,uintptr_t(preview_->host->winId())); }
    void import_files() { QPointer<Main> self(this);auto files=QFileDialog::getOpenFileNames(this,t("导入壁纸","Import wallpapers"),{},t("壁纸 (*.png *.jpg *.jpeg *.bmp *.tif *.tiff *.webp *.gif *.mp4 *.mkv *.webm *.mov *.avi *.wmv *.ogv)","Wallpapers (*.png *.jpg *.jpeg *.bmp *.tif *.tiff *.webp *.gif *.mp4 *.mkv *.webm *.mov *.avi *.wmv *.ogv)"));if(!self)return;for(auto const& file:files) {if(!self)break;api.import_file(w(file));} }
    void refresh_github_icon(){if(github_){github_->setIcon(github_mark(state.dark));github_->setIconSize(QSize(19,19));}}
    QWidget* about_page() {
        auto page=new QWidget;auto outer=new QVBoxLayout(page);outer->setContentsMargins(0,0,0,0);
        auto card=new QFrame;card->setObjectName("panel");auto layout=new QVBoxLayout(card);layout->setContentsMargins(30,30,30,30);layout->setSpacing(18);
        auto logo=new QLabel;auto pix=QIcon(s(state.directory)+"/assets/app.ico").pixmap(QSize(72,72),devicePixelRatioF());logo->setPixmap(pix);logo->setFixedSize(72,72);layout->addWidget(logo);
        layout->addWidget(label(t("轻块桌面","Light Block Desktop")+QString("  /  v" LB_VERSION_UTF8),"title",true));
        layout->addWidget(label(t("给桌面一点风景，给工作一点安静。","A little scenery for your desktop. A little calm for your work."),"section",true));
        layout->addWidget(label(t("纯属个人娱乐，有BUG随便提issues，自己用得不顺就改改","Made for personal enjoyment. Report bugs in Issues, or change what does not suit you."),"muted",true));
        auto links=new QHBoxLayout;links->setSpacing(10);
        auto web_link=[this,links](char const* id,QString title,QString path){
            QUrl url("https://light-block-desktop.vercel.app"+path);
            auto control=button(title,[this,url]{
                if(!QDesktopServices::openUrl(url))
                    QMessageBox::information(this,t("请在浏览器中打开","Open in your browser"),url.toString());
            },nullptr,id);
            control->setToolTip(url.toString());
            links->addWidget(control);
        };
        web_link("aboutWebsite",t("官网  ↗","Website  ↗"),t("/?lang=zh","/en/"));
        web_link("aboutGuide",t("教程  ↗","Guide  ↗"),t("/guide/","/en/guide/"));
        github_=button(t("GitHub  ↗","GitHub  ↗"),[]{QDesktopServices::openUrl(QUrl("https://github.com/GalokPeng/light-block-desktop"));});
        links->addWidget(github_);
        links->addWidget(button(t("定位运行日志  ↗","Show log  ↗"),[this]{auto path=s(state.data)+"/native.log";if(QFileInfo(path).isFile())reveal_wallpaper(this,path);else api.action(704);}));
        links->addStretch();layout->addLayout(links);refresh_github_icon();
        layout->addWidget(label(t("设置保存在本机。在线图库按需访问素材来源，无账户、无广告、无遥测。","Settings stay on your computer. Online wallpapers connect to their sources on demand. No accounts, ads or telemetry."),"muted",true));
        outer->addWidget(card);
        auto history=new QFrame;history->setObjectName("surface");
        auto entries=new QVBoxLayout(history);entries->setContentsMargins(22,18,22,18);entries->setSpacing(12);
        auto title=new SectionButton;title->setText(t("更新日志","Release notes"));
        title->setObjectName("releaseHistory");
        title->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        title->setArrowType(Qt::DownArrow);title->setCheckable(true);title->setChecked(true);
        entries->addWidget(title);
        auto body=new QWidget;auto changes=new QVBoxLayout(body);changes->setContentsMargins(6,0,6,0);
        changes->setSpacing(10);
        QFile file(s(state.directory)+"/ui/CHANGES.md");
        if(file.open(QIODevice::ReadOnly)){
            int versions=0;
            for(auto line:QString::fromUtf8(file.read(512*1024)).split('\n')){
                line=line.trimmed();
                if(line.startsWith("# v")){
                    if(versions)break;
                    if(line.mid(2).section(' ',0,0)!="v" LB_VERSION_UTF8)continue;
                    ++versions;
                    auto parts=line.mid(2).split(" / ");
                    auto version=parts.first().section(' ',0,0);
                    auto heading=state.english&&parts.size()>1?version+"  ·  "+parts.last():parts.first();
                    changes->addWidget(label(heading,"section",true));
                }else if(versions&&line.startsWith("- ")){
                    bool chinese=line.contains(QRegularExpression("[\\x{4e00}-\\x{9fff}]"));
                    if(chinese==bool(state.english))continue;
                    auto text=label("•  "+line.mid(2).remove("**"),"muted",true);
                    text->setTextFormat(Qt::PlainText);changes->addWidget(text);
                }
            }
        }
        entries->addWidget(body);connect(title,&QToolButton::toggled,body,[body,title](bool open){
            body->setVisible(open);title->setArrowType(open?Qt::DownArrow:Qt::RightArrow);
        });
        outer->addWidget(history);outer->addStretch();return scroll(page);
    }
    void build() {
        if(!flush_pending()) return;int prior_library_mode=library_stack_?library_stack_->currentIndex():0;auto prior_query=search_?search_->text():QString{};auto prior_online=online_?online_->view_state():OnlinePage::ViewState{};suspend_preview();++image_generation_;rebuilding_=true;pointer_settings_=nullptr;group_settings_=nullptr;fields_.clear();pending_.clear();tool_pages_.clear();values_.clear();items_.clear();local_grid_=nullptr;selected_=-1;revision_=0;auto old=centralWidget();root_=new QWidget;root_->setObjectName("root");auto main=new QHBoxLayout(root_);main->setContentsMargins(0,0,0,0);main->setSpacing(0);sidebar_=new QFrame;sidebar_->setObjectName("sidebar");sidebar_->setFixedWidth(state.english?224:184);auto side=new QVBoxLayout(sidebar_);side->setContentsMargins(16,28,16,20);side->setSpacing(7);auto brand=new QHBoxLayout;auto logo=new QLabel;QPixmap pix=QIcon(s(state.directory)+"/assets/app.ico").pixmap(QSize(34,34),devicePixelRatioF());if(!pix.isNull()) logo->setPixmap(pix);else logo->setText("◈");logo->setFixedSize(36,36);brand->addWidget(logo);auto name=new QVBoxLayout;name->setSpacing(1);name->addWidget(label(t("轻块桌面","Light Block"),"section"));name->addWidget(label(t("桌面工作台","Desktop workspace"),"muted"));brand->addLayout(name);side->addLayout(brand);side->addSpacing(33);side->addWidget(label(t("  工作空间","  WORKSPACE"),"muted"));side->addSpacing(5);char const* zh[]={"壁纸","美化","截屏","工具","设置","关于"};char const* en[]={"Wallpapers","Appearance","Capture","Tools","Settings","About"};auto navigation=new QButtonGroup(sidebar_);for(int n=0;n<6;++n) { nav_[n]=button(t(zh[n],en[n]),[this,n]{navigate(n);},nullptr,"nav");nav_[n]->setIcon(icon(n,!state.dark));nav_[n]->setIconSize(QSize(18,18));nav_[n]->setCheckable(true);navigation->addButton(nav_[n]);side->addWidget(nav_[n]); }side->addStretch();auto local=update_button(this);side->addWidget(local);main->addWidget(sidebar_);auto content=new QWidget;auto outer=new QVBoxLayout(content);outer->setContentsMargins(28,24,28,16);outer->setSpacing(18);auto top=new QHBoxLayout;auto titles=new QVBoxLayout;titles->setSpacing(6);eyebrow_=label(t("给桌面留一点安静","A QUIETER DESKTOP"),"eyebrow");heading_=label("","title",true);heading_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);titles->addWidget(eyebrow_);titles->addWidget(heading_);top->addLayout(titles);top->addStretch();theme_=button("",[]{api.action(601);},nullptr,"compactAction");theme_->setFixedSize(38,36);theme_->setIcon(icon(6,!state.dark));theme_->setIconSize(QSize(20,20));theme_->setToolTip(t("切换明暗主题","Toggle theme"));theme_->setAccessibleName(theme_->toolTip());top->addWidget(theme_);language_=button(state.english?"中":"EN",[]{api.action(602);},nullptr,"compactAction");language_->setFixedSize(47,36);language_->setAccessibleName(t("界面语言","Interface language"));language_->setToolTip(t("切换为 English","Switch to 简体中文"));top->addWidget(language_);import_=button(t("＋  导入壁纸","＋  Import"),[]{},nullptr,"primary");import_->setMinimumWidth(124);top->addWidget(import_);outer->addLayout(top);pages_=new QStackedWidget;pages_->addWidget(library());pages_->addWidget(settings_page({1,2,3}));pages_->addWidget(settings_page({4}));pages_->addWidget(tools());pages_->addWidget(settings_page({0,5}));pages_->addWidget(about_page());outer->addWidget(pages_,1);status_=label("","muted",true);auto bar=new QHBoxLayout;bar->addWidget(status_,1);
        importDetails_=button(t("导入明细","Import details"),[this]{
            auto b=plus::backend();if(!b)return;
            QDialog d(this);d.setWindowTitle(importDetails_->text());d.resize(510,340);auto box=new QVBoxLayout(&d);
            auto rows=new QListWidget;box->addWidget(rows);
            auto details=label(t("失败代码 11 表示图片或格式无效，2 表示源文件不存在。","Code 11 indicates invalid format, 2 indicates a missing file."),"muted",true);box->addWidget(details);
            auto sync=[=]{int count=b->import_report(-1,nullptr,0);for(int n=rows->count();n<count;++n){wchar_t line[512]{};if(b->import_report(n,line,512))rows->addItem(s(line));}};
            QTimer timer;connect(&timer,&QTimer::timeout,&d,sync);timer.start(250);sync();d.exec();
        });bar->addWidget(importDetails_);outer->addLayout(bar);main->addWidget(content,1);setCentralWidget(root_);if(old) old->deleteLater();rebuilding_=false;rendered_language_=state.english;search_->setText(prior_query);online_->restore_view(prior_online);library_stack_->setCurrentIndex(prior_library_mode);library_tabs_[prior_library_mode]->setChecked(true);navigate(std::min(page_,5));refresh_state();
    }
    void style() { QPalette palette;palette.setColor(QPalette::Window,QColor(state.dark?"#11151c":"#f3f6f4"));palette.setColor(QPalette::WindowText,QColor(state.dark?"#e9edf0":"#26343b"));palette.setColor(QPalette::Text,palette.color(QPalette::WindowText));palette.setColor(QPalette::ButtonText,palette.color(QPalette::WindowText));palette.setColor(QPalette::Base,QColor(state.dark?"#121a24":"#ffffff"));palette.setColor(QPalette::Button,QColor(state.dark?"#242d39":"#f6f8f7"));palette.setColor(QPalette::Highlight,QColor("#426855"));palette.setColor(QPalette::HighlightedText,QColor("#f4faf7"));qApp->setPalette(palette);QFile sheet(s(state.directory)+(state.dark?"/ui/dark.qss":"/ui/light.qss"));if(sheet.open(QIODevice::ReadOnly)) setStyleSheet(themedSheet(QString::fromUtf8(sheet.readAll())+QString("QSlider::groove:horizontal {height:4px;background:#354151;border-radius:2px;} QSlider::handle:horizontal {width:14px;margin:-5px 0;background:#a6e4ca;border-radius:7px;} QPlainTextEdit {background:%1;color:%2;border:1px solid %3;border-radius:8px;padding:10px;} QKeySequenceEdit {background:%1;color:%2;border:1px solid %3;border-radius:7px;padding:7px;} ").arg(state.dark?"#172330":"#ffffff",state.dark?"#e9edf0":"#26343b",state.dark?"#344253":"#c5d5cd")));BOOL dark=state.dark;HWND hwnd=reinterpret_cast<HWND>(winId());DwmSetWindowAttribute(hwnd,20,&dark,sizeof dark);COLORREF background=state.dark?RGB(17,21,28):RGB(243,246,244);DwmSetWindowAttribute(hwnd,35,&background,sizeof background); }
public:
    int forget_wallpaper(QString path){
        auto prefs=plus::read(),updated=prefs;auto data=sets::read("albums");auto previous=data;
        auto id=plus::assetId(path);bool empty=false;
        for(auto key:data.keys()){
            auto ids=data[key].toString().split('\n',Qt::SkipEmptyParts);
            if(ids.removeAll(id))data[key]=ids.join('\n');
        }
        auto names=prefs["wallpaperNames"].toObject();
        if(names.contains(plus::nameKey(path))){names.remove(plus::nameKey(path));updated["wallpaperNames"]=names;}
        for(QString key:{"rotationSet","daySet","nightSet"}){
            auto ids=plus::selectionIds(prefs.value(key).toString());
            if(!ids.removeAll(id))continue;
            updated[key]=ids.join('\n');
            if(!ids.isEmpty())continue;
            empty=true;updated[key+"Empty"]=1;
            if(key=="rotationSet"){
                updated.remove("albumLink");
                if(updated.value("rotation").toInt()!=3)updated["rotation"]=0;
            }
        }
        if(updated!=prefs&&!plus::save(updated,717,false))return 0;
        if(data!=previous&&!sets::save(this,"albums",data))return 0;
        albumsData_=data;
        return empty?2:1;
    }
    bool prepare_exit(bool closing) { if(!flush_pending()) return false;if(closing) {setEnabled(false);refresh_.stop();}return true; }
    void cancel_exit() {setEnabled(true);if(isVisible()) refresh_.start();}
#include "snapshot.inc"
    Main() { setWindowTitle(s(state.english?LB_PRODUCT_ENGLISH:LB_PRODUCT_NAME));setWindowIcon(QIcon(s(state.directory)+"/assets/app.ico"));setMinimumSize(960,620);auto available=QGuiApplication::primaryScreen()?QGuiApplication::primaryScreen()->availableGeometry().size():QSize(1250,850);resize(QSize(1250,850).boundedTo(available-QSize(40,60)));setAcceptDrops(true);build();style();refresh_.setInterval(200);connect(&refresh_,&QTimer::timeout,this,[this]{
        refresh_state();
        auto interval=state.download_busy||page_==0?200:600;
        if(refresh_.interval()!=interval)refresh_.setInterval(interval);
    });refresh_.start(); }
    void navigate(int page) { if(!flush_pending()) return;if(page!=0) suspend_preview();page_=page;update_context();char const* headingsZh[]={"壁纸","美化","截屏与录屏","工具","设置","关于"};char const* headingsEn[]={"Wallpapers","Appearance","Capture and recording","Tools","Settings","About"};heading_->setText(t(headingsZh[page],headingsEn[page]));setWindowTitle(s(state.english?LB_PRODUCT_ENGLISH:LB_PRODUCT_NAME));pages_->setCurrentIndex(page);nav_[page]->setChecked(true);
        if(!rebuilding_&&refresh_.isActive()){refresh_.setInterval(200);QTimer::singleShot(0,this,[this]{refresh_state();});}if(page==0) resume_gif();if(page==3) tools_->setCurrentIndex(0);import_->setVisible(page==0||page==3);import_->setText(page==3?t("＋  新建便签","＋  New note"):t("＋  导入壁纸","＋  Import"));disconnect(import_,nullptr,this,nullptr);connect(import_,&QPushButton::clicked,this,[this]{if(page_==3) api.action(700);else import_files();}); }
    void show_tool_page(int action) { if(action==710)open_media();else if(action==706){navigate(0);suspend_preview();library_stack_->setCurrentIndex(1);library_tabs_[1]->setChecked(true);}else{navigate(3);open_tool(action==702?0:action==707?1:action==708?3:4);}show_page(-1); }
    void show_page(int page) { release_after_close_=false;if(page>=0&&page<6) navigate(page);showNormal();ShowWindow(reinterpret_cast<HWND>(winId()),SW_RESTORE);raise();activateWindow();refresh_.start();refresh_state(); }
    uintptr_t preview_host() { return uintptr_t(preview_->host->winId()); }
    void show_notes() { navigate(3);auto page=notes_page();tools_->addWidget(page);tools_->setCurrentWidget(page); }
    void refresh_state() {
        if(rebuilding_) return;auto old=state;api.state(&state);if(state.english!=rendered_language_) { build();style();return; }if(state.dark!=old.dark) { style();for(int n=0;n<6;++n) nav_[n]->setIcon(icon(n,!state.dark));theme_->setIcon(icon(6,!state.dark));refresh_github_icon(); }
        observe_wallpaper();if(pointer_settings_&&page_==1)pointer_settings_->refresh();update_context();importDetails_->setVisible(page_==0&&plus::backend()&&plus::backend()->import_report(-1,nullptr,0)>0);if(online_) online_->refresh(state);for(auto const& pair:fields_) { int id=pair.first;auto control=pair.second;if(!control->isVisibleTo(this))continue;UiSetting d{};if(!api.setting(id,&d)) continue;control->setEnabled(!d.disabled);if(d.kind==1&&id!=8){auto combo=static_cast<QComboBox*>(control);if(!combo->view()->isVisible())sync_combo(combo,d);values_[id]=d.value;continue;}if(pending_.contains(id)&&pending_[id]->isActive()) continue;if(values_.contains(id)&&values_[id]==d.value) continue;QSignalBlocker block(control);if(id==8)d.kind=2;if(d.kind==0) static_cast<QCheckBox*>(control)->setChecked(d.value);else if(d.kind==1) { auto combo=static_cast<QComboBox*>(control);combo->setCurrentIndex(combo->findData(d.value)); }else if(d.kind==2) { auto slider=qobject_cast<QSlider*>(control->property("slider").value<QObject*>());if(slider) { QSignalBlocker b(slider);slider->setValue(d.value);if(auto label=qobject_cast<QLabel*>(control->property("valueLabel").value<QObject*>())) label->setText(setting_value(id,d.value)); } }else if(d.kind==3) set_color(static_cast<QPushButton*>(control),d.value);else if(d.kind==5) static_cast<QKeySequenceEdit*>(control)->setKeySequence(sequence(d.value));values_[id]=d.value; }
        if(page_==0)for(auto pair:{std::pair{fit_,0},std::pair{monitor_,1}}) { UiSetting d{};api.setting(pair.second,&d);sync_combo(pair.first,d); }
        if(thumbnail_revision_!=state.thumbnail_revision){thumbnail_revision_=state.thumbnail_revision;if(local_grid_)local_grid_->thumbnails_changed();if(selected_>=0&&selected_<items_.size()&&items_[selected_].kind!=0&&preview_->host->isHidden()&&api.thumbnail){auto image=bitmap(api.thumbnail(selected_));if(!image.isNull()){preview_->image=image;preview_->update();}}}
        if(revision_!=state.library_revision||items_.size()!=state.count) { QString prior=selected_>=0&&selected_<items_.size()?items_[selected_].path:QString{};revision_=state.library_revision;items_.clear();auto names=plus::read()["wallpaperNames"].toObject();
            for(int n=0;n<state.count;++n) { UiItem item{};if(api.item(n,&item)){
                auto entry=LocalWallpaper::from(item,n);entry.title=plus::displayName(entry,names);items_.push_back(entry);
            }}int target=items_.isEmpty()?-1:std::clamp(state.selected,0,int(items_.size())-1);bool changed=target<0||prior!=items_[target].path;selected_=target;cards();if(changed&&target>=0&&selected_==target) select(target);else if(target<0) { ++image_generation_;if(local_visible())api.preview(-1,0);preview_->host->hide();preview_->play->hide();preview_->image={};preview_->title.clear();preview_->update();item_title_->clear();meta_->clear();apply_wallpaper_->setProperty("metadataPending",false);apply_wallpaper_->setEnabled(false);apply_wallpaper_->setToolTip({}); } }else if(state.selected!=selected_&&local_grid_->contains_index(state.selected))select(state.selected);
    }
    void closeEvent(QCloseEvent* event) override {
        event->ignore();
        if(!flush_pending())return;
        release_after_close_=true;refresh_.stop();hide();
        QTimer::singleShot(0,qApp,[self=QPointer<Main>(this)]{
            if(self&&main_window.get()==self.data()&&self->release_after_close_&&!self->isVisible())main_window.reset();
        });
    }
    void showEvent(QShowEvent*) override { resume_gif(); }
    void hideEvent(QHideEvent*) override { suspend_preview();refresh_.stop(); }
    void dragEnterEvent(QDragEnterEvent* e) override { if(e->mimeData()->hasUrls()) e->acceptProposedAction(); }
    void dropEvent(QDropEvent* e) override { for(auto const& url:e->mimeData()->urls()) if(url.isLocalFile()) api.import_file(w(url.toLocalFile())); }
};
std::unique_ptr<QApplication> application;std::unique_ptr<Main> main_window;
// Qt top-level windows can receive the session notification before the native
// controller. Route both through the same idempotent cleanup path, instead of
// letting Qt quit its event loop before desktop restoration has started.
class SessionEvents final:public QAbstractNativeEventFilter {
public:
    bool nativeEventFilter(QByteArray const&,void* raw,qintptr* result) override {
        auto message=static_cast<MSG*>(raw);
        if(message->message==WM_QUERYENDSESSION) {*result=api.session_end(-1);return true;}
        if(message->message==WM_ENDSESSION) {*result=api.session_end(message->wParam?1:0);return true;}
        return false;
    }
};
SessionEvents session_events;
int initialize(UiApi const* supplied,int visible) { if(!supplied||supplied->version!=LB_UI_ABI||supplied->size!=sizeof(UiApi)) return 0;api=*supplied;api.state(&state);qputenv("QT_QPA_PLATFORM_PLUGIN_PATH",QFile::encodeName(s(state.directory)+"/qt-plugins/platforms"));if(qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))qputenv("QT_QPA_PLATFORM","windows:fontengine=gdi");qInstallMessageHandler([](QtMsgType,QMessageLogContext const&,QString const& message){QFile log(s(state.data)+"/qt-ui.log");if(log.size()>=4*1024*1024){auto old=log.fileName()+".1";QFile::remove(old);QFile::rename(log.fileName(),old);}if(log.open(QIODevice::WriteOnly|QIODevice::Append)) { log.write(message.toUtf8());log.write("\n"); }});static int argc=1;static char name[]="LightBlockDesktop";static char* argv[]={name,nullptr};application=std::make_unique<QApplication>(argc,argv);application->setFont(QFont("Microsoft YaHei UI",9));application->setQuitOnLastWindowClosed(false);application->installNativeEventFilter(&session_events);application->setStyle("Fusion");application->addLibraryPath(s(state.directory)+"/qt-plugins");if(visible) { main_window=std::make_unique<Main>();main_window->show();ShowWindow(reinterpret_cast<HWND>(main_window->winId()),SW_RESTORE);QTimer::singleShot(1000,qApp,[]{updates().check();}); }return 1; }
int snapshots(wchar_t const* directory) { if(!main_window) main_window=std::make_unique<Main>();bool ok=main_window->snapshots(s(directory));QTimer::singleShot(0,qApp,[]{api.action(900);});return ok; }
int update_tests(wchar_t const* directory) { bool ok=UpdateService::tests(s(directory));QTimer::singleShot(0,qApp,[]{api.action(900);});return ok?1:0; }
int prepare_exit(int closing){if(!notes_flush_all())return 0;return !main_window||main_window->prepare_exit(closing!=0);}
void update_exit_failed(){if(main_window)main_window->cancel_exit();if(update_service)update_service->quit_failed();}
int run() { int code=application->exec();notes_shutdown(1);main_window.reset();update_service.reset();application.reset();return code; }
void show(int page) { if(!main_window) { api.state(&state);main_window=std::make_unique<Main>(); }main_window->show_page(page); }
void hide() {
    if(auto popup=QApplication::activePopupWidget()) popup->hide();
    if(!main_window) return;
    auto hwnd=HWND(main_window->winId());BOOL previous=FALSE,disabled=TRUE;
    DwmGetWindowAttribute(hwnd,DWMWA_TRANSITIONS_FORCEDISABLED,&previous,sizeof previous);
    DwmSetWindowAttribute(hwnd,DWMWA_TRANSITIONS_FORCEDISABLED,&disabled,sizeof disabled);
    main_window->hide();
    QTimer::singleShot(350,main_window.get(),[hwnd,previous]{if(IsWindow(hwnd))DwmSetWindowAttribute(hwnd,DWMWA_TRANSITIONS_FORCEDISABLED,&previous,sizeof previous);});
}
int forget_wallpaper(wchar_t const* path)try{return main_window&&path?main_window->forget_wallpaper(s(path)):0;}catch(...){return 0;}
int capture_hidden(){return (!main_window||!main_window->isVisible())&&!QApplication::activePopupWidget();}
uintptr_t preview_host() { return main_window?main_window->preview_host():0; }
void show_tool(int action) {if(!main_window){api.state(&state);main_window=std::make_unique<Main>();}main_window->show_tool_page(action);}
void show_launcher(){show_tool(702);}
void notes_manager() { if(!main_window) { api.state(&state);main_window=std::make_unique<Main>(); }main_window->show_notes();main_window->show_page(-1); }
}
extern "C" __declspec(dllexport) void LightBlockScheduleBackups(){
    auto schedule=[]{
        ui::OnlinePage::resume_saved_downloads();
        auto root=ui::s(ui::state.data);
        auto native=ui::plus::backend();
        bool canBackup=native&&ui::notes_flush_all()&&!native->flush_profile();
        if(!canBackup)ui::backup::backupState=-2;
        auto active=native?native->transfer_active:nullptr;
        (void)QtConcurrent::run([root,canBackup,active]{if(canBackup)ui::backup::daily(root);auto cfg=ui::plus::read(root);if(cfg["autoClean"].toInt(1))ui::plus::clean(root,cfg,0,active);});
    };
    QTimer::singleShot(45000,qApp,schedule);
    auto timer=new QTimer(qApp);QObject::connect(timer,&QTimer::timeout,qApp,schedule);timer->start(3600000);
}
extern "C" __declspec(dllexport) UiExports const* LightBlockUiExports() {
    static UiExports exports{LB_UI_ABI,sizeof(UiExports),ui::initialize,ui::run,ui::show,ui::hide,ui::preview_host,ui::note_open,ui::note_close,ui::notes_shutdown,ui::notes_manager,ui::snapshots,ui::show_launcher,ui::show_tool,ui::update_tests,ui::update_exit_failed,ui::prepare_exit,ui::capture_hidden,ui::forget_wallpaper};return &exports;
}
