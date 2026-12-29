#pragma once
#include "ui.hpp"
#include "../src/clipboard_ui_api.h"
#include <QtConcurrent>

namespace ui {
class ClipboardImage final:public QWidget {
    QImage image_;
public:
    explicit ClipboardImage(QWidget* parent=nullptr):QWidget(parent){setMinimumSize(180,180);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);}
    void set_image(QImage image){image_=std::move(image);update();}
    bool has_image()const{return !image_.isNull();}
    void paintEvent(QPaintEvent*)override {QPainter painter(this);painter.setRenderHint(QPainter::SmoothPixmapTransform);painter.setRenderHint(QPainter::Antialiasing);painter.setPen(Qt::NoPen);painter.setBrush(QColor(state.dark?"#111b24":"#edf3f0"));painter.drawRoundedRect(rect(),10,10);if(!image_.isNull()){auto size=image_.size().scaled(this->size()-QSize(20,20),Qt::KeepAspectRatio);painter.drawImage(QRect(QPoint((width()-size.width())/2,(height()-size.height())/2),size),image_);}}
};
class ClipboardDelegate final:public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(QStyleOptionViewItem const&,QModelIndex const&)const override{return {300,72};}
    void paint(QPainter* painter,QStyleOptionViewItem const& option,QModelIndex const& index)const override {
        painter->save();painter->setRenderHint(QPainter::Antialiasing);auto rect=QRectF(option.rect).adjusted(0,2,-2,-2);bool selected=option.state&QStyle::State_Selected;bool hover=option.state&QStyle::State_MouseOver;
        painter->setPen(QPen(QColor(selected?"#6f9f89":state.dark?"#2c394a":"#dce6e0"),selected?1.2:1));painter->setBrush(QColor(selected?(state.dark?"#304c43":"#d7eee2"):(hover?(state.dark?"#24333f":"#eff6f2"):(state.dark?"#182331":"#ffffff"))));painter->drawRoundedRect(rect,9,9);
        auto title=index.data(Qt::DisplayRole).toString().simplified();bool pinned=index.data(Qt::UserRole+2).toBool();if(pinned)title="★  "+title;painter->setPen(QColor(state.dark?"#edf3f5":"#263b33"));painter->setFont(option.font);painter->drawText(rect.adjusted(13,9,-13,-29),Qt::AlignVCenter,painter->fontMetrics().elidedText(title,Qt::ElideRight,int(rect.width()-26)));
        painter->setPen(QColor(state.dark?"#bdcedc":"#456052"));auto font=option.font;font.setPixelSize(qMax(12,QFontInfo(font).pixelSize()-1));painter->setFont(font);painter->drawText(rect.adjusted(13,37,-13,-9),Qt::AlignVCenter,painter->fontMetrics().elidedText(index.data(Qt::UserRole+3).toString(),Qt::ElideRight,int(rect.width()-26)));painter->restore();
    }
};
class ClipboardPage final:public QWidget {
    ClipboardUiApi const* service_{};ClipboardUiState snapshot_{};QCheckBox* enabled_{};QLineEdit* search_{};QListWidget* history_{};QStackedWidget* preview_{};QLabel *empty_{},*metadata_{},*status_{},*count_{};QPlainTextEdit* text_{};ClipboardImage* image_{};
    int removable_{};
    std::function<bool(int)> confirm_clear_;
    QPushButton *retry_{},*capture_{},*copy_{},*pin_image_{},*pin_{},*remove_{},*clear_{};QTimer poll_,search_timer_;uint32_t rows_revision_{},detail_revision_{};quint64 decode_generation_{};qint64 selected_{};bool refreshing_{};int rendered_theme_{-1};
    static bool compatible(ClipboardUiApi const* value){return value&&value->version==LB_CLIPBOARD_UI_ABI&&value->size>=sizeof(ClipboardUiApi)&&value->state&&value->item&&value->query&&value->select&&value->action&&value->text&&value->image&&value->active;}
    void update_theme(){if(rendered_theme_==state.dark||!text_)return;rendered_theme_=state.dark;text_->setStyleSheet(QString("QPlainTextEdit{background:%1;color:%2;border:0;padding:7px;selection-background-color:%3;}").arg(state.dark?"#121c27":"#f5f8f6",state.dark?"#e9edf0":"#26343b",state.dark?"#426855":"#d3e9de"));if(history_)history_->viewport()->update();if(image_)image_->update();}
    void command(int action,qint64 id=0,int value=0){if(service_){service_->action(action,id,value);refresh();}}
    void update_actions(){bool chosen=selected_>0;copy_->setEnabled(chosen);pin_->setEnabled(chosen);remove_->setEnabled(chosen);clear_->setEnabled(removable_>0&&!snapshot_.busy&&!search_timer_.isActive());
        clear_->setText(search_->text().isEmpty()?ui::tr("清空未固定项","Clear unpinned"):ui::tr("删除匹配项","Remove matches"));
        capture_->setEnabled(!snapshot_.paused&&!snapshot_.busy);
        retry_->setVisible(snapshot_.unsaved!=0);
        pin_image_->setEnabled(chosen&&snapshot_.detail_id==selected_&&snapshot_.detail_kind==1&&!snapshot_.detail_busy);}
    void select_current(){if(refreshing_)return;auto item=history_->currentItem();selected_=item?item->data(Qt::UserRole).toLongLong():0;++decode_generation_;image_->set_image({});text_->clear();preview_->setCurrentIndex(0);empty_->setText(selected_?ui::tr("正在加载预览…","Loading preview…"):ui::tr("选择一条记录，预览内容。","Select an entry to preview its contents."));metadata_->clear();if(service_)service_->select(selected_);update_actions();}
    void details(){
        if(snapshot_.detail_id!=selected_||!selected_||snapshot_.detail_busy)return;int index=history_->currentRow();ClipboardUiItem item{};if(service_->item(index,&item)&&item.id==selected_)metadata_->setText(QDateTime::fromMSecsSinceEpoch(item.created).toLocalTime().toString("yyyy-MM-dd HH:mm")+"  ·  "+(item.kind?ui::tr("图片","Image"):ui::tr("文字","Text")));
        if(snapshot_.detail_kind==0){int length=qBound(0,snapshot_.text_chars,65536);QVector<wchar_t> buffer(length+1);int copied=service_->text(buffer.data(),buffer.size());QString value=QString::fromWCharArray(buffer.constData(),qBound(0,copied,length));if(snapshot_.text_chars>length)value+=ui::tr("\n\n…预览仅显示前 64K 字符；复制保留完整内容。","\n\n…Preview shows the first 64K characters; copying preserves the complete content.");text_->setPlainText(value);text_->verticalScrollBar()->setValue(0);preview_->setCurrentWidget(text_);}
        else {int size=snapshot_.image_bytes;if(size<=0||size>LB_CLIPBOARD_IMAGE_BYTES){empty_->setText(ui::tr("图片预览暂不可用。","Image preview is unavailable."));return;}QByteArray bytes(size,Qt::Uninitialized);if(service_->image(bytes.data(),size)!=size)return;auto generation=++decode_generation_;auto selected=selected_;auto watcher=new QFutureWatcher<QImage>(this);connect(watcher,&QFutureWatcher<QImage>::finished,this,[this,watcher,generation,selected]{auto image=watcher->result();watcher->deleteLater();if(generation!=decode_generation_||selected!=selected_||!isVisible())return;if(image.isNull()){empty_->setText(ui::tr("图片预览暂不可用；仍可复制原图。","Image preview is unavailable; you can still copy the original."));preview_->setCurrentIndex(0);}else{image_->set_image(std::move(image));preview_->setCurrentWidget(image_);}});watcher->setFuture(QtConcurrent::run([bytes=std::move(bytes)]{QBuffer input;input.setData(bytes);input.open(QIODevice::ReadOnly);QImageReader reader(&input);reader.setAutoTransform(true);auto size=reader.size();if(!size.isValid()||qint64(size.width())*size.height()>LB_CLIPBOARD_IMAGE_PIXELS)return QImage{};reader.setScaledSize(size.scaled(QSize(1400,1000),Qt::KeepAspectRatio));return reader.read();}));}
    }
    void refresh(){
        update_theme();
        if(!service_||!isVisible())return;service_->state(&snapshot_);{QSignalBlocker blocker(enabled_);enabled_->setChecked(snapshot_.enabled!=0);}status_->setText(snapshot_.paused&&!snapshot_.error?ui::tr("自动和手动记录已暂停，约 %1 分钟后恢复。","History paused. Resumes in about %1 min.").arg(snapshot_.paused):s(snapshot_.status));status_->setToolTip(status_->text());
        if(rows_revision_!=snapshot_.revision){rows_revision_=snapshot_.revision;refreshing_=true;QSignalBlocker blocker(history_);auto prior=selected_;history_->clear();removable_=0;int target=-1;for(int n=0;n<qBound(0,snapshot_.count,500);++n){ClipboardUiItem row{};if(!service_->item(n,&row))continue;if(!row.pinned)++removable_;auto item=new QListWidgetItem(s(row.summary),history_);item->setData(Qt::UserRole,QVariant::fromValue<qlonglong>(row.id));item->setData(Qt::UserRole+1,row.kind);item->setData(Qt::UserRole+2,bool(row.pinned));auto date=QDateTime::fromMSecsSinceEpoch(row.created).toLocalTime().toString("yyyy-MM-dd HH:mm");item->setData(Qt::UserRole+3,date+"  ·  "+(row.kind?ui::tr("图片","Image"):ui::tr("文字","Text")));item->setToolTip(s(row.summary));if(row.id==prior)target=history_->count()-1;}if(target<0&&history_->count())target=0;history_->setCurrentRow(target);refreshing_=false;count_->setText((search_->text().isEmpty()?ui::tr("%1 条记录","%1 entries"):ui::tr("匹配 %1 条","%1 matches")).arg(history_->count()));auto current=history_->currentItem();auto id=current?current->data(Qt::UserRole).toLongLong():0;if(id!=selected_)select_current();}
        if(detail_revision_!=snapshot_.detail_revision){detail_revision_=snapshot_.detail_revision;details();}update_actions();
    }
protected:
    bool event(QEvent* event)override{bool handled=QWidget::event(event);if(event->type()==QEvent::ApplicationPaletteChange)update_theme();return handled;}
    void changeEvent(QEvent* event)override{QWidget::changeEvent(event);if(event->type()==QEvent::PaletteChange||event->type()==QEvent::ApplicationPaletteChange||event->type()==QEvent::StyleChange)update_theme();}
    void showEvent(QShowEvent* event)override{QWidget::showEvent(event);if(service_){service_->active(1);service_->query(w(search_->text()));rows_revision_=detail_revision_=0;refresh();if(selected_)service_->select(selected_);poll_.start();}}
    void hideEvent(QHideEvent* event)override{poll_.stop();search_timer_.stop();++decode_generation_;image_->set_image({});text_->clear();if(service_)service_->active(0);QWidget::hideEvent(event);}
public:
    explicit ClipboardPage(QWidget* parent=nullptr,ClipboardUiApi const* supplied=nullptr):QWidget(parent){
        auto candidate=supplied?supplied:(api.extension?static_cast<ClipboardUiApi const*>(api.extension(LB_CLIPBOARD_UI_EXTENSION)):nullptr);if(compatible(candidate))service_=candidate;
        auto outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);outer->setSpacing(12);outer->addWidget(label(ui::tr("复制过的灵感，随时找回来。","Find the ideas you copied, whenever you need them."),"section",true));enabled_=new QCheckBox(ui::tr("启用本地剪贴板记录（默认关闭）","Enable local clipboard history (off by default)"));enabled_->setAccessibleName(enabled_->text());outer->addWidget(enabled_);
        retry_=button(ui::tr("重试保存关闭状态","Retry saving off state"),[this]{command(ClipboardEnable,0,0);});retry_->hide();outer->addWidget(retry_);
        outer->addWidget(label(ui::tr("仅存本机，跳过受保护内容。文字最多 5 MiB，图片最多 16 MiB、约 3355 万像素，历史总量 32 MiB。再次编辑支持 4000 万像素。","Local only. Protected content is skipped. Text up to 5 MiB, images up to 16 MiB and 33.55 MP, history 32 MiB total. Editing supports 40 MP."),"muted",true));
        auto toolbar=new QHBoxLayout;search_=new QLineEdit;search_->setPlaceholderText(ui::tr("搜索剪贴板历史…","Search clipboard history…"));search_->setAccessibleName(ui::tr("搜索剪贴板历史","Search clipboard history"));search_->setClearButtonEnabled(true);search_->setMaxLength(512);toolbar->addWidget(search_,1);capture_=button(ui::tr("记录当前内容","Record current content"),[this]{command(ClipboardCapture);});toolbar->addWidget(capture_);outer->addLayout(toolbar);
        auto split=new QSplitter;split->setChildrenCollapsible(false);history_=new QListWidget;history_->setMinimumWidth(250);history_->setAccessibleName(ui::tr("剪贴板记录","Clipboard entries"));history_->setItemDelegate(new ClipboardDelegate(history_));history_->setMouseTracking(true);history_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);history_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);history_->setFrameShape(QFrame::NoFrame);history_->setStyleSheet("QListWidget{background:transparent;border:0;outline:0;}");split->addWidget(history_);
        auto inspector=new QFrame;inspector->setObjectName("panel");inspector->setMinimumWidth(235);auto right=new QVBoxLayout(inspector);right->setContentsMargins(14,14,14,14);right->setSpacing(10);right->addWidget(label(ui::tr("内容预览","Content preview"),"section"));metadata_=label({},"muted",true);right->addWidget(metadata_);preview_=new QStackedWidget;empty_=label(ui::tr("选择一条记录，预览内容。","Select an entry to preview its contents."),"muted",true);empty_->setAlignment(Qt::AlignCenter);preview_->addWidget(empty_);text_=new QPlainTextEdit;text_->setReadOnly(true);text_->setFrameShape(QFrame::NoFrame);text_->setAccessibleName(ui::tr("文字内容预览","Text content preview"));text_->setPlaceholderText(ui::tr("暂无文字内容","No text content"));preview_->addWidget(text_);image_=new ClipboardImage;image_->setAccessibleName(ui::tr("图片内容预览","Image content preview"));preview_->addWidget(image_);right->addWidget(preview_,1);copy_=button(ui::tr("复制所选","Copy selected"),[this]{command(ClipboardCopy,selected_);},nullptr,"primary");pin_image_=button(ui::tr("图片贴到桌面","Pin image to desktop"),[this]{command(ClipboardPinImage,selected_);});right->addWidget(copy_);right->addWidget(pin_image_);split->addWidget(inspector);split->setStretchFactor(0,3);split->setStretchFactor(1,2);outer->addWidget(split,1);
        auto actions=new QHBoxLayout;pin_=button(ui::tr("固定 / 取消固定","Pin / unpin"),[this]{command(ClipboardTogglePin,selected_);});remove_=button(ui::tr("删除所选","Delete selected"),[this]{command(ClipboardDelete,selected_);});clear_=button(ui::tr("清空未固定项","Clear unpinned"),[this]{
            if(!removable_||search_timer_.isActive()||snapshot_.busy)return;
            const auto rev=snapshot_.revision;
            const auto query=search_->text();
            auto prompt=(query.isEmpty()?ui::tr("将清空全部 %1 条未固定记录，无法撤销。固定项保留。","Remove all %1 unpinned entries? This cannot be undone. Pinned items stay."):
                ui::tr("仅删除匹配的 %1 条未固定记录，无法撤销。其他记录保留。","Remove only the %1 unpinned matches? Other entries stay. This cannot be undone.")).arg(removable_);
            bool ok=confirm_clear_?confirm_clear_(removable_):QMessageBox::question(this,clear_->text(),prompt,QMessageBox::Yes|QMessageBox::No,QMessageBox::No)==QMessageBox::Yes;
            if(!ok)return;
            if(query!=search_->text()||search_timer_.isActive()||rev!=snapshot_.revision){
                QMessageBox::information(this,clear_->text(),ui::tr("列表已变化，请重新确认。","The list changed. Please confirm again."));return;
            }
            command(ClipboardClear,rev);
        });actions->addWidget(pin_);actions->addWidget(remove_);actions->addWidget(clear_);actions->addStretch();count_=label({},"muted");actions->addWidget(count_);outer->addLayout(actions);status_=label({},"muted",true);status_->setMinimumHeight(19);outer->addWidget(status_);
        poll_.setInterval(200);connect(&poll_,&QTimer::timeout,this,[this]{refresh();});search_timer_.setSingleShot(true);search_timer_.setInterval(150);connect(&search_timer_,&QTimer::timeout,this,[this]{if(service_)service_->query(w(search_->text()));});connect(search_,&QLineEdit::textChanged,this,[this]{search_timer_.start();clear_->setEnabled(false);});connect(enabled_,&QCheckBox::toggled,this,[this](bool value){command(ClipboardEnable,0,value);});connect(history_,&QListWidget::currentItemChanged,this,[this]{select_current();});connect(history_,&QListWidget::itemDoubleClicked,this,[this]{command(ClipboardCopy,selected_);});
        if(!service_){enabled_->setEnabled(false);capture_->setEnabled(false);search_->setEnabled(false);status_->setText(ui::tr("剪贴板服务暂不可用。","Clipboard service is unavailable."));}refresh();update_actions();
    }
    ~ClipboardPage()override{if(service_&&isVisible())service_->active(0);}
    static bool fixture_tests(QString const& directory);
};

namespace clipboard_fixture {
struct Data {
    struct Row{ClipboardUiItem item{};QString text;QByteArray image;};
    QList<Row> rows;QList<int> shown;ClipboardUiState state{};QString query;QList<int> actions;bool active{};int real_clipboard_calls{};
    Data(){state.revision=state.detail_revision=1;}
    static inline Data* current{};
    void filter(){shown.clear();for(int n=0;n<rows.size();++n)if(rows[n].text.contains(query,Qt::CaseInsensitive))shown<<n;std::stable_sort(shown.begin(),shown.end(),[this](int a,int b){return rows[a].item.pinned>rows[b].item.pinned;});state.count=shown.size();++state.revision;}
    Row* selected(){for(auto& row:rows)if(row.item.id==state.detail_id)return &row;return nullptr;}
    static void read_state(ClipboardUiState* output){*output=current->state;}
    static int item(int index,ClipboardUiItem* output){if(index<0||index>=current->shown.size())return 0;*output=current->rows[current->shown[index]].item;return 1;}
    static void query_changed(wchar_t const* value){current->query=QString::fromWCharArray(value);current->filter();}
    static void select(int64_t id){auto& data=*current;data.state.selected=data.state.detail_id=id;++data.state.detail_revision;auto row=data.selected();data.state.detail_kind=row?row->item.kind:0;data.state.image_bytes=row?row->image.size():0;data.state.text_chars=row?row->text.size():0;}
    static void action(int action,int64_t id,int value){auto& data=*current;data.actions<<action;if(action==ClipboardEnable)data.state.enabled=value;else if(action==ClipboardTogglePin){for(auto& row:data.rows)if(row.item.id==id)row.item.pinned=!row.item.pinned;}else if(action==ClipboardDelete)data.rows.removeIf([id](auto const& row){return row.item.id==id;});else if(action==ClipboardClear&&id==data.state.revision)data.rows.removeIf([&](auto const& row){return !row.item.pinned&&row.text.contains(data.query,Qt::CaseInsensitive);});data.filter();}
    static int text(wchar_t* output,int capacity){auto row=current->selected();if(!row)return 0;int length=row->text.size();int count=qMin(length,qMax(0,capacity-1));if(output&&capacity>0){std::copy_n(reinterpret_cast<wchar_t const*>(row->text.utf16()),count,output);output[count]=0;}return count;}
    static int image(void* output,int capacity){auto row=current->selected();if(!row)return 0;if(output&&capacity>=row->image.size())memcpy(output,row->image.constData(),size_t(row->image.size()));return row->image.size();}
    static void activate(int value){current->active=value;}
    ClipboardUiApi api{LB_CLIPBOARD_UI_ABI,sizeof(ClipboardUiApi),read_state,item,query_changed,select,action,text,image,activate};
};
}
inline bool ClipboardPage::fixture_tests(QString const& directory){
    QDir().mkpath(directory);clipboard_fixture::Data data;auto previous=clipboard_fixture::Data::current;clipboard_fixture::Data::current=&data;struct Reset{clipboard_fixture::Data* previous;~Reset(){clipboard_fixture::Data::current=previous;}}reset{previous};
    for(int n=0;n<4;++n){clipboard_fixture::Data::Row row;row.item.id=n+1;row.item.created=1794528000000LL-n*60000;row.item.kind=n==1;row.item.pinned=n==0;row.text=n==0?QString::fromUtf8("设计笔记 · 温柔的绿色与留白\n\n保留原始内容，复制后可随时回到工作中。\n\nA calm workspace, close at hand."):n==1?QString::fromUtf8("图片 · 山海晨光 960 × 540"):n==2?QString("https://example.com/design-reference"):QString::fromUtf8("今天要完成的三件小事\n1. 整理桌面\n2. 记录灵感\n3. 专注片刻");auto summary=row.text.left(320).toStdWString();std::copy(summary.begin(),summary.end(),row.item.summary);
        if(row.item.kind){QImage image(960,540,QImage::Format_RGB32);QPainter painter(&image);QLinearGradient gradient(0,0,960,540);gradient.setColorAt(0,QColor("#334e62"));gradient.setColorAt(1,QColor("#afdfc6"));painter.fillRect(image.rect(),gradient);painter.setPen(QColor("#f1fff7"));painter.setFont(QFont("Segoe UI",26));painter.drawText(image.rect(),Qt::AlignCenter,"LOCAL IMAGE FIXTURE");painter.end();QBuffer buffer(&row.image);buffer.open(QIODevice::WriteOnly);image.save(&buffer,"PNG");}data.rows<<row;}
    data.filter();ClipboardPage page(nullptr,&data.api);page.setObjectName("root");page.setAttribute(Qt::WA_StyledBackground);QString theme_file=state.dark?"dark.qss":"light.qss";QFile theme(s(state.directory)+"/ui/"+theme_file);if(!theme.open(QIODevice::ReadOnly)){theme.setFileName("ui/"+theme_file);theme.open(QIODevice::ReadOnly);}if(theme.isOpen())page.setStyleSheet(QString::fromUtf8(theme.readAll()));page.resize(1000,660);page.show();qApp->processEvents();page.refresh();page.refresh();auto render=[&](QString name){QImage image(page.size()*page.devicePixelRatioF(),QImage::Format_ARGB32_Premultiplied);image.setDevicePixelRatio(page.devicePixelRatioF());image.fill(Qt::transparent);page.render(&image);return image.save(directory+"/"+name+".png");};
    bool text_preview=page.preview_->currentWidget()==page.text_&&page.text_->toPlainText().contains("A calm workspace");bool dark=render("clipboard-text-preview");page.history_->setCurrentRow(1);page.refresh();QElapsedTimer wait;wait.start();while(wait.elapsed()<1500&&!page.image_->has_image()){qApp->processEvents();QThread::msleep(5);}bool image_preview=page.preview_->currentWidget()==page.image_&&page.image_->has_image();bool image_render=render("clipboard-image-preview");
    page.copy_->click();bool copy=data.actions.contains(ClipboardCopy);page.pin_image_->click();bool pin_image=data.actions.contains(ClipboardPinImage);page.history_->setCurrentRow(0);page.refresh();bool image_action_disabled=!page.pin_image_->isEnabled();page.capture_->click();bool capture=data.actions.contains(ClipboardCapture)&&!data.state.enabled;page.enabled_->click();bool optin=data.state.enabled==1&&!page.enabled_->accessibleName().isEmpty();
    page.search_->setText("__no_fixture_matches__");page.search_timer_.stop();data.api.query(w(page.search_->text()));page.refresh();bool empty=page.history_->count()==0&&!page.copy_->isEnabled()&&!page.pin_image_->isEnabled()&&!page.pin_->isEnabled()&&!page.remove_->isEnabled();page.search_->clear();page.search_timer_.stop();data.api.query(L"");page.refresh();page.history_->setCurrentRow(2);page.remove_->click();bool deleted=data.rows.size()==3;
    page.confirm_clear_=[](int n){return n==2;};page.clear_->click();bool pinned_survives=data.rows.size()==1&&data.rows[0].item.pinned;
    for(int i=1;i<150;i++){clipboard_fixture::Data::Row row;row.item.id=10+i;row.text="match-"+QString::number(i);data.rows<<row;}
    data.filter();page.refresh();bool limit=page.history_->count()==150;
    page.search_->setText("match-149");page.search_timer_.stop();data.api.query(L"match-149");page.refresh();
    page.confirm_clear_=[](int){return false;};page.clear_->click();
    bool scoped=data.rows.size()==150&&page.history_->count()==1;
    page.confirm_clear_=[](int n){return n==1;};page.clear_->click();
    scoped=scoped&&data.rows.size()==149&&data.rows[0].item.pinned&&page.history_->count()==0;
    data.state.paused=1;page.refresh();bool paused=!page.capture_->isEnabled();data.state.paused=0;page.refresh();paused=paused&&page.capture_->isEnabled();
    page.search_->clear();page.search_timer_.stop();data.api.query(L"");page.refresh();
    for(int i=data.rows.size();i<500;++i){clipboard_fixture::Data::Row row;row.item.id=600+i;row.text="limit-"+QString::number(i);data.rows<<row;}
    data.filter();page.refresh();bool capacity=page.history_->count()==500;
    int original_dark=state.dark;state.dark=!state.dark;auto palette=page.palette();palette.setColor(QPalette::Window,QColor(state.dark?"#11151c":"#f3f6f4"));page.setPalette(palette);bool live_theme=page.rendered_theme_==state.dark&&page.text_->styleSheet().contains(state.dark?"#121c27":"#f5f8f6");page.hide();bool hidden=!page.poll_.isActive()&&!data.active;state.dark=original_dark;QEvent theme_event(QEvent::ApplicationPaletteChange);QCoreApplication::sendEvent(&page,&theme_event);bool hidden_theme=page.rendered_theme_==state.dark;page.show();page.refresh();bool resumed_theme=page.rendered_theme_==state.dark&&page.text_->styleSheet().contains(state.dark?"#121c27":"#f5f8f6");page.hide();
    QJsonObject result{{"history_500",capacity},{"history_150",limit},{"confirm_filtered_clear",scoped},{"privacy_pause",paused},{"text_preview",text_preview},{"image_preview",image_preview},{"text_render",dark},{"image_render",image_render},{"copy_command",copy},{"pin_image_command",pin_image},{"text_disables_image_action",image_action_disabled},{"explicit_capture_without_auto_record",capture},{"labeled_opt_in",optin},{"empty_disables_actions",empty},{"delete_command",deleted},{"clear_preserves_pinned",pinned_survives},{"hide_stops_polling",hidden},{"live_palette_switch",live_theme},{"hidden_palette_switch",hidden_theme},{"resumed_palette",resumed_theme},{"real_clipboard_calls",data.real_clipboard_calls}};bool ok=true;for(auto it=result.begin();it!=result.end();++it)if(it.key()!="real_clipboard_calls"&&!it.value().toBool())ok=false;result["passed"]=ok;QSaveFile output(directory+"/clipboard-ui-checks.json");if(!output.open(QIODevice::WriteOnly))return false;auto bytes=QJsonDocument(result).toJson();return output.write(bytes)==bytes.size()&&output.commit()&&ok;
}
}
