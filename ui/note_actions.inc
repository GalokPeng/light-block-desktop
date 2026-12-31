bool changingBatch{};
void list_notes();
bool save_page();
void refresh_options();
void release_idle_documents();
void detachSelection(){
    page.loading=true;
    page.selected.clear();page.title->clear();
    auto empty=new QTextDocument(page.body);

    page.body->setDocument(empty);
    page.dirty=false;page.loading=false;
    refresh_options();release_idle_documents();
}
void dropRemovedRow(QString const& file){
    if(!page.window||page.selected!=file)return;
    QSignalBlocker block(page.list);
    auto row=page.list->currentItem();
    page.list->setCurrentRow(-1,QItemSelectionModel::Clear);
    if(row&&row->data(Qt::UserRole).toString()==file)delete row;
    detachSelection();
}
void changedBackground(QString file){
    if(!file.isEmpty())if(auto i=pins.find(file);i!=pins.end())i->second->loadBackground();
}
void refreshPin(QString file){
    if(page.window&&page.selected!=file)list_notes();
}
QString pendingTitle(QString file){
    return page.window&&page.selected==file?page.title->text():storedTitle(file);
}
void updateTitle(QString file,QString title){
    if(page.window&&page.selected==file){QSignalBlocker b(page.title);page.title->setText(title);}
}
void followNote(QString file){
    api.action(705);
    if(!page.window)return;
    QSignalBlocker a(page.query),b(page.filter),c(page.category);
    page.query->clear();page.filter->setCurrentIndex(0);page.category->setCurrentIndex(0);page.focusNext=file;list_notes();
}
void imagesChanged(QString const& path){
    if(auto i=pins.find(path);i!=pins.end())i->second->refreshGallery();
    if(page.window&&page.selected==path)page.gallery->load(path,true);
}
void togglePins(){
    if(pins.empty())return;
    pinsHidden=!pinsHidden;
    for(auto const& [_,pin]:pins)pin->setVisible(!pinsHidden);
}
void arrangePins(){
    for(auto screen:QGuiApplication::screens()){
        auto area=screen->availableGeometry().adjusted(14,14,-14,-14);QList<QRect> occupied;
        for(auto const& [_,n]:pins)if(n->locked()&&n->screen()==screen)occupied<<n->geometry();
        for(HWND h=GetTopWindow(nullptr);h;h=GetWindow(h,GW_HWNDNEXT)){
            if(!IsWindowVisible(h)||!lb::desktop_layer::is_surface(h)||QWidget::find(WId(h)))continue;
            DWORD pid{};GetWindowThreadProcessId(h,&pid);if(pid!=GetCurrentProcessId())continue;
            RECT r{};if(!GetWindowRect(h,&r))continue;
            auto a=screen->geometry().topLeft();auto d=screen->devicePixelRatio();
            occupied<<QRect(a.x()+qRound((r.left-a.x())/d),a.y()+qRound((r.top-a.y())/d),qRound((r.right-r.left)/d),qRound((r.bottom-r.top)/d));
        }
        for(auto const& [_,n]:pins)if(!n->locked()&&n->screen()==screen){
            bool found=false;
            for(int y=area.top();!found&&y+n->height()<=area.bottom()+1;){
                int next=area.bottom()+1;
                for(int x=area.left();x+n->width()<=area.right()+1;){
                    QRect box(QPoint(x,y),n->size());int right=x;
                    for(auto const& rect:occupied)if(rect.adjusted(-9,-9,9,9).intersects(box)){right=std::max(right,rect.right()+11);next=std::min(next,rect.bottom()+11);}
                    if(right==x){n->move(x,y);occupied<<box;found=true;break;}
                    x=right;
                }
                y=std::max(y+1,next);
            }
            if(!found)occupied<<n->geometry();
        }
    }
}
bool removeNote(QString path,bool restore){
    if(!safeBase(path)||pendingImages.contains(path)||!save_page())return false;
    auto pin=pins.find(path);
    if(pin!=pins.end()&&(pin->second->locked()||!pin->second->close()))return false;
    QSettings m(metadata(path),QSettings::IniFormat);
    m.setValue("note/deleted",int(!restore));m.setValue("note/pinned",0);
    m.setValue("note/deletedAt",restore?qint64(0):QDateTime::currentMSecsSinceEpoch());
    if(restore&&dueMs(m)<=QDateTime::currentMSecsSinceEpoch())m.setValue("note/notified",1);
    m.sync();if(m.status()!=QSettings::NoError)return false;
    if(!restore&&fixture_notes_root.isEmpty())task_link::stop(path);
    scheduleNote(path);page.index.remove(path);dropRemovedRow(path);list_notes();return true;
}
QStringList selectedPaths(){
    QStringList items;
    for(auto row:page.list->selectedItems())items<<row->data(Qt::UserRole).toString();
    if(items.isEmpty()&&!page.selected.isEmpty())items<<page.selected;
    return items;
}
enum class Batch { trash,restore,erase,archive,unarchive,unpin,category,color };
bool batch(QStringList paths,Batch op,QVariant value={}){
    if(!save_page())return false;
    int failed=0;auto fixture=page.fixture;
    QScopedValueRollback<bool> hold(changingBatch,true);
    for(auto path:paths){
        if(!safeBase(path)||pendingImages.contains(path)){failed++;continue;}
        QSettings m(metadata(path),QSettings::IniFormat);bool trashed=m.value("note/deleted").toBool();
        if(trashed!=(op==Batch::restore||op==Batch::erase)){failed++;continue;}
        if(op==Batch::erase){
            if(!purge(path))failed++;
            else {if(agenda)agenda->schedule(path,0);page.index.remove(path);dropRemovedRow(path);}
            continue;
        }
        if(op==Batch::trash||op==Batch::restore){if(!removeNote(path,op==Batch::restore))failed++;continue;}
        if(op==Batch::archive||op==Batch::unpin){
            auto pin=pins.find(path);
            if(pin!=pins.end()&&(pin->second->locked()||!pin->second->close())){failed++;continue;}
            m.setValue("note/pinned",0);
        }
        if(op==Batch::archive||op==Batch::unarchive)m.setValue("note/archived",int(op==Batch::archive));
        if(op==Batch::category)m.setValue("note/category",value.toString().trimmed().left(32));
        if(op==Batch::color)m.setValue("note/color",value);
        m.sync();
        if(m.status()!=QSettings::NoError){failed++;continue;}
        if(!fixture&&op==Batch::archive)task_link::stop(path);
        if(auto pin=pins.find(path);pin!=pins.end())pin->second->reload();
        scheduleNote(path);page.index.remove(path);
    }
    changingBatch=false;list_notes();
    if(failed&&page.window)page.status->setText(ui::tr("%1 条未处理，请检查锁定状态、图片保存及目录权限。","%1 skipped. Check locks, image saves and folder access.").arg(failed));
    return !failed;
}
void confirmTrash(){
    auto paths=selectedPaths();if(paths.isEmpty())return;
    bool trash=page.trashed;
    auto text=trash?ui::tr("永久删除 %1 条便签、附图和历史版本？此操作无法撤销。","Permanently delete %1 notes, images and revisions? This cannot be undone."):
        ui::tr("把 %1 条便签移到回收站？30 天内可还原。","Move %1 notes to trash? Restore within 30 days.");
    QPointer<QWidget> guard=page.window;
    if(QMessageBox::question(guard,ui::tr("删除便签","Delete notes"),text.arg(paths.size()),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes&&guard)
        batch(paths,trash?Batch::erase:Batch::trash);
}
void restoreVersion(QString file,QJsonObject entry){
    if(!validSnapshot(entry)||page.selected!=file||page.trashed||!save_page())return;
    auto doc=page.body->document();
    for(const auto& row:entry["runs"].toArray()){
        auto run=row.toArray();if(run.size()!=9)continue;
        QFileInfo image(imagePath(doc,run.at(6).toString()));
        if(!image.isFile()||image.isSymLink()){
            QMessageBox::warning(page.window,ui::tr("缺少附图","Missing image"),ui::tr("请先从 Windows 回收站还原原图。当前正文未改动。","Restore the image from the Recycle Bin first. Current note unchanged."));return;
        }
    }
    QTextCursor c(doc);c.beginEditBlock();c.select(QTextCursor::Document);
    c.insertText(entry["text"].toString(),QTextCharFormat{});applyStyles(doc,entry["runs"].toArray());c.endEditBlock();
    page.title->setText(entry["title"].toString());page.dirty=true;
    if(save_page())list_notes();
}
void revisions(){
    if(page.selected.isEmpty()||!save_page())return;
    auto path=page.selected;auto list=sidecars(path,".rev-*");
    QDialog dialog(page.window);dialog.setWindowTitle(ui::tr("历史版本 · 标题与正文","Versions · title and text"));
    QVBoxLayout layout(&dialog);QComboBox combo;QPlainTextEdit preview;preview.setReadOnly(true);
    layout.addWidget(&combo);layout.addWidget(&preview);
    for(auto name:list){
        QFileInfo info(QFileInfo(path).dir(),name);
        combo.addItem(info.lastModified().toString("yyyy-MM-dd  HH:mm:ss"),info.filePath());
    }
    auto view=[&]{auto data=loadObject(combo.currentData().toString());preview.setPlainText(data["title"].toString()+"\n\n"+data["text"].toString());};
    QObject::connect(&combo,&QComboBox::currentIndexChanged,&dialog,view);
    QDialogButtonBox buttons(QDialogButtonBox::Cancel);auto ok=buttons.addButton(ui::tr("恢复此版本","Restore version"),QDialogButtonBox::AcceptRole);
    ok->setEnabled(!list.isEmpty());layout.addWidget(&buttons);
    QObject::connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
    QObject::connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(list.isEmpty())preview.setPlaceholderText(ui::tr("修改后自动保留最近 12 个版本。","Up to 12 prior revisions will appear here."));else view();
    dialog.resize(500,380);
    if(dialog.exec()==QDialog::Accepted&&page.window&&path==page.selected)restoreVersion(path,loadObject(combo.currentData().toString()));
}
#include "note_portable.inc"
void manageMenu(){
    QPointer<QWidget> guard=page.window;auto paths=selectedPaths();QMenu menu(page.window);
    auto categorize=menu.addAction(ui::tr("设置分类…","Set category…"));
    auto tint=menu.addAction(ui::tr("统一颜色…","Set color…"));
    auto picture=menu.addAction(ui::tr("设置桌面便签背景图…","Desktop note background…"));
    auto clear=menu.addAction(ui::tr("移除背景图","Remove background"));
    bool one=paths.size()==1&&!page.trashed;
    picture->setEnabled(one);clear->setEnabled(one&&QFileInfo::exists(backgroundFile(paths.first())));
    auto hide=menu.addAction(ui::tr("从桌面移除","Unpin selection"));
    for(auto a:{categorize,tint,hide})a->setEnabled(!paths.isEmpty()&&!page.trashed);
    menu.addSeparator();
    auto arrange=menu.addAction(ui::tr("排列桌面便签","Arrange desktop notes"));
    auto all=menu.addAction(pinsHidden?ui::tr("显示全部便签","Show all notes"):ui::tr("隐藏全部便签","Hide all notes"));
    menu.addSeparator();
    auto pack=menu.addAction(ui::tr("导出所选图文便签…","Export selected notes with images…"));
    pack->setEnabled(!page.trashed&&!paths.isEmpty());
    auto unpack=menu.addAction(ui::tr("导入图文便签包…","Import portable notes…"));
    auto action=menu.exec(page.manage->mapToGlobal(QPoint(0,page.manage->height())));
    if(!action||!guard)return;
    if(action==pack||action==unpack){portable_notes::transfer(paths,action==unpack);return;}
    if(action==picture&&one){chooseBackground(guard,paths.first());return;}
    if(action==clear&&one){clearBackground(guard,paths.first());return;}
    if(action==categorize){
        bool ok=false;QString current=paths.size()==1?QSettings(metadata(paths.first()),QSettings::IniFormat).value("note/category").toString():QString();
        auto text=QInputDialog::getText(guard,ui::tr("分类","Category"),ui::tr("分类名称，留空移除","Name, or leave blank to clear"),QLineEdit::Normal,current,&ok);
        if(ok&&guard)batch(paths,Batch::category,text);
    }else if(action==tint){auto color=dialogs::color(QColor("#a6e4ca"),guard,ui::tr("便签颜色","Note color"));if(color.isValid()&&guard)batch(paths,Batch::color,rgb(color));}
    else if(action==hide)batch(paths,Batch::unpin);
    else if(action==arrange)arrangePins();else if(action==all)togglePins();
}
