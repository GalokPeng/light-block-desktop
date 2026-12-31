#include <bit>
#include <cmath>
#include "task_link.hpp"
#include "../src/plus_api.h"
#include <QtConcurrent>
#include "ui.hpp"
#include "note_limits.hpp"
#include "dialogs.hpp"
#include "../src/window_shape.hpp"
#include "../src/desktop_layer.hpp"
#include <map>
#include <QStringConverter>
extern "C" __declspec(dllexport) int LightBlockNotesV1(int,uintptr_t);
namespace ui {
QImage bitmap(uintptr_t);
namespace {
QString metadata(QString const& file) { return file+".ini"; }
constexpr qint64 note_limit=ui::noteBodyBytes;
QString read(QString const& file,bool* success=nullptr) {
    if(success) *success=false;QFile input(file);if(!input.open(QIODevice::ReadOnly)||input.size()>note_limit) return {};
    auto bytes=input.read(note_limit+1);if(bytes.size()>note_limit||input.error()!=QFile::NoError) return {};QStringDecoder decode(QStringDecoder::Utf8);QString text=decode(bytes);if(decode.hasError()) return {};if(success) *success=true;return text;
}
bool write(QString const& file,QString const& body) { auto bytes=body.toUtf8();if(bytes.size()>note_limit||QFileInfo(file).size()>note_limit) return false;QSaveFile output(file);return output.open(QIODevice::WriteOnly)&&output.write(bytes)==bytes.size()&&output.commit(); }
QString save_error() { return ui::tr("保存失败或内容超过 1 MiB。文字仍保留在编辑区，请缩短内容或检查目录权限。","Save failed or text exceeds 1 MiB. Your text remains in the editor; shorten it or check folder permissions."); }
#include "note_store.inc"
#include "note_preferences.inc"
#include "note_background.inc"
QColor note_color(QString const& file) { QSettings meta(metadata(file),QSettings::IniFormat);return color(meta.value("note/color",rgb(notePrefs().tint)).toInt()); }
#include "note_reminders.inc"
#include "note_editor.inc"
class Note;
std::map<QString,Note*> pins;
bool preserving{},pinsHidden{};
bool removeNote(QString file,bool restore=false);
void togglePins();
void arrangePins();
void refreshPin(QString file);
void followNote(QString file);
void updateTitle(QString file,QString title);
QString pendingTitle(QString file);
#include "note_desktop.inc"
    QJsonObject qa(QString const& directory) {
        QJsonObject result;resize(420,300);resizeEvent(nullptr);ensurePolished();
        RECT bounds{};GetWindowRect(reinterpret_cast<HWND>(winId()),&bounds);LONG cx=(bounds.left+bounds.right)/2,cy=(bounds.top+bounds.bottom)/2;
        struct Hit { LONG x,y;int expected; };Hit zones[]={{bounds.left+2,bounds.top+2,HTTOPLEFT},{cx,bounds.top+2,HTTOP},{bounds.right-2,bounds.top+2,HTTOPRIGHT},{bounds.right-2,cy,HTRIGHT},{bounds.right-2,bounds.bottom-2,HTBOTTOMRIGHT},{cx,bounds.bottom-2,HTBOTTOM},{bounds.left+2,bounds.bottom-2,HTBOTTOMLEFT},{bounds.left+2,cy,HTLEFT}};
        WINDOWPOS initial{reinterpret_cast<HWND>(winId()),HWND_TOP,0,0,0,0,SWP_SHOWWINDOW|SWP_NOZORDER};MSG showing{};showing.hwnd=initial.hwnd;showing.message=WM_WINDOWPOSCHANGING;showing.lParam=reinterpret_cast<LPARAM>(&initial);qintptr unused{};nativeEvent({},&showing,&unused);result["first_show_desktop_layer"]=(initial.flags&SWP_NOACTIVATE)&&!(initial.flags&SWP_NOZORDER)&&initial.hwndInsertAfter==lb::desktop_layer::anchor(initial.hwnd,lb::desktop_layer::host());
        bool hit=true;for(auto const& zone:zones) { MSG message{};message.hwnd=reinterpret_cast<HWND>(winId());message.message=WM_NCHITTEST;message.lParam=MAKELPARAM(zone.x,zone.y);qintptr actual{};hit=hit&&nativeEvent({},&message,&actual)&&actual==zone.expected; }result["eight_resize_edges"]=hit;result["excluded_from_taskbar_coverage"]=lb::desktop_layer::is_surface(reinterpret_cast<HWND>(winId()));
        QString content;for(int n=0;n<120;++n) content+=QString::fromUtf8("第 %1 行 · C++ 桌面便签与滚动测试\n").arg(n+1);body_->setPlainText(content);body_->moveCursor(QTextCursor::End);qApp->processEvents();auto scroll=body_->verticalScrollBar();scroll->setValue(scroll->maximum());result["hidden_scrollbar_long_content"]=scroll->maximum()>0&&scroll->value()==scroll->maximum()&&body_->verticalScrollBarPolicy()==Qt::ScrollBarAlwaysOff;
        QTextEdit second;second.setDocument(document(file_));QTextCursor cursor(second.document());cursor.movePosition(QTextCursor::End);cursor.insertText(QString::fromUtf8("同步编辑 · shared document"));bool shared=body_->toPlainText()==second.toPlainText();result["shared_document"]=shared;
        bool stored=save()&&read(file_)==body_->toPlainText();result["unicode_body_roundtrip"]=stored;QSettings meta(metadata(file_),QSettings::IniFormat);result["resize_persistence"]=meta.value("note/width").toInt()==420&&meta.value("note/height").toInt()==300;
        QImage frame(size(),QImage::Format_ARGB32);frame.fill(Qt::transparent);render(&frame);result["rendered"]=frame.save(directory+"/cpp-desktop-note.png");result["transparent_corner_pixels"]=qAlpha(frame.pixel(0,0))==0&&qAlpha(frame.pixel(frame.width()-1,0))==0&&qAlpha(frame.pixel(0,frame.height()-1))==0&&qAlpha(frame.pixel(frame.width()-1,frame.height()-1))==0;save_.stop();
        auto stamp=QFileInfo(file_).lastModified();auto versions=sidecars(file_,".rev-*");
        move(pos()+QPoint(3,4));geometryDirty_=true;
        result["geometry_skips_body"]=save()&&QFileInfo(file_).lastModified()==stamp&&versions==sidecars(file_,".rev-*");
        auto normal=size();fold(true);bool small=height()==46&&body_->isHidden();
        fold(false);result["fold_roundtrip"]=small&&size()==normal;
        setLock(true);bool lock=body_->isReadOnly()&&!close_->isEnabled()&&!pin_->isEnabled();
        setLock(false);result["lock_roundtrip"]=lock&&!body_->isReadOnly()&&close_->isEnabled();
        opacity_=51;appearance_=1;scheme();geometryDirty_=true;save();
        result["independent_background_alpha"]=windowOpacity()==1.&&QSettings(metadata(file_),QSettings::IniFormat).value("note/opacity").toInt()==51;
        auto previous=fontSize_;body_->zoom(1);result["body_font_wheel"]=fontSize_==previous+1;body_->zoom(-1);
        auto oldTitle=storedTitle(file_);
        titleEdit_->setText("qa");editTitle();titleEdit_->setText(ui::tr("工作安排","Work plan"));commitTitle();
        bool revision=false;
        for(auto name:sidecars(file_,".rev-*"))if(loadObject(QFileInfo(file_).dir().filePath(name))["title"].toString()==oldTitle)revision=true;
        result["desktop_title_revision"]=revision&&storedTitle(file_)==ui::tr("工作安排","Work plan");
        result["inline_title"]=storedTitle(file_)==ui::tr("工作安排","Work plan");
        appearance_=0;opacity_=93;scheme();body_->setPlainText(ui::tr("☑ 确认设计稿\n☐ 检查高缩放下的便签\n☐ 整理演示材料\n\n周五 15:30 · 团队评审","☑ Check design\n☐ Check scaling\n☐ Prepare demo"));
        body_->moveCursor(QTextCursor::Start);body_->highlight();overview();feedback_.clear();layoutBody();
        qApp->processEvents();
        auto capture=[&](QString name){
            QImage view(size()*devicePixelRatioF(),QImage::Format_ARGB32_Premultiplied);
            view.setDevicePixelRatio(devicePixelRatioF());view.fill(Qt::transparent);render(&view);
            return view.save(directory+"/notes-"+name+".png");
        };
        hovered_=false;updateChrome();
        result["idle_title_body_only"]=quiet_&&menu_->isHidden()&&status_->isHidden()&&close_->isHidden()&&add_->isHidden()&&!body_->isHidden();
        bool examples=capture("desk");hovered_=true;updateChrome();
        editTitle();titleEdit_->setText("Typing");geometryDirty_=true;save(false);
        result["title_survives_auto_save"]=!titleEdit_->isHidden()&&titleEdit_->text()=="Typing";
        QKeyEvent esc(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(titleEdit_,&esc);
        result["title_escape_cancels"]=titleEdit_->isHidden()&&storedTitle(file_)==ui::tr("工作安排","Work plan");
        fold(true);examples=examples&&capture("folded");fold(false);
        body_->editing(true);layoutBody();
        result["editing_toolbar"]=bar_&&!bar_->isHidden()&&!body_->geometry().intersects(bar_->geometry());
        result["examples"]=examples&&capture("editing");
        hovered_=false;editing_=false;updateChrome();layoutBody();
        auto image=directory+"/fixture-landscape.png";QImage pattern(960,420,QImage::Format_RGB32);
        {QPainter p(&pattern);QLinearGradient sky(0,0,950,350);sky.setColorAt(0,QColor("#21486c"));sky.setColorAt(.75,QColor("#ea9062"));sky.setColorAt(1,QColor("#f6dc90"));
            p.fillRect(pattern.rect(),sky);p.setPen(Qt::NoPen);p.setBrush(QColor("#fff0b8"));p.drawEllipse(584,91,92,92);
            p.setBrush(QColor("#215065"));p.drawPolygon(QPolygon{{0,190},{230,270},{440,195},{565,291},{690,229},{825,288},{960,200},{960,420},{0,420}});
            p.setBrush(QColor("#10384a"));p.drawEllipse(-60,300,1100,230);}
        auto path=backgroundFile(file_);
        bool ok=pattern.save(image)&&storeBytes(path,encodeBackground(image));
        loadBackground();QElapsedTimer timeout;timeout.start();
        while(background_.isNull()&&timeout.elapsed()<4000)qApp->processEvents(QEventLoop::AllEvents,30);
        result["background_load_crop_render"]=ok&&!background_.isNull()&&capture("background");
        auto original=background_;
        auto oldShade=shade_;
        QImage flat(32,32,QImage::Format_RGB32);
        flat.fill(Qt::white);shade_=20;photoChanged(flat);
        bool bright=darkInk_&&capture("light-photo");
        flat.fill(Qt::black);photoChanged(flat);
        result["photo_ink_adapts_without_modifying_text"]=bright&&!darkInk_;
        shade_=oldShade;photoChanged(original);
        shade_=64;geometryDirty_=true;save();
        result["background_shade_saved"]=QSettings(metadata(file_),QSettings::IniFormat).value("note/backgroundShade").toInt()==64;
        result["remove_background_preserves_source"]=clearBackground(this,file_)&&QFileInfo::exists(image)&&!QFileInfo::exists(path);
        save_.stop();draft_.stop();return result;
    }
    void closeEvent(QCloseEvent* e) override { if(!save()) { e->ignore();return; }QSettings meta(metadata(file_),QSettings::IniFormat);if(!preserving){meta.setValue("note/pinned",0);meta.setValue("note/onTop",0);}meta.sync();if(meta.status()!=QSettings::NoError) { setToolTip(ui::tr("保存失败，便签仍保留在桌面。","Save failed. The note remains on your desktop."));e->ignore();return; }pins.erase(file_);setAttribute(Qt::WA_DeleteOnClose);e->accept();notes_refresh_page(); }
};
class NoteCheck final:public QCheckBox {
public:
    using QCheckBox::QCheckBox;
protected:
    void paintEvent(QPaintEvent* e) override {
        QCheckBox::paintEvent(e);
        QStyleOptionButton option;initStyleOption(&option);
        auto box=QRectF(style()->subElementRect(QStyle::SE_CheckBoxIndicator,&option,this)).adjusted(.8,.8,-.8,-.8);
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);if(!isEnabled())p.setOpacity(.55);
        auto ink=QColor(state.dark?"#97dbc6":"#176c5a");
        p.setPen(QPen(isChecked()||underMouse()?ink:QColor("#839e9b"),1.3));
        p.setBrush(isChecked()?ink:QColor(state.dark?"#17222c":"#ffffff"));p.drawRoundedRect(box,4,4);
        if(isChecked()){
            p.setPen(QPen(QColor(state.dark?"#14352d":"white"),1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            auto mid=box.center();
            p.drawPolyline(QPolygonF{mid+QPointF(-4,0),mid+QPointF(-1,3),mid+QPointF(4,-3)});
        }
    }
};
class NotesRoot final:public QWidget {
    QListWidget* list_{};QTextEdit* body_{};int theme_{-1};
    void refresh_theme(){if(!list_||!body_||theme_==state.dark)return;theme_=state.dark;
        const auto dark=bool(state.dark);
        setStyleSheet(themedSheet(QString(
            "QWidget#notesManager {color:%1;}"
            "QFrame#noteCard {background:%2;border:1px solid %3;border-radius:14px;}"
            "QFrame#noteFormat {background:%4;border:0;border-radius:7px;}"
            "QWidget#notesManager QPushButton, QWidget#notesManager QComboBox, QWidget#notesManager QDateTimeEdit, QWidget#notesManager QSpinBox, QWidget#notesManager QLineEdit {background:%4; color:%1; border:1px solid %3; border-radius:7px; min-height:22px; padding:4px 8px;}"
            "QWidget#notesManager QPushButton:hover {background:%5;}"
            "QWidget#notesManager QPushButton#primary {background:%6;color:#132b24;border:0;font-weight:600;}"
            "QWidget#notesManager QLineEdit:focus {border:1px solid #539f8c;}"
            "QWidget#notesManager QCheckBox {spacing:6px;color:%1;}"
            "QWidget#notesManager QCheckBox::indicator {width:16px;height:16px;background:transparent;border:none;}"
            "QWidget#notesManager QCheckBox:disabled,QWidget#notesManager QComboBox:disabled,QWidget#notesManager QDateTimeEdit:disabled,QWidget#notesManager QPushButton:disabled {color:%7;}"
            "QWidget#notesManager QToolButton {color:%1;border:0;background:transparent;border-radius:5px;padding:0;}"
            "QWidget#notesManager QToolButton:hover,QWidget#notesManager QToolButton:checked {background:%5;}"
            "QWidget#notesManager QLabel {color:%1;}"
            "QWidget#notesManager QLabel#muted {color:%7;font-size:12px;}"
            "QWidget#notesManager QLabel#section {font-size:18px;font-weight:600;}"
            "QWidget#notesManager QLabel#noteStats {font-size:12px;color:%7;}"
        ).arg(dark?"#e3eaf0":"#253a42",dark?"#192330":"#ffffff",dark?"#334151":"#d3e1dd",
              dark?"#202e3d":"#f2f6f5",dark?"#34574f":"#cfece1","#a6e4ca",dark?"#99aebf":"#54736a")));
        list_->setStyleSheet(state.dark?"QListWidget {color:#e3eaf0;selection-color:#ffffff;background:#192330;border:0;border-radius:10px;outline:0;} QListWidget::item {padding:12px;} QListWidget::item:selected {background:#345347;color:#ffffff;}":"QListWidget {color:#253a42;selection-color:#173e36;background:#edf2f2;border:0;border-radius:10px;outline:0;} QListWidget::item {padding:12px;} QListWidget::item:selected {background:#cce8db;color:#173e36;}");
        body_->setStyleSheet(state.dark?"QTextEdit {background:#141e29;color:#edf4f8;border:1px solid #344253;border-radius:9px;padding:11px;font-size:15px;}":"QTextEdit {background:#fbfdfc;color:#253a42;border:1px solid #d8e3de;border-radius:9px;padding:11px;font-size:15px;}");
    }
public:
    void accentChanged(){theme_=-1;refresh_theme();}
    explicit NotesRoot(QWidget* parent):QWidget(parent){}
    void attach(QListWidget* list,QTextEdit* body){list_=list;body_=body;refresh_theme();}
protected:
    bool event(QEvent* event)override{bool handled=QWidget::event(event);if(event->type()==QEvent::PaletteChange||event->type()==QEvent::ApplicationPaletteChange)refresh_theme();return handled;}
};
struct IndexedNote {
    QString title,content,summary,category;bool deleted{},pinned{};qint64 due{};
    qint64 modified{},metaTime{},bytes{};
    int tint{};bool done{},archived{},cached{};
};
struct NoteIndex {QHash<QString,IndexedNote> items;QStringList hits;int reads{};};
NoteIndex scanNotes(QString root,QString query,int filter,QHash<QString,IndexedNote> prior);
struct Page {
    QHash<QString,IndexedNote> index;
    QString focusNext;
    QTimer* debounce{};
    quint64 epoch{};bool scanning{},rerun{};
    QPointer<QWidget> window;QListWidget* list{};QLineEdit *query{},*title{};NoteEdit* body{};
    QLabel* count{};QPushButton *remove{},*recover{},*versions{},*manage{};
    QComboBox *category{},*repeat{};QSpinBox* interval{};QFrame* formatting{};Gallery* gallery{};
    QTimer* draftTimer{};QWidget* assistant{};bool trashed{};
    QComboBox *filter{},*colors{};QCheckBox *done{},*pinned{},*has_due{};QDateTimeEdit* due{};
    QPushButton *palette{},*archive{};QLabel* status{};QTimer* save{};QString selected;bool loading{},dirty{},fixture{};
} page;
// The editor and a pinned note can share one document. Keep it (and its undo
// stack) until the final editor lets go. Never evict a failed/dirty save.
#include "note_actions.inc"
void release_idle_documents(){
    for(auto it=documents.begin();it!=documents.end();){
        auto doc=it->second.data();
        if(doc&&(doc->isModified()||pendingImages.contains(it->first)||pins.contains(it->first)||
            (page.window&&page.body&&page.body->document()==doc))){++it;continue;}
        it=documents.erase(it);
        if(doc)doc->deleteLater();
    }
}
QIcon note_swatch(QColor color) {QPixmap image(32,32);image.fill(Qt::transparent);QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);p.setPen(QColor("#83969e"));p.setBrush(color);p.drawRoundedRect(QRectF(2,2,28,28),6,6);p.end();image.setDevicePixelRatio(2);return QIcon(image);}
void select_note_color(int value) {
    QSignalBlocker block(page.colors);int index=page.colors->findData(value);
    if(index<0){index=4;if(page.colors->count()==4)page.colors->addItem({},value);page.colors->setItemText(index,ui::tr("自定义","Custom"));page.colors->setItemData(index,value);page.colors->setItemIcon(index,note_swatch(color(value)));}
    page.colors->setCurrentIndex(index);auto name=color(value).name().toUpper();page.colors->setToolTip(name);page.colors->setItemData(index,name,Qt::ToolTipRole);page.palette->setToolTip(name);page.palette->setIcon(note_swatch(color(value)));
}
void refresh_options() {
    bool selected=!page.selected.isEmpty();page.loading=true;
    std::unique_ptr<QSettings> meta;if(selected)meta=std::make_unique<QSettings>(metadata(page.selected),QSettings::IniFormat);
    // Filter results are asynchronous. Use the selected record for destructive actions.
    page.trashed=selected?meta->value("note/deleted").toBool():page.filter->currentData().toInt()==-3;
    page.remove->setEnabled(selected);page.remove->setText(page.trashed?ui::tr("永久删除","Delete forever"):ui::tr("删除","Delete"));
    page.archive->setEnabled(selected);page.versions->setEnabled(selected&&!page.trashed);
    page.formatting->setEnabled(selected&&!page.trashed);page.body->setReadOnly(page.trashed||!selected);
    page.gallery->load(page.selected);page.gallery->setLocked(page.trashed);
    page.assistant->setEnabled(selected&&!page.trashed);
    page.body->findText(page.query->text());
    for(auto control:std::initializer_list<QWidget*>{page.title,page.colors,page.done,page.pinned,page.has_due,page.palette})control->setEnabled(selected&&!page.trashed);
    page.body->setEnabled(selected);
    if(!selected)page.body->setPlaceholderText(page.query->text().isEmpty()?ui::tr("此分类暂无便签","No notes in this view"):ui::tr("没有匹配结果 · 请换个关键词","No matches · try another search"));
    else page.body->setPlaceholderText(ui::tr("记录想法，粘贴图片，或按 Ctrl + Enter 新建待办…","Write, paste an image or use Ctrl + Enter for tasks…"));
    bool archived=selected&&meta->value("note/archived").toBool();
    page.pinned->setEnabled(selected&&!page.trashed&&!archived);
    page.pinned->setToolTip(archived?ui::tr("请先还原归档便签","Restore the archived note first"):QString());
    page.done->setChecked(selected&&meta->value("note/done",0).toBool());page.pinned->setChecked(selected&&meta->value("note/pinned",0).toBool());
    auto stamp=selected?meta->value("note/due",0).toULongLong():0;page.has_due->setChecked(stamp>116444736000000000ULL);page.due->setEnabled(selected&&page.has_due->isChecked());
    page.due->setDateTime(stamp>116444736000000000ULL?QDateTime::fromMSecsSinceEpoch(qint64((stamp-116444736000000000ULL)/10000)):QDateTime::currentDateTime().addSecs(3600));
    select_note_color(selected?meta->value("note/color",rgb(QColor("#a6e4ca"))).toInt():rgb(QColor("#a6e4ca")));
    page.repeat->setCurrentIndex(selected?std::clamp(meta->value("note/repeat").toInt(),0,5):0);
    page.interval->setValue(selected?std::clamp(meta->value("note/interval",1).toInt(),1,365):1);
    page.interval->setVisible(page.repeat->currentIndex()==5);
    for(QWidget* control:std::initializer_list<QWidget*>{page.repeat,page.interval,page.due})control->setEnabled(selected&&!page.trashed&&page.has_due->isChecked());
    page.archive->setText(page.trashed?ui::tr("还原","Restore"):selected&&meta->value("note/archived",0).toBool()?ui::tr("还原便签","Restore note"):ui::tr("归档便签","Archive note"));page.loading=false;
}
bool save_page() {
    if(!page.window||page.loading||page.selected.isEmpty()) return true;
    page.save->stop();if(page.draftTimer)page.draftTimer->stop();
    if(!page.dirty&&!page.body->document()->isModified())return true;
    if(page.trashed||!persist(page.selected,page.body->document(),page.title->text())){
        page.status->setText(ui::tr("未保存 · 请检查文件冲突、权限或 1 MiB 限制。已保留编辑内容。","Unsaved · check conflicts, permissions or 1 MiB limit. Editor retained."));return false;
    }
    syncTasks(page.selected,page.body->document());
    {QSignalBlocker guard(page.done);page.done->setChecked(QSettings(metadata(page.selected),QSettings::IniFormat).value("note/done").toBool());}
    page.status->setText(ui::tr("已保存到本机","Saved locally"));
    page.index.remove(page.selected);
    page.body->document()->setModified(false);page.dirty=false;if(auto pin=pins.find(page.selected);pin!=pins.end()) pin->second->reload();return true;
}
void list_notes();
bool set_metadata(QString const& key,QVariant value,bool notify=true) {
    if(page.selected.isEmpty()||!save_page())return false;
    QSettings meta(metadata(page.selected),QSettings::IniFormat);meta.setValue(key,value);meta.sync();
    if(meta.status()!=QSettings::NoError){page.status->setText(ui::tr("设置保存失败，便签内容仍保留。","Settings could not be saved. Your note text is preserved."));refresh_options();return false;}
    if(auto pin=pins.find(page.selected);pin!=pins.end())pin->second->reload();
    page.index.remove(page.selected);
    if(!page.fixture&&(key=="note/done"||key=="note/archived")&&value.toBool())task_link::stop(page.selected);
    if(notify&&!page.fixture)scheduleNote(page.selected);return true;
}
bool set_pinned(bool enabled) {
    if(page.loading||page.selected.isEmpty()||!save_page())return false;auto path=page.selected;
    QSettings meta(metadata(path),QSettings::IniFormat);
    if(meta.value("note/deleted").toBool()||(enabled&&meta.value("note/archived").toBool()))return false;
    if(page.fixture)return set_metadata("note/pinned",int(enabled),false);
    if(enabled){
        note_open(w(path),0);
        if(!pins.contains(path)){page.status->setText(save_error());refresh_options();return false;}
    }
    else {if(pins.contains(path)){note_close(w(path));if(pins.contains(path)){page.status->setText(save_error());refresh_options();return false;}}if(!set_metadata("note/pinned",0,false))return false;}
    scheduleNote(path);refresh_options();return true;
}
void save_due() {
    if(page.loading||page.trashed||page.selected.isEmpty()||!save_page())return;
    auto due=page.due->dateTime();bool enabled=page.has_due->isChecked();
    QSettings m(metadata(page.selected),QSettings::IniFormat);
    m.setValue("note/due",QString::number(enabled?quint64(due.toMSecsSinceEpoch())*10000+epochOffset:0));
    m.setValue("note/repeat",page.repeat->currentIndex());m.setValue("note/interval",page.interval->value());
    m.setValue("note/monthDay",due.date().day());m.setValue("note/notified",0);m.sync();
    if(m.status()!=QSettings::NoError){page.status->setText(save_error());return;}
    page.index.remove(page.selected);scheduleNote(page.selected);refresh_options();
    if(auto pin=pins.find(page.selected);pin!=pins.end())pin->second->reload();
}
void checklist(){
    if(page.selected.isEmpty()||!save_page())return;
    auto path=page.selected,original=page.body->toPlainText();auto lines=original.split('\n');
    QDialog dialog(page.window);if(page.fixture)dialog.setAttribute(Qt::WA_DontShowOnScreen);dialog.setWindowTitle(ui::tr("待办清单","Checklist"));dialog.resize(460,360);
    QVBoxLayout layout(&dialog);QListWidget list;layout.addWidget(&list,1);
    auto append=[&](QString text,bool checked,int line){
        auto item=new QListWidgetItem(text,&list);item->setCheckState(checked?Qt::Checked:Qt::Unchecked);item->setData(Qt::UserRole,line);
        item->setFlags(item->flags()|Qt::ItemIsEditable);
    };
    for(int i=0;i<lines.size();++i){auto l=lines[i];if(l.startsWith("☐ ")||l.startsWith("☑ "))append(l.mid(2),l.startsWith("☑ "),i);}
    QLineEdit entry;entry.setPlaceholderText(ui::tr("填写待办，按回车继续添加","Type a task and press Enter"));layout.addWidget(&entry);
    auto add=[&]{if(!entry.text().trimmed().isEmpty()){append(entry.text().trimmed(),false,-1);entry.clear();}};
    QObject::connect(&entry,&QLineEdit::returnPressed,&dialog,add);
    QDialogButtonBox buttons(QDialogButtonBox::Save|QDialogButtonBox::Cancel);layout.addWidget(&buttons);
    for(auto b:buttons.buttons())if(auto p=qobject_cast<QPushButton*>(b))p->setAutoDefault(false);
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted||!page.window||path!=page.selected)return;
    if(original!=page.body->toPlainText()){page.status->setText(ui::tr("便签有新修改，请重新打开清单。","The note changed. Reopen the checklist."));return;}
    add();if(!list.count())return;bool all=true;if(original.isEmpty())lines.clear();
    for(int i=0;i<list.count();++i){
        auto item=list.item(i);int line=item->data(Qt::UserRole).toInt();bool checked=item->checkState()==Qt::Checked;
        all&=checked;auto text=QString(checked?"☑ ":"☐ ")+item->text();
        if(line<0)lines.append(text);else lines[line]=text;
    }
    // Edit only affected blocks so formatting and undo survive checklist changes.
    auto doc=page.body->document();QTextCursor c(doc);c.beginEditBlock();
    for(int i=0;i<lines.size();i++){
        auto b=doc->findBlockByNumber(i);
        if(!b.isValid()){c.movePosition(QTextCursor::End);c.insertBlock();c.insertText(lines[i]);continue;}
        auto old=b.text();if(old==lines[i])continue;
        c.setPosition(b.position());
        c.setPosition(b.position()+(old.mid(1)==lines[i].mid(1)?1:old.size()),QTextCursor::KeepAnchor);
        c.insertText(old.mid(1)==lines[i].mid(1)?lines[i].left(1):lines[i]);
    }
    c.endEditBlock();if(save_page()){page.done->setChecked(all);list_notes();}
}
void taskControls(QVBoxLayout* layout,QWidget* root){
    page.assistant=new QWidget;auto row=new QHBoxLayout(page.assistant);row->setContentsMargins(0,0,0,0);layout->addWidget(page.assistant);
    row->addWidget(button(ui::tr("待办清单","Checklist"),checklist));
    auto clock=button(ui::tr("开始专注","Start focus"),[]{
        auto file=page.selected;auto f=task_link::service();UiFocusState now{};
        if(file.isEmpty()||!f||!f->read(&now)||!save_page())return;
        if(now.stage){task_link::stop(file);return;}
        bool ok=false;auto minutes=QInputDialog::getInt(page.window,ui::tr("任务专注","Task focus"),ui::tr("分钟","Minutes"),std::clamp(now.minutes,1,180),1,180,1,&ok);
        if(ok&&page.window&&page.selected==file&&!task_link::start(file,minutes))page.status->setText(ui::tr("计时未能启动","Could not start timer"));
    });
    row->addWidget(clock);
    row->addWidget(button(ui::tr("稍后提醒 ▾","Remind later ▾"),[]{
        if(page.selected.isEmpty())return;auto file=page.selected;QMenu menu;
        for(int n:{10,30,60,1440})menu.addAction(n==1440?ui::tr("明天此时","Tomorrow"):ui::tr("%1 分钟后","In %1 minutes").arg(n))->setData(n);
        auto mode=menu.exec(QCursor::pos());if(!mode||!page.window||page.selected!=file)return;
        {QSignalBlocker a(page.due),b(page.has_due);page.due->setDateTime(QDateTime::currentDateTime().addSecs(mode->data().toInt()*60));page.has_due->setChecked(true);}save_due();
    }));
    auto timer=new QTimer(root);
    QObject::connect(timer,&QTimer::timeout,root,[clock]{
        if(!page.window||!clock->isVisible()||page.fixture)return;
        auto f=task_link::service();UiFocusState now{};
        bool available=f&&f->read(&now);bool mine=now.stage==1&&!page.selected.isEmpty()&&QDir::fromNativeSeparators(task_link::linked(now))==QDir::fromNativeSeparators(page.selected);
        clock->setEnabled(available&&!page.selected.isEmpty()&&(mine||(!now.stage&&!page.done->isChecked())));
        clock->setText(mine?ui::tr("停止 · %1:%2","Stop · %1:%2").arg(now.seconds/60).arg(now.seconds%60,2,10,QChar('0')):
            now.stage?ui::tr("计时中","Timer busy"):ui::tr("开始专注","Start focus"));
    });timer->start(1000);
}
void select_item() {
    auto item=page.list->currentItem();if(!item) return;auto next=item->data(Qt::UserRole).toString();if(next==page.selected){refresh_options();return;}
    if(!safeBase(next))return;
    if(!documents.contains(next)&&!recoverDraft(next)){page.status->setText(ui::tr("草稿待恢复，请检查文件权限。","Draft pending. Check folder permissions."));return;}
    bool valid=false;auto content=read(next,&valid);
    if(!valid||!save_page()) { QSignalBlocker block(page.list);page.list->setCurrentRow(-1);for(int n=0;n<page.list->count();++n) if(page.list->item(n)->data(Qt::UserRole).toString()==page.selected) { page.list->setCurrentRow(n);break; }if(!valid) page.status->setText(ui::tr("便签超过 1 MiB 或无法读取，原文件已保留。","The note exceeds 1 MiB or cannot be read. The original file is preserved."));return; }
    page.loading=true;page.selected=next;page.dirty=false;QSettings meta(metadata(next),QSettings::IniFormat);page.title->setText(displayText(meta.value("note/title",content.section('\n',0,0)).toString()));page.body->setDocument(document(next));page.body->findText(page.query->text());
    page.status->setText(meta.value("note/deleted").toBool()?ui::tr("回收站保留 30 天 · 还原后可编辑","Trash · retained for 30 days. Restore to edit."):meta.value("note/recovered").toBool()?ui::tr("已找回上次草稿","Recovered draft"):ui::tr("本地自动保存","Autosave on this device"));
    release_idle_documents();page.loading=false;refresh_options();
}
bool matches_note_filter(bool archived,bool done,int filter) {return archived==(filter==-2)&&(filter<0||done==(filter==1));}
NoteIndex scanNotes(QString root,QString query,int filter,QHash<QString,IndexedNote> prior){
    NoteIndex result;qsizetype remaining=8*1024*1024; // 16 MiB UTF-16 body budget
    for(auto const& info:QDir(root).entryInfoList({"note-*.txt"},QDir::Files,QDir::Time)){
        if(info.isSymLink())continue;auto path=info.absoluteFilePath();auto metaPath=metadata(path);
        auto modified=info.lastModified().toMSecsSinceEpoch(),mtime=QFileInfo(metaPath).lastModified().toMSecsSinceEpoch();
        auto row=prior.value(path);
        if(!prior.contains(path)||row.modified!=modified||row.metaTime!=mtime||row.bytes!=info.size()||(!row.cached&&!query.isEmpty())){
            QSettings meta(metaPath,QSettings::IniFormat);
            row.content=read(path);++result.reads;row.cached=true;
            row.title=displayText(meta.value("note/title",row.content.section('\n',0,0)).toString().trimmed());
            row.summary=displayText(row.content.simplified().left(55));
            row.deleted=meta.value("note/deleted").toBool();row.pinned=meta.value("note/pinned").toBool();
            row.category=meta.value("note/category").toString().left(32);row.due=dueMs(meta);
            row.done=meta.value("note/done",0).toBool();row.archived=meta.value("note/archived",0).toBool();
            row.tint=meta.value("note/color",rgb(QColor("#a6e4ca"))).toInt();
            row.modified=modified;row.metaTime=mtime;row.bytes=info.size();
        }
        if((filter==-3?row.deleted:!row.deleted&&matches_note_filter(row.archived,row.done,filter))&&(query.isEmpty()||row.category.contains(query,Qt::CaseInsensitive)||row.title.contains(query,Qt::CaseInsensitive)||row.content.contains(query,Qt::CaseInsensitive)))result.hits<<path;
        if(row.content.size()>remaining){row.content=row.content.left(300);row.cached=false;}
        remaining-=std::min(remaining,row.content.size());
        result.items.insert(path,row);
    }
    return result;
}
void applyIndex(NoteIndex data){
    if(!page.window||page.dirty||page.body->document()->isModified())return;
    auto keepMany=page.focusNext.isEmpty()&&page.list->selectedItems().size()>1;
    auto keep=keepMany?selectedPaths():QStringList{};
    auto selected=page.focusNext.isEmpty()?page.selected:page.focusNext;page.focusNext.clear();
    QSignalBlocker block(page.list);auto scroll=page.list->verticalScrollBar()->value();
    QHash<QString,QListWidgetItem*> rows;
    for(int n=0;n<page.list->count();++n){auto item=page.list->item(n);rows.insert(item->data(Qt::UserRole).toString(),item);}
    int at=0;QListWidgetItem* current=nullptr;
    auto category=page.category->currentData().toString();
    QSet<QString> kinds;for(auto& record:data.items)if(!record.category.isEmpty()&&!record.deleted)kinds.insert(record.category);
    {QSignalBlocker silence(page.category);page.category->clear();page.category->addItem(ui::tr("全部分类","Categories"),QString());
    auto names=kinds.values();names.sort();for(auto const& k:names)page.category->addItem(k,k);
    if(!kinds.contains(category)||page.filter->currentData().toInt()==-3)category.clear();
    page.category->setCurrentIndex(std::max(0,page.category->findData(category)));}
    for(auto const& path:data.hits){
        if(!category.isEmpty()&&data.items.value(path).category!=category)continue;
        auto const row=data.items.value(path);auto item=rows.take(path);
        if(!item){item=new QListWidgetItem;item->setData(Qt::UserRole,path);page.list->insertItem(at,item);}
        else if(page.list->item(at)!=item){page.list->takeItem(page.list->row(item));page.list->insertItem(at,item);}
        auto title=row.title.isEmpty()?ui::tr("未命名便签","Untitled note"):row.title;
        auto text=(row.category.isEmpty()?QString():row.category+"  ·  ")+(row.done?ui::tr("已完成 · ","Done · "):QString{})+title+"\n"+row.summary;
        if(item->text()!=text)item->setText(text);
        if(item->data(Qt::UserRole+1)!=row.tint){item->setIcon(note_swatch(color(row.tint)));item->setData(Qt::UserRole+1,row.tint);}
        item->setToolTip(displayText(row.content.left(300)));if(path==selected)current=item;++at;
    }
    for(auto item:rows)delete item;
    page.index=std::move(data.items);
    page.count->setText(ui::tr("%1 条便签","%1 notes").arg(at));
    if(!at)page.status->setText(!page.query->text().isEmpty()?ui::tr("没有匹配的便签，试试其他关键词","No matches. Try a different search."):ui::tr("这里还没有便签","No notes here yet"));
    if(!current)current=page.list->item(0);
    if(current){
        page.list->setCurrentItem(current,QItemSelectionModel::ClearAndSelect);
        if(keepMany&&current->data(Qt::UserRole).toString()==selected){
            const QSet<QString> retained(keep.begin(),keep.end());
            for(int i=0;i<page.list->count();++i){
                auto row=page.list->item(i);
                if(retained.contains(row->data(Qt::UserRole).toString()))row->setSelected(true);
            }
        }
        select_item();
        if(selected==page.selected)page.list->verticalScrollBar()->setValue(scroll);
    }else if(!page.selected.isEmpty()||page.title->isEnabled())detachSelection();
    else refresh_options();
}
void list_notes(){
    if(changingBatch||!page.window||!save_page())return;
    auto stamp=++page.epoch;
    if(page.scanning){page.rerun=true;return;}
    auto root=notesRoot();
    auto q=page.query->text();auto filter=page.filter->currentData().toInt();
    if(!fixture_notes_root.isEmpty()){applyIndex(scanNotes(root,q,filter,page.index));return;}
    page.scanning=true;
    auto task=new QFutureWatcher<NoteIndex>(page.window);
    QObject::connect(task,&QFutureWatcher<NoteIndex>::finished,page.window,[task,stamp]{
        task->deleteLater();page.scanning=false;
        if(page.rerun){page.rerun=false;list_notes();return;}
        if(page.epoch==stamp)applyIndex(task->result());
    });
    task->setFuture(QtConcurrent::run(scanNotes,root,q,filter,page.index));
}
void refreshSavedRow(){
    if(!save_page())return;
    if(page.fixture||page.scanning||!page.query->text().isEmpty()||page.filter->currentIndex()!=0||page.category->currentIndex()!=0){list_notes();return;}
    auto item=page.list->currentItem();if(!item||item->data(Qt::UserRole).toString()!=page.selected)return;
    auto text=page.body->toPlainText(),title=page.title->text().trimmed();
    if(title.isEmpty())title=ui::tr("未命名便签","Untitled note");
    auto kind=QSettings(metadata(page.selected),QSettings::IniFormat).value("note/category").toString();
    item->setText((kind.isEmpty()?QString():kind+"  ·  ")+(page.done->isChecked()?ui::tr("已完成 · ","Done · "):QString{})+title+"\n"+displayText(text.simplified().left(55)));
    item->setToolTip(displayText(text.left(300)));
}
}
void desktop_layer(HWND window) {
    lb::desktop_layer::place(window,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOOWNERZORDER);
}
void note_open(wchar_t const* file,int activate) {
    // A desktop pin is never a request to raise the editor over the foreground app.

    QString path=noteKey(s(file));
    if(!safeBase(path)||(!documents.contains(path)&&!recoverDraft(path)))return;
    QSettings meta(metadata(path),QSettings::IniFormat);
    if(meta.value("note/deleted").toBool()||meta.value("note/archived").toBool())return;
    if(pinsHidden&&!restoreDesktopNotes)togglePins();
    if(auto found=pins.find(path);found!=pins.end()){
        found->second->reload();if(!pinsHidden)found->second->show();return;
    }
    if(!documents.contains(path)){
        bool readable=false;read(path,&readable);
        if(!readable){
            QMessageBox::warning(nullptr,ui::tr("无法打开便签","Cannot open note"),ui::tr("便签超过 1 MiB、编码无效或无法读取。原文件保持不变。","Note exceeds 1 MiB or cannot be read. Original preserved."));return;
        }
    }
    if(activate&&!meta.contains("note/color")&&!meta.contains("note/x")&&QFileInfo(path).size()==0)inheritBackground(path);
    auto note=new Note(path);pins[path]=note;
    if(!pinsHidden){
        note->show();
        // Present the newly pinned surface before flushing the metadata.
        if(!restoreDesktopNotes)note->repaint();
    }
    if(!meta.contains("note/color"))meta.setValue("note/color",rgb(notePrefs().tint));
    if(!meta.value("note/pinned").toBool()){
        meta.setValue("note/pinned",1);meta.sync();
        if(meta.status()!=QSettings::NoError)note->saveWarning();
    }
    if(!restoreDesktopNotes)notes_refresh_page();
}
void note_close(wchar_t const* file) { auto found=pins.find(noteKey(s(file)));if(found!=pins.end()) found->second->close(); }
int notes_shutdown(int preserve) { if(!save_page()||!pendingImages.isEmpty()||!pendingBackgrounds.isEmpty())return 0;restoreDesktopNotes=false;preserving=preserve!=0;auto copy=pins;for(auto const& pin:copy) pin.second->close();preserving=false;return pins.empty(); }
void refresh_notes() { for(auto const& pin:pins) pin.second->reload();notes_refresh_page(); }
bool finish_linked_note(QString const& file) {
    auto f=task_link::service();UiFocusState now{};
    if(!f||file.isEmpty()||!f->read(&now)||task_link::linked(now)!=file||!save_page())return false;
    auto path=noteKey(file);
    if(!safeBase(path)||!QFileInfo::exists(path))return false;
    QSettings meta(metadata(path),QSettings::IniFormat);
    if(meta.value("note/deleted").toBool()||meta.value("note/archived").toBool())return false;
    auto d=document(path);if(markTasks(d,true)&&!persist(path,d,pendingTitle(path)))return false;
    release_idle_documents();
    if(auto pin=pins.find(path);pin!=pins.end())pin->second->reload();
    meta.setValue("note/done",1);meta.sync();if(meta.status()!=QSettings::NoError)return false;
    task_link::stop(file);
    if(page.window){page.index.clear();notes_refresh_page();}
    scheduleNote(path);return true;
}
void notes_refresh_page() { if(page.window&&!changingBatch) list_notes(); }
bool notes_flush() { return save_page(); }
bool notes_flush_all() { if(!pendingImages.isEmpty()||!pendingBackgrounds.isEmpty())return false;bool ok=save_page();for(auto const& pin:pins) ok=pin.second->save()&&ok;return ok; }
bool notes_ui_tests(QString const& directory) {
    if(!QDir().mkpath(directory)) return false;
    // Test the real controls against isolated files; never pin windows or notify the engine.
    struct PageRestore {
        Page previous;QString previous_root;bool timer_active{};
        ~PageRestore(){if(page.window&&page.window!=previous.window)delete page.window.data();page=previous;fixture_notes_root=previous_root;if(timer_active&&page.window)page.save->start();}
    } restore{page,fixture_notes_root,page.window&&page.save->isActive()};
    if(page.window)page.save->stop();page=Page{};fixture_notes_root=QDir(directory).absolutePath()+"/manager";QDir().mkpath(fixture_notes_root);
    QString fixture=directory+"/note-ui-fixture.txt";if(!write(fixture,QString::fromUtf8("便签测试"))) return false;
    Note note(fixture);auto report=note.qa(directory);
    // A metadata write failure must leave the editor alive with its text.
    QString blocked=directory+"/note-ui-blocked.txt";write(blocked,QString::fromUtf8("请保留这条内容"));QDir().mkpath(metadata(blocked));Note unsaved(blocked);QCloseEvent close;unsaved.closeEvent(&close);report["failed_metadata_save_retains_note"]=!close.isAccepted();
    QString boundary=directory+"/note-ui-boundary.txt";bool exact=write(boundary,QString(note_limit,QChar('a'))),readable=false;auto loaded=read(boundary,&readable);bool rejected=!write(boundary,QString(note_limit+1,QChar('a')))&&!write(boundary,QString(note_limit/3+1,QChar(0x4e2d)));report["utf8_byte_limit_keeps_prior_file"]=exact&&readable&&loaded.size()==note_limit&&rejected&&QFileInfo(boundary).size()==note_limit;
    QString oversized=directory+"/note-ui-oversized.txt";QFile large(oversized);bool created=large.open(QIODevice::WriteOnly)&&large.write(QByteArray(note_limit+1,'x'))==note_limit+1;large.close();read(oversized,&readable);report["oversized_existing_file_not_truncated"]=created&&!readable&&!write(oversized,"replacement")&&QFileInfo(oversized).size()==note_limit+1;
    auto active=fixture_notes_root+"/note-active.txt",completed=fixture_notes_root+"/note-completed.txt",archived=fixture_notes_root+"/note-archived.txt";
    bool fixtures=true;for(auto const& path:{active,completed,archived}) {
        fixtures=write(path,path==active?QString::fromUtf8("独特正文 · 下一步行动\n在这里记录一个想法。"):QString::fromUtf8("演示内容"))&&fixtures;
        QSettings meta(metadata(path),QSettings::IniFormat);meta.clear();meta.setValue("note/title",path==active?ui::tr("设计下一步","Design the next step"):path==completed?ui::tr("已完成的想法","Finished idea"):ui::tr("归档的记录","Archived record"));meta.setValue("note/done",path==completed?1:0);meta.setValue("note/archived",path==archived?1:0);meta.setValue("note/color",rgb(notePrefs().tint));meta.sync();fixtures=fixtures&&meta.status()==QSettings::NoError;
    }
    auto firstIndex=scanNotes(fixture_notes_root,{},-1,{});
    auto nextIndex=scanNotes(fixture_notes_root,QString::fromUtf8("独特"),-1,firstIndex.items);
    report["incremental_note_search"]=firstIndex.reads>=3&&nextIndex.reads==0&&nextIndex.hits==QStringList{active};
    QTemporaryDir bulk;
    bool indexed=bulk.isValid();
    for(int i=0;indexed&&i<1000;++i)indexed=write(bulk.filePath(QString("note-%1.txt").arg(i)),QString("工作笔记 note %1").arg(i));
    auto initial=scanNotes(bulk.path(),{},-1,{});
    auto reused=scanNotes(bulk.path(),"NOTE 99",-1,initial.items);
    if(indexed)indexed=write(bulk.filePath("note-99.txt"),"New content");
    auto changed=scanNotes(bulk.path(),"工作笔记",-1,reused.items);
    report["bulk_note_index"]=indexed&&initial.reads==1000&&reused.reads==0&&reused.hits.size()==11&&changed.reads==1&&changed.hits.size()==999;
    auto manager=notes_page();page.fixture=true;manager->resize(1060,610);QPalette test_palette=manager->palette();test_palette.setColor(QPalette::Window,state.dark?QColor("#11151c"):QColor("#f4f7f5"));manager->setPalette(test_palette);manager->ensurePolished();manager->layout()->activate();
    auto select_path=[](QString const& path){for(int n=0;n<page.list->count();++n)if(page.list->item(n)->data(Qt::UserRole).toString()==path){page.list->setCurrentRow(n,QItemSelectionModel::ClearAndSelect);return page.selected==path;}return false;};
    bool filters=page.list->count()==2;
    page.filter->setCurrentIndex(1);filters=filters&&page.list->count()==1&&page.selected==active;
    page.filter->setCurrentIndex(2);filters=filters&&page.list->count()==1&&page.selected==completed;
    page.filter->setCurrentIndex(3);filters=filters&&page.list->count()==1&&page.selected==archived;
    report["archive_requires_restore_before_pin"]=!page.pinned->isEnabled()&&!set_pinned(true)&&!QSettings(metadata(archived),QSettings::IniFormat).value("note/pinned").toBool();
    page.filter->setCurrentIndex(0);report["manager_original_filter_semantics"]=fixtures&&filters&&!page.filter->isEditable();
    page.query->setText(QString::fromUtf8("独特正文"));report["manager_fulltext_search"]=page.list->count()==1&&page.selected==active;page.query->clear();select_path(active);
    bool presets=true;for(int n=0;n<4;++n){page.colors->setCurrentIndex(n);QSettings meta(metadata(active),QSettings::IniFormat);presets=presets&&meta.value("note/color",rgb(QColor("#a6e4ca"))).toInt()==page.colors->itemData(n).toInt();}
    int custom=rgb(QColor("#b58bea"));bool saved_color=set_metadata("note/color",custom,false);select_note_color(custom);list_notes();
    report["manager_preset_and_custom_colors"]=presets&&saved_color&&note_color(active)==color(custom)&&page.colors->currentData().toInt()==custom&&page.colors->currentText()==ui::tr("自定义","Custom")&&page.colors->minimumContentsLength()>=9&&!page.colors->isEditable();
    auto beforeActiveColor=note_color(active),beforeCompletedColor=note_color(completed);auto previousPicker=dialogs::color_fixture;dialogs::color_fixture=[&](QColor const&,QWidget*,QString const&){select_path(completed);return QColor("#ff1234");};page.palette->click();dialogs::color_fixture=previousPicker;report["palette_selection_change_does_not_write_wrong_note"]=page.selected==completed&&note_color(active)==beforeActiveColor&&note_color(completed)==beforeCompletedColor;select_path(active);
    page.done->setChecked(true);{QSettings meta(metadata(active),QSettings::IniFormat);report["manager_completed_toggle"]=meta.value("note/done").toBool();}page.done->setChecked(false);
    auto initial_pins=pins.size();page.pinned->setChecked(true);bool pinned_value=false;{QSettings meta(metadata(active),QSettings::IniFormat);pinned_value=meta.value("note/pinned").toBool();}page.pinned->setChecked(false);{QSettings meta(metadata(active),QSettings::IniFormat);report["manager_pin_unpin_without_desktop_side_effects"]=pinned_value&&!meta.value("note/pinned").toBool()&&pins.size()==initial_pins;}
    page.title->setText(QString::fromUtf8("自动保存 · 标题"));page.body->setPlainText(QString::fromUtf8("新的内容不会丢失。\nShared document."));bool saved_editor=save_page();{QSettings meta(metadata(active),QSettings::IniFormat);report["manager_editor_atomic_save"]=saved_editor&&read(active)==page.body->toPlainText()&&meta.value("note/title").toString()==page.title->text();}
    page.has_due->setChecked(true);auto chosen_time=QDateTime::currentDateTime().addSecs(7200);page.due->setDateTime(chosen_time);bool due_value=false;{QSettings meta(metadata(active),QSettings::IniFormat);auto stamp=meta.value("note/due").toULongLong();due_value=stamp>116444736000000000ULL&&qAbs(qint64((stamp-116444736000000000ULL)/10000)-chosen_time.toMSecsSinceEpoch())<1000;}page.has_due->setChecked(false);{QSettings meta(metadata(active),QSettings::IniFormat);report["manager_reminder_immediate_save"]=due_value&&meta.value("note/due").toULongLong()==0&&!page.due->isEnabled();}
    page.pinned->setChecked(true);page.archive->click();bool archived_value=false;{QSettings meta(metadata(active),QSettings::IniFormat);archived_value=meta.value("note/archived").toBool()&&!meta.value("note/pinned").toBool();}page.filter->setCurrentIndex(3);select_path(active);page.archive->click();{QSettings meta(metadata(active),QSettings::IniFormat);report["manager_archive_restore"]=archived_value&&!meta.value("note/archived").toBool();}page.filter->setCurrentIndex(0);select_path(active);
    {
        QTimer::singleShot(0,manager,[manager]{
            auto popup=manager->findChild<QDialog*>();if(!popup)return;
            auto entry=popup->findChild<QLineEdit*>();if(!entry){popup->reject();return;}
            entry->setText("Task A");popup->accept();
        });
        checklist();bool added=page.body->toPlainText().contains("☐ Task A")&&!page.done->isChecked();
        QTimer::singleShot(0,manager,[manager]{
            auto popup=manager->findChild<QDialog*>();if(!popup)return;
            auto list=popup->findChild<QListWidget*>();if(!list||!list->count()){popup->reject();return;}
            list->item(0)->setCheckState(Qt::Checked);popup->accept();
        });
        checklist();report["checklist_body_and_status"]=added&&page.body->toPlainText().contains("☑ Task A")&&page.done->isChecked();
    }
    #include "note_checks.inc"
    QImage manager_frame(manager->size(),QImage::Format_ARGB32);manager_frame.fill(state.dark?QColor("#11151c"):QColor("#f4f7f5"));manager->render(&manager_frame);report["manager_rendered"]=manager_frame.save(directory+"/cpp-notes-manager.png");
    auto previous_theme=state.dark;state.dark=!previous_theme;QEvent palette_event(QEvent::ApplicationPaletteChange);QApplication::sendEvent(manager,&palette_event);report["manager_live_theme_updates"]=page.list->styleSheet().contains(state.dark?"#192330":"#edf2f2")&&page.body->styleSheet().contains(state.dark?"#141e29":"#fbfdfc");state.dark=previous_theme;QApplication::sendEvent(manager,&palette_event);
    report["manager_fixture_does_not_create_desktop_windows"]=pins.size()==initial_pins;
    auto idleKey=directory+"/idle-test.txt";auto dirtyKey=directory+"/dirty-test.txt";
    document(idleKey);auto dirtyDoc=document(dirtyKey);dirtyDoc->setModified(true);
    auto openDoc=page.body->document();release_idle_documents();
    report["evict_idle_keep_dirty_and_active"]=!documents.contains(noteKey(idleKey))&&documents.contains(noteKey(dirtyKey))&&page.body->document()==openDoc;
    dirtyDoc->setModified(false);release_idle_documents();
    QPointer<QWidget> guardedManager(manager);dialogs::color_fixture=[](QColor const&,QWidget* owner,QString const&){delete owner;return QColor("#ff1234");};page.palette->click();dialogs::color_fixture=previousPicker;report["palette_owner_destroyed_during_dialog"]=guardedManager.isNull();manager=nullptr;
    bool ok=true;for(auto value:report) ok=ok&&value.toBool();report["passed"]=ok;QSaveFile output(directory+"/notes-ui-checks.json");if(!output.open(QIODevice::WriteOnly)) return false;auto bytes=QJsonDocument(report).toJson();return output.write(bytes)==bytes.size()&&output.commit()&&ok;
}
QWidget* notes_page(QWidget* parent) {
    if(page.window) { notes_refresh_page();return page.window; }
    page=Page{};auto root=new NotesRoot(parent);page.window=root;root->setObjectName("notesManager");
    QObject::connect(root,&QObject::destroyed,qApp,[]{QTimer::singleShot(0,qApp,release_idle_documents);});
    auto outer=new QVBoxLayout(root);outer->setContentsMargins(0,0,0,0);outer->setSpacing(10);
    auto heading=new QHBoxLayout;outer->addLayout(heading);
    auto title=label(ui::tr("便签与任务","Notes & tasks"),"section");heading->addWidget(title);
    page.count=label("","muted");heading->addWidget(page.count);heading->addStretch();
    page.manage=button(ui::tr("管理 ▾","Manage ▾"),manageMenu);heading->addWidget(page.manage);
    page.versions=button(ui::tr("历史版本","History"),revisions);heading->addWidget(page.versions);
    auto recycle=button(ui::tr("回收站","Trash"),[]{page.filter->setCurrentIndex(page.filter->currentIndex()==4?0:4);});
    heading->addWidget(recycle);
    page.remove=button(ui::tr("删除","Delete"),confirmTrash);heading->addWidget(page.remove);
    page.remove->setToolTip(ui::tr("移至回收站，保留 30 天","Move to Trash · 30 days"));
    page.remove->setStyleSheet("QPushButton{color:#e17676;} QPushButton:hover{background:#813e49;color:white;}");
    auto top=new QHBoxLayout;top->setSpacing(10);
    page.query=new QLineEdit;page.query->setPlaceholderText(ui::tr("搜索标题或正文…","Search titles or notes…"));top->addWidget(page.query,1);
    page.filter=new QComboBox;page.filter->setEditable(false);
    page.filter->addItem(ui::tr("全部","All"),-1);page.filter->addItem(ui::tr("待办","Active"),0);page.filter->addItem(ui::tr("已完成","Completed"),1);page.filter->addItem(ui::tr("归档","Archived"),-2);top->addWidget(page.filter);
    page.query->setClearButtonEnabled(true);page.query->setPlaceholderText(ui::tr("搜索标题、正文或分类","Search title, text or category"));
    page.filter->addItem(ui::tr("回收站","Trash"),-3);
    page.category=new QComboBox;page.category->addItem(ui::tr("全部分类","Categories"),QString());page.category->setMaximumWidth(145);top->addWidget(page.category);
    top->addWidget(button(ui::tr("＋ 新建便签","＋ New note"),[]{
        if(!save_page())return;
        auto directory=notesRoot();
        auto path=directory+"/note-"+QUuid::createUuid().toString(QUuid::Id128)+".txt";
        if(!QDir().mkpath(directory)||!write(path,{})){page.status->setText(save_error());return;}
        inheritBackground(path);
        QSettings meta(metadata(path),QSettings::IniFormat);meta.setValue("note/title",ui::tr("未命名便签","Untitled note"));meta.setValue("note/color",rgb(notePrefs().tint));meta.sync();
        if(meta.status()!=QSettings::NoError){page.status->setText(save_error());return;}
        {QSignalBlocker a(page.query),b(page.filter),c(page.category);page.query->clear();page.filter->setCurrentIndex(0);page.category->setCurrentIndex(0);}
        // Bind the editor before waiting for an index scan. A fast first keystroke
        // must never land in the previously selected document.
        page.focusNext.clear();page.debounce->stop();
        {QSignalBlocker guard(page.list);
            auto row=new QListWidgetItem(note_swatch(notePrefs().tint),storedTitle(path));
            row->setData(Qt::UserRole,path);page.list->insertItem(0,row);
            page.list->setCurrentItem(row,QItemSelectionModel::ClearAndSelect);
        }
        select_item();
        if(page.selected==path)page.body->setFocus();
        list_notes();
    },nullptr,"primary"));
    page.archive=button(ui::tr("归档便签","Archive note"),[]{
        if(page.selected.isEmpty()||!save_page())return;
        batch(selectedPaths(),page.trashed?Batch::restore:page.filter->currentData().toInt()==-2?Batch::unarchive:Batch::archive);
    });top->addWidget(page.archive);outer->addLayout(top);
    auto row=new QHBoxLayout;row->setSpacing(16);page.list=new QListWidget;page.list->setMinimumWidth(165);page.list->setMaximumWidth(248);page.list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    page.list->setToolTip(ui::tr("按住 Ctrl 或 Shift 多选 · Delete 删除","Ctrl or Shift to select multiple · Delete to remove"));
    auto del=new QShortcut(QKeySequence::Delete,page.list);del->setContext(Qt::WidgetShortcut);QObject::connect(del,&QShortcut::activated,root,confirmTrash);
    page.list->setWordWrap(false);page.list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);page.list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    row->addWidget(page.list,1);
    auto editor=new QFrame;editor->setObjectName("noteCard");auto v=new QVBoxLayout(editor);v->setContentsMargins(15,14,15,12);v->setSpacing(8);
    page.title=new QLineEdit;page.title->setPlaceholderText(ui::tr("便签标题","Title"));page.title->setMaxLength(160);
    page.title->setStyleSheet("QLineEdit{font-size:17px;font-weight:600;padding:5px 4px;background:transparent;border:none;}");
    page.body=new NoteEdit;page.body->setPlaceholderText(ui::tr("写下想法、清单或下一步行动…","Write an idea, a list, or your next step…"));page.body->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    page.body->setMinimumHeight(82);page.body->message=[](QString msg){page.status->setText(msg);};
    v->addWidget(page.title);page.formatting=formatBar(page.body,editor,false);
    page.formatting->setStyleSheet("QToolButton{border:none;background:transparent;border-radius:5px;padding:0;font-size:14px;}QToolButton:checked,QToolButton:hover{background:#438d80;color:white;}");
    auto stats=label("","noteStats");page.formatting->layout()->addWidget(stats);
    auto statsUpdate=[stats]{if(page.body)stats->setText(ui::tr("%1 字","%1 chars").arg(std::max(0,page.body->document()->characterCount()-1)));};
    QObject::connect(page.body,&QTextEdit::textChanged,stats,statsUpdate);
    v->addWidget(page.formatting);v->addWidget(page.body,1);
    page.gallery=new Gallery(page.body,editor);taskControls(v,root);
    auto options=new QHBoxLayout;page.done=new NoteCheck(ui::tr("已完成","Completed"));page.pinned=new NoteCheck(ui::tr("贴到桌面","Pin to desktop"));options->addWidget(page.done);options->addWidget(page.pinned);options->addStretch();
    page.colors=new QComboBox;page.colors->setEditable(false);page.colors->setSizeAdjustPolicy(QComboBox::AdjustToContents);page.colors->setMinimumContentsLength(9);page.colors->setIconSize(QSize(16,16));
    struct Preset{char const* zh;char const* en;char const* hex;};
    for(auto preset:{Preset{"薄荷","Mint","#a6e4ca"},Preset{"海蓝","Blue","#9ac8ff"},Preset{"暖砂","Amber","#f5d18e"},Preset{"蔷薇","Rose","#efb5c5"}})page.colors->addItem(note_swatch(QColor(preset.hex)),ui::tr(preset.zh,preset.en),rgb(QColor(preset.hex)));
    options->addWidget(page.colors);page.palette=button(ui::tr("调色板","Palette"),[]{if(page.selected.isEmpty())return;QPointer<QWidget> window(page.window);auto selected=page.selected;auto chosen=ui::dialogs::color(color(page.colors->currentData().toInt()),page.window,ui::tr("便签颜色","Note color"));if(window&&page.window==window&&page.selected==selected&&chosen.isValid()&&set_metadata("note/color",rgb(chosen))){select_note_color(rgb(chosen));list_notes();}});options->addWidget(page.palette);v->addLayout(options);
    auto reminder=new QHBoxLayout;page.has_due=new NoteCheck(ui::tr("到期提醒","Remind me"));page.due=new QDateTimeEdit(QDateTime::currentDateTime().addSecs(3600));page.due->setCalendarPopup(true);page.due->setDisplayFormat("yyyy-MM-dd HH:mm");reminder->addWidget(page.has_due);reminder->addWidget(page.due);page.repeat=new QComboBox;
    page.repeat->addItems({ui::tr("仅一次","Once"),ui::tr("每天","Daily"),ui::tr("工作日","Weekdays"),ui::tr("每周","Weekly"),ui::tr("每月","Monthly"),ui::tr("自定义","Custom")});
    page.interval=new QSpinBox;page.interval->setRange(1,365);page.interval->setSuffix(ui::tr(" 天"," d"));page.interval->setPrefix(ui::tr("每 ","Every "));
    reminder->addWidget(page.repeat);reminder->addWidget(page.interval);reminder->addStretch();v->addLayout(reminder);
    page.status=label(ui::tr("自动保存到本机","Local autosave"),"muted",true);page.status->setTextFormat(Qt::PlainText);v->addWidget(page.status);row->addWidget(editor,3);outer->addLayout(row,1);
    page.save=new QTimer(root);page.save->setSingleShot(true);page.save->setInterval(300);
    QObject::connect(page.save,&QTimer::timeout,root,[]{refreshSavedRow();});
    auto retry=new QShortcut(QKeySequence::Save,root);retry->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(retry,&QShortcut::activated,root,[]{refreshSavedRow();});
    page.status->setToolTip(ui::tr("Ctrl + S 立即保存或重试","Ctrl + S to save or retry"));
    page.draftTimer=new QTimer(root);page.draftTimer->setSingleShot(true);
    QObject::connect(page.draftTimer,&QTimer::timeout,root,[]{
        if(page.window&&page.dirty&&!page.selected.isEmpty()&&!draft(page.selected,page.body->document(),page.title->text()))page.status->setText(save_error());
    });
    auto pending=[]{
        if(!page.loading&&!page.trashed&&!page.selected.isEmpty()){
            page.dirty=true;page.save->start();if(!page.draftTimer->isActive())page.draftTimer->start(110);
            page.status->setText(ui::tr("正在保存…","Saving…"));
        }
    };
    QObject::connect(page.title,&QLineEdit::textChanged,root,pending);
    QObject::connect(page.body,&QTextEdit::textChanged,root,pending);
    page.debounce=new QTimer(root);page.debounce->setSingleShot(true);
    QObject::connect(page.debounce,&QTimer::timeout,root,[]{list_notes();});
    QObject::connect(page.query,&QLineEdit::textChanged,root,[]{++page.epoch;if(page.fixture)list_notes();else page.debounce->start(140);});QObject::connect(page.filter,&QComboBox::currentIndexChanged,root,[]{list_notes();});QObject::connect(page.list,&QListWidget::currentItemChanged,root,[]{select_item();});
    QObject::connect(page.done,&QCheckBox::toggled,root,[](bool checked){if(!page.loading&&!page.trashed){markTasks(page.body->document(),checked);if(set_metadata("note/done",int(checked)))list_notes();}});
    QObject::connect(page.pinned,&QCheckBox::toggled,root,[](bool checked){if(!page.loading){set_pinned(checked);refresh_options();}});
    QObject::connect(page.colors,&QComboBox::currentIndexChanged,root,[]{if(!page.loading&&set_metadata("note/color",page.colors->currentData()))list_notes();});
    QObject::connect(page.has_due,&QCheckBox::toggled,root,[]{save_due();});QObject::connect(page.due,&QDateTimeEdit::dateTimeChanged,root,[]{save_due();});
    QObject::connect(page.repeat,&QComboBox::currentIndexChanged,root,[]{save_due();});
    QObject::connect(page.interval,&QSpinBox::valueChanged,root,[]{save_due();});
    QObject::connect(page.category,&QComboBox::currentIndexChanged,root,[]{list_notes();});
    root->attach(page.list,page.body);refresh_options();list_notes();return root;
}
}

namespace ui {
#include "note_options.inc"
bool createPhotoNote(QImage image){
    if(pendingImages.size()>=2||image.isNull()||qint64(image.width())*image.height()>24000000||!QDir().mkpath(notesRoot()))return false;
    auto path=newFile();
    if(!write(path,{}))return false;
    inheritBackground(path);
    QSettings meta(metadata(path),QSettings::IniFormat);
    meta.setValue("note/title",ui::tr("截图 · ","Capture · ")+QDateTime::currentDateTime().toString("MM-dd HH:mm"));
    meta.setValue("note/pinned",1);meta.sync();
    if(meta.status()!=QSettings::NoError)return false;
    pendingImages.insert(path);
    auto watcher=new QFutureWatcher<bool>(qApp);
    QObject::connect(watcher,&QFutureWatcherBase::finished,qApp,[path,watcher,image]{
        auto ok=watcher->result();watcher->deleteLater();pendingImages.remove(path);
        if(!ok){
            auto dialog=new QDialog;dialog->setAttribute(Qt::WA_DeleteOnClose);dialog->setWindowTitle(ui::tr("图片便签保存失败","Could not save image note"));
            auto layout=new QVBoxLayout(dialog);
            layout->addWidget(label(ui::tr("图片仍在内存中，请另存 PNG。","The image is still in memory. Save it as PNG.")));
            layout->addWidget(button(ui::tr("另存图片…","Save image…"),[dialog,image]{
                auto path=QFileDialog::getSaveFileName(dialog,ui::tr("保存","Save"),"Capture.png","PNG (*.png)");
                if(path.isEmpty())return;
                QSaveFile out(path);
                if(out.open(QIODevice::WriteOnly)&&image.save(&out,"PNG")&&out.commit())dialog->close();
            }));dialog->show();return;
        }
        // The initial screenshot must also have an anchor when the user opens
        // its note while encoding is still in progress.
        auto d=document(path);
        if(!d->toPlainText().contains(QChar::ObjectReplacementCharacter)){
            auto photos=images(path);
            if(!photos.isEmpty())putPhoto(QTextCursor(d),photos.first(),image);
        }
        if(!persist(path,d,storedTitle(path)))draft(path,d,storedTitle(path));
        if(fixture_notes_root.isEmpty()){note_open(w(path),0);imagesChanged(path);}
    });
    watcher->setFuture(QtConcurrent::run(storeImage,path,image,notesRoot(),QUuid::createUuid().toString(QUuid::Id128)));return true;
}
}
extern "C" __declspec(dllexport) int LightBlockNotesV1(int command,uintptr_t value){
    using namespace ui;
    if(command==4){restoreDesktopNotes=value!=0;return 1;}
    if(command==0){
        if(!agenda)agenda=new Agenda(qApp);
        agenda->start(reinterpret_cast<Deliver>(value));return 1;
    }
    if(command==1){
        if(pendingImages.size()>=2)return 0;
        auto h=HBITMAP(value);BITMAP info{};
        if(!h||!GetObjectW(h,sizeof info,&info)||info.bmWidth<=0||info.bmHeight<=0||qint64(info.bmWidth)*info.bmHeight>24000000)return 0;
        return createPhotoNote(bitmap(value));
    }
    if(command==2){togglePins();return 1;}
    if(command==3&&agenda){agenda->arm();return 1;}
    return 0;
}
