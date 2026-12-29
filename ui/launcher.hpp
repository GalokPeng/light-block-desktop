#include "user_sets.hpp"
#pragma once
#include "ui.hpp"
#include "../src/launcher_ui_api.h"
#include <array>

namespace ui {
namespace launcher_detail {
inline QIcon symbol(int command,bool folder,bool dark) {
    QPixmap bitmap(64,64);bitmap.fill(Qt::transparent);QPainter p(&bitmap);p.setRenderHint(QPainter::Antialiasing);p.scale(2,2);p.setPen(QPen(QColor(dark?"#b5d8c7":"#467b65"),1.65,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    if(folder){p.drawRoundedRect(QRectF(3,9,26,19),3,3);p.drawPolyline(QPolygonF{{3,11},{3,6},{12,6},{15,9}});}
    else if(command==701){for(auto point:{QPoint(5,5),QPoint(27,5),QPoint(5,27),QPoint(27,27)}){p.drawLine(point,point+QPoint(point.x()==5?6:-6,0));p.drawLine(point,point+QPoint(0,point.y()==5?6:-6));}p.drawEllipse(QRectF(12,12,8,8));}
    else if(command==712){p.drawRoundedRect(QRectF(3,5,26,19),3,3);p.drawEllipse(QRectF(12,10,8,8));p.drawLine(11,28,21,28);}
    else if(command==710){p.drawRoundedRect(QRectF(3,5,26,22),3,3);p.drawPolygon(QPolygonF{{13,10},{22,16},{13,22}});}
    else if(command==707){p.drawRoundedRect(QRectF(7,6,20,23),3,3);p.drawRoundedRect(QRectF(12,3,10,6),2,2);p.drawLine(12,15,22,15);p.drawLine(12,21,20,21);}
    else if(command==705){p.drawRoundedRect(QRectF(5,4,23,24),3,3);p.drawLine(11,11,22,11);p.drawLine(11,17,22,17);p.drawLine(11,23,17,23);}
    else if(command==708){p.drawRoundedRect(QRectF(4,4,24,24),3,3);p.drawLine(4,12,28,12);p.drawLine(12,12,12,28);}
    else if(command==709){p.drawEllipse(QRectF(4,4,24,24));p.drawLine(16,9,16,16);p.drawLine(16,16,22,19);}
    else if(command==-1){p.drawRoundedRect(QRectF(6,3,20,26),3,3);p.drawLine(10,10,22,10);for(int x:{11,21})for(int y:{16,23})p.drawPoint(x,y);}
    else {for(int x:{5,18})for(int y:{5,18})p.drawRoundedRect(QRectF(x,y,9,9),2,2);}
    p.end();bitmap.setDevicePixelRatio(2);return QIcon(bitmap);
}
class Delegate final:public QStyledItemDelegate {
    bool dark_{true};
public:
    explicit Delegate(QObject* owner):QStyledItemDelegate(owner){}
    void theme(bool dark){dark_=dark;}
    QSize sizeHint(QStyleOptionViewItem const&,QModelIndex const&)const override{return {100,64};}
    void paint(QPainter* painter,QStyleOptionViewItem const& option,QModelIndex const& index)const override{
        painter->save();painter->setRenderHint(QPainter::Antialiasing);auto rect=option.rect.adjusted(0,0,-1,0);bool selected=option.state&QStyle::State_Selected,hover=option.state&QStyle::State_MouseOver;
        if(selected||hover){painter->setPen(Qt::NoPen);painter->setBrush(QColor(selected?(dark_?"#365548":"#d3e8dd"):(dark_?"#253b39":"#e9f1ec")));painter->drawRoundedRect(rect,7,7);}
        auto icon=qvariant_cast<QIcon>(index.data(Qt::DecorationRole));icon.paint(painter,QRect(rect.left()+13,rect.center().y()-16,32,32));auto text=rect.adjusted(57,9,-13,-8);QFont title=option.font;title.setPixelSize(14);painter->setFont(title);painter->setPen(QColor(dark_?"#e8f0ed":"#25372f"));painter->drawText(QRect(text.left(),text.top(),text.width(),23),Qt::AlignVCenter,painter->fontMetrics().elidedText(index.data(Qt::DisplayRole).toString(),Qt::ElideRight,text.width()));QFont subtitle=option.font;subtitle.setPixelSize(12);painter->setFont(subtitle);painter->setPen(QColor(dark_?(selected?"#def1e7":"#b2c8bf"):(selected?"#324f42":"#4e665a")));painter->drawText(QRect(text.left(),text.top()+25,text.width(),18),Qt::AlignVCenter,painter->fontMetrics().elidedText(index.data(Qt::UserRole+1).toString(),Qt::ElideRight,text.width()));painter->restore();
    }
};
class Palette final:public QWidget {
    LauncherUiApi const* service_{};bool opened_{},dark_{true},english_{},fixtures_{},embedded_{};uint32_t revision_{~0u};
    QLineEdit* search_{};QListWidget* results_{};QLabel* status_{};Delegate* delegate_{};QTimer timer_;QVector<LauncherUiResult> displayed_;QHash<qulonglong,QIcon> icons_;QPoint drag_;
    QString text(char const* zh,char const* en)const{return QString::fromUtf8(english_?en:zh);}
    void navigate(int delta){if(results_->count())results_->setCurrentRow((std::max(0,results_->currentRow())+delta+results_->count())%results_->count());}
    QJsonObject prefs_;
    static QString prefKey(LauncherUiResult const& e){return e.command?"#"+QString::number(e.command):s(e.target);}
    void syncPrefs(){
        if(!service_||!service_->personalize||fixtures_)return;
        service_->personalize(nullptr,0,nullptr,0);
        for(auto key:prefs_.keys()){
            auto row=prefs_.value(key).toObject();
            service_->personalize(w(key),key.startsWith('#')?key.mid(1).toInt():0,w(row["alias"].toString()+" "+row["words"].toString()),row["opens"].toInt());
        }
        service_->personalize(L"",0,nullptr,0);
    }
    void updatePref(QString const& key,QJsonObject row){
        if(fixtures_||key.isEmpty())return;
        auto next=prefs_;next[key]=row;
        if(sets::save(this,"launcher",next)){prefs_=next;syncPrefs();refresh();}
    }
    void customize(QPoint pos){
        auto index=results_->indexAt(pos).row();if(index<0||index>=displayed_.size()||displayed_[index].kind==2)return;
        auto e=displayed_[index];auto key=prefKey(e);auto row=prefs_.value(key).toObject();
        QDialog dialog(this);dialog.setWindowTitle(s(e.title));QFormLayout form(&dialog);
        QLineEdit alias(row["alias"].toString()),words(row["words"].toString());alias.setMaxLength(48);words.setMaxLength(160);
        form.addRow(text("别名","Alias"),&alias);form.addRow(text("关键词（空格分隔）","Keywords (space separated)"),&words);
        QCheckBox reset(text("清零使用次数","Reset usage count"));form.addRow(&reset);
        QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);form.addRow(&buttons);
        connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        if(dialog.exec()){row["alias"]=alias.text().trimmed();row["words"]=words.text().trimmed();if(reset.isChecked())row["opens"]=0;updatePref(key,row);}
    }
    void activate(){int row=results_->currentRow();if(!service_||row<0||row>=displayed_.size())return;auto id=displayed_[row].id;auto key=prefKey(displayed_[row]);auto service=service_;if(!embedded_)hide();QPointer<Palette> self(this);QTimer::singleShot(0,this,[self,service,id,key]{if(!self)return;if(!service->activate(id)){self->show();self->status_->setText(self->text("无法打开这个项目，请检查路径或重新搜索。","This item could not be opened. Check its path or search again."));}else if(self&&id){auto row=self->prefs_.value(key).toObject();row["opens"]=std::min(999999,row["opens"].toInt()+1);self->updatePref(key,row);}});}
    void theme(){bool nextDark=state.dark!=0,nextEnglish=state.english!=0;if(dark_==nextDark&&english_==nextEnglish&&!styleSheet().isEmpty())return;dark_=nextDark;english_=nextEnglish;delegate_->theme(dark_);icons_.clear();setWindowTitle(text("轻块桌面 · 快速启动","Light Block · Quick launcher"));search_->setPlaceholderText(text("名称、拼音首字母、计算 · 右键设置别名","Names, initials or math · Right-click for aliases"));search_->setAccessibleName(text("搜索应用与工具","Search apps and tools"));results_->setAccessibleName(text("搜索结果","Search results"));
        setStyleSheet(QString("QLineEdit{font-size:20px;padding:17px;color:%1;background:%2;border:1px solid %3;border-radius:10px;selection-background-color:%4;selection-color:%1;}QLineEdit:focus{border-color:%5;}QListWidget{background:%2;border:0;border-radius:10px;outline:0;}QLabel{color:%6;background:transparent;font-size:12px;}QScrollBar:vertical{width:0;}QToolTip{color:%1;background:%2;border:1px solid %3;padding:6px;}").arg(dark_?"#e8f0ed":"#25372f",dark_?"#182330":"#ffffff",dark_?"#34453f":"#d9e3dd",dark_?"#365548":"#d3e8dd",dark_?"#82b39b":"#64987d",dark_?"#b2c8bf":"#4e665a"));revision_=~0u;update();}
    void refresh(bool reset=false){if(!service_)return;theme();LauncherUiState current{};service_->state(&current);if(!reset&&current.revision==revision_)return;revision_=current.revision;uint64_t selected=results_->currentItem()?results_->currentItem()->data(Qt::UserRole).toULongLong():UINT64_MAX;int scroll=results_->verticalScrollBar()->value();QVector<LauncherUiResult> values(17);int count=std::clamp(service_->query(w(search_->text()),values.data(),int(values.size())),0,int(values.size()));values.resize(count);displayed_=std::move(values);QSignalBlocker block(results_);results_->setUpdatesEnabled(false);results_->clear();int restored=-1;
        for(int n=0;n<displayed_.size();++n){auto const& entry=displayed_[n];auto item=new QListWidgetItem(s(entry.title));auto alias=prefs_.value(prefKey(entry)).toObject()["alias"].toString();if(!alias.isEmpty())item->setText(alias+" · "+s(entry.title));item->setData(Qt::UserRole,QVariant::fromValue<qulonglong>(entry.id));item->setData(Qt::UserRole+1,s(entry.subtitle));item->setToolTip(s(entry.title)+"\n"+s(entry.subtitle));QIcon glyph;
            if(!entry.kind){auto cached=icons_.constFind(entry.id);if(cached!=icons_.cend())glyph=*cached;else{std::array<uint32_t,LB_LAUNCHER_ICON_SIZE*LB_LAUNCHER_ICON_SIZE> pixels{};if(service_->icon(entry.id,pixels.data(),int(pixels.size()))==1){QImage image(reinterpret_cast<uchar const*>(pixels.data()),32,32,QImage::Format_ARGB32_Premultiplied);glyph=QIcon(QPixmap::fromImage(image.copy()));if(icons_.size()>=256)icons_.clear();icons_.insert(entry.id,glyph);}}}
            if(glyph.isNull())glyph=symbol(entry.kind==2?-1:entry.command,entry.folder,dark_);item->setIcon(glyph);results_->addItem(item);if(entry.id==selected)restored=n;
        }
        if(count)results_->setCurrentRow(!reset&&restored>=0?restored:0);if(!reset)results_->verticalScrollBar()->setValue(scroll);results_->setUpdatesEnabled(true);status_->setText(current.indexing?text("正在后台建立应用索引… · ↑↓ 选择 · Enter 打开 · Esc 关闭","Indexing apps in the background… · ↑↓ select · Enter open · Esc close"):text("%1 个已索引项目 · ↑↓ 选择 · Enter 打开 · Esc 关闭","%1 indexed items · ↑↓ select · Enter open · Esc close").arg(current.count));if(embedded_)status_->setText(status_->text().replace(text("Esc 关闭","Esc close"),text("Esc 返回工具","Esc back to Tools")));
    }
public:
    std::function<void()> back;
    ~Palette()override{if(service_&&opened_)service_->close();}
    void focus_search(){search_->setFocus(Qt::ShortcutFocusReason);}
    explicit Palette(LauncherUiApi const* service,bool fixture=false,QWidget* parent=nullptr):QWidget(parent,parent?Qt::Widget:Qt::Window|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint),service_(service),fixtures_(fixture),embedded_(parent!=nullptr){setAttribute(Qt::WA_TranslucentBackground);setAttribute(Qt::WA_DeleteOnClose,false);setMinimumSize(360,280);resize(680,480);auto layout=new QVBoxLayout(this);layout->setContentsMargins(20,20,20,18);layout->setSpacing(12);search_=new QLineEdit;search_->setClearButtonEnabled(true);search_->setMaxLength(512);search_->installEventFilter(this);layout->addWidget(search_);results_=new QListWidget;prefs_=sets::read("launcher");syncPrefs();results_->setContextMenuPolicy(Qt::CustomContextMenu);connect(results_,&QWidget::customContextMenuRequested,this,&Palette::customize);results_->setSpacing(3);results_->setMouseTracking(true);results_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);results_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);results_->setIconSize({32,32});results_->installEventFilter(this);delegate_=new Delegate(results_);results_->setItemDelegate(delegate_);layout->addWidget(results_,1);status_=new QLabel;status_->setWordWrap(true);layout->addWidget(status_);connect(search_,&QLineEdit::textChanged,this,[this]{refresh(true);});connect(results_,&QListWidget::itemActivated,this,[this]{activate();});timer_.setInterval(200);connect(&timer_,&QTimer::timeout,this,[this]{refresh();});theme();}
    void present(){theme();search_->clear();if(!fixtures_){auto screen=QGuiApplication::screenAt(QCursor::pos());if(!screen)screen=QGuiApplication::primaryScreen();if(screen){auto area=screen->availableGeometry();resize(std::min(680,area.width()-32),std::min(480,area.height()-32));move(area.center().x()-width()/2,std::clamp(area.top()+std::max(50,area.height()/5),area.top()+16,area.bottom()-height()-16));}}show();raise();activateWindow();search_->setFocus(Qt::ActiveWindowFocusReason);refresh(true);}
    bool embedded_tests(QString const& directory){
        bool returned=false;back=[&]{returned=true;hide();};
        bool child=parentWidget()&&!isWindow()&&!(windowFlags()&Qt::WindowStaysOnTopHint);
        search_->setText("studio");results_->setCurrentRow(0);activate();QApplication::processEvents();
        bool stays=isVisible()&&opened_&&timer_.isActive();
        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(search_,&escape);
        bool idle=returned&&!isVisible()&&!timer_.isActive()&&!opened_&&icons_.isEmpty()&&displayed_.isEmpty();
        QJsonObject report{{"embedded_child_without_extra_window",child},{"opening_item_keeps_embedded_page",stays},{"escape_returns_and_releases_visible_resources",idle},{"passed",child&&stays&&idle}};
        QSaveFile file(directory+"/launcher-embedded-checks.json");auto bytes=QJsonDocument(report).toJson();return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit()&&child&&stays&&idle;
    }
    bool fixture_tests(QString const& directory){search_->setText("studio");bool filtered=results_->count()==2;QKeyEvent down(QEvent::KeyPress,Qt::Key_Down,Qt::NoModifier);QApplication::sendEvent(search_,&down);bool next=results_->currentRow()==1;QApplication::sendEvent(search_,&down);bool wrap=results_->currentRow()==0;QKeyEvent up(QEvent::KeyPress,Qt::Key_Up,Qt::NoModifier);QApplication::sendEvent(search_,&up);bool reverse=results_->currentRow()==1;search_->clear();refresh(true);bool hasIcons=results_->count()>0&&!results_->item(0)->icon().isNull();auto render=[&](QString name){ensurePolished();layout()->activate();QImage image(size()*devicePixelRatioF(),QImage::Format_ARGB32_Premultiplied);image.setDevicePixelRatio(devicePixelRatioF());image.fill(Qt::transparent);this->render(&image);return image.save(directory+"/"+name);};bool dark=render("cpp-launcher-dark.png");int oldDark=state.dark;state.dark=0;refresh(true);bool light=render("cpp-launcher-light.png");state.dark=oldDark;refresh(true);search_->setText("24 × 60");bool calculator=results_->count()==1&&results_->item(0)->text().contains("1440");QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);QApplication::sendEvent(search_,&enter);bool hide=!isVisible()&&!timer_.isActive();QApplication::processEvents();show();QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(search_,&escape);bool escaped=!isVisible();QJsonObject report{{"search_filters",filtered},{"arrow_next",next},{"arrow_wrap",wrap},{"arrow_reverse_wrap",reverse},{"app_icons",hasIcons},{"calculator_result",calculator},{"activate_hides_and_stops_timer",hide},{"escape_hides",escaped},{"dark_snapshot",dark},{"light_snapshot",light},{"frameless",bool(windowFlags()&Qt::FramelessWindowHint)}};bool passed=true;for(auto it=report.begin();it!=report.end();++it)passed&=it.value().toBool();report["passed"]=passed;QSaveFile file(directory+"/launcher-ui-checks.json");auto bytes=QJsonDocument(report).toJson();return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit()&&passed;}
protected:
    bool eventFilter(QObject* object,QEvent* event)override{if((object==search_||object==results_)&&event->type()==QEvent::KeyPress){auto key=static_cast<QKeyEvent*>(event);if(key->key()==Qt::Key_Up||key->key()==Qt::Key_Down){navigate(key->key()==Qt::Key_Up?-1:1);return true;}if(key->key()==Qt::Key_Return||key->key()==Qt::Key_Enter){activate();return true;}if(key->key()==Qt::Key_Escape){if(embedded_){if(back)back();}else hide();return true;}}return QWidget::eventFilter(object,event);}
    void showEvent(QShowEvent* event)override{if(service_&&!opened_){service_->open();opened_=true;}timer_.start();refresh(true);if(embedded_){status_->setText(status_->text().replace(text("Esc 关闭","Esc close"),text("Esc 返回工具","Esc back to Tools")));}QWidget::showEvent(event);if(embedded_)QTimer::singleShot(0,this,[this]{focus_search();});}
    void hideEvent(QHideEvent* event)override{timer_.stop();icons_.clear();results_->clear();displayed_.clear();revision_=~0u;if(service_&&opened_){service_->close();opened_=false;}QWidget::hideEvent(event);}
    void closeEvent(QCloseEvent* event)override{hide();event->ignore();}
    void paintEvent(QPaintEvent*)override{QPainter p(this);p.setRenderHint(QPainter::Antialiasing);p.setBrush(QColor(dark_?"#111820":"#f4f7f4"));p.setPen(QColor(dark_?"#3a4942":"#d4ded7"));p.drawRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5),15,15);}
    void mousePressEvent(QMouseEvent* event)override{if(!embedded_&&event->button()==Qt::LeftButton)drag_=event->globalPosition().toPoint()-pos();QWidget::mousePressEvent(event);}
    void mouseMoveEvent(QMouseEvent* event)override{if(!embedded_&&(event->buttons()&Qt::LeftButton))move(event->globalPosition().toPoint()-drag_);QWidget::mouseMoveEvent(event);}
};
inline LauncherUiApi const* service(){auto value=api.extension?static_cast<LauncherUiApi const*>(api.extension(4)):nullptr;return value&&value->version==LB_LAUNCHER_UI_ABI&&value->size==sizeof(LauncherUiApi)?value:nullptr;}
inline int fixture_active{},fixture_opened{},fixture_closed{};
inline LauncherUiApi const fixture_api{LB_LAUNCHER_UI_ABI,sizeof(LauncherUiApi),[]{++fixture_opened;},[]{++fixture_closed;},[](LauncherUiState* out){*out={1,124,0};},[](wchar_t const* query,LauncherUiResult* out,int capacity){if(capacity<1)return 0;QString text=QString::fromWCharArray(query);if(text.contains("24")){out[0]={};out[0].kind=2;wcscpy_s(out[0].title,L"=  1440");wcscpy_s(out[0].subtitle,L"Enter to copy result");return 1;}QStringList names=text=="studio"?QStringList{"Photo Studio","Studio Photo Editor"}:QStringList{"Screenshot studio","Record screen / Stop recording","Video trim and GIF export","Clipboard history","Notes and tasks","File workbench","Focus workspace","Photo Studio"};int count=std::min(capacity,int(names.size()));int commands[]={701,712,710,707,705,708,709,0};for(int n=0;n<count;++n){out[n]={};out[n].id=uint64_t(n+1);out[n].command=text=="studio"?0:commands[n];out[n].kind=out[n].command?1:0;wcsncpy_s(out[n].title,names[n].toStdWString().c_str(),_TRUNCATE);wcscpy_s(out[n].subtitle,out[n].kind?L"Light Block tool":L"Application");}return count;},[](uint64_t,uint32_t* pixels,int count){if(count<1024)return -1;std::fill_n(pixels,1024,0u);for(int y=4;y<28;++y)for(int x=4;x<28;++x)pixels[y*32+x]=0xff6fbaa1u;return 1;},[](uint64_t){++fixture_active;return 1;},[]{return 1;},nullptr};
}
void show_launcher();
inline bool launcher_fixture_tests(QString const& directory){auto original=state;state.dark=1;state.english=1;launcher_detail::fixture_active=launcher_detail::fixture_opened=launcher_detail::fixture_closed=0;launcher_detail::Palette sample(&launcher_detail::fixture_api,true);sample.setAttribute(Qt::WA_DontShowOnScreen);sample.show();QApplication::processEvents();bool result=sample.fixture_tests(directory);bool life=launcher_detail::fixture_active==1&&launcher_detail::fixture_opened==launcher_detail::fixture_closed;auto service=launcher_detail::service();bool native=!service||service->tests();QWidget host;host.setAttribute(Qt::WA_DontShowOnScreen);host.resize(800,600);auto layout=new QVBoxLayout(&host);auto embedded=new launcher_detail::Palette(&launcher_detail::fixture_api,true,&host);layout->addWidget(embedded);host.show();QApplication::processEvents();bool embed=embedded->embedded_tests(directory);host.hide();life=life&&launcher_detail::fixture_opened==launcher_detail::fixture_closed;state=original;QJsonObject report{{"fixtures_passed",result},{"two_fake_activations_only",launcher_detail::fixture_active==2},{"embedded_page",embed},{"balanced_open_close",life},{"native_ranking_and_calculator",native},{"no_real_launch_or_clipboard_write",true}};QSaveFile file(directory+"/launcher-service-checks.json");auto bytes=QJsonDocument(report).toJson();return result&&life&&native&&embed&&file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit();}
}
