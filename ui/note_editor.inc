// The two editors operate on the same QTextDocument. No external HTML, OLE,
// executable links or downloaded resources are interpreted on paste or load.
bool taskLine(QString const& s){return s.startsWith("☐ ")||s.startsWith("☑ ");}
QPair<int,int> progress(QTextDocument* doc){
    int done=0,total=0;
    for(auto b=doc->begin();b.isValid();b=b.next()){
        auto line=b.text();if(taskLine(line)){++total;done+=line.startsWith("☑ ");}
    }
    return {done,total};
}
void syncTasks(QString const& file,QTextDocument* doc){
    auto [done,total]=progress(doc);if(!total)return;
    QSettings m(metadata(file),QSettings::IniFormat);
    bool complete=done==total;
    if(m.value("note/done").toBool()==complete)return;
    m.setValue("note/done",int(complete));m.sync();
    if(complete&&fixture_notes_root.isEmpty())task_link::stop(file);
    scheduleNote(file);
}
// Completing a note completes its checklist too. Reopening preserves
// previous progress and reopens only the last completed item.
bool markTasks(QTextDocument* doc,bool done){
    QList<int> changes;bool incomplete=false;
    for(auto b=doc->begin();b.isValid();b=b.next()){
        auto line=b.text();if(!taskLine(line))continue;
        bool checked=line.startsWith("☑ ");incomplete|=!checked;
        if(checked!=done)changes<<b.position();
    }
    if(changes.isEmpty()||(!done&&incomplete))return false;
    if(!done)changes={changes.last()};
    QTextCursor c(doc);c.beginEditBlock();
    for(int at:changes){c.setPosition(at);c.movePosition(QTextCursor::Right,QTextCursor::KeepAnchor);c.insertText(done?"☑":"☐");}
    c.endEditBlock();return true;
}
QStringList images(QString const& file){
    if(file.isEmpty())return {};
    auto files=sidecars(file,".img-*.png");
    for(auto& name:files)name=QFileInfo(file).dir().filePath(name);
    return files;
}
QImage boundedImage(QString path,int edge){
    if(QFileInfo(path).size()>24*1024*1024)return {};
    QImageReader reader(path);reader.setAutoTransform(true);
    auto size=reader.size();
    if(!size.isValid()||size.isEmpty()||qint64(size.width())*size.height()>24000000)return {};
    if(size.width()>edge||size.height()>edge)reader.setScaledSize(size.scaled(edge,edge,Qt::KeepAspectRatio));
    return reader.read();
}
bool storeImage(QString const& file,QImage const& img,QString root,QString id){
    if(img.isNull()||!safeBase(file,root)||!QFileInfo::exists(file)||qint64(img.width())*img.height()>24000000)return false;
    auto existing=images(file);if(existing.size()>=12)return false;
    qint64 used=0;for(auto path:existing)used+=QFileInfo(path).size();
    QSaveFile stream(file+".img-"+id+".png");
    if(!stream.open(QIODevice::WriteOnly))return false;
    QImageWriter png(&stream,"png");png.setCompression(15);
    if(!png.write(img)||stream.size()>24*1024*1024||used+stream.size()>64*1024*1024)return false;
    return stream.commit();
}
void imagesChanged(QString const& file);
QString linkAt(QString text,int at){
    static QRegularExpression links(R"lb(https?://[^\s<>"，。]+|[A-Za-z]:[\\/][^<>"|?*\r\n]+)lb",QRegularExpression::CaseInsensitiveOption);
    auto it=links.globalMatch(text);
    while(it.hasNext()){auto m=it.next();if(m.capturedStart()<=at&&at<m.capturedEnd())return m.captured().trimmed();}
    return {};
}
void openLink(QString link){
    if(link.startsWith("http",Qt::CaseInsensitive)){
        QUrl url(link,QUrl::StrictMode);
        if(url.isValid()&&!url.host().isEmpty()&&url.userInfo().isEmpty()&&(url.scheme()=="https"||url.scheme()=="http"))QDesktopServices::openUrl(url);
    }else if(link.size()>3&&link[1]==':'&&QFileInfo::exists(link)){
        auto info=QFileInfo(link);
        // Reveal files instead of executing a pasted program, shortcut or script.
        QDesktopServices::openUrl(QUrl::fromLocalFile(info.isDir()?info.absoluteFilePath():info.absolutePath()));
    }
}
class NoteEdit final:public QTextEdit{
    QString query_;
    bool queued_{};
    // The two live editors share one layout. Keep its line width inside both viewports.
    inline static QSet<NoteEdit*> live;
    void wrap(){
        int limit=std::max(120,viewport()->width()-4);
        for(auto view:live)if(view!=this&&view->document()==document()&&view->isVisible())
            limit=std::min(limit,std::max(120,view->viewport()->width()-4));
        if(!isVisible())for(auto view:live)if(view!=this&&view->document()==document()&&view->isVisible()){
            limit=std::max(120,view->viewport()->width()-4);break;
        }
        if(lineWrapColumnOrWidth()!=limit)setLineWrapColumnOrWidth(limit);
        if(document()->textWidth()!=limit)document()->setTextWidth(limit);
    }
    void resizeEvent(QResizeEvent* e)override{QTextEdit::resizeEvent(e);wrap();}
    void showEvent(QShowEvent* e)override{QTextEdit::showEvent(e);wrap();}
    void hideEvent(QHideEvent* e)override{
        QTextEdit::hideEvent(e);
        for(auto view:live)if(view!=this&&view->document()==document())view->wrap();
    }
    QString pictureAt(QPoint pos)const{
        auto name=document()->documentLayout()->imageAt(pos+QPoint(horizontalScrollBar()->value(),verticalScrollBar()->value()));
        return name.startsWith("lbnote:/")?imagePath(document(),QUrl(name).path().mid(1)):QString();
    }
    void contextMenuEvent(QContextMenuEvent* e)override{
        auto path=pictureAt(e->pos());
        if(!path.isEmpty()&&photoAction){
            auto point=e->pos()+QPoint(horizontalScrollBar()->value(),verticalScrollBar()->value());
            setProperty("photoHit",document()->documentLayout()->hitTest(point,Qt::ExactHit));
            QPointer<NoteEdit> guard(this);photoAction(path,true);
            if(guard)setProperty("photoHit",QVariant());return;
        }
        QTextEdit::contextMenuEvent(e);
    }
public:
    std::function<void(QString,bool)> photoAction;
    std::function<void(bool)> editing;
    ~NoteEdit()override{live.remove(this);}
    void setDocument(QTextDocument* next){
        auto prior=document();QTextEdit::setDocument(next);wrap();
        for(auto view:live)if(view!=this&&view->document()==prior)view->wrap();
    }
    void appendPlainText(QString text){
        auto c=textCursor();c.movePosition(QTextCursor::End);
        if(!c.atBlockStart())c.insertBlock();c.insertText(text,QTextCharFormat{});
    }
    std::function<void(int)> zoom;
    std::function<void(QString)> message;
    QString file()const{return document()->property("noteFile").toString();}
    explicit NoteEdit(QWidget* parent=nullptr):QTextEdit(parent){
        live.insert(this);setAcceptRichText(false);setAcceptDrops(false);
        setLineWrapMode(QTextEdit::FixedPixelWidth);setLineWrapColumnOrWidth(240);
        setMouseTracking(true);setTabChangesFocus(false);
        connect(this,&QTextEdit::textChanged,this,[this]{highlight();});
        connect(verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{highlight();});
        connect(this,&QTextEdit::cursorPositionChanged,this,[this]{highlight();});
    }
    void findText(QString q){query_=q;highlight();}
    void highlight(){
        if(queued_)return;queued_=true;
        QTimer::singleShot(0,this,[this]{
            queued_=false;QList<QTextEdit::ExtraSelection> selections;
            int lines=0;
            for(auto block=cursorForPosition({0,0}).block();block.isValid()&&lines++<128;block=block.next()){
                if(cursorRect(QTextCursor(block)).top()>viewport()->height())break;
                auto text=block.text();
                auto mark=[&](int start,int count,QTextCharFormat f){
                    QTextCursor c(block);c.setPosition(block.position()+start);c.setPosition(c.position()+count,QTextCursor::KeepAnchor);
                    selections.append({c,f});
                };
                if(text.startsWith("☑ ")){
                    // The desktop and manager can display this document on opposite backgrounds.
                    // Use each view's own ink; never store a presentation colour in the document.
                    QTextCharFormat f;f.setFontStrikeOut(true);mark(2,text.size()-2,f);
                }
                static QRegularExpression link(R"lb(https?://[^\s<>"，。]+|[A-Za-z]:[\\/][^<>"|?*\r\n]+)lb",QRegularExpression::CaseInsensitiveOption);
                auto found=link.globalMatch(text);
                while(selections.size()<240&&found.hasNext()){
                    auto m=found.next();QTextCharFormat f;f.setFontUnderline(true);mark(m.capturedStart(),m.capturedLength(),f);
                }
                if(!query_.isEmpty())for(int at=0;selections.size()<256;){
                    at=text.indexOf(query_,at,Qt::CaseInsensitive);if(at<0)break;
                    QTextCharFormat f;f.setBackground(QColor("#ffda75"));f.setForeground(QColor("#26313d"));mark(at,query_.size(),f);at+=query_.size();
                }
            }
            setExtraSelections(selections);
        });
    }
    void format(int command,int size=0){
        if(isReadOnly()||!isEnabled())return;
        auto old=currentCharFormat();QTextCharFormat f;
        if(command==1)f.setFontWeight(old.fontWeight()>=QFont::DemiBold?QFont::Normal:QFont::Bold);
        if(command==2)f.setFontItalic(!old.fontItalic());
        if(command==3)f.setFontStrikeOut(!old.fontStrikeOut());
        if(command==4)f.setFontPointSize(std::clamp(size,8,48));
        if(command==5||command==6){
            QPointer<NoteEdit> self(this);auto key=file();
            auto c=dialogs::color(command==5?QColor("#459fc0"):QColor("#ffda75"),this,ui::tr("选择颜色","Choose color"));
            if(!self||!c.isValid()||file()!=key||isReadOnly())return;
            if(command==5)f.setForeground(c);else f.setBackground(c);
        }
        if(command==7){
            auto c=textCursor();auto block=c.block();c.movePosition(QTextCursor::StartOfBlock);
            if(taskLine(block.text())){c.movePosition(QTextCursor::Right,QTextCursor::KeepAnchor,2);c.removeSelectedText();}
            else c.insertText("☐ ");
            setTextCursor(c);setFocus();return;
        }
        if(command==8){
            auto c=textCursor();if(c.hasSelection()&&c.selectedText().contains(QChar::ObjectReplacementCharacter)){
                auto end=c.selectionEnd();int from=c.selectionStart();c.beginEditBlock();
                while(from<end){
                    if(document()->characterAt(from)==QChar::ObjectReplacementCharacter){++from;continue;}
                    c.setPosition(from);while(from<end&&document()->characterAt(from)!=QChar::ObjectReplacementCharacter)++from;
                    c.setPosition(from,QTextCursor::KeepAnchor);c.setCharFormat(QTextCharFormat{});
                }
                c.endEditBlock();
            }else setCurrentCharFormat(QTextCharFormat());
        }else mergeCurrentCharFormat(f);
        setFocus();
    }
    void addTask(){
        if(isReadOnly()||!isEnabled())return;
        auto c=textCursor();c.movePosition(QTextCursor::End);
        if(!c.block().text().isEmpty())c.insertBlock();
        c.insertText("☐ ",QTextCharFormat{});setTextCursor(c);setFocus();
    }
    bool tick(QTextCursor c){
        auto line=c.block().text();if(!taskLine(line)||isReadOnly())return false;
        c.movePosition(QTextCursor::StartOfBlock);c.movePosition(QTextCursor::Right,QTextCursor::KeepAnchor);
        c.insertText(line.startsWith("☑ ")?"☐":"☑");highlight();return true;
    }
    void attach(QImage img,QTextCursor anchor={});
    void choosePhoto(){
        QPointer<NoteEdit> self(this);auto path=file();
        QString name=QFileDialog::getOpenFileName(this,ui::tr("添加图片","Add image"),{},ui::tr("图片 (*.png *.jpg *.jpeg *.bmp *.webp)","Images (*.png *.jpg *.jpeg *.bmp *.webp)"));
        if(!self||name.isEmpty()||file()!=path)return;
        auto anchor=textCursor();anchor.clearSelection();anchor.setKeepPositionOnInsert(true);
        auto watcher=new QFutureWatcher<QImage>(this);
        connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,path,anchor]{auto img=watcher->result();watcher->deleteLater();if(path==file())attach(img,anchor);});
        watcher->setFuture(QtConcurrent::run(boundedImage,name,6000));
    }
    bool canInsertFromMimeData(const QMimeData* src)const override{return src->hasImage()||src->hasText();}
    void insertFromMimeData(const QMimeData* src)override{
        if(isReadOnly())return;
        if(src->hasImage()){attach(qvariant_cast<QImage>(src->imageData()));return;}
        if(src->hasText()){
            auto text=src->text();if(text.toUtf8().size()>note_limit){if(message)message(save_error());return;}
            insertPlainText(text);
        }
    }
    void mousePressEvent(QMouseEvent* e)override{
        auto c=cursorForPosition(e->pos());auto line=c.block().text();
        if(e->button()==Qt::LeftButton){
            auto pic=pictureAt(e->pos());
            if(!pic.isEmpty()&&photoAction){e->accept();photoAction(pic,false);return;}
            if(c.positionInBlock()<=1&&tick(c)){e->accept();return;}
            auto link=linkAt(line,c.positionInBlock());
            if(!link.isEmpty()&&(isReadOnly()||e->modifiers().testFlag(Qt::ControlModifier))){openLink(link);e->accept();return;}
        }
        QTextEdit::mousePressEvent(e);
    }
    void mouseMoveEvent(QMouseEvent* e)override{
        QTextEdit::mouseMoveEvent(e);
        auto c=cursorForPosition(e->pos());auto text=c.block().text();auto link=linkAt(text,c.positionInBlock());
        auto pic=pictureAt(e->pos());
        if(!pic.isEmpty()){
            viewport()->setCursor(Qt::PointingHandCursor);viewport()->setToolTip(ui::tr("单击查看原图 · 右键提取文字或管理图片","Click to view · right-click for OCR or options"));return;
        }
        viewport()->setCursor((c.positionInBlock()<2&&taskLine(text))||!link.isEmpty()?Qt::PointingHandCursor:Qt::IBeamCursor);
        auto tip=link.isEmpty()?QString():ui::tr("Ctrl + 单击打开链接或文件位置","Ctrl + click to open link or file location");
        if(viewport()->toolTip()!=tip)viewport()->setToolTip(tip);
    }
    void keyPressEvent(QKeyEvent* e)override{
        if(!isReadOnly()){
            if(e->matches(QKeySequence::Bold)){format(1);return;}
            if(e->matches(QKeySequence::Italic)){format(2);return;}
            if(e->modifiers()==Qt::ControlModifier&&e->key()==Qt::Key_Return){if(!tick(textCursor()))format(7);return;}
            if(e->modifiers()==Qt::NoModifier&&(e->key()==Qt::Key_Return||e->key()==Qt::Key_Enter)){
                auto c=textCursor();auto line=c.block().text();
                if(!c.hasSelection()&&c.atBlockEnd()&&taskLine(line)){
                    if(line.size()==2)format(7);
                    else {c.beginEditBlock();c.insertBlock();c.insertText("☐ ",QTextCharFormat{});c.endEditBlock();setTextCursor(c);}
                    return;
                }
            }
        }
        QTextEdit::keyPressEvent(e);
    }
    void wheelEvent(QWheelEvent* e)override{
        if(zoom&&e->modifiers().testFlag(Qt::ControlModifier)&&e->angleDelta().y()){
            zoom(e->angleDelta().y()>0?1:-1);e->accept();return;
        }
        QTextEdit::wheelEvent(e);
    }
    void focusInEvent(QFocusEvent* e)override{QTextEdit::focusInEvent(e);if(editing)editing(true);}
    void focusOutEvent(QFocusEvent* e)override{QTextEdit::focusOutEvent(e);if(editing)editing(false);}
};
// Vector controls use the widget palette and stay sharp at mixed DPI.
class NoteButton final:public QToolButton{
public:
    enum Glyph { normal,pushpin,picture,highlighter,task } kind{normal};
    using QToolButton::QToolButton;
    void paintEvent(QPaintEvent* event)override{
        QToolButton::paintEvent(event);if(kind==normal)return;
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        p.translate(width()/2.,height()/2.);
        auto color=palette().color(QPalette::ButtonText);
        if(isChecked())color=QColor("#70c8a6");
        p.setPen(QPen(color,1.55,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.setBrush(Qt::NoBrush);
        if(kind==pushpin){
            p.rotate(35);if(isChecked())p.setBrush(color);
            QPainterPath path;path.moveTo(-4,-7);path.lineTo(4,-7);path.lineTo(3,-5);path.lineTo(3,0);path.lineTo(6,3);path.lineTo(-6,3);path.lineTo(-3,0);path.lineTo(-3,-5);path.closeSubpath();p.drawPath(path);p.drawLine(0,3,0,8);
        }else if(kind==picture){
            p.drawRoundedRect(QRectF(-8,-7,16,14),2,2);p.drawEllipse(QPointF(-3.7,-2.8),1.35,1.35);
            p.drawPolyline(QPolygonF{{-7,5},{-3,1},{0,3},{4,-2},{7,1}});
        }else if(kind==highlighter){
            p.drawLine(-5,2,3,-6);p.drawLine(3,-6,6,-3);p.drawLine(6,-3,-2,5);p.drawLine(-2,5,-5,2);
            p.setPen(QPen(QColor("#efb748"),2.8,Qt::SolidLine,Qt::RoundCap));p.drawLine(-7,7,6,7);
        }else{
            p.drawRoundedRect(QRectF(-7,-7,14,14),2,2);p.drawLine(-4,0,-1,3);p.drawLine(-1,3,5,-3);
        }
    }
};
QToolButton* tool(QWidget* parent,QString caption,QString hint){
    auto b=new NoteButton(parent);
    if(caption=="◇")b->kind=NoteButton::pushpin;
    if(caption=="▧")b->kind=NoteButton::picture;
    if(caption=="▰")b->kind=NoteButton::highlighter;
    if(caption=="☑")b->kind=NoteButton::task;
    if(b->kind==NoteButton::normal)b->setText(caption);b->setToolTip(hint);b->setAccessibleName(hint);
    b->setFixedSize(27,28);b->setCursor(Qt::PointingHandCursor);b->setFocusPolicy(Qt::NoFocus);
    return b;
}
QFrame* formatBar(NoteEdit* editor,QWidget* owner,bool compact){
    auto strip=new QFrame(owner);strip->setObjectName("noteFormat");
    auto row=new QHBoxLayout(strip);row->setContentsMargins(3,2,3,2);row->setSpacing(2);
    auto add=[&](QString caption,QString hint,int command){
        auto b=tool(strip,caption,hint);row->addWidget(b);b->setObjectName("noteCommand"+QString::number(command));
        if(command==4){
            b->setStyleSheet("QToolButton::menu-indicator{image:none;width:0px;}");auto menu=new QMenu(b);b->setPopupMode(QToolButton::InstantPopup);b->setMenu(menu);
            for(int size:{9,10,11,12,14,16,18,20,24,28,32,36,48})menu->addAction(QString::number(size)+" pt",editor,[=]{editor->format(4,size);});
        }else QObject::connect(b,&QToolButton::clicked,editor,[=]{if(command==9)editor->choosePhoto();else editor->format(command);});
        if(command<=3){
            b->setCheckable(true);auto f=b->font();f.setBold(command==1);f.setItalic(command==2);f.setStrikeOut(command==3);b->setFont(f);
            auto sync=[=]{auto fmt=editor->currentCharFormat();b->setChecked(command==1?fmt.fontWeight()>=QFont::DemiBold:command==2?fmt.fontItalic():fmt.fontStrikeOut());};
            QObject::connect(editor,&QTextEdit::cursorPositionChanged,b,sync);
            QObject::connect(editor,&QTextEdit::selectionChanged,b,sync);
            QObject::connect(editor,&QTextEdit::textChanged,b,sync);
        }
        return b;
    };
    add("B",ui::tr("粗体 · Ctrl+B","Bold · Ctrl+B"),1);
    add("I",ui::tr("斜体 · Ctrl+I","Italic · Ctrl+I"),2);
    add("S",ui::tr("删除线","Strike through"),3);
    add("Aa",ui::tr("字号","Text size"),4)->setFixedWidth(36);
    auto ink=add("A",ui::tr("文字颜色","Text color"),5);ink->setStyleSheet("border-bottom:3px solid #5aafed;");
    add("▰",ui::tr("高亮颜色","Highlight"),6);
    add("☑",ui::tr("待办 · Ctrl+Enter","Task · Ctrl+Enter"),7);
    auto photo=add(compact?"▧":ui::tr("＋ 图片","＋ Image"),ui::tr("添加图片 · 也可直接粘贴","Add image or paste"),9);
    photo->setToolTip(ui::tr("单击添加图片 · 右键管理或重新插入已有图片","Add image · right-click to manage or reinsert saved images"));
    photo->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(photo,&QWidget::customContextMenuRequested,editor,[editor,photo](QPoint at){
        auto file=editor->file();if(file.isEmpty()||editor->isReadOnly())return;
        auto files=images(file);QPointer<NoteEdit> safe(editor);
        QMenu menu;
        if(files.isEmpty())menu.addAction(ui::tr("没有已保存的图片","No saved images"))->setEnabled(false);
        for(auto path:files.mid(0,12)){
            auto item=menu.addMenu(ui::tr("附图 %1","Image %1").arg(files.indexOf(path)+1));
            item->addAction(ui::tr("插入到光标处","Insert here"),editor,[=]{
                if(safe&&safe->file()==file&&!safe->isReadOnly())putPhoto(safe->textCursor(),path);
            });
            item->addAction(ui::tr("查看及管理","View and manage"),editor,[=]{
                if(safe&&safe->file()==file&&safe->photoAction)safe->photoAction(path,true);
            });
        }
        menu.exec(photo->mapToGlobal(at));
    });
    if(!compact){photo->setFixedWidth(76);add("Tx",ui::tr("清除格式","Clear style"),8);}
    row->addStretch();return strip;
}

QSet<QString> pendingImages;
void NoteEdit::attach(QImage img,QTextCursor anchor){
    auto key=file();
    if(isReadOnly()||key.isEmpty())return;
    if(document()->toPlainText().toUtf8().size()>note_limit-5){
        if(message)message(save_error());return;
    }
    if(img.isNull()||pendingImages.contains(key)||pendingImages.size()>=2){
        if(message)message(ui::tr("无法加载图片，或上一张图片仍在保存。","Image unavailable or previous image still saving."));return;
    }
    if(message)message(ui::tr("正在保存图片…","Saving image…"));
    pendingImages.insert(key);
    if(anchor.isNull())anchor=textCursor();
    anchor.clearSelection();anchor.setKeepPositionOnInsert(true);
    auto id=QUuid::createUuid().toString(QUuid::Id128);
    QPointer<QTextDocument> target=document();
    auto task=new QFutureWatcher<bool>(qApp);
    QObject::connect(task,&QFutureWatcherBase::finished,qApp,[self=QPointer<NoteEdit>(this),task,key,id,img,anchor,target]()mutable{
        pendingImages.remove(key);auto ok=task->result();task->deleteLater();
        if(ok&&target&&target->property("noteFile").toString()==key){
            anchor.setKeepPositionOnInsert(false);
            ok=putPhoto(anchor,imagePath(target,id),img);
            if(ok&&self&&key==self->file()&&self->document()==target){
                if(!self->textCursor().hasSelection()&&self->textCursor().position()==anchor.position())self->ensureCursorVisible();
            }else if(ok){
                ok=persist(key,target,storedTitle(key));
                if(ok)release_idle_documents();
            }
        }
        if(self&&key==self->file()&&self->message)self->message(ok?ui::tr("图片已保存","Image saved"):ui::tr("图片保存失败，单张上限 24 MB，每条最多 12 张 / 64 MB","Image failed. Limit 24 MB each, 12 images / 64 MB per note."));
        if(ok)imagesChanged(key);
    });
    task->setFuture(QtConcurrent::run(storeImage,key,img,notesRoot(),id));
}
// Remove exactly one selected occurrence; its resource stays available for undo and revisions.
bool detachPhoto(QTextDocument* doc,int pos,QString const& path){
    if(pos<0||pos>=doc->characterCount()-1||doc->characterAt(pos)!=QChar::ObjectReplacementCharacter)return false;
    QTextCursor c(doc);c.setPosition(pos);c.setPosition(pos+1,QTextCursor::KeepAnchor);
    if(c.charFormat().toImageFormat().name()!=imageUri(imageId(path)))return false;
    c.removeSelectedText();return true;
}
// Context actions follow the image under the pointer. There is no second image strip.
class Gallery:public QObject{
    NoteEdit* editor_;QString file_;QStringList files_;int pos_{};bool recognizing_{};
    QAction *preview_,*ocr_,*remove_;
public:
    void load(QString file,bool force=false){
        if(!force&&file_==file)return;
        file_=file;files_=images(file_);pos_=0;
    }
    void setLocked(bool value){remove_->setEnabled(!value);ocr_->setEnabled(!value&&!recognizing_);}
    explicit Gallery(NoteEdit* editor,QWidget* parent):QObject(parent),editor_(editor){
        preview_=new QAction(ui::tr("查看原图","View original"),this);
        ocr_=new QAction(ui::tr("提取文字到正文","Extract text locally"),this);ocr_->setObjectName("noteOCR");
        remove_=new QAction(ui::tr("将附图移到回收站…","Move attachment to Recycle Bin…"),this);
        editor->photoAction=[this](QString path,bool menu){
            int i=files_.indexOf(path);if(i<0)return;pos_=i;
            if(!menu){preview_->trigger();return;}
            QMenu options;options.addAction(preview_);options.addAction(ocr_);options.addSeparator();
            const auto hit=editor_->property("photoHit");
            if(hit.isValid()&&!editor_->isReadOnly()){
                auto doc=QPointer<QTextDocument>(editor_->document());
                options.addAction(ui::tr("仅从正文移除这一处","Remove this occurrence"),this,[this,doc,hit,path]{
                    if(doc&&doc==editor_->document()&&!editor_->isReadOnly())detachPhoto(doc,hit.toInt(),path);
                });
            }
            options.addAction(remove_);
            options.exec(QCursor::pos());
        };
        connect(remove_,&QAction::triggered,this,[this]{
            if(files_.isEmpty()||editor_->isReadOnly())return;
            auto path=files_[pos_];QPointer<Gallery> self(this);
            if(QMessageBox::question(editor_,ui::tr("移除图片","Remove image"),ui::tr("将移除本便签中的所有引用，并把原图移到 Windows 回收站。撤销和历史版本无法找回原图，需从系统回收站还原。继续吗？","Remove every occurrence and move the file to the Windows Recycle Bin? Undo and versions cannot restore the file. Restore it from the Recycle Bin if needed."),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes||!self||!files_.contains(path))return;
            if(QFile::moveToTrash(path)){
                auto d=editor_->document();QTextCursor c(d);c.beginEditBlock();
                for(int at=d->characterCount()-2;at>=0;--at){
                    if(d->characterAt(at)!=QChar::ObjectReplacementCharacter)continue;
                    c.setPosition(at);c.setPosition(at+1,QTextCursor::KeepAnchor);
                    if(c.charFormat().toImageFormat().name()==imageUri(imageId(path)))c.removeSelectedText();
                }
                c.endEditBlock();
                QImage placeholder(204,60,QImage::Format_RGB32);placeholder.fill(QColor("#495567"));
                {QPainter p(&placeholder);p.setPen(Qt::white);p.drawText(placeholder.rect(),Qt::AlignCenter,ui::tr("图片已移除 · 请检查回收站","Removed · Check Recycle Bin"));}
                d->addResource(QTextDocument::ImageResource,QUrl(imageUri(imageId(path))),placeholder);
                imagesChanged(file_);
            }else if(editor_->message)editor_->message(ui::tr("无法移至回收站，已保留原图","Image retained. Could not move to Recycle Bin."));
        });
        connect(preview_,&QAction::triggered,this,[this]{
            if(files_.isEmpty())return;
            auto dialog=new QDialog(editor_);dialog->setAttribute(Qt::WA_DeleteOnClose);dialog->resize(editor_->screen()->availableSize()*0.72);
            dialog->setWindowTitle(ui::tr("便签图片 · 单击切换原始大小","Note image · click for actual size"));
            auto layout=new QVBoxLayout(dialog);auto scroll=new QScrollArea;layout->addWidget(scroll);scroll->setAlignment(Qt::AlignCenter);
            auto b=new QToolButton;b->setText("…");scroll->setWidget(b);
            auto watcher=new QFutureWatcher<QImage>(dialog);
            connect(watcher,&QFutureWatcherBase::finished,dialog,[=]{
                auto pic=QPixmap::fromImage(watcher->result());watcher->deleteLater();
                if(pic.isNull()){b->setText("!");return;}b->setText("");b->setIcon(pic);
                auto show=[=](bool full){auto size=pic.size();if(!full)size.scale(scroll->viewport()->size()-QSize(14,14),Qt::KeepAspectRatio);b->setIconSize(size);b->resize(size+QSize(8,8));};
                b->setCheckable(true);connect(b,&QToolButton::toggled,b,show);show(false);
            });
            dialog->show();watcher->setFuture(QtConcurrent::run(boundedImage,files_[pos_],24000000));
        });
        connect(ocr_,&QAction::triggered,this,[this]{
            auto ext=api.extension?static_cast<UiPlusApi const*>(api.extension(8)):nullptr;
            if(!ext||ext->version!=LB_PLUS_ABI||ext->size<sizeof *ext||files_.isEmpty()||editor_->isReadOnly())return;
            auto file=file_,path=files_[pos_];recognizing_=true;ocr_->setEnabled(false);ocr_->setText("…");
            auto watcher=new QFutureWatcher<QString>(this);
            connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,file,path]{
                auto text=watcher->result();watcher->deleteLater();recognizing_=false;ocr_->setText(ui::tr("提取文字到正文","Extract text locally"));ocr_->setEnabled(!editor_->isReadOnly());
                if(file!=file_||editor_->isReadOnly()||!files_.contains(path))return;
                if(text.isEmpty()){if(editor_->message)editor_->message(ui::tr("未识别到文字，请检查 Windows OCR 语言包","No text found. Check Windows OCR languages."));return;}
                QTextCursor c(editor_->document());c.movePosition(QTextCursor::End);c.insertText((c.position()?"\n":"")+text);editor_->setTextCursor(c);
            });
            watcher->setFuture(QtConcurrent::run([path,ext]{
                auto img=boundedImage(path,4096).convertToFormat(QImage::Format_Grayscale8);if(img.isNull())return QString();
                QByteArray pixels(img.width()*img.height(),Qt::Uninitialized);
                for(int y=0;y<img.height();++y)memcpy(pixels.data()+img.width()*y,img.constScanLine(y),img.width());
                QVector<wchar_t> output(65536);return ext->recognize(reinterpret_cast<unsigned char const*>(pixels.constData()),img.width(),img.height(),0,output.data(),unsigned(output.size()))>0?s(output.constData()).trimmed():QString();
            }));
        });
    }
};
