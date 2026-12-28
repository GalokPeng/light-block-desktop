#pragma once
#include <QtWidgets>
#include <cmath>
#include <functional>

// Owns only short vector strokes, never desktop pixels. The toolbar is excluded
// from capture, this surface deliberately is not. Hide it to return mouse input.
class RecordingInk final:public QWidget {
public:
    enum Kind { Pen, Box, Ellipse, Arrow, Text, Badge, Erase };
    struct Mark {
        Kind tool;
        QColor color;
        QPolygonF path;
        QString label;
    };
    static constexpr int maxMarks=128,maxPoints=1024;
    QList<Mark> marks;
    Kind tool=Pen;
    QColor color=QColor("#ff626e");
    bool dragging=false;
    std::function<void()> dismiss;
    QLineEdit* editor;
    explicit RecordingInk(bool english):QWidget(nullptr,Qt::Tool|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint) {
        setAttribute(Qt::WA_TranslucentBackground);setAttribute(Qt::WA_ShowWithoutActivating);
        setWindowTitle(english?"Recording annotations":"录屏标注");
        setCursor(Qt::CrossCursor);setFocusPolicy(Qt::StrongFocus);
        editor=new QLineEdit(this);editor->setMaxLength(96);editor->hide();
        editor->setStyleSheet("background:rgba(27,32,42,180);color:white;border:1px dashed #aad3fc;font-size:18px;");
        connect(editor,&QLineEdit::editingFinished,this,[this]{commit();});
        auto escape=new QShortcut(QKeySequence(Qt::Key_Escape),this);
        connect(escape,&QShortcut::activated,this,[this]{
            if(!editor->isHidden()){editor->hide();editor->clear();}
            else if(dismiss)dismiss();
        });
        auto undoKey=new QShortcut(QKeySequence(QKeySequence::Undo),this);
        connect(undoKey,&QShortcut::activated,this,[this]{undo();});
    }
    void commit(){
        if(editor->isHidden())return;
        auto value=editor->text().trimmed();editor->hide();editor->clear();
        if(!value.isEmpty()&&marks.size()<maxMarks){
            marks.append(Mark{Text,color,{QPointF(editor->x()+3,editor->y()+22)},value});update();
        }
    }
    void undo(){
        dragging=false;
        if(!editor->isHidden()){editor->clear();editor->hide();}
        else if(!marks.empty()){marks.removeLast();update();}
    }
    void finishStroke(){
        commit();dragging=false;
        if(QWidget::mouseGrabber()==this)releaseMouse();
    }
protected:
    void mousePressEvent(QMouseEvent* e)override{
        finishStroke();
        if(e->button()==Qt::RightButton){if(dismiss)dismiss();return;}
        if(e->button()!=Qt::LeftButton)return;
        if(marks.size()>=maxMarks){QApplication::beep();return;}
        auto pos=e->position();
        if(tool==Text){
            auto w=std::min(width(),260);
            editor->setGeometry(std::clamp(int(pos.x()),0,width()-w),std::clamp(int(pos.y()),0,std::max(0,height()-32)),w,32);
            editor->show();editor->setFocus();return;
        }
        QString n;
        if(tool==Badge)n=QString::number(1+std::count_if(marks.cbegin(),marks.cend(),[](const Mark& m){return m.tool==Badge;}));
        marks.append(Mark{tool,color,{pos,pos},n});
        dragging=tool!=Badge;update();
    }
    void extend(QPointF pos){
        if(!dragging||marks.isEmpty())return;
        auto& mark=marks.last();auto& pts=mark.path;
        if(mark.tool==Pen||mark.tool==Erase){
            if(QLineF(pts.last(),pos).length()<1)return;
            auto dirty=QRectF(pts.last(),pos).normalized().toAlignedRect().adjusted(-18,-18,18,18);
            if(pts.size()>=maxPoints){
                if(marks.size()>=maxMarks){dragging=false;return;}
                Mark more{mark.tool,mark.color,{pts.last(),pos},{}};
                marks.append(std::move(more));
            }else pts.append(pos);
            update(dirty);
        }else{
            auto dirty=QRectF(pts.first(),pts.last()).normalized()|QRectF(pts.first(),pos).normalized();
            pts.last()=pos;update(dirty.toAlignedRect().adjusted(-24,-24,24,24));
        }
    }
    void mouseMoveEvent(QMouseEvent* e)override{extend(e->position());}
    void mouseReleaseEvent(QMouseEvent* e)override{extend(e->position());dragging=false;}
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(rect(),QColor(0,0,0,1));p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.setRenderHint(QPainter::Antialiasing);
        auto f=font();f.setBold(true);
        for(auto const& mark:marks){
            const auto& path=mark.path;if(path.isEmpty())continue;
            auto a=path.first(),b=path.last();auto bounds=QRectF(a,b).normalized();
            p.setPen(QPen(mark.color,3.5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.setBrush(Qt::NoBrush);
            switch(mark.tool){
            case Box:p.drawRoundedRect(bounds,4,4);break;
            case Ellipse:p.drawEllipse(bounds);break;
            case Arrow:{
                p.drawLine(a,b);QLineF ray(b,a);if(ray.length()<1)break;
                ray.setLength(std::min(16.,double(ray.length()*.48)));ray.setAngle(ray.angle()+27);
                p.drawLine(ray);ray.setAngle(ray.angle()-54);p.drawLine(ray);break;
            }
            case Badge:
                p.setBrush(mark.color);p.drawEllipse(a,16,16);
                f.setPixelSize(mark.label.size()>2?13:17);p.setFont(f);p.setPen(mark.color.lightness()>160?Qt::black:Qt::white);
                p.drawText(QRectF(a.x()-16,a.y()-16,32,32),Qt::AlignCenter,mark.label);break;
            case Text:
                f.setPixelSize(19);p.setFont(f);p.drawText(a,mark.label);break;
            case Erase:
                p.setCompositionMode(QPainter::CompositionMode_Source);
                p.setPen(QPen(QColor(0,0,0,1),26,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
                if(path.size()<=2)p.drawPoint(a);else p.drawPolyline(path);
                p.setCompositionMode(QPainter::CompositionMode_SourceOver);break;
            case Pen:if(path.size()<=2)p.drawPoint(a);else p.drawPolyline(path);break;
            }
        }
    }
};
