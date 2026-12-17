#include "task_link.hpp"
#include <QtConcurrent>
#include "ui.hpp"
#include "dialogs.hpp"
#include "../src/window_shape.hpp"
#include "../src/desktop_layer.hpp"
#include <map>
#include <QStringConverter>
namespace ui {
namespace {
QString metadata(QString const& file) { return file+".ini"; }
constexpr qint64 note_limit=1024*1024;
QString read(QString const& file,bool* success=nullptr) {
    if(success) *success=false;QFile input(file);if(!input.open(QIODevice::ReadOnly)||input.size()>note_limit) return {};
    auto bytes=input.read(note_limit+1);if(bytes.size()>note_limit||input.error()!=QFile::NoError) return {};QStringDecoder decode(QStringDecoder::Utf8);QString text=decode(bytes);if(decode.hasError()) return {};if(success) *success=true;return text;
}
std::map<QString,QPointer<QTextDocument>> documents;
void release_idle_documents();
QTextDocument* document(QString const& file) { auto& value=documents[file];if(!value) { value=new QTextDocument(qApp);value->setDocumentLayout(new QPlainTextDocumentLayout(value));value->setDocumentMargin(0);value->setPlainText(read(file));value->setModified(false); }return value; }
bool write(QString const& file,QString const& body) { auto bytes=body.toUtf8();if(bytes.size()>note_limit||QFileInfo(file).size()>note_limit) return false;QSaveFile output(file);return output.open(QIODevice::WriteOnly)&&output.write(bytes)==bytes.size()&&output.commit(); }
QString save_error() { return ui::tr("保存失败或内容超过 1 MiB。文字仍保留在编辑区，请缩短内容或检查目录权限。","Save failed or text exceeds 1 MiB. Your text remains in the editor; shorten it or check folder permissions."); }
QColor note_color(QString const& file) { QSettings meta(metadata(file),QSettings::IniFormat);return color(meta.value("note/color",rgb(QColor("#a6e4ca"))).toInt()); }
class Note;
std::map<QString,Note*> pins;
bool preserving{};
class Note:public QWidget {
    QString file_;QPlainTextEdit *body_{};QTimer save_;QPoint drag_;bool dragging_{},loading_{true},interactive_{};QColor tint_;QPushButton* palette_{};QPushButton* close_{};
    QString title() const { QSettings meta(metadata(file_),QSettings::IniFormat);auto name=meta.value("note/title").toString();if(name.isEmpty()) name=body_->toPlainText().section('\n',0,0).trimmed();return name.isEmpty()?ui::tr("未命名便签","Untitled note"):name; }
    void scheme() { body_->setStyleSheet("QPlainTextEdit {background:transparent;color:#edf3fa;border:0;font:10pt 'Microsoft YaHei UI';selection-background-color:#476c7b;}");update(); }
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
        meta.setValue(key+"width",width());meta.setValue(key+"height",height());
        meta.setValue(key+"x",std::clamp(double(x()-area.x())/std::max(1,area.width()-width()),0.,1.));
        meta.setValue(key+"y",std::clamp(double(y()-area.y())/std::max(1,area.height()-height()),0.,1.));
    }
    Note(QString file):QWidget(nullptr,Qt::Tool|Qt::FramelessWindowHint),file_(file),tint_(note_color(file)) {
        setWindowTitle(ui::tr("轻块桌面 · 桌面便签","Light Block · Desktop note"));setAttribute(Qt::WA_TranslucentBackground);setAttribute(Qt::WA_ShowWithoutActivating);setMinimumSize(220,150);setMouseTracking(true);body_=new QPlainTextEdit(this);body_->setFrameShape(QFrame::NoFrame);body_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);body_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);body_->document()->setDocumentMargin(0);body_->setDocument(document(file_));
        connect(this,&QObject::destroyed,qApp,[]{QTimer::singleShot(0,qApp,release_idle_documents);});body_->setMouseTracking(true);palette_=button("◉",[this]{QPointer<Note> self(this);auto chosen=ui::dialogs::color(tint_,this,ui::tr("便签颜色","Note color"));if(self&&chosen.isValid()) { tint_=chosen;save();scheme();notes_refresh_page(); }},this);close_=button("×",[this]{close();},this);for(auto b:{palette_,close_}) b->setStyleSheet("QPushButton {background:transparent;color:#d9ece6;border:0;border-radius:6px;padding:0;font-size:17px;} QPushButton:hover {background:#426158;}");save_.setSingleShot(true);save_.setInterval(300);connect(&save_,&QTimer::timeout,this,[this]{save();});connect(body_,&QPlainTextEdit::textChanged,this,[this]{if(!loading_) { save_.start();update(); }});QSettings meta(metadata(file_),QSettings::IniFormat);resize(std::clamp(meta.value("note/width",290).toInt(),220,1400),std::clamp(meta.value("note/height",240).toInt(),150,1400));move(meta.value("note/x",180).toInt(),meta.value("note/y",160).toInt());auto fitToScreen=[this]{if(!dragging_)fitOnDisplay();};
        fitToScreen();
        auto recheck=[this,fitToScreen]{QTimer::singleShot(120,this,fitToScreen);};
        auto watch=[this,recheck](QScreen* screen){
            connect(screen,&QScreen::availableGeometryChanged,this,recheck);
            connect(screen,&QScreen::geometryChanged,this,recheck);
        };
        for(auto screen:QGuiApplication::screens())watch(screen);
        connect(qApp,&QGuiApplication::screenAdded,this,[watch,recheck](QScreen* screen){watch(screen);recheck();});
        connect(qApp,&QGuiApplication::screenRemoved,this,recheck);
        scheme();setToolTip(ui::tr("拖动标题移动 · 拖动边缘缩放 · 滚轮浏览 · 右键管理","Drag title to move · Drag edges to resize · Scroll content · Right click to manage"));auto hwnd=reinterpret_cast<HWND>(winId());lb::desktop_layer::mark(hwnd);SetWindowLongPtrW(hwnd,GWL_STYLE,GetWindowLongPtrW(hwnd,GWL_STYLE)|WS_THICKFRAME);SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_NOSIZE|SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);lb::window_shape::own_frame(hwnd);loading_=false;
    }
    void activate_body() {
        interactive_=true;auto hwnd=reinterpret_cast<HWND>(winId());SetWindowLongPtrW(hwnd,GWLP_HWNDPARENT,0);SetWindowPos(hwnd,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);SetForegroundWindow(hwnd);activateWindow();body_->setFocus(Qt::OtherFocusReason);
    }
    bool event(QEvent* event) override {
        if(event->type()==QEvent::WindowDeactivate&&interactive_) QTimer::singleShot(0,this,[this]{auto modal=QApplication::activeModalWidget(),popup=QApplication::activePopupWidget();if((modal&&(modal==this||isAncestorOf(modal)))||(popup&&(popup==this||isAncestorOf(popup)))||isActiveWindow()) return;interactive_=false;desktop_layer(reinterpret_cast<HWND>(winId()));});
        return QWidget::event(event);
    }
    void enterEvent(QEnterEvent*) override { setWindowOpacity(1); }
    void leaveEvent(QEvent*) override { setWindowOpacity(.72); }
    bool save() { if(loading_) return true;save_.stop();if(!write(file_,body_->toPlainText())) { setToolTip(save_error());return false; }body_->document()->setModified(false);QSettings meta(metadata(file_),QSettings::IniFormat);storeDisplay(meta);meta.setValue("note/color",rgb(tint_));meta.setValue("note/x",x());meta.setValue("note/y",y());meta.setValue("note/width",width());meta.setValue("note/height",height());meta.setValue("note/pinned",1);meta.sync();return meta.status()==QSettings::NoError; }
    void reload() { bool valid=false;auto contents=read(file_,&valid);if(valid&&contents!=body_->toPlainText()&&!body_->document()->isModified()) { loading_=true;auto scroll=body_->verticalScrollBar()->value();body_->setPlainText(contents);body_->verticalScrollBar()->setValue(scroll);loading_=false; }tint_=note_color(file_);scheme(); }
    void resizeEvent(QResizeEvent*) override { body_->setGeometry(18,64,std::max(1,width()-36),std::max(1,height()-83));palette_->setGeometry(width()-68,13,26,28);close_->setGeometry(width()-36,13,26,28);if(!loading_) save_.start(); }
    void moveEvent(QMoveEvent*) override { if(!loading_) save_.start(); }
    void showEvent(QShowEvent*) override { lb::desktop_layer::mark(reinterpret_cast<HWND>(winId()));setWindowOpacity(geometry().contains(QCursor::pos())?1:.72);if(!interactive_) desktop_layer(reinterpret_cast<HWND>(winId())); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);auto r=QRectF(rect()).adjusted(.5,.5,-.5,-.5);auto shade=[this](int red,int green,int blue,int alpha){return QColor(qRound(red*.67+tint_.red()*.33),qRound(green*.67+tint_.green()*.33),qRound(blue*.67+tint_.blue()*.33),alpha);};QLinearGradient fill(0,0,0,height());fill.setColorAt(0,shade(39,51,71,217));fill.setColorAt(1,shade(20,28,43,237));p.setBrush(fill);auto edge=tint_;edge.setAlpha(125);p.setPen(QPen(edge,1));p.drawRoundedRect(r,14,14);p.setPen(Qt::NoPen);p.setBrush(tint_);p.drawEllipse(QPoint(23,29),4,4);p.setPen(QColor("#f4f7fc"));QFont font("Microsoft YaHei UI",12,QFont::DemiBold);p.setFont(font);p.drawText(QRect(34,12,width()-110,34),Qt::AlignVCenter,QFontMetrics(font).elidedText(title(),Qt::ElideRight,width()-110));p.setPen(QColor(210,226,244,48));p.drawLine(18,52,width()-18,52);p.setPen(QColor(232,241,250,100));for(int offset:{0,5}) p.drawLine(width()-20+offset,height()-8,width()-8,height()-20+offset);
    }
    bool nativeEvent(QByteArray const&,void* event,qintptr* result) override { auto msg=static_cast<MSG*>(event);if(msg->message==WM_DESTROY)RemovePropW(msg->hwnd,lb::desktop_layer::surface_property);if(msg->message==WM_WINDOWPOSCHANGING&&!interactive_) lb::desktop_layer::protect_show(*reinterpret_cast<WINDOWPOS*>(msg->lParam),lb::desktop_layer::host());if(msg->message==WM_NCCALCSIZE) { *result=0;return true; }if(msg->message==WM_NCHITTEST) { RECT r{};GetWindowRect(msg->hwnd,&r);int x=short(LOWORD(msg->lParam)),y=short(HIWORD(msg->lParam));int grip=qRound(8*devicePixelRatioF());bool left=x<r.left+grip,right=x>=r.right-grip,top=y<r.top+grip,bottom=y>=r.bottom-grip;int hit=top&&left?HTTOPLEFT:top&&right?HTTOPRIGHT:bottom&&left?HTBOTTOMLEFT:bottom&&right?HTBOTTOMRIGHT:left?HTLEFT:right?HTRIGHT:top?HTTOP:bottom?HTBOTTOM:0;if(hit) { *result=hit;return true; } }return false; }
    void mousePressEvent(QMouseEvent* e) override { if(e->button()==Qt::LeftButton&&e->position().y()<54) { drag_=e->globalPosition().toPoint()-pos();dragging_=true; } }
    void mouseMoveEvent(QMouseEvent* e) override { if(dragging_) move(e->globalPosition().toPoint()-drag_); }
    void mouseReleaseEvent(QMouseEvent*) override { if(dragging_)if(auto screen=QGuiApplication::screenAt(geometry().center()))home_=displayKey(screen);dragging_=false;save_.start(); }
    void contextMenuEvent(QContextMenuEvent* e) override { QPointer<Note> self(this);QMenu menu;auto popup=reinterpret_cast<HWND>(menu.winId());lb::desktop_layer::mark(popup);auto manage=menu.addAction(ui::tr("管理便签与提醒","Manage notes and reminders"));auto done=menu.addAction(ui::tr("切换完成状态","Toggle completed"));auto archive=menu.addAction(ui::tr("归档","Archive"));auto chosen=menu.exec(e->globalPos());RemovePropW(popup,lb::desktop_layer::surface_property);if(!self)return;if(chosen==manage) { if(save()) api.action(705); }else if(chosen==done||chosen==archive) { QSettings meta(metadata(file_),QSettings::IniFormat);meta.setValue(chosen==done?"note/done":"note/archived",chosen==done?int(!meta.value("note/done",false).toBool()):1);meta.sync();if(chosen==archive||meta.value("note/done").toBool())task_link::stop(file_);api.notes_changed();notes_refresh_page();if(chosen==archive) close(); } }
    QJsonObject qa(QString const& directory) {
        QJsonObject result;resize(420,300);resizeEvent(nullptr);ensurePolished();
        RECT bounds{};GetWindowRect(reinterpret_cast<HWND>(winId()),&bounds);LONG cx=(bounds.left+bounds.right)/2,cy=(bounds.top+bounds.bottom)/2;
        struct Hit { LONG x,y;int expected; };Hit zones[]={{bounds.left+2,bounds.top+2,HTTOPLEFT},{cx,bounds.top+2,HTTOP},{bounds.right-2,bounds.top+2,HTTOPRIGHT},{bounds.right-2,cy,HTRIGHT},{bounds.right-2,bounds.bottom-2,HTBOTTOMRIGHT},{cx,bounds.bottom-2,HTBOTTOM},{bounds.left+2,bounds.bottom-2,HTBOTTOMLEFT},{bounds.left+2,cy,HTLEFT}};
        WINDOWPOS initial{reinterpret_cast<HWND>(winId()),HWND_TOP,0,0,0,0,SWP_SHOWWINDOW|SWP_NOZORDER};MSG showing{};showing.hwnd=initial.hwnd;showing.message=WM_WINDOWPOSCHANGING;showing.lParam=reinterpret_cast<LPARAM>(&initial);qintptr unused{};nativeEvent({},&showing,&unused);result["first_show_desktop_layer"]=(initial.flags&SWP_NOACTIVATE)&&!(initial.flags&SWP_NOZORDER)&&initial.hwndInsertAfter==lb::desktop_layer::anchor(initial.hwnd,lb::desktop_layer::host());
        bool hit=true;for(auto const& zone:zones) { MSG message{};message.hwnd=reinterpret_cast<HWND>(winId());message.message=WM_NCHITTEST;message.lParam=MAKELPARAM(zone.x,zone.y);qintptr actual{};hit=hit&&nativeEvent({},&message,&actual)&&actual==zone.expected; }result["eight_resize_edges"]=hit;result["excluded_from_taskbar_coverage"]=lb::desktop_layer::is_surface(reinterpret_cast<HWND>(winId()));
        QString content;for(int n=0;n<120;++n) content+=QString::fromUtf8("第 %1 行 · C++ 桌面便签与滚动测试\n").arg(n+1);body_->setPlainText(content);body_->moveCursor(QTextCursor::End);qApp->processEvents();auto scroll=body_->verticalScrollBar();scroll->setValue(scroll->maximum());result["hidden_scrollbar_long_content"]=scroll->maximum()>0&&scroll->value()==scroll->maximum()&&body_->verticalScrollBarPolicy()==Qt::ScrollBarAlwaysOff;
        QPlainTextEdit second;second.setDocument(document(file_));QTextCursor cursor(second.document());cursor.movePosition(QTextCursor::End);cursor.insertText(QString::fromUtf8("同步编辑 · shared document"));bool shared=body_->toPlainText()==second.toPlainText();result["shared_document"]=shared;
        bool stored=save()&&read(file_)==body_->toPlainText();result["unicode_body_roundtrip"]=stored;QSettings meta(metadata(file_),QSettings::IniFormat);result["resize_persistence"]=meta.value("note/width").toInt()==420&&meta.value("note/height").toInt()==300;
        QImage frame(size(),QImage::Format_ARGB32);frame.fill(Qt::transparent);render(&frame);result["rendered"]=frame.save(directory+"/cpp-desktop-note.png");result["transparent_corner_pixels"]=qAlpha(frame.pixel(0,0))==0&&qAlpha(frame.pixel(frame.width()-1,0))==0&&qAlpha(frame.pixel(0,frame.height()-1))==0&&qAlpha(frame.pixel(frame.width()-1,frame.height()-1))==0;save_.stop();return result;
    }
    void closeEvent(QCloseEvent* e) override { if(!save()) { e->ignore();return; }QSettings meta(metadata(file_),QSettings::IniFormat);if(!preserving) meta.setValue("note/pinned",0);meta.sync();if(meta.status()!=QSettings::NoError) { setToolTip(ui::tr("保存失败，便签仍保留在桌面。","Save failed. The note remains on your desktop."));e->ignore();return; }pins.erase(file_);setAttribute(Qt::WA_DeleteOnClose);e->accept();notes_refresh_page(); }
};
class NotesRoot final:public QWidget {
    QListWidget* list_{};QPlainTextEdit* body_{};int theme_{-1};
    void refresh_theme(){if(!list_||!body_||theme_==state.dark)return;theme_=state.dark;
        list_->setStyleSheet(state.dark?"QListWidget {background:#192330;border:0;border-radius:10px;outline:0;} QListWidget::item {padding:12px;} QListWidget::item:selected {background:#345347;}":"QListWidget {background:#edf2f2;border:0;border-radius:10px;outline:0;} QListWidget::item {padding:12px;} QListWidget::item:selected {background:#cce8db;}");
        body_->setStyleSheet(state.dark?"QPlainTextEdit {background:#18222f;border:1px solid #344253;border-radius:10px;padding:10px;}":"QPlainTextEdit {background:#fbfdfc;border:1px solid #c9d7d0;border-radius:10px;padding:10px;}");
    }
public:
    explicit NotesRoot(QWidget* parent):QWidget(parent){}
    void attach(QListWidget* list,QPlainTextEdit* body){list_=list;body_=body;refresh_theme();}
protected:
    bool event(QEvent* event)override{bool handled=QWidget::event(event);if(event->type()==QEvent::PaletteChange||event->type()==QEvent::ApplicationPaletteChange)refresh_theme();return handled;}
};
struct IndexedNote {
    QString title,content,summary;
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
    QPointer<QWidget> window;QListWidget* list{};QLineEdit *query{},*title{};QPlainTextEdit* body{};
    QComboBox *filter{},*colors{};QCheckBox *done{},*pinned{},*has_due{};QDateTimeEdit* due{};
    QPushButton *palette{},*archive{};QLabel* status{};QTimer* save{};QString selected;bool loading{},dirty{},fixture{};
} page;
// The editor and a pinned note can share one document. Keep it (and its undo
// stack) until the final editor lets go. Never evict a failed/dirty save.
void release_idle_documents(){
    for(auto it=documents.begin();it!=documents.end();){
        auto doc=it->second.data();
        if(doc&&(doc->isModified()||pins.contains(it->first)||
            (page.window&&page.body&&page.body->document()==doc))){++it;continue;}
        it=documents.erase(it);
        if(doc)doc->deleteLater();
    }
}
QString fixture_notes_root;
QIcon note_swatch(QColor color) {QPixmap image(32,32);image.fill(Qt::transparent);QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);p.setPen(QColor("#83969e"));p.setBrush(color);p.drawRoundedRect(QRectF(2,2,28,28),6,6);p.end();image.setDevicePixelRatio(2);return QIcon(image);}
void select_note_color(int value) {
    QSignalBlocker block(page.colors);int index=page.colors->findData(value);
    if(index<0){index=4;if(page.colors->count()==4)page.colors->addItem({},value);page.colors->setItemText(index,ui::tr("自定义","Custom"));page.colors->setItemData(index,value);page.colors->setItemIcon(index,note_swatch(color(value)));}
    page.colors->setCurrentIndex(index);auto name=color(value).name().toUpper();page.colors->setToolTip(name);page.colors->setItemData(index,name,Qt::ToolTipRole);page.palette->setToolTip(name);page.palette->setIcon(note_swatch(color(value)));
}
void refresh_options() {
    bool selected=!page.selected.isEmpty();page.loading=true;
    for(auto control:std::initializer_list<QWidget*>{page.title,page.body,page.colors,page.done,page.pinned,page.has_due,page.palette,page.archive})control->setEnabled(selected);
    std::unique_ptr<QSettings> meta;if(selected)meta=std::make_unique<QSettings>(metadata(page.selected),QSettings::IniFormat);
    page.done->setChecked(selected&&meta->value("note/done",0).toBool());page.pinned->setChecked(selected&&meta->value("note/pinned",0).toBool());
    auto stamp=selected?meta->value("note/due",0).toULongLong():0;page.has_due->setChecked(stamp>116444736000000000ULL);page.due->setEnabled(selected&&page.has_due->isChecked());
    page.due->setDateTime(stamp>116444736000000000ULL?QDateTime::fromMSecsSinceEpoch(qint64((stamp-116444736000000000ULL)/10000)):QDateTime::currentDateTime().addSecs(3600));
    select_note_color(selected?meta->value("note/color",rgb(QColor("#a6e4ca"))).toInt():rgb(QColor("#a6e4ca")));
    page.archive->setText(selected&&meta->value("note/archived",0).toBool()?ui::tr("还原便签","Restore note"):ui::tr("归档便签","Archive note"));page.loading=false;
}
bool save_page() {
    if(!page.window||page.loading||page.selected.isEmpty()) return true;
    page.save->stop();
    if(!page.dirty&&!page.body->document()->isModified())return true;
    if(!write(page.selected,page.body->toPlainText())) { page.status->setText(save_error());return false; }
    QSettings meta(metadata(page.selected),QSettings::IniFormat);meta.setValue("note/title",page.title->text());meta.sync();
    if(meta.status()!=QSettings::NoError) { page.status->setText(ui::tr("标题保存失败，请保留编辑区后重试。","Title could not be saved. Keep this editor open and retry."));return false; }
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
    if(notify&&!page.fixture)api.notes_changed();return true;
}
bool set_pinned(bool enabled) {
    if(page.loading||page.selected.isEmpty()||!save_page())return false;auto path=page.selected;
    if(page.fixture)return set_metadata("note/pinned",int(enabled),false);
    if(enabled){if(!set_metadata("note/pinned",1,false))return false;note_open(w(path),0);if(!pins.contains(path)){set_metadata("note/pinned",0,false);refresh_options();return false;}}
    else {if(pins.contains(path)){note_close(w(path));if(pins.contains(path)){page.status->setText(save_error());refresh_options();return false;}}if(!set_metadata("note/pinned",0,false))return false;}
    api.notes_changed();refresh_options();return true;
}
void save_due() {
    if(page.loading||page.selected.isEmpty())return;qulonglong stamp=page.has_due->isChecked()?qulonglong(page.due->dateTime().toMSecsSinceEpoch())*10000+116444736000000000ULL:0;
    if(set_metadata("note/due",QString::number(stamp),false)){set_metadata("note/notified",0);page.due->setEnabled(page.has_due->isChecked());}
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
    page.body->setPlainText(lines.join('\n'));if(save_page()){page.done->setChecked(all);list_notes();}
}
void taskControls(QVBoxLayout* layout,QWidget* root){
    auto row=new QHBoxLayout;layout->addLayout(row);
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
        for(int n:{10,30,60,1440})menu.addAction(ui::tr("%1 分钟后","In %1 minutes").arg(n))->setData(n);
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
    bool valid=false;auto content=read(next,&valid);
    if(!valid||!save_page()) { QSignalBlocker block(page.list);page.list->setCurrentRow(-1);for(int n=0;n<page.list->count();++n) if(page.list->item(n)->data(Qt::UserRole).toString()==page.selected) { page.list->setCurrentRow(n);break; }if(!valid) page.status->setText(ui::tr("便签超过 1 MiB 或无法读取，原文件已保留。","The note exceeds 1 MiB or cannot be read. The original file is preserved."));return; }
    page.loading=true;page.selected=next;page.dirty=false;QSettings meta(metadata(next),QSettings::IniFormat);page.title->setText(meta.value("note/title",content.section('\n',0,0)).toString());page.body->setDocument(document(next));release_idle_documents();page.loading=false;refresh_options();
}
bool matches_note_filter(bool archived,bool done,int filter) {return archived==(filter==-2)&&(filter<0||done==(filter==1));}
NoteIndex scanNotes(QString root,QString query,int filter,QHash<QString,IndexedNote> prior){
    NoteIndex result;qsizetype remaining=8*1024*1024; // 16 MiB UTF-16 body budget
    for(auto const& info:QDir(root).entryInfoList({"note-*.txt"},QDir::Files,QDir::Time)){
        auto path=info.absoluteFilePath();auto metaPath=metadata(path);
        auto modified=info.lastModified().toMSecsSinceEpoch(),mtime=QFileInfo(metaPath).lastModified().toMSecsSinceEpoch();
        auto row=prior.value(path);
        if(!prior.contains(path)||row.modified!=modified||row.metaTime!=mtime||row.bytes!=info.size()||(!row.cached&&!query.isEmpty())){
            QSettings meta(metaPath,QSettings::IniFormat);
            row.content=read(path);++result.reads;row.cached=true;
            row.title=meta.value("note/title",row.content.section('\n',0,0)).toString().trimmed();
            row.summary=row.content.simplified().left(55);
            row.done=meta.value("note/done",0).toBool();row.archived=meta.value("note/archived",0).toBool();
            row.tint=meta.value("note/color",rgb(QColor("#a6e4ca"))).toInt();
            row.modified=modified;row.metaTime=mtime;row.bytes=info.size();
        }
        if(matches_note_filter(row.archived,row.done,filter)&&(query.isEmpty()||row.title.contains(query,Qt::CaseInsensitive)||row.content.contains(query,Qt::CaseInsensitive)))result.hits<<path;
        if(row.content.size()>remaining){row.content=row.content.left(300);row.cached=false;}
        remaining-=std::min(remaining,row.content.size());
        result.items.insert(path,row);
    }
    return result;
}
void applyIndex(NoteIndex data){
    if(!page.window||page.dirty||page.body->document()->isModified())return;
    auto selected=page.focusNext.isEmpty()?page.selected:page.focusNext;page.focusNext.clear();
    QSignalBlocker block(page.list);auto scroll=page.list->verticalScrollBar()->value();
    QHash<QString,QListWidgetItem*> rows;
    for(int n=0;n<page.list->count();++n){auto item=page.list->item(n);rows.insert(item->data(Qt::UserRole).toString(),item);}
    int at=0;QListWidgetItem* current=nullptr;
    for(auto const& path:data.hits){
        auto const row=data.items.value(path);auto item=rows.take(path);
        if(!item){item=new QListWidgetItem;item->setData(Qt::UserRole,path);page.list->insertItem(at,item);}
        else if(page.list->item(at)!=item){page.list->takeItem(page.list->row(item));page.list->insertItem(at,item);}
        auto title=row.title.isEmpty()?ui::tr("未命名便签","Untitled note"):row.title;
        auto text=(row.done?ui::tr("已完成 · ","Done · "):QString{})+title+"\n"+row.summary;
        if(item->text()!=text)item->setText(text);
        if(item->data(Qt::UserRole+1)!=row.tint){item->setIcon(note_swatch(color(row.tint)));item->setData(Qt::UserRole+1,row.tint);}
        item->setToolTip(row.content.left(300));if(path==selected)current=item;++at;
    }
    for(auto item:rows)delete item;
    page.index=std::move(data.items);
    if(!current)current=page.list->item(0);
    if(current){page.list->setCurrentItem(current);select_item();if(selected==page.selected)page.list->verticalScrollBar()->setValue(scroll);}
    else if(!page.selected.isEmpty()||page.title->isEnabled()){
        page.loading=true;page.selected.clear();page.title->clear();auto empty=new QTextDocument(page.body);
        empty->setDocumentLayout(new QPlainTextDocumentLayout(empty));page.body->setDocument(empty);release_idle_documents();page.loading=false;refresh_options();
    }
}
void list_notes(){
    if(!page.window||!save_page())return;
    auto stamp=++page.epoch;
    if(page.scanning){page.rerun=true;return;}
    auto root=fixture_notes_root.isEmpty()?s(state.data)+"/notes":fixture_notes_root;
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
    if(page.fixture||page.scanning||!page.query->text().isEmpty()){list_notes();return;}
    auto item=page.list->currentItem();if(!item||item->data(Qt::UserRole).toString()!=page.selected)return;
    auto text=page.body->toPlainText(),title=page.title->text().trimmed();
    if(title.isEmpty())title=ui::tr("未命名便签","Untitled note");
    item->setText((page.done->isChecked()?ui::tr("已完成 · ","Done · "):QString{})+title+"\n"+text.simplified().left(55));
    item->setToolTip(text.left(300));
}
}
void desktop_layer(HWND window) { if(auto owner=lb::desktop_layer::host()) SetWindowLongPtrW(window,GWLP_HWNDPARENT,LONG_PTR(owner));lb::desktop_layer::place(window,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE); }
void note_open(wchar_t const* file,int activate) { QString path=s(file);if(auto found=pins.find(path);found!=pins.end()) { found->second->reload();found->second->show();if(!activate) desktop_layer(reinterpret_cast<HWND>(found->second->winId()));if(activate) { found->second->raise();found->second->activateWindow();found->second->activate_body(); }return; }bool readable=false;read(path,&readable);if(!readable) { QMessageBox::warning(nullptr,ui::tr("无法打开便签","Cannot open note"),ui::tr("便签超过 1 MiB、编码无效或无法读取。原文件保持不变。","The note exceeds 1 MiB, has invalid encoding, or cannot be read. The original file is unchanged."));return; }auto note=new Note(path);pins[path]=note;QSettings meta(metadata(path),QSettings::IniFormat);meta.setValue("note/pinned",1);meta.sync();note->show();if(activate) { note->activateWindow();note->activate_body(); }notes_refresh_page(); }
void note_close(wchar_t const* file) { auto found=pins.find(s(file));if(found!=pins.end()) found->second->close(); }
int notes_shutdown(int preserve) { if(!save_page()) return 0;preserving=preserve!=0;auto copy=pins;for(auto const& pin:copy) pin.second->close();preserving=false;return pins.empty(); }
void refresh_notes() { for(auto const& pin:pins) pin.second->reload();notes_refresh_page(); }
bool finish_linked_note(QString const& file) {
    auto f=task_link::service();UiFocusState now{};
    if(!f||file.isEmpty()||!f->read(&now)||task_link::linked(now)!=file||!save_page())return false;
    QSettings meta(metadata(file),QSettings::IniFormat);
    meta.setValue("note/done",1);meta.sync();if(meta.status()!=QSettings::NoError)return false;
    task_link::stop(file);
    if(page.window){page.index.clear();notes_refresh_page();}
    if(api.notes_changed)api.notes_changed();return true;
}
void notes_refresh_page() { if(page.window) list_notes(); }
bool notes_flush() { return save_page(); }
bool notes_flush_all() { bool ok=save_page();for(auto const& pin:pins) ok=pin.second->save()&&ok;return ok; }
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
        QSettings meta(metadata(path),QSettings::IniFormat);meta.clear();meta.setValue("note/title",path==active?ui::tr("设计下一步","Design the next step"):path==completed?ui::tr("已完成的想法","Finished idea"):ui::tr("归档的记录","Archived record"));meta.setValue("note/done",path==completed?1:0);meta.setValue("note/archived",path==archived?1:0);meta.setValue("note/color",rgb(QColor("#a6e4ca")));meta.sync();fixtures=fixtures&&meta.status()==QSettings::NoError;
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
    auto select_path=[](QString const& path){for(int n=0;n<page.list->count();++n)if(page.list->item(n)->data(Qt::UserRole).toString()==path){page.list->setCurrentRow(n);return page.selected==path;}return false;};
    bool filters=page.list->count()==2;
    page.filter->setCurrentIndex(1);filters=filters&&page.list->count()==1&&page.selected==active;
    page.filter->setCurrentIndex(2);filters=filters&&page.list->count()==1&&page.selected==completed;
    page.filter->setCurrentIndex(3);filters=filters&&page.list->count()==1&&page.selected==archived;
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
    QImage manager_frame(manager->size(),QImage::Format_ARGB32);manager_frame.fill(state.dark?QColor("#11151c"):QColor("#f4f7f5"));manager->render(&manager_frame);report["manager_rendered"]=manager_frame.save(directory+"/cpp-notes-manager.png");
    auto previous_theme=state.dark;state.dark=!previous_theme;QEvent palette_event(QEvent::ApplicationPaletteChange);QApplication::sendEvent(manager,&palette_event);report["manager_live_theme_updates"]=page.list->styleSheet().contains(state.dark?"#192330":"#edf2f2")&&page.body->styleSheet().contains(state.dark?"#18222f":"#fbfdfc");state.dark=previous_theme;QApplication::sendEvent(manager,&palette_event);
    report["manager_fixture_does_not_create_desktop_windows"]=pins.size()==initial_pins;
    auto idleKey=directory+"/idle-test.txt";auto dirtyKey=directory+"/dirty-test.txt";
    document(idleKey);auto dirtyDoc=document(dirtyKey);dirtyDoc->setModified(true);
    auto openDoc=page.body->document();release_idle_documents();
    report["evict_idle_keep_dirty_and_active"]=!documents.contains(idleKey)&&documents.contains(dirtyKey)&&page.body->document()==openDoc;
    dirtyDoc->setModified(false);release_idle_documents();
    QPointer<QWidget> guardedManager(manager);dialogs::color_fixture=[](QColor const&,QWidget* owner,QString const&){delete owner;return QColor("#ff1234");};page.palette->click();dialogs::color_fixture=previousPicker;report["palette_owner_destroyed_during_dialog"]=guardedManager.isNull();manager=nullptr;
    bool ok=true;for(auto value:report) ok=ok&&value.toBool();report["passed"]=ok;QSaveFile output(directory+"/notes-ui-checks.json");if(!output.open(QIODevice::WriteOnly)) return false;auto bytes=QJsonDocument(report).toJson();return output.write(bytes)==bytes.size()&&output.commit()&&ok;
}
QWidget* notes_page(QWidget* parent) {
    if(page.window) { notes_refresh_page();return page.window; }
    page=Page{};auto root=new NotesRoot(parent);page.window=root;root->setObjectName("notesManager");
    QObject::connect(root,&QObject::destroyed,qApp,[]{QTimer::singleShot(0,qApp,release_idle_documents);});
    auto outer=new QVBoxLayout(root);outer->setContentsMargins(0,0,0,0);outer->setSpacing(16);
    auto title=label(ui::tr("留住想法，也完成它。","Keep your ideas. Get things done."),"section");title->setMinimumHeight(30);outer->addWidget(title);
    auto top=new QHBoxLayout;top->setSpacing(10);
    page.query=new QLineEdit;page.query->setPlaceholderText(ui::tr("搜索标题或正文…","Search titles or notes…"));top->addWidget(page.query,1);
    page.filter=new QComboBox;page.filter->setEditable(false);
    page.filter->addItem(ui::tr("全部","All"),-1);page.filter->addItem(ui::tr("待办","Active"),0);page.filter->addItem(ui::tr("已完成","Completed"),1);page.filter->addItem(ui::tr("归档","Archived"),-2);top->addWidget(page.filter);
    top->addWidget(button(ui::tr("＋ 新建便签","＋ New note"),[]{
        if(!save_page())return;
        auto directory=fixture_notes_root.isEmpty()?s(state.data)+"/notes":fixture_notes_root;
        auto path=directory+"/note-"+QUuid::createUuid().toString(QUuid::Id128)+".txt";
        if(!QDir().mkpath(directory)||!write(path,{})){page.status->setText(save_error());return;}
        QSettings meta(metadata(path),QSettings::IniFormat);meta.setValue("note/title",ui::tr("未命名便签","Untitled note"));meta.setValue("note/color",rgb(QColor("#a6e4ca")));meta.sync();
        if(meta.status()!=QSettings::NoError){page.status->setText(save_error());return;}
        {QSignalBlocker a(page.query),b(page.filter);page.query->clear();page.filter->setCurrentIndex(0);}page.focusNext=path;list_notes();
        for(int n=0;n<page.list->count();++n)if(page.list->item(n)->data(Qt::UserRole).toString()==path){page.list->setCurrentRow(n);break;}
        if(!page.fixture)api.notes_changed();page.body->setFocus();
    },nullptr,"primary"));
    page.archive=button(ui::tr("归档便签","Archive note"),[]{
        if(page.selected.isEmpty()||!save_page())return;auto path=page.selected;QSettings meta(metadata(path),QSettings::IniFormat);bool archiving=!meta.value("note/archived",0).toBool();
        if(archiving&&!set_pinned(false))return;
        if(set_metadata("note/archived",int(archiving)))list_notes();
    });top->addWidget(page.archive);outer->addLayout(top);
    auto row=new QHBoxLayout;row->setSpacing(16);page.list=new QListWidget;page.list->setFixedWidth(260);page.list->setWordWrap(false);page.list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);page.list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    page.list->setStyleSheet(state.dark?"QListWidget {background:#192330;border:0;border-radius:10px;outline:0;} QListWidget::item {padding:12px;} QListWidget::item:selected {background:#345347;}":"QListWidget {background:#edf2f2;border:0;border-radius:10px;outline:0;} QListWidget::item {padding:12px;} QListWidget::item:selected {background:#cce8db;}");row->addWidget(page.list);
    auto editor=new QFrame;editor->setObjectName("surface");auto v=new QVBoxLayout(editor);v->setContentsMargins(18,18,18,18);v->setSpacing(12);
    page.title=new QLineEdit;page.title->setPlaceholderText(ui::tr("便签标题","Title"));page.title->setMaxLength(160);
    page.body=new QPlainTextEdit;page.body->setPlaceholderText(ui::tr("写下想法、清单或下一步行动…","Write an idea, a list, or your next step…"));page.body->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    page.body->setStyleSheet(state.dark?"QPlainTextEdit {background:#18222f;border:1px solid #344253;border-radius:10px;padding:10px;}":"QPlainTextEdit {background:#fbfdfc;border:1px solid #c9d7d0;border-radius:10px;padding:10px;}");
    v->addWidget(page.title);v->addWidget(page.body,1);taskControls(v,root);
    auto options=new QHBoxLayout;page.done=new QCheckBox(ui::tr("已完成","Completed"));page.pinned=new QCheckBox(ui::tr("贴到桌面","Pin to desktop"));options->addWidget(page.done);options->addWidget(page.pinned);options->addStretch();
    page.colors=new QComboBox;page.colors->setEditable(false);page.colors->setSizeAdjustPolicy(QComboBox::AdjustToContents);page.colors->setMinimumContentsLength(9);page.colors->setIconSize(QSize(16,16));
    struct Preset{char const* zh;char const* en;char const* hex;};
    for(auto preset:{Preset{"薄荷","Mint","#a6e4ca"},Preset{"海蓝","Blue","#9ac8ff"},Preset{"暖砂","Amber","#f5d18e"},Preset{"蔷薇","Rose","#efb5c5"}})page.colors->addItem(note_swatch(QColor(preset.hex)),ui::tr(preset.zh,preset.en),rgb(QColor(preset.hex)));
    options->addWidget(page.colors);page.palette=button(ui::tr("调色板","Palette"),[]{if(page.selected.isEmpty())return;QPointer<QWidget> window(page.window);auto selected=page.selected;auto chosen=ui::dialogs::color(color(page.colors->currentData().toInt()),page.window,ui::tr("便签颜色","Note color"));if(window&&page.window==window&&page.selected==selected&&chosen.isValid()&&set_metadata("note/color",rgb(chosen))){select_note_color(rgb(chosen));list_notes();}});options->addWidget(page.palette);v->addLayout(options);
    auto reminder=new QHBoxLayout;page.has_due=new QCheckBox(ui::tr("到期提醒","Remind me"));page.due=new QDateTimeEdit(QDateTime::currentDateTime().addSecs(3600));page.due->setCalendarPopup(true);page.due->setDisplayFormat("yyyy-MM-dd HH:mm");reminder->addWidget(page.has_due);reminder->addWidget(page.due);reminder->addStretch();v->addLayout(reminder);
    page.status=label(ui::tr("自动保存到本机。设置到期提醒或贴到桌面后，关闭设置窗口仍会保留后台。","Saved automatically on this device. Reminders and desktop notes stay active after you close settings."),"muted",true);v->addWidget(page.status);row->addWidget(editor,1);outer->addLayout(row,1);
    page.save=new QTimer(root);page.save->setSingleShot(true);page.save->setInterval(300);
    QObject::connect(page.save,&QTimer::timeout,root,[]{refreshSavedRow();});
    QObject::connect(page.title,&QLineEdit::textChanged,root,[]{if(!page.loading){page.dirty=true;page.save->start();}});
    QObject::connect(page.body,&QPlainTextEdit::textChanged,root,[]{if(!page.loading){page.dirty=true;page.save->start();}});
    page.debounce=new QTimer(root);page.debounce->setSingleShot(true);
    QObject::connect(page.debounce,&QTimer::timeout,root,[]{list_notes();});
    QObject::connect(page.query,&QLineEdit::textChanged,root,[]{++page.epoch;if(page.fixture)list_notes();else page.debounce->start(140);});QObject::connect(page.filter,&QComboBox::currentIndexChanged,root,[]{list_notes();});QObject::connect(page.list,&QListWidget::currentItemChanged,root,[]{select_item();});
    QObject::connect(page.done,&QCheckBox::toggled,root,[](bool checked){if(!page.loading&&set_metadata("note/done",int(checked)))list_notes();});
    QObject::connect(page.pinned,&QCheckBox::toggled,root,[](bool checked){if(!page.loading){set_pinned(checked);refresh_options();}});
    QObject::connect(page.colors,&QComboBox::currentIndexChanged,root,[]{if(!page.loading&&set_metadata("note/color",page.colors->currentData()))list_notes();});
    QObject::connect(page.has_due,&QCheckBox::toggled,root,[]{save_due();});QObject::connect(page.due,&QDateTimeEdit::dateTimeChanged,root,[]{save_due();});
    root->attach(page.list,page.body);refresh_options();list_notes();return root;
}
}
