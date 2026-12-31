// Privacy review is opt-in. All edits apply only to the flattened copy.
class PrivacyCanvas final:public QWidget {
public:
    QImage source;
    QList<QRect> masks;
    QPoint first,tip;
    bool dragging{};
    QPoint pixel(QPointF pos)const{
        return {std::clamp(int(pos.x()*source.width()/std::max(1,width())),0,source.width()-1),
                std::clamp(int(pos.y()*source.height()/std::max(1,height())),0,source.height()-1)};
    }
    QRect box()const{return QRect(first,tip).normalized().adjusted(-1,-1,1,1).intersected(source.rect());}
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.scale(double(width())/source.width(),double(height())/source.height());
        p.drawImage(0,0,source);for(auto const& r:masks)p.fillRect(r,Qt::black);
        if(dragging)p.fillRect(box(),Qt::black);
    }
    void mousePressEvent(QMouseEvent* e)override{
        if(e->button()==Qt::LeftButton&&masks.size()<256){dragging=true;first=tip=pixel(e->position());update();}
    }
    void mouseMoveEvent(QMouseEvent* e)override{if(dragging){tip=pixel(e->position());update();}}
    void mouseReleaseEvent(QMouseEvent* e)override{
        if(dragging&&e->button()==Qt::LeftButton){dragging=false;tip=pixel(e->position());masks.append(box());update();}
    }
    void undo(){if(!masks.empty())masks.removeLast();update();}
};
int review_copy(uintptr_t bitmap,int english,UiPrivacyBox* boxes,int capacity)try{
    BITMAP info{};
    auto handle=HBITMAP(bitmap);
    if(!GetObjectW(handle,sizeof info,&info)||info.bmWidth<=0||info.bmHeight<=0||qint64(info.bmWidth)*info.bmHeight>48000000)return -1;
    auto trp=[=](const char* zh,const char* en){return QString::fromUtf8(english?en:zh);};
    QDialog dialog(nullptr,Qt::Dialog|Qt::WindowStaysOnTopHint);
    dialog.setWindowTitle(trp("隐私复制 · 检查成品","Private copy · Review"));
    QVBoxLayout layout(&dialog);
    auto screen=QGuiApplication::screenAt(QCursor::pos());if(!screen)screen=QGuiApplication::primaryScreen();
    auto available=screen->availableGeometry().size();
    dialog.resize(available.boundedTo({1080,760})*0.93);
    auto hint=new QLabel(trp("请检查打码结果。拖动画黑框补遮，确认后仅复制成品。取消不会更改剪贴板。","Check sensitive areas. Drag to cover with black. Only the reviewed image is copied. Cancel leaves the clipboard untouched."));
    hint->setWordWrap(true);layout.addWidget(hint);
    auto scroll=new QScrollArea;layout.addWidget(scroll,1);
    auto canvas=new PrivacyCanvas;scroll->setWidget(canvas);scroll->setAlignment(Qt::AlignCenter);
    canvas->source=QImage::fromHBITMAP(handle);if(canvas->source.isNull())return -1;
    canvas->setCursor(Qt::CrossCursor);
    auto tools=new QHBoxLayout;layout.addLayout(tools);
    auto add=[&](QString name,auto fn){
        auto b=new QPushButton(name);b->setAutoDefault(false);tools->addWidget(b);
        QObject::connect(b,&QPushButton::clicked,&dialog,fn);
    };
    auto fit=[&]{canvas->resize(canvas->source.size().scaled(scroll->viewport()->size(),Qt::KeepAspectRatio).expandedTo({1,1}));};
    add(trp("适应窗口","Fit"),fit);
    add("100%",[&]{canvas->resize((canvas->source.size()/canvas->devicePixelRatioF()).expandedTo({1,1}));});
    add(trp("撤销补遮","Undo mask"),[&]{canvas->undo();});
    new QShortcut(QKeySequence::Undo,&dialog,[canvas]{canvas->undo();});
    tools->addStretch();
    add(trp("取消","Cancel"),[&]{dialog.reject();});
    add(trp("确认复制","Copy reviewed image"),[&]{if(!canvas->dragging)dialog.accept();});
    QTimer::singleShot(0,&dialog,fit);
    if(dialog.exec()!=QDialog::Accepted)return 0;
    if(canvas->masks.size()>capacity)return -1;
    int n=0;for(auto r:canvas->masks)boxes[n++]={r.x(),r.y(),r.width(),r.height()};
    return n+1;
}catch(...){return -1;}
