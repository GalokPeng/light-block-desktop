// Run only from notes_ui_tests inside the isolated fixture directory.
{
    const auto file=fixture_notes_root+"/note-qa.txt";
    const auto other=fixture_notes_root+"/note-other.txt";
    bool files=write(file,"☐ 拟定议程\n☐ 复核数据")&&write(other,"Independent");
    report["path_separators_shared"]=files&&document(file)==document(QDir::toNativeSeparators(file));
    list_notes();select_path(file);
    auto edit=page.body;auto doc=edit->document();
    bool task=edit->tick(QTextCursor(doc))&&save_page()&&!page.done->isChecked();
    task=task&&edit->tick(QTextCursor(doc->lastBlock()))&&save_page()&&page.done->isChecked();
    report["inline_tasks_sync"]=task&&edit->tick(QTextCursor(doc))&&save_page()&&!page.done->isChecked();
    QTextCursor c(doc);c.setPosition(2);c.setPosition(6,QTextCursor::KeepAnchor);edit->setTextCursor(c);
    edit->format(1);edit->format(2);edit->format(3);edit->format(4,16);
    auto fixtureColor=dialogs::color_fixture;
    dialogs::color_fixture=[](QColor const&,QWidget*,QString const&){return QColor("#468ac4");};
    edit->format(5);edit->format(6);dialogs::color_fixture=fixtureColor;
    bool rich=save_page();QTextDocument reopened;loadDoc(&reopened,file,read(file));QTextCursor verify(&reopened);verify.setPosition(4);
    auto fmt=verify.charFormat();
    report["rich_six_styles_roundtrip"]=rich&&fmt.fontWeight()>=QFont::Bold&&fmt.fontItalic()&&fmt.fontStrikeOut()&&fmt.fontPointSize()==16&&fmt.foreground().color()==QColor("#468ac4")&&fmt.background().color()==QColor("#468ac4");
    edit->format(8);save_page();auto original=read(file);auto oldTitle=storedTitle(file);
    page.title->setText("New title");edit->appendPlainText("history change");save_page();
    auto rev=sidecars(file,".rev-*");bool version=false;
    for(auto name:rev){
        auto snap=loadObject(QFileInfo(file).dir().filePath(name));
        if(snap["text"].toString()==original&&snap["title"].toString()==oldTitle){
            restoreVersion(file,snap);version=read(file)==original&&storedTitle(file)==oldTitle;break;
        }
    }
    report["history_restore"]=version;
    for(int i=0;i<15;i++)history(other,snapshot("t",QString::number(i),{}));
    report["history_bound"]=sidecars(other,".rev-*").size()==12;
    QString crash=fixture_notes_root+"/note-crash.txt";write(crash,"before");
    QTextDocument temp;loadDoc(&temp,crash,"before");
    temp.setPlainText("after");bool restored=draft(crash,&temp,"recovered")&&recoverDraft(crash)&&read(crash)=="after"&&!QFileInfo::exists(crash+".draft");
    report["crash_draft_recovery"]=restored;
    loadDoc(&temp,crash,"after");temp.setPlainText("kept draft");write(crash,"external");
    bool conflict=!persist(crash,&temp,"v")&&read(crash)=="external"&&recoverDraft(crash)&&read(crash)=="external";
    bool found=false;for(auto f:QDir(fixture_notes_root).entryList({"note-*.txt"},QDir::Files))if(read(fixture_notes_root+"/"+f)=="kept draft")found=true;
    report["external_edit_recovered_separately"]=conflict&&found;
    report["link_schemes_and_paths"]=linkAt("https://example.org/a",5)=="https://example.org/a"&&linkAt("C:\\Folder Name\\test.txt",8)=="C:\\Folder Name\\test.txt"&&linkAt("data:unsafe",4).isEmpty();
    auto later=[](QDate from,int type,int count){QDateTime date(from,QTime(10,30));return nextDue(date,type,count,from.day(),date).date();};
    report["recurrence_daily_weekday_week_month_custom"]=later({2025,1,31},1,1)==QDate(2025,2,1)&&later({2025,1,31},2,1)==QDate(2025,2,3)&&later({2025,1,31},3,1)==QDate(2025,2,7)&&later({2024,1,31},4,1)==QDate(2024,2,29)&&later({2025,1,31},5,5)==QDate(2025,2,5);
    Agenda fixtureAgenda(nullptr);auto now=QDateTime::currentMSecsSinceEpoch();
    {
        QSettings m(metadata(other),QSettings::IniFormat);m.setValue("note/due",QString::number(quint64(now-10000)*10000+epochOffset));m.sync();
        fixtureAgenda.deliver=[](wchar_t const*,wchar_t const*){return 0;};
        fixtureAgenda.refresh(other);fixtureAgenda.run();
        bool retry=fixtureAgenda.times.value(other)>now&&!m.value("note/notified").toBool();
        fixtureAgenda.deliver=[](wchar_t const*,wchar_t const*){return 1;};fixtureAgenda.refresh(other);fixtureAgenda.run();m.sync();
        report["notification_retry_and_resume"]=retry&&m.value("note/notified").toBool()&&fixtureAgenda.queue.isEmpty();
    }
    QImage img(640,480,QImage::Format_RGB32);img.fill(QColor("#85c5aa"));
    QMimeData mime;mime.setImageData(img);select_path(file);edit->insertFromMimeData(&mime);select_path(other);
    QElapsedTimer wait;wait.start();
    while(!pendingImages.isEmpty()&&wait.elapsed()<5000)qApp->processEvents(QEventLoop::AllEvents,25);
    auto photos=images(file);
    report["image_paste_async_switch"]=photos.size()==1&&images(other).isEmpty()&&boundedImage(photos.value(0),128).size()==QSize(128,96);
    auto withPhoto=read(file);
    report["inline_anchor_survives_switch"]=withPhoto.contains(QChar::ObjectReplacementCharacter)&&withPhoto.contains(original);
    original=withPhoto;
    // Use real Qt text objects and rasterized widgets, independent of the clipboard.
    auto photoTest=fixture_notes_root+"/note-picture-test.txt";
    write(photoTest,ui::tr("活动现场\n周三确认海报尺寸。","Event site\nConfirm the poster size."));
    list_notes();select_path(photoTest);
    auto caption=edit->toPlainText();auto split=caption.indexOf('\n')+1;
    QTextCursor where(edit->document());where.setPosition(split);edit->setTextCursor(where);
    QImage card(520,252,QImage::Format_RGB32);
    {QPainter p(&card);QLinearGradient g(0,0,520,252);g.setColorAt(0,QColor("#30415d"));g.setColorAt(1,QColor("#097374"));
        p.fillRect(card.rect(),g);p.setPen(Qt::NoPen);p.setBrush(QColor("#f5ca8d"));p.drawEllipse(QPoint(412,80),44,44);
        p.setBrush(QColor("#389a8c"));p.drawEllipse(QRect(166,113,480,324));p.setBrush(QColor("#194953"));p.drawEllipse(QRect(-108,145,570,235));
        p.setPen(Qt::white);QFont f("Microsoft YaHei UI");f.setPixelSize(35);f.setBold(true);p.setFont(f);p.drawText(30,72,ui::tr("初夏 · 市集","Summer fair"));
        f.setPixelSize(22);p.setFont(f);p.drawText(32,117,"06.20   /   16:00");}
    mime.setImageData(card);edit->insertFromMimeData(&mime);
    wait.restart();while(!pendingImages.isEmpty()&&wait.elapsed()<5000)qApp->processEvents(QEventLoop::AllEvents,25);
    auto plain=edit->toPlainText();auto photoFiles=images(photoTest);
    auto expected=caption.left(split)+QChar(QChar::ObjectReplacementCharacter)+"\n"+caption.mid(split);
    auto hasImage=[&](QTextDocument* d){QTextCursor c(d);if(d->characterCount()<=split+1)return false;
        c.setPosition(split);c.setPosition(split+1,QTextCursor::KeepAnchor);
        return c.charFormat().isImageFormat()&&c.charFormat().toImageFormat().name().startsWith("lbnote:/");};
    report["photo_at_caret"]=plain==expected&&photoFiles.size()==1&&hasImage(edit->document())&&save_page();
    edit->undo();bool undone=edit->toPlainText()==caption;
    edit->redo();report["inline_undo_redo"]=undone&&edit->toPlainText()==expected&&hasImage(edit->document());
    edit->selectAll();edit->format(8);
    report["clear_style_keeps_image"]=hasImage(edit->document())&&save_page();
    edit->moveCursor(QTextCursor::Start);
    select_path(active);select_path(photoTest);
    auto checkRender=[&]{
        manager->resize(1060,610);manager->layout()->activate();
        edit->verticalScrollBar()->setValue(0);
        QImage frame(manager->size(),QImage::Format_ARGB32);frame.fill(state.dark?QColor("#11151c"):QColor("#f4f7f5"));
        manager->render(&frame);auto img=edit->viewport()->grab().toImage();
        int green=0;
        for(int y=0;y<img.height();y+=3)for(int x=0;x<img.width();x+=3){
            auto c=img.pixelColor(x,y);if(c.green()>105&&c.green()-c.red()>60&&c.blue()>90)++green;
        }
        if(green<100)return false;
        return frame.save(directory+"/notes-inline.png");
    };
    bool rendered=false;wait.restart();
    do{qApp->processEvents(QEventLoop::AllEvents,25);rendered=checkRender();}while(!rendered&&wait.elapsed()<1200);
    report["inline_photo_after_reopen"]=rendered&&hasImage(edit->document())&&read(photoTest)==expected;
    auto docPos=edit->document()->findBlock(split);
    auto rect=edit->document()->documentLayout()->blockBoundingRect(docPos);
    report["inline_image_hit"]=edit->document()->documentLayout()->imageAt(rect.topLeft()+QPointF(12,12)).startsWith("lbnote:/");
    {
        QTemporaryDir dest;
        auto b=portable_notes::build({photoTest},fixture_notes_root);
        auto pack=dest.filePath("迁移包.lbnotes"),target=dest.filePath("isolated");
        bool ok=b.valid&&b.pictures==1&&portable_notes::publish(b,pack,fixture_notes_root);
        auto copy=portable_notes::inspect(pack,target,{});
        ok=ok&&copy.valid&&portable_notes::commit(copy);
        if(ok){
            auto imported=copy.files.back().second;
            ok=read(imported)==read(photoTest)&&images(imported).size()==1&&
               !boundedImage(images(imported).first(),100).isNull()&&loadObject(imported+".rich")==loadObject(photoTest+".rich");
        }
        // A collision after attachments have moved must roll back the partial import.
        auto retry=portable_notes::inspect(pack,target,QSet<QString>{b.titles.value(0)});
        if(!retry.valid||retry.duplicates!=1||retry.files.isEmpty())ok=false;
        else{
            auto occupied=retry.files.back().second;
            ok=ok&&write(occupied,"keep")&&!portable_notes::commit(retry)&&read(occupied)=="keep";
            for(const auto& pair:retry.files)if(pair.second!=occupied&&QFileInfo::exists(pair.second))ok=false;
        }
        report["portable_collision_rollback"]=ok;
        QFile brokenPack(pack);if(brokenPack.open(QIODevice::Append)){brokenPack.write("x");brokenPack.close();}
        report["portable_notes_roundtrip"]=ok&&!portable_notes::inspect(pack,target,{}).valid;
        auto doc=edit->document();
        bool detached=!photoFiles.empty()&&detachPhoto(doc,split,photoFiles.first())&&!hasImage(doc)&&QFileInfo::exists(photoFiles.first());
        edit->undo();report["detach_image_undo"]=detached&&hasImage(doc);
        if(!photoFiles.empty()){
            auto name=photoFiles.first(),hold=name+".held";
            auto moved=QFile::rename(name,hold);
            auto incomplete=portable_notes::build({photoTest},fixture_notes_root);
            report["portable_missing_asset"]=moved&&QFile::rename(hold,name)&&!incomplete.valid&&incomplete.missing==1;
            QTextDocument repeated;QTextCursor c(&repeated),from(doc);
            from.setPosition(split);from.setPosition(split+1,QTextCursor::KeepAnchor);
            auto image=from.charFormat().toImageFormat();
            c.insertImage(image);c.insertText(" / ");c.insertImage(image);
            auto twice=repeated.toPlainText();
            bool single=detachPhoto(&repeated,4,name)&&repeated.toPlainText().count(QChar::ObjectReplacementCharacter)==1;
            repeated.undo();
            report["detach_only_one_occurrence"]=single&&repeated.toPlainText()==twice&&QFileInfo::exists(name);
        }
    }
    // Simulate an interrupted save and an independent disk edit.
    edit->appendPlainText("draft-image-marker");
    auto snapOk=draft(photoTest,edit->document(),"media conflict")&&write(photoTest,"other content");
    // An incomplete attachment set cannot publish an incomplete recovery copy.
    auto broken=photoTest+".img-0.png";
    auto sidecarList=[](){return QDir(fixture_notes_root).entryList({"note-*"},QDir::Files,QDir::Name);};
    bool prepared=snapOk&&storeBytes(broken,"bad id")&&storeBytes(backgroundFile(photoTest),"fixture");
    auto beforeRecovery=sidecarList();
    report["failed_recovery_rolls_back_only_copy"]=prepared&&!recoverDraft(photoTest)&&sidecarList()==beforeRecovery&&
        QFile::exists(photoTest+".draft")&&read(photoTest)=="other content";
    QFile::remove(broken);
    auto recovered=snapOk&&recoverDraft(photoTest);QString separate;
    for(auto f:QDir(fixture_notes_root).entryList({"note-*.txt"},QDir::Files)){
        auto name=fixture_notes_root+"/"+f;
        if(read(name).contains("draft-image-marker")){separate=name;break;}
    }
    report["conflict_preserves_inline_media"]=recovered&&!separate.isEmpty()&&images(separate).size()==1&&images(photoTest).size()==1&&
        read(photoTest)=="other content"&&savedStyles(separate,read(separate)).size()>0&&backgroundBytes(backgroundFile(separate))=="fixture";
    // Put the fixture's source back before testing ordinary soft deletion.
    write(photoTest,expected);save_page();
    batch({photoTest},Batch::trash);batch({photoTest},Batch::erase);
    if(!separate.isEmpty()){batch({separate},Batch::trash);batch({separate},Batch::erase);}
    select_path(file);
    bool group=batch({file,other},Batch::category,"工作")&&batch({file,other},Batch::color,rgb(QColor("#69aaaa")));
    page.category->setCurrentIndex(page.category->findData("工作"));
    group=group&&page.list->count()==2&&note_color(other)==QColor("#69aaaa");
    page.category->setCurrentIndex(0);report["batch_category_color"]=group;
    auto bytes=encodeBackground(directory+"/fixture-landscape.png");
    bool independent=!bytes.isEmpty()&&storeBytes(backgroundFile(),bytes)&&inheritBackground(file)&&!inheritBackground(file);
    auto primary=backgroundPreview(backgroundFile(file),840),second=backgroundPreview(backgroundFile(),840);
    report["background_default_and_cache"]=independent&&!primary.isNull()&&primary.constBits()==second.constBits()&&images(file).size()==1;
    clearBackground(manager);
    auto trash=batch({file,other},Batch::trash);
    page.filter->setCurrentIndex(4);
    report["trash_separate_readonly"]=trash&&page.list->count()==2&&page.body->isReadOnly()&&read(file)==original&&!images(file).isEmpty();
    {QSignalBlocker paused(page.filter);page.filter->setCurrentIndex(0);refresh_options();
    report["trash_readonly_during_async_filter"]=page.trashed&&page.body->isReadOnly()&&!page.pinned->isEnabled()&&!set_pinned(true);
    page.filter->setCurrentIndex(4);}
    bool back=batch({file,other},Batch::restore);page.filter->setCurrentIndex(0);
    report["trash_restore_body_and_images"]=back&&select_path(file)&&read(file)==original&&!images(file).isEmpty();
    report["background_survives_trash_restore"]=back&&backgroundBytes(backgroundFile(file))==bytes&&!QFileInfo::exists(backgroundFile());
    bool noPurge=!purge(file)&&QFileInfo::exists(file);
    bool erased=batch({file},Batch::trash)&&batch({file},Batch::erase);
    report["permanent_delete_only_trash"]=noPurge&&erased&&!QFile::exists(file)&&!QFile::exists(metadata(file))&&images(file).isEmpty()&&sidecars(file,".rev-*").isEmpty();
    report["background_purged_with_note"]=erased&&!QFileInfo::exists(backgroundFile(file));
    batch({other},Batch::trash);fixtureAgenda.refresh(other);fixtureAgenda.run();
    bool recent=QFileInfo::exists(other);
    {QSettings m(metadata(other),QSettings::IniFormat);m.setValue("note/deletedAt",now-trashLife-1);m.sync();}
    fixtureAgenda.refresh(other);fixtureAgenda.run();
    report["trash_retention_expiry"]=recent&&!QFile::exists(other)&&QFile::exists(archived);
    if(api.extension){
        QImage shot(640,120,QImage::Format_RGB32);shot.fill(Qt::white);
        QPainter painter(&shot);QFont font("Microsoft YaHei");font.setPixelSize(54);painter.setFont(font);
        painter.setPen(Qt::black);painter.drawText(shot.rect(),Qt::AlignCenter,"桌面测试 123");painter.end();
        auto handle=shot.toHBITMAP();bool created=handle&&LightBlockNotesV1(1,uintptr_t(handle));
        if(handle)DeleteObject(handle);
        auto path=pendingImages.isEmpty()?QString():*pendingImages.constBegin();wait.restart();
        while(!pendingImages.isEmpty()&&wait.elapsed()<10000)qApp->processEvents(QEventLoop::AllEvents,20);
        list_notes();
        auto ok=created&&!path.isEmpty()&&images(path).size()==1&&select_path(path);
        report["capture_attachment_copy_before_release"]=ok;
        if(ok){
            auto button=page.gallery->findChild<QAction*>("noteOCR");
            bool ready=button&&button->isEnabled();if(ready)button->trigger();
            wait.restart();while(button&&!button->isEnabled()&&wait.elapsed()<12000)qApp->processEvents(QEventLoop::AllEvents,20);
            bool recognized=ready&&page.body->toPlainText().contains("123")&&save_page()&&read(path).contains("123");
            QSaveFile result(directory+"/notes-ocr.json");if(result.open(QIODevice::WriteOnly)){
                result.write(encode({{"recognized",recognized},{"image_preserved",!images(path).isEmpty()}}));result.commit();
            }
            report["ocr_returns_control_keeps_image"]=ready&&button->isEnabled()&&!images(path).isEmpty();
            batch({path},Batch::trash);batch({path},Batch::erase);
        }
    }
    page.query->setText("test__no_hits__xyz");
    report["empty_search_feedback"]=page.list->count()==0&&page.selected.isEmpty()&&!page.status->text().isEmpty()&&!page.query->isHidden();
    page.query->clear();select_path(active);
    const auto previousBody=read(active);
    auto add=manager->findChild<QPushButton*>("primary");
    page.scanning=true;
    if(add)add->click();
    page.scanning=false;page.rerun=false;
    const auto created=page.selected;
    bool switched=add&&created!=active&&!created.isEmpty()&&page.body->toPlainText().isEmpty();
    if(switched)page.body->insertPlainText("First keystrokes");
    report["new_note_while_index_busy"]=switched&&save_page()&&read(created)=="First keystrokes"&&read(active)==previousBody;
    page.scanning=true;
    auto removed=switched&&batch({created},Batch::trash);
    report["trash_while_index_busy"]=removed&&page.selected.isEmpty()&&page.body->isReadOnly()&&read(created)=="First keystrokes";
    page.scanning=false;page.rerun=false;
    if(removed)batch({created},Batch::erase);
    for(const auto& f:QDir(fixture_notes_root).entryList({"note-*.txt"},QDir::Files)){
        auto path=fixture_notes_root+"/"+f;
        if(read(path)=="kept draft"||path==crash){
            bool plan=path==crash;
            write(path,plan?ui::tr("14:00 · 设计评审","14:00 · Design review"):ui::tr("收集项目灵感与参考","Collect visual references"));
            QSettings m(metadata(path),QSettings::IniFormat);
            m.setValue("note/title",plan?ui::tr("明日安排","Tomorrow"):ui::tr("灵感速记","Ideas"));
            m.setValue("note/color",rgb(QColor(plan?"#f1cc8c":"#85c9db")));m.sync();
        }
    }
    list_notes();select_path(active);
    page.title->setText(ui::tr("本周计划","Weekly plan"));
    page.body->setPlainText(ui::tr("☑ 整理设计反馈\n☐ 完成新版使用教程\n☐ 预约周五的产品演示\n\n演示前记得检查音频与投影。","☑ Review feedback\n☐ Finish the new guide\n☐ Schedule the Friday demo\n\nCheck audio before presenting."));save_page();
    page.has_due->setChecked(true);page.repeat->setCurrentIndex(2);list_notes();select_path(active);
    page.body->highlight();qApp->processEvents();
    report["no_implicit_bulk_selection"]=selectedPaths()==QStringList{active};
    bool fits=true;
    for(auto size:{QSize(1060,610),QSize(760,490)}){
        manager->resize(size);manager->layout()->activate();
        QImage frame(manager->size(),QImage::Format_ARGB32);frame.fill(state.dark?QColor("#11151c"):QColor("#f4f7f5"));manager->render(&frame);
        fits=fits&&frame.save(directory+QString("/notes-editor-%1.png").arg(size.width()))&&page.body->height()>=80&&!page.repeat->isHidden()&&page.body->width()>240;
    }
    report["editor_sizes"]=fits;
    {
        QWidget prefs;auto form=new QVBoxLayout(&prefs);prefs.resize(710,432);
        prefs.setObjectName("surface");form->setContentsMargins(22,20,22,20);
        form->addWidget(label(ui::tr("主题与便签","Theme and notes"),"section"));
        QFile theme(s(state.directory)+(state.dark?"/ui/dark.qss":"/ui/light.qss"));
        if(theme.open(QIODevice::ReadOnly))prefs.setStyleSheet(QString::fromUtf8(theme.readAll()));
        storeBytes(backgroundFile(),bytes);
        bool styled=false;noteSettings(form,[&]{styled=true;});
        auto check=prefs.findChild<QCheckBox*>("noteMinimal");
        auto tone=prefs.findChild<QComboBox*>("noteTone");
        auto before=notePrefs();if(check)check->click();
        if(tone)tone->setCurrentIndex(3);
        auto data=loadObject(preferenceHome()+"/note-preferences.json");
        report["minimal_and_sound_persist"]=check&&tone&&before.minimal&&!data["minimal"].toBool(true)&&data["tone"].toInt()==3;
        auto colorTest=dialogs::color_fixture;
        dialogs::color_fixture=[](QColor const&,QWidget*,QString const&){return QColor("#603da6");};
        int changed=0;
        for(auto opt:prefs.findChildren<QPushButton*>())if(opt->text().startsWith("#")){opt->click();changed++;}
        dialogs::color_fixture=colorTest;
        report["theme_and_tint_independent"]=changed==2&&styled&&notePrefs().tint.name()=="#603da6"&&themedSheet("#a6e4ca").contains("#603da6");
        QElapsedTimer previewTime;previewTime.start();
        while(previewTime.elapsed()<500){
            qApp->processEvents(QEventLoop::AllEvents,5);
            bool ready=false;for(auto view:prefs.findChildren<QLabel*>())if(!view->pixmap().isNull())ready=true;
            if(ready)break;
        }
        prefs.ensurePolished();prefs.layout()->activate();
        QImage frame(prefs.size(),QImage::Format_ARGB32);frame.fill(prefs.palette().window().color());prefs.render(&frame);
        frame.save(directory+"/notes-settings.png");
        writePrefs(before);clearBackground(manager);
        QSet<QByteArray> tones;bool sound=true;auto wav=preferenceHome()+"/fixture.wav";
        for(int i:{2,3,4}){
            auto bytes=toneWav(i);tones.insert(bytes);sound=sound&&storeBytes(wav,bytes)&&pcmClip(wav)==bytes;
        }
        report["tone_wav_validation"]=sound&&tones.size()==3&&storeBytes(wav,"RIFF_bad")&&pcmClip(wav).isEmpty()&&playNoteTone(0);
    }
    manager->resize(1060,610);manager->layout()->activate();
}
