#pragma once
#include "ui.hpp"
#include "settings_widgets.hpp"
#include <algorithm>
#include <utility>
#include "dialogs.hpp"
#include "../src/plus_api.h"
namespace ui {
// A single delegate keeps even long lists lightweight and keyboard navigable.
class GroupRow final:public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem& opt,const QModelIndex&)const override{
        return {180,qMax(38,opt.fontMetrics.height()+16)};
    }
    void paint(QPainter* p,const QStyleOptionViewItem& o,const QModelIndex& i)const override{
        p->save();p->setRenderHint(QPainter::Antialiasing);
        bool on=o.state&QStyle::State_Selected,hot=o.state&QStyle::State_MouseOver;
        auto choose=[](const char* dark,const char* light){return QColor(state.dark?dark:light);};
        auto box=o.rect.adjusted(3,2,-3,-2);
        p->setPen(Qt::NoPen);
        if(on||hot){
            p->setBrush(on?choose("#29453f","#d7eee4"):choose("#212e3a","#e8efef"));
            if(o.state&QStyle::State_HasFocus)p->setPen(choose("#6eab96","#5c907e"));
            p->drawRoundedRect(box,8,8);
        }
        auto tint=i.data(Qt::UserRole+1).value<QColor>();
        p->setPen(QColor(state.dark?255:0,state.dark?255:0,state.dark?255:0,44));
        p->setBrush(tint);p->drawEllipse(QPoint(box.left()+17,box.center().y()),5,5);
        auto font=o.font;font.setBold(on);p->setFont(font);
        auto count=i.data(Qt::UserRole+2).toString();
        int width=qMax(26,o.fontMetrics.horizontalAdvance(count)+12);
        auto text=box.adjusted(32,0,-width-16,0);
        p->setPen(on?choose("#bbf0d9","#165b45"):choose("#e3eaf1","#223143"));
        p->drawText(text,Qt::AlignVCenter|Qt::AlignLeft,p->fontMetrics().elidedText(i.data().toString(),Qt::ElideRight,text.width()));
        QRect badge(box.right()-width-9,box.center().y()-10,width,21);
        p->setPen(Qt::NoPen);p->setBrush(on?choose("#3c5d52","#bae2d0"):choose("#222d39","#e6ebef"));p->drawRoundedRect(badge,10,10);
        p->setFont(o.font);p->setPen(on?choose("#d7faea","#17583d"):choose("#b2bfce","#536475"));
        p->drawText(badge,Qt::AlignCenter,count);p->restore();
    }
};
class GroupSettings:public QWidget {
    QComboBox *age_{};
    QSpinBox* days_{};
    QListWidget* groups_{};
    QLineEdit *name_{},*rules_{};
    QPushButton *custom_{},*remove_{};
    QLabel *summary_{},*description_{},*status_{};
    QWidget* editor_{};
    QString selected_,rule_value_;
    bool updating_{};
    QList<UiGroup> values_;
    QList<QPushButton*> colors_;
    static QString description(const QString& key){
        if(key=="system")return ui::tr("此电脑、回收站和 Windows 设置","This PC, Recycle Bin and Windows Settings");
        if(key=="folders")return ui::tr("桌面上的文件夹","Folders on the desktop");
        if(key=="shortcuts")return ui::tr("应用程序、快捷方式和网页链接","Apps, shortcuts and web links");
        if(key=="documents")return ui::tr("Word、PDF、WPS 文档和文本文件","Word, PDF, WPS documents and text files");
        if(key=="sheets")return ui::tr("Excel、WPS 表格、CSV 和其他表格文件","Excel, WPS spreadsheets, CSV and other sheets");
        if(key=="slides")return ui::tr("PowerPoint、WPS 演示和其他幻灯片","PowerPoint, WPS Presentation and other slides");
        if(key=="images")return ui::tr("照片、截图和设计文件，如 JPG、PNG、PSD","Photos, screenshots and designs such as JPG, PNG, PSD");
        if(key=="media")return ui::tr("视频、录音和音乐，如 MP4、MOV、MP3","Video, recordings and music such as MP4, MOV, MP3");
        if(key=="archives")return ui::tr("压缩包、磁盘映像和安装包，如 ZIP、ISO、MSI","Archives, disk images and installers such as ZIP, ISO, MSI");
        if(key=="other")return ui::tr("没有匹配其他分组的项目","Items that do not match any other group");
        return ui::tr("可手动添加项目，或按下方规则收纳新文件","Add items manually or match new files with a rule");
    }
    bool action(int operation,QString const& argument={},int value=0,bool reload=true){
        if(updating_||!api.group_action)return false;
        bool ok=api.group_action(operation,w(selected_),w(argument),value)!=0;
        if(ok&&reload)refresh();
        status_->setText(ok?ui::tr("更改已保存，原文件位置不变。","Saved. Files remain in place."):
                            ui::tr("未能保存更改，请重试。","Could not save. Please retry."));
        return ok;
    }
    void saveRule(){
        if(updating_||selected_.isEmpty())return;
        QStringList patterns;
        for(auto& pattern:rules_->text().split(';',Qt::SkipEmptyParts))
            if(!pattern.trimmed().isEmpty())patterns<<pattern.trimmed();
        QString value=patterns.join(';');
        if(age_->currentIndex())value=(value.isEmpty()?QString("*"):value)+"|"+QString::number((age_->currentIndex()==1?1:-1)*days_->value());
        if(value==rule_value_)return;
        if(value.size()>240){
            status_->setText(ui::tr("规则过长，请缩短后重试。","Rule too long. Shorten it and retry."));
            selection();return;
        }
        if(!action(7,value))selection();
    }
    void preview(bool undo){
        auto ext=api.extension?static_cast<UiPlusApi const*>(api.extension(8)):nullptr;
        if(!ext||ext->version!=LB_PLUS_ABI||ext->size<sizeof *ext)return;
        QVector<wchar_t> buffer(131072);auto n=ext->rule_operation(undo?2:0,buffer.data(),unsigned(buffer.size()));
        if(!undo&&n>0){
            QDialog d(this);d.setWindowTitle(ui::tr("规则预演 · %1 项","Rule preview · %1 items").arg(n));d.resize(620,416);
            QVBoxLayout layout(&d);QPlainTextEdit view;view.setReadOnly(true);view.setPlainText(s(buffer.data()));layout.addWidget(&view);
            layout.addWidget(button(ui::tr("仅调整收纳分组","Apply to organizer only"),[&]{d.accept();},nullptr,"primary"));
            if(!d.exec())return;n=ext->rule_operation(1,nullptr,0);
        }
        if(n>0)refresh();
        status_->setText(n>0?ui::tr("分组已更新，磁盘文件未移动。","Groups updated. Files stay in place."):n==0?ui::tr("没有需调整的文件。","No changes."):n==-1?ui::tr("请先启用桌面收纳。","Enable the organizer first."):ui::tr("收纳已变化或无可撤销的规则，请重新预演。","Organizer changed or no rule to undo. Preview again."));
    }
    void selection(){
        int row=groups_->currentRow();
        if(row<0||row>=values_.size()){
            selected_.clear();editor_->setEnabled(false);name_->clear();rules_->clear();description_->clear();return;
        }
        editor_->setEnabled(true);
        const auto& g=values_.at(row);
        selected_=s(g.id);
        QSignalBlocker b(name_),r(rules_),lock(age_),lockDays(days_);
        rule_value_=s(g.patterns);
        auto parts=rule_value_.split('|');int age=parts.value(1).toInt();
        rules_->setText(age&&parts.first()=="*"?QString():parts.first());
        age_->setCurrentIndex(age<0?2:age>0?1:0);
        days_->setValue(age?std::abs(age):7);days_->setVisible(age!=0);
        name_->setText(s(g.name));name_->setModified(false);
        description_->setText(description(selected_));
        remove_->setEnabled(selected_!="other");
        remove_->setToolTip(selected_=="other"?ui::tr("未匹配项目需要保留此组","Required for unmatched items"):
                                              ui::tr("组内项目将转到其他文件","Items will move to the fallback group"));
        auto tint=color(g.color);
        for(auto swatch:colors_){
            auto value=swatch->property("swatch").value<QColor>();
            swatch->setChecked(value==tint);swatch->setText(value==tint?"✓":"");
        }
        QPixmap icon(28,28);icon.fill(Qt::transparent);
        {QPainter p(&icon);p.setRenderHint(QPainter::Antialiasing);p.setPen(QColor(110,120,126,100));p.setBrush(tint);p.drawEllipse(1,1,26,26);}
        icon.setDevicePixelRatio(2);custom_->setIcon(QIcon(icon));custom_->setIconSize({14,14});
        custom_->setToolTip(tint.name().toUpper());
        custom_->setStyleSheet(QString("QPushButton{border:1px solid %1;padding:4px 8px;border-radius:7px;}").arg(tint.name()));
        custom_->setProperty("swatch",tint);
    }
    void addItems(QPushButton* anchor){
        if(selected_.isEmpty())return;
        QPointer<GroupSettings> self(this);auto selected=selected_;
        QMenu menu;
        auto files=menu.addAction(ui::tr("应用或文件…","Apps or files…"));
        auto folder=menu.addAction(ui::tr("文件夹…","Folder…"));
        menu.addSeparator();
        QStringList names{ui::tr("此电脑","This PC"),ui::tr("回收站","Recycle Bin"),ui::tr("Windows 设置","Windows settings")};
        QStringList paths{"shell:MyComputerFolder","shell:RecycleBinFolder","ms-settings:"};
        for(int n=0;n<3;++n)menu.addAction(names[n])->setData(paths[n]);
        auto choice=menu.exec(anchor->mapToGlobal(QPoint(0,anchor->height())));
        if(!self||selected_!=selected||!choice)return;
        if(choice==files){
            auto items=QFileDialog::getOpenFileNames(this,ui::tr("添加应用或文件","Add apps or files"));
            if(!self||selected_!=selected||items.isEmpty())return;
            for(auto const& item:items)
                if(!action(5,QDir::toNativeSeparators(item),0,false))break;
            refresh();
        }else if(choice==folder){
            auto path=ui::dialogs::folder(this,ui::tr("添加文件夹","Add folder"));
            if(self&&selected_==selected&&!path.isEmpty())action(5,QDir::toNativeSeparators(path));
        }else action(6,choice->data().toString());
    }
    void createGroup(){
        auto base=ui::tr("新分组","New group"),name=base;
        for(int i=2;std::any_of(values_.cbegin(),values_.cend(),[&](auto const& g){return s(g.name)==name;});++i)
            name=base+" "+QString::number(i);
        if(action(0,name)&&groups_->count()){
            groups_->setCurrentRow(groups_->count()-1);
            groups_->scrollToItem(groups_->currentItem());
            name_->setFocus();name_->selectAll();
        }
    }
    void removeGroup(){
        if(selected_.isEmpty()||selected_=="other")return;
        QPointer<GroupSettings> self(this);auto id=selected_;
        auto text=ui::tr("移除「%1」？该组项目将转入「%2」，磁盘文件会保留。",
                         "Remove “%1”? Items will move to “%2”. Files stay on disk.");
        auto fallback=ui::tr("其他文件","Other");
        for(auto const& g:std::as_const(values_))if(s(g.id)=="other"&&g.name[0])fallback=s(g.name);
        if(QMessageBox::question(this,ui::tr("移除分组","Remove group"),
            text.arg(groups_->currentItem()->text(),fallback),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)==QMessageBox::Yes&&
           self&&id==selected_)action(3);
    }
    QHBoxLayout* paletteRow(){
        auto row=new QHBoxLayout;row->setSpacing(8);
        for(auto hex:{"#a6e4ca","#8bbeff","#bfadf6","#efa4c3","#fa9d77","#f9cb71"}){
            auto swatch=new QPushButton;swatch->setObjectName("groupSwatch");
            QColor tint(hex);swatch->setProperty("swatch",tint);swatch->setCheckable(true);
            swatch->setFixedSize(24,24);
            swatch->setToolTip(hex);swatch->setAccessibleName(ui::tr("分组颜色 ","Group color ")+hex);
            swatch->setStyleSheet(QString("QPushButton{background:%1;color:#14242b;padding:0;border:1px solid rgba(0,0,0,22);border-radius:12px;font-weight:bold;}"
                "QPushButton:hover,QPushButton:focus{border:2px solid #648d83;}").arg(hex));
            connect(swatch,&QPushButton::clicked,this,[this,tint]{if(!action(2,{},rgb(tint)))selection();});
            colors_<<swatch;row->addWidget(swatch);
        }
        custom_=button(ui::tr("自定义","Custom"),[this]{
            if(selected_.isEmpty())return;
            QPointer<GroupSettings> self(this);auto id=selected_;
            auto chosen=ui::dialogs::color(custom_->property("swatch").value<QColor>(),this,ui::tr("分组颜色","Group color"));
            if(self&&selected_==id&&chosen.isValid())action(2,{},rgb(chosen));
        });
        custom_->setAccessibleName(ui::tr("自定义颜色","Custom color"));
        custom_->setFixedHeight(30);row->addSpacing(3);row->addWidget(custom_);row->addStretch();
        return row;
    }
public:
    explicit GroupSettings(QWidget* parent=nullptr):QWidget(parent){
        auto outer=new QVBoxLayout(this);
        outer->setContentsMargins(0,0,0,0);outer->setSpacing(14);
        auto heading=new QHBoxLayout;
        summary_=label("","muted");
        heading->addWidget(summary_);heading->addStretch();
        heading->addWidget(button(ui::tr("同步桌面","Sync desktop"),[this]{action(4);}));
        auto add=button(ui::tr("＋ 新建分组","＋ New group"),[this]{createGroup();},nullptr,"primary");
        add->setProperty("groupCreate",true);heading->addWidget(add);outer->addLayout(heading);

        auto columns=new QHBoxLayout;columns->setSpacing(22);
        groups_=new QListWidget;groups_->setObjectName("organizerGroups");
        groups_->setAccessibleName(ui::tr("分组列表","Groups"));
        groups_->setItemDelegate(new GroupRow(groups_));groups_->setUniformItemSizes(true);
        groups_->setMinimumWidth(208);groups_->setMaximumWidth(295);groups_->setMinimumHeight(398);
        groups_->setMouseTracking(true);groups_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        groups_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        columns->addWidget(groups_,2);
        editor_=new QWidget;auto editor=new QVBoxLayout(editor_);
        editor->setContentsMargins(0,2,0,3);editor->setSpacing(8);
        auto basic=new QHBoxLayout;
        name_=new QLineEdit;name_->setObjectName("groupName");name_->setMaxLength(120);
        name_->setPlaceholderText(ui::tr("未命名分组","Unnamed group"));
        auto title=label(ui::tr("分组名称","Group name"));title->setBuddy(name_);editor->addWidget(title);
        basic->addWidget(name_,1);
        auto insert=new QPushButton(ui::tr("添加项目  ▾","Add items  ▾"));
        connect(insert,&QPushButton::clicked,this,[this,insert]{addItems(insert);});
        basic->addWidget(insert);editor->addLayout(basic);
        description_=label("","muted",true);editor->addWidget(description_);
        editor->addSpacing(6);
        editor->addWidget(label(ui::tr("分组颜色","Group color")));editor->addLayout(paletteRow());
        editor->addSpacing(6);
        rules_=new QLineEdit;rules_->setObjectName("groupRule");rules_->setMaxLength(240);
        rules_->setValidator(new QRegularExpressionValidator(QRegularExpression("[^|]*"),rules_));
        rules_->setPlaceholderText(ui::tr("例如  *.pdf; 会议纪要*.docx","Example  *.pdf; Minutes*.docx"));
        auto ruleTitle=label(ui::tr("新文件匹配规则","Rules for new files"));ruleTitle->setBuddy(rules_);
        editor->addWidget(ruleTitle);editor->addWidget(rules_);
        auto time=new QHBoxLayout;age_=new SettingsCombo;
        age_->addItems(ui::tr("不限修改时间|最近修改|早于","Any date|Modified within|Older than").split('|'));
        days_=new QSpinBox;days_->setRange(1,36500);days_->setSuffix(ui::tr(" 天"," days"));
        days_->setAccessibleName(ui::tr("天数","Days"));days_->setMinimumWidth(108);
        time->addWidget(age_,1);time->addWidget(days_);editor->addLayout(time);
        editor->addWidget(label(ui::tr("多条规则用分号隔开，按分组顺序优先匹配。","Separate patterns with semicolons. First match wins."),"muted",true));
        editor->addStretch();
        auto run=new QHBoxLayout;
        run->addWidget(button(ui::tr("预演全部规则","Preview rules"),[this]{preview(false);}));
        run->addWidget(button(ui::tr("撤销分组","Undo rules"),[this]{preview(true);}));
        run->addStretch();
        remove_=button(ui::tr("移除分组","Remove"),[this]{removeGroup();},nullptr,"text");
        remove_->setObjectName("removeGroup");
        run->addWidget(remove_);editor->addLayout(run);
        columns->addWidget(editor_,3);outer->addLayout(columns);
        status_=label(ui::tr("编辑后自动保存。移除分组会保留文件。","Changes save automatically. Removing a group keeps its files."),"muted",true);
        outer->addWidget(status_);
        connect(groups_,&QListWidget::currentItemChanged,this,[this]{selection();});
        connect(name_,&QLineEdit::editingFinished,this,[this]{
            if(!selected_.isEmpty()&&name_->isModified()&&!action(1,name_->text()))selection();
        });
        connect(rules_,&QLineEdit::editingFinished,this,&GroupSettings::saveRule);
        connect(age_,&QComboBox::currentIndexChanged,this,[this](int n){days_->setVisible(n!=0);saveRule();});
        connect(days_,&QSpinBox::editingFinished,this,&GroupSettings::saveRule);
    }
    void refresh(){
        if(!api.group||updating_)return;
        QScopedValueRollback<bool> guard(updating_,true);
        QSignalBlocker block(groups_);
        values_.clear();int current=-1,total=0,prior=groups_->currentRow();
        for(int n=0;n<128;++n){
            UiGroup g{};if(!api.group(n,&g))break;
            values_.append(g);total+=g.count;
            auto row=groups_->item(n);
            if(!row)row=new QListWidgetItem(groups_);
            auto title=g.name[0]?s(g.name):ui::tr("未命名分组","Unnamed group");
            row->setText(title);row->setData(Qt::UserRole,s(g.id));row->setData(Qt::UserRole+1,color(g.color));
            row->setData(Qt::UserRole+2,g.count);
            row->setData(Qt::AccessibleTextRole,ui::tr("%1，%2 项","%1, %2 items").arg(title).arg(g.count));
            row->setToolTip(title.toHtmlEscaped());
            if(s(g.id)==selected_)current=n;
        }
        while(groups_->count()>values_.size())delete groups_->takeItem(groups_->count()-1);
        if(current<0&&groups_->count())current=qBound(0,prior,groups_->count()-1);
        if(groups_->currentRow()!=current)groups_->setCurrentRow(current);
        summary_->setText(ui::tr("%1 个分组  ·  %2 个项目","%1 groups  ·  %2 items").arg(groups_->count()).arg(total));
        selection();
    }
};
}
