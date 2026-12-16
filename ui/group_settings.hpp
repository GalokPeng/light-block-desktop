#pragma once
#include "ui.hpp"
#include "dialogs.hpp"
#include "../src/plus_api.h"
namespace ui {
class GroupSettings:public QWidget {
    QComboBox *age_{};QSpinBox* days_{};
    void saveRule(){
        if(updating_||selected_.isEmpty())return;
        auto patterns=rules_->text().split(';',Qt::SkipEmptyParts);for(auto& pattern:patterns)pattern=pattern.trimmed();
        QString value=patterns.join(';');
        if(age_->currentIndex())value=(value.isEmpty()?QString("*"):value)+"|"+QString::number((age_->currentIndex()==1?1:-1)*days_->value());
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
    QListWidget* groups_;QLineEdit *name_,*rules_;QPushButton* color_;QLabel* status_;QString selected_;bool updating_{};QList<UiGroup> values_;
    bool action(int operation,QString const& argument={},int value=0){if(updating_)return false;bool ok=api.group_action(operation,w(selected_),w(argument),value)!=0;status_->setText(ok?ui::tr("更改已保存，原文件保留。","Saved. Original files are preserved."):ui::tr("未能保存更改，请重试。","Could not save. Please retry."));if(ok)refresh();return ok;}
    void selection(){auto row=groups_->currentItem();if(!row)return;selected_=row->data(Qt::UserRole).toString();for(auto const& g:values_)if(s(g.id)==selected_){QSignalBlocker b(name_),r(rules_);QSignalBlocker lock(age_),lockDays(days_);auto parts=s(g.patterns).split('|');int age=parts.value(1).toInt();
        rules_->setText(age&&parts.first()=="*"?QString():parts.first());age_->setCurrentIndex(age<0?2:age>0?1:0);days_->setValue(age?std::abs(age):7);days_->setEnabled(age!=0);name_->setText(s(g.name));color_->setText(color(g.color).name().toUpper());color_->setStyleSheet(QString("QPushButton{border:2px solid %1;}").arg(color(g.color).name()));break;}}
public:
    explicit GroupSettings(QWidget* parent=nullptr):QWidget(parent){auto outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);outer->setSpacing(12);auto heading=new QHBoxLayout;heading->addWidget(button(ui::tr("同步分类","Sync desktop"),[this]{action(4);}));heading->addStretch();heading->addWidget(button(ui::tr("＋ 新建","＋ New group"),[this]{selected_.clear();action(0,ui::tr("新分组","New group"));if(groups_->count())groups_->setCurrentRow(groups_->count()-1);},nullptr,"primary"));outer->addLayout(heading);auto columns=new QHBoxLayout;groups_=new QListWidget;groups_->setObjectName("collectionList");groups_->setMinimumWidth(235);groups_->setMaximumHeight(225);groups_->setSpacing(7);columns->addWidget(groups_,1);auto editor=new QVBoxLayout;name_=new QLineEdit;name_->setPlaceholderText(ui::tr("分组名称（可为空）","Group name (may be empty)"));name_->setMaxLength(40);editor->addWidget(name_);
        editor->addWidget(label(ui::tr("新文件匹配规则","Rules for new files")));
        rules_=new QLineEdit;rules_->setMaxLength(240);rules_->setValidator(new QRegularExpressionValidator(QRegularExpression("[^|]*"),rules_));rules_->setPlaceholderText(ui::tr("例如 *.pdf;会议纪要*.docx","Example: *.pdf;Minutes*.docx"));
        editor->addWidget(rules_);
        editor->addWidget(label(ui::tr("多个规则用分号隔开，按分组顺序优先匹配。","Separate patterns with semicolons. The first matching group wins."),"muted",true));
        auto time=new QHBoxLayout;age_=new QComboBox;age_->addItems(ui::tr("不限修改时间|最近修改（天）|早于（天）","Any date|Within days|Older than days").split('|'));
        days_=new QSpinBox;days_->setRange(1,36500);time->addWidget(age_,1);time->addWidget(days_);editor->addLayout(time);
        connect(rules_,&QLineEdit::editingFinished,this,&GroupSettings::saveRule);
        connect(age_,&QComboBox::currentIndexChanged,this,[this](int n){days_->setEnabled(n!=0);saveRule();});
        connect(days_,&QSpinBox::editingFinished,this,&GroupSettings::saveRule);
        auto run=new QHBoxLayout;run->addWidget(button(ui::tr("预演全部规则","Preview rules"),[this]{preview(false);}));
        run->addWidget(button(ui::tr("撤销分组","Undo rules"),[this]{preview(true);}));editor->addLayout(run);
        color_=button(ui::tr("分组颜色","Group color"),[this]{if(selected_.isEmpty())return;QPointer<GroupSettings> self(this);auto selected=selected_;QColor initial;for(auto const& g:values_)if(s(g.id)==selected_)initial=color(g.color);auto chosen=ui::dialogs::color(initial,this,ui::tr("分组颜色","Group color"));if(self&&selected_==selected&&chosen.isValid())action(2,{},rgb(chosen));});editor->addWidget(color_);auto palette=new QHBoxLayout;for(auto value:{"#a6e4ca","#9ac8ff","#cbb7f7","#f5d18e","#efb5c5"}){auto b=new QPushButton;b->setFixedSize(26,26);b->setToolTip(value);b->setStyleSheet(QString("background:%1;border:1px solid #83998f;border-radius:6px;").arg(value));connect(b,&QPushButton::clicked,this,[this,value]{action(2,{},rgb(QColor(value)));});palette->addWidget(b);}palette->addStretch();editor->addLayout(palette);editor->addWidget(button(ui::tr("移除分组（保留文件）","Remove group (keep files)"),[this]{action(3);}));editor->addStretch();columns->addLayout(editor,1);outer->addLayout(columns);auto actions=new QHBoxLayout;actions->addWidget(button(ui::tr("＋ 添加应用 / 文件","＋ Add apps / files"),[this]{if(selected_.isEmpty())return;QPointer<GroupSettings> self(this);auto selected=selected_;auto files=QFileDialog::getOpenFileNames(this,ui::tr("添加应用或文件","Add apps or files"));for(auto const& file:files)if(!self||selected_!=selected||!action(5,QDir::toNativeSeparators(file)))break;},nullptr,"primary"));actions->addWidget(button(ui::tr("添加文件夹","Add folder"),[this]{if(selected_.isEmpty())return;QPointer<GroupSettings> self(this);auto selected=selected_;auto folder=ui::dialogs::folder(this,ui::tr("添加文件夹","Add folder"));if(self&&selected_==selected&&!folder.isEmpty())action(5,QDir::toNativeSeparators(folder));}));actions->addWidget(button(ui::tr("添加系统入口","Add system entry"),[this]{if(selected_.isEmpty())return;QMenu menu;QStringList names{ui::tr("此电脑","This PC"),ui::tr("回收站","Recycle Bin"),ui::tr("Windows 设置","Windows settings")};QStringList paths{"shell:MyComputerFolder","shell:RecycleBinFolder","ms-settings:"};for(int n=0;n<3;++n){auto a=menu.addAction(names[n]);connect(a,&QAction::triggered,this,[this,paths,n]{action(6,paths[n]);});}menu.exec(QCursor::pos());}));outer->addLayout(actions);status_=label(ui::tr("编辑名称直接保存；移除分组不会删除文件。","Names save directly. Removing a group never deletes files."),"muted",true);outer->addWidget(status_);connect(groups_,&QListWidget::currentItemChanged,this,[this]{selection();});connect(name_,&QLineEdit::editingFinished,this,[this]{if(!selected_.isEmpty())action(1,name_->text());});refresh();}
    void refresh(){if(!api.group)return;updating_=true;QSignalBlocker block(groups_);values_.clear();groups_->clear();for(int n=0;n<128;++n){UiGroup g{};if(!api.group(n,&g))break;values_.append(g);auto row=new QListWidgetItem((s(g.name).isEmpty()?ui::tr("未命名分组","Unnamed group"):s(g.name))+QString("  ·  %1").arg(g.count),groups_);QPixmap swatch(18,18);swatch.fill(color(g.color));row->setIcon(QIcon(swatch));row->setData(Qt::UserRole,s(g.id));if(s(g.id)==selected_)groups_->setCurrentItem(row);}if(!groups_->currentItem()&&groups_->count())groups_->setCurrentRow(0);updating_=false;selection();}
};
}
