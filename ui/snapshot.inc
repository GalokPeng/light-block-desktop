bool snapshots(QString const& directory) {
    if(!QDir().mkpath(directory)||!shortcut_check::tests(directory))return false;
    // Hidden QWidget::render temporarily exposes descendants, but does not run
    // their normal show/layout lifecycle. Realize the fixture offscreen so
    // expanded forms contribute their actual minimum heights to QScrollArea.
    struct SnapshotVisibility {
        QWidget* window;bool visible,dont_show,without_activation;
        ~SnapshotVisibility(){if(!visible){window->hide();window->setAttribute(Qt::WA_DontShowOnScreen,dont_show);window->setAttribute(Qt::WA_ShowWithoutActivating,without_activation);}}
    } visibility{this,isVisible(),testAttribute(Qt::WA_DontShowOnScreen),testAttribute(Qt::WA_ShowWithoutActivating)};
    if(!visibility.visible){setAttribute(Qt::WA_DontShowOnScreen);setAttribute(Qt::WA_ShowWithoutActivating);show();}
    // Standalone fixture pages have no Main ancestor. Give them the same
    // effective application theme for this test only, then restore it on exit.
    struct SnapshotTheme {QString previous;~SnapshotTheme(){qApp->setStyleSheet(previous);}} fixture_theme{qApp->styleSheet()};
    qApp->setStyleSheet(fixture_theme.previous+"\n"+styleSheet());
    QDir().mkpath(directory);resize(1250,850);ensurePolished();root_->layout()->activate();QElapsedTimer wait;wait.start();while(wait.elapsed()<800) { qApp->processEvents(QEventLoop::AllEvents,20);QThread::msleep(5); }
    if(qEnvironmentVariable("LIGHTBLOCK_TEST_SCOPE")=="taskbar"){
        navigate(1);
        auto page=pages_->widget(1);
        for(auto section:page->findChildren<QToolButton*>())if(section->text()==t("原生任务栏","Native taskbar"))section->setChecked(true);
        auto checkbox=[&](QString const& name)->QCheckBox* {
            for(auto control:page->findChildren<QCheckBox*>())if(control->accessibleName()==name)return control;
            return nullptr;
        };
        auto fill=checkbox(t("其他窗口铺满","Let windows fill the taskbar area"));
        auto hide=checkbox(t("自动隐藏","Auto-hide the taskbar"));
        bool ok=fill&&hide&&fill->isVisible()&&hide->isVisible()&&fill->isChecked()&&hide->isChecked()&&hide->isEnabled();
        if(ok) {
            fill->click();ok=!hide->isChecked()&&!hide->isEnabled();
            hide->click();fill->click();ok=ok&&hide->isChecked()&&hide->isEnabled();
            hide->click();fill->click();fill->click();ok=ok&&!hide->isChecked()&&hide->isEnabled();
            hide->click();ok=ok&&fill->isChecked()&&hide->isChecked();
        }
        QFile report(directory+"/ui-checks.json");
        return report.open(QIODevice::WriteOnly)&&report.write(QJsonDocument(QJsonObject{{"taskbar_switches",ok}}).toJson())>0&&ok;
    }
    if(qEnvironmentVariable("LIGHTBLOCK_TEST_SCOPE")=="organizer"){
        navigate(1);auto area=qobject_cast<QScrollArea*>(pages_->widget(1));
        for(auto toggle:area->findChildren<QToolButton*>())if(toggle->isCheckable()&&toggle->arrowType()!=Qt::NoArrow)toggle->setChecked(true);
        int id=-1;UiSetting d{};for(int n=0;api.setting(n,&d);++n)if(d.section==1&&d.kind==2&&d.high==100)id=n;
        bool ok=id>=0&&fields_.contains(id);QJsonObject result{{"python_runtime",false},{"focused_organizer_scope",true}};
        if(ok){auto wrapper=fields_[id];auto slider=qobject_cast<QSlider*>(wrapper->property("slider").value<QObject*>());auto value=qobject_cast<QLabel*>(wrapper->property("valueLabel").value<QObject*>());
            ok=slider&&value&&slider->minimum()==0&&slider->maximum()==100;
            if(ok)for(int n:{0,37,100}){slider->setValue(n);QElapsedTimer timer;timer.start();while(timer.elapsed()<260){qApp->processEvents(QEventLoop::AllEvents,15);QThread::msleep(2);}api.setting(id,&d);ok=ok&&d.value==n&&value->text()==QString::number(n)+"%";}
            result["independent_opacity_slider_immediate_apply"]=ok;
            if(ok){area->ensureWidgetVisible(wrapper);qApp->processEvents();QImage frame(size(),QImage::Format_ARGB32);frame.fill(Qt::transparent);render(&frame);ok=frame.save(directory+"/organizer-settings.png")&&ok;}
        }
        bool groupsOk=group_settings_&&group_settings_->isVisible();
        if(groupsOk){
            auto panel=group_settings_;
            auto list=panel->findChild<QListWidget*>("organizerGroups");
            auto name=panel->findChild<QLineEdit*>("groupName");
            auto rule=panel->findChild<QLineEdit*>("groupRule");
            auto remove=panel->findChild<QPushButton*>("removeGroup");
            groupsOk=list&&name&&rule&&remove&&list->count()==10;
            if(groupsOk){
                list->setCurrentRow(4);panel->refresh();
                area->ensureWidgetVisible(panel);qApp->processEvents();
                groupsOk=list->currentItem()->data(Qt::UserRole)=="sheets"&&name->text()==list->currentItem()->text()
                    &&remove->isEnabled()&&panel->width()<=area->viewport()->width()
                    &&panel->grab().save(directory+"/groups.png");
                list->setCurrentRow(9);
                groupsOk=groupsOk&&!remove->isEnabled()&&list->currentItem()->data(Qt::UserRole)=="other";
                for(auto b:panel->findChildren<QPushButton*>())if(b->property("groupCreate").toBool()){b->click();break;}
                groupsOk=groupsOk&&list->count()==11&&list->currentRow()==10;
                if(groupsOk){
                    auto key=list->currentItem()->data(Qt::UserRole).toString();
                    name->setText("Reports");name->setModified(true);name->editingFinished();
                    rule->setText("*.pdf; *.docx");rule->editingFinished();panel->refresh();
                    groupsOk=name->text()=="Reports"&&rule->text()=="*.pdf;*.docx"&&list->currentRow()==10&&
                        api.group_action(3,w(key),L"",0);
                    panel->refresh();groupsOk=groupsOk&&list->count()==10;
                }
            }
            result["group_count"]=list?list->count():-1;
        }
        if(groupsOk){
            QScopedValueRollback language(state.english,1),theme(state.dark,0);
            GroupSettings small;small.setAttribute(Qt::WA_DontShowOnScreen);
            QFile css(s(state.directory)+"/ui/light.qss");
            if(css.open(QIODevice::ReadOnly))small.setStyleSheet(QString::fromUtf8(css.readAll()));
            small.resize(640,485);small.refresh();small.show();small.ensurePolished();small.layout()->activate();
            auto age=small.findChild<QComboBox*>();auto days=small.findChild<QSpinBox*>();
            auto tint=small.findChild<QPushButton*>("groupSwatch");
            groupsOk=age&&days&&tint&&days->isHidden()&&small.width()<=640;
            if(groupsOk){
                age->setCurrentIndex(1);
                groupsOk=days->isVisible()&&days->value()==7;
                age->setCurrentIndex(0);tint->click();small.refresh();
                groupsOk=groupsOk&&days->isHidden()&&tint->isChecked()&&small.grab().save(directory+"/groups-en.png");
            }
            result["groups_compact_width"]=small.width();
        }
        result["group_management"]=groupsOk;ok=groupsOk&&ok;
        result["passed"]=ok;QFile report(directory+"/ui-checks.json");if(report.open(QIODevice::WriteOnly))report.write(QJsonDocument(result).toJson());else ok=false;return ok;
    }
    QJsonArray memory_samples;auto memory_sample=[&](QString phase){PROCESS_MEMORY_COUNTERS_EX usage{};usage.cb=sizeof usage;bool measured=K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&usage),sizeof usage)!=FALSE;memory_samples.append(QJsonObject{{"phase",phase},{"measured",measured},{"private_bytes",double(usage.PrivateUsage)},{"working_set_bytes",double(usage.WorkingSetSize)},{"gdi_objects",int(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS))},{"user_objects",int(GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS))},{"widgets",QApplication::allWidgets().size()}});};memory_sample("main_initial");
    bool ok=true;QJsonObject report;report["width"]=width();report["height"]=height();report["python_runtime"]=false;report["fixture_layout_visible"]=isVisible();report["fixture_offscreen"]=testAttribute(Qt::WA_DontShowOnScreen);report["isolated_fixtures_inherit_main_theme"]=!styleSheet().isEmpty()&&qApp->styleSheet().contains(styleSheet());
    {
        auto root=pages_->widget(4);int count=0;
        bool initial=true;
        for(auto button:root->findChildren<QToolButton*>())if(auto section=dynamic_cast<SectionButton*>(button)){
            auto body=section->parentWidget()->layout()->itemAt(1)->widget();
            initial&=body&&section->isChecked()==(count<2)&&body->isHidden()==(count>=2);
            if(body&&count>=2){
                section->click();initial&=section->isChecked()&&!body->isHidden();
                section->click();initial&=!section->isChecked()&&body->isHidden();
            }
            ++count;
        }
        report["settings_section_count"]=count;
        report["only_first_two_open"]=initial&&count>=6;
        auto finder=root->findChild<QLineEdit*>("settingsFinder");
        auto matches=root->findChild<QListWidget*>("settingMatches");
        bool search=finder&&matches;
        if(search){
            navigate(4);finder->setText("zzzz-empty-888");search=!matches->count();
            finder->setText(t("存储空间","Storage"));search&=matches->count()>0;
            QPointer<QToolButton> title;
            if(matches->count())title=qobject_cast<QToolButton*>(matches->item(0)->data(Qt::UserRole+1).value<QObject*>());
            finder->returnPressed();qApp->processEvents();
            search&=title&&title->isChecked()&&finder->text().isEmpty();
            if(title)title->setChecked(false);
            finder->setText(t("前台时优先隐藏","Prefer hiding for"));
            search&=matches->count()>0;finder->returnPressed();qApp->processEvents();
            search&=page_==1;finder->clear();
            for(auto b:pages_->widget(1)->findChildren<QToolButton*>())if(dynamic_cast<SectionButton*>(b))b->setChecked(false);
            for(int i:{1,4})if(auto area=qobject_cast<QScrollArea*>(pages_->widget(i)))area->verticalScrollBar()->setValue(0);
        }
        report["settings_find_and_jump"]=search;ok=ok&&initial&&count>=6&&search;
    }
    report["toggle_blocked_refresh_reversal_idle_settle"]=Toggle::fixture_tests();ok=report["toggle_blocked_refresh_reversal_idle_settle"].toBool()&&ok;
    for(int page=0;page<6;++page) { navigate(page);root_->layout()->activate();qApp->processEvents();QImage frame(size(),QImage::Format_ARGB32);frame.fill(Qt::transparent);render(&frame);ok=frame.save(directory+QString("/cpp-page-%1.png").arg(page))&&ok; }
    if(QFileInfo(s(state.data)).fileName().startsWith("lb-gallery-fixture-")&&qEnvironmentVariableIsSet("LB_TEST_GALLERY")){
        // Use the real language switch here: isolated tests reject pre-existing settings.ini.
        const auto locale=qEnvironmentVariable("LB_TEST_GALLERY_LANGUAGE");
        if(locale=="en"||locale=="zh"){
            const bool english=locale=="en";
            if(bool(state.english)!=english){api.action(602);refresh_state();}
            if(bool(state.english)!=english)return false;
        }
        navigate(0);auto sizeBefore=size();resize(960,620);qApp->processEvents();
        grab().save(directory+"/compact.png");
        bool fits=preview_->mapTo(root_,QPoint(0,preview_->height())).y()<filter_group_->button(0)->mapTo(root_,QPoint(0,0)).y();
        report["compact_wallpaper_layout"]=fits;ok=fits&&ok;
        auto testMode=qEnvironmentVariable("LB_TEST_GALLERY");
        // Match the localized copy name in both the creation and cold-start phases.
        const auto copyTitle=t("Fixture · 压缩副本","Fixture · Compressed copy");
        report["gallery_expected_copy_title"]=copyTitle;
        auto hasCopy=[&]{
            for(auto const& entry:items_)if(entry.title==copyTitle&&entry.kind==2&&QFileInfo(entry.path).size()>0)return entry.index;
            return -1;
        };
        bool check=false;
        if(testMode=="new"){
            int index=-1;for(auto const& item:items_)if(item.builtin==4)index=item.index;
            if(index>=0){
                auto original=items_[index].path;
                QTimer::singleShot(0,this,[]{
                    if(auto prompt=qobject_cast<QInputDialog*>(QApplication::activeModalWidget())){prompt->setTextValue("Fixture");prompt->accept();}
                });
                local_grid_->rename_item(index);filter_group_->button(2)->click();search_->setText("Fixture");
                QTimer exit;exit.setInterval(200);
                QObject::connect(&exit,&QTimer::timeout,this,[]{if(auto error=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))error->reject();});
                exit.start();local_grid_->compress(index,false);
                QElapsedTimer elapsed;elapsed.start();
                while(hasCopy()<0&&elapsed.elapsed()<30000){qApp->processEvents();QThread::msleep(12);}
                check=hasCopy()>=0&&selected_==hasCopy()&&filter_==-1&&search_->text().isEmpty()&&QFileInfo::exists(original);
                report["gallery_copy_selected"]=check;
                grab().save(directory+"/copy.png");
                bool multi=false,gallery=false;
                QTimer::singleShot(1,this,[&]{
                    auto d=qobject_cast<QDialog*>(QApplication::activeModalWidget());if(!d)return;
                    auto buttons=d->findChildren<QPushButton*>("rotationType");
                    if(buttons.size()==3){
                        buttons[1]->click();multi=buttons[0]->isChecked()&&!buttons[1]->isChecked()&&buttons[2]->isChecked()&&plus::read()["rotationKinds"].toInt()==5;
                        d->grab().save(directory+"/rotation.png");
                    }
                    QTimer::singleShot(50,this,[&]{
                        auto picker=qobject_cast<QDialog*>(QApplication::activeModalWidget());if(!picker)return;
                        auto list=picker->findChild<QListView*>("rotationGallery");
                        if(list&&list->model()->rowCount()>1){
                            auto m=list->model();gallery=m->setData(m->index(0,0),Qt::Checked,Qt::CheckStateRole)&&m->index(0,0).data(Qt::CheckStateRole).toInt()==Qt::Checked;
                            picker->grab().save(directory+"/gallery.png");
                        }
                        picker->accept();
                    });
                    plus::pickRotation(d,"Gallery","rotationSet");d->accept();
                });
                plus::rotation(this);
                report["gallery_rotation_types"]=multi;
                report["gallery_rotation_picker"]=gallery;
                check=check&&multi&&gallery&&!plus::read()["rotationSet"].toString().isEmpty();
            }
        }else{
            bool renamed=false;for(auto const& entry:items_)if(entry.builtin==4&&entry.title=="Fixture")renamed=true;
            check=renamed&&hasCopy()>=0&&plus::read()["rotationKinds"].toInt()==5;
            if(check&&testMode=="replace"){
                auto old=items_[hasCopy()].path;auto prefix=s(state.data)+"/conversions/lb-"+QUuid::createUuid().toString(QUuid::Id128);
                auto file=plus::convertWallpaper(items_[0].path,0,prefix,std::make_shared<std::atomic_bool>(false));
                auto temp=QDir::toNativeSeparators(file);auto dest=QDir::toNativeSeparators(s(state.data)+"/media/1-Static.jpg");
                auto lock=CreateFileW(w(old),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
                check=lock!=INVALID_HANDLE_VALUE&&!file.isEmpty()&&plus::backend()->finish_conversion(w(old),w(temp),w(dest),1);
                bool releasePending=check&&plus::backend()->retire(w(old),0)==0&&QFileInfo::exists(old)&&QFileInfo::exists(dest);
                if(lock!=INVALID_HANDLE_VALUE)CloseHandle(lock);
                report["conversion_locked_source_waits"]=releasePending;check=check&&releasePending;
                QElapsedTimer elapsed;elapsed.start();
                while(check&&plus::backend()->retire(w(old),0)==0&&elapsed.elapsed()<10000){qApp->processEvents();QThread::msleep(12);}
                auto from=plus::assetId(old),to=plus::assetId(dest);
                QJsonObject links{{"*",from},{"~",from},{"+one",from},{"+two",from}};
                auto prefs=plus::read();prefs["albumLink"]="+one";
                for(auto key:{"rotationSet","daySet","nightSet"})prefs[key]=from;
                check=check&&sets::save(this,"albums",links)&&plus::save(prefs);
                bool rollback=false;
                auto runConversion=[&](bool commit){
                    return plus::commitConversion(old,dest,"Fixture","Fixture","Fixture",true,1,rollback,
                        [&](int phase){return commit?plus::backend()->retire(w(old),phase):-1;});
                };
                check=check&&!runConversion(false)&&rollback&&sets::read("albums")==links&&plus::read()==prefs&&QFileInfo::exists(old);
                check=check&&runConversion(true);
                albumsData_=sets::read("albums");
                for(auto k:links.keys())check=check&&albumsData_.value(k)==to;
                for(auto key:{"rotationSet","daySet","nightSet"})check=check&&plus::read().value(key)==to;
                report["album_replacement_rollback_and_commit"]=check;
                refresh_state();check=check&&!QFileInfo::exists(old)&&hasCopy()<0&&selected_>=0&&items_[selected_].path==dest&&items_[selected_].kind==0;
            }
        }
        if(testMode=="replace"&&check){
            QTemporaryDir inputs;
            auto run=[&](bool drag){
                QList<QUrl> urls;
                for(int n=0;n<20;++n){
                    auto path=inputs.filePath(QString("测试-%1-%2.png").arg(drag?2:1).arg(n));
                    QImage image(20,20,QImage::Format_RGB32);image.fill(QColor(drag?150:20,n==17?2:n,55));
                    if(n==5){QFile f(path);if(!f.open(QIODevice::WriteOnly))return false;f.write("broken");}
                    else if(!image.save(path))return false;
                    urls.append(QUrl::fromLocalFile(path));
                }
                auto count=items_.size();
                if(drag){
                    QMimeData data;data.setUrls(urls);
                    QDropEvent event(QPointF(),Qt::CopyAction,&data,Qt::LeftButton,Qt::NoModifier);dropEvent(&event);
                }else for(auto url:urls)api.import_file(w(url.toLocalFile()));
                QElapsedTimer timer;timer.start();auto ext=plus::backend();
                while(timer.elapsed()<15000&&ext->import_report(-1,nullptr,0)<20){qApp->processEvents();QThread::msleep(10);}
                refresh_state();
                return ext->import_report(-1,nullptr,0)==20&&items_.size()==count+18;
            };
            bool batch=inputs.isValid()&&run(false)&&run(true);
            report["two_batches_20_inputs_each"]=batch;check=check&&batch;
            QStringList paths;
            for(int n=0;n<10000;++n)paths<<QString("D:/原图库/%1/%2-海边.mp4").arg(QString(136,'x')).arg(n);
            auto ids=plus::selectionIds(paths.join('\n'));auto cfg=plus::read();
            for(auto key:{"rotationSet","daySet","nightSet"})cfg[key]=ids.join('\n');
            bool scale=ids.size()==10000&&plus::save(cfg,717,false)&&plus::selectionIds(plus::read()["nightSet"].toString())==ids&&ids[12]==plus::assetId("C:/media/12-海边.mp4");
            report["three_rotation_sets_10000"]=scale;check=check&&scale;
        }
        report["gallery_integration"]=check;ok=check&&ok;resize(sizeBefore);navigate(5);
    }
    UiSetting before{};api.setting(0,&before);auto combo=fit_;combo->setCurrentIndex(combo->findData(before.value==0?1:0));UiSetting after{};api.setting(0,&after);bool instant=after.value==(before.value==0?1:0);combo->setCurrentIndex(combo->findData(before.value));report["immediate_setting_signal"]=instant;ok=instant&&ok;
    navigate(1);auto area=qobject_cast<QScrollArea*>(pages_->widget(1));for(auto toggle:area->findChildren<QToolButton*>())if(toggle->isCheckable()&&toggle->arrowType()!=Qt::NoArrow)toggle->setChecked(true);
    auto bar=area->verticalScrollBar();
    // Expanded descendants can require several posted layout passes before the
    // scroll area updates its content size and range. A single processEvents()
    // can still expose the old maximum of zero and produce 16 identical frames.
    auto settle_scroll=[&](int numerator=-1){
        QElapsedTimer timer;timer.start();QSize previous_body,previous_view;int previous_max=-1,previous_value=-1,stable=0;
        do {
            root_->layout()->activate();if(area->widget()->layout())area->widget()->layout()->activate();area->widget()->updateGeometry();QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);qApp->processEvents(QEventLoop::ExcludeUserInputEvents,10);
            if(numerator>=0)bar->setValue(bar->maximum()*numerator/15);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);qApp->processEvents(QEventLoop::ExcludeUserInputEvents,10);
            auto body=area->widget()->size(),viewport=area->viewport()->size();int maximum=bar->maximum(),value=bar->value();
            if(body==previous_body&&viewport==previous_view&&maximum==previous_max&&value==previous_value)++stable;else stable=0;
            previous_body=body;previous_view=viewport;previous_max=maximum;previous_value=value;
            if(maximum>0&&stable>=5&&timer.elapsed()>=80)return true;QThread::msleep(5);
        }while(timer.elapsed()<1500);return false;
    };
    bool settled=settle_scroll(),actual_positions=true;QJsonArray scroll_positions,scroll_ranges,scroll_origins,scroll_hashes;QSet<int> distinct_positions;QSet<QByteArray> distinct_frames;
    for(int n=0;n<16;++n){
        settled=settle_scroll(n)&&settled;int actual=bar->value(),maximum=bar->maximum(),origin=area->widget()->mapTo(area->viewport(),QPoint()).y();
        actual_positions=actual_positions&&maximum>0&&actual==maximum*n/15&&origin==-actual;scroll_positions.append(actual);scroll_ranges.append(maximum);scroll_origins.append(origin);distinct_positions.insert(actual);
        QImage frame(size(),QImage::Format_ARGB32);frame.fill(Qt::transparent);render(&frame);actual_positions=actual_positions&&bar->value()==actual&&bar->maximum()==maximum&&area->widget()->mapTo(area->viewport(),QPoint()).y()==origin;ok=frame.save(directory+QString("/cpp-scroll-%1.png").arg(n,2,10,QChar('0')))&&ok;
        auto content=frame.copy(QRect(area->viewport()->mapTo(this,QPoint()),area->viewport()->size()));auto digest=QCryptographicHash::hash(QByteArrayView(reinterpret_cast<char const*>(content.constBits()),content.sizeInBytes()),QCryptographicHash::Sha256).toHex();distinct_frames.insert(digest);scroll_hashes.append(QString::fromLatin1(digest));
    }
    bool scrolled=settled&&actual_positions&&distinct_positions.size()==16&&distinct_frames.size()==16&&scroll_positions.first().toInt()==0&&scroll_positions.last().toInt()==bar->maximum();
    report["scroll_frames"]=16;report["scroll_layout_stable"]=settled;report["scroll_positions"]=scroll_positions;report["scroll_ranges"]=scroll_ranges;report["scroll_content_origins"]=scroll_origins;report["scroll_content_sha256"]=scroll_hashes;report["scroll_frames_distinct"]=scrolled;report["scroll_body_height"]=area->widget()->height();report["scroll_body_minimum_hint"]=area->widget()->minimumSizeHint().height();report["scroll_viewport_height"]=area->viewport()->height();ok=scrolled&&ok;
    bool keys=true;for(auto key:{Qt::Key_F10,Qt::Key_A,Qt::Key_Space,Qt::Key_Home,Qt::Key_Delete,Qt::Key_Period}) keys=keys&&qt_key(virtual_key(key))==key;for(int modifiers=0;modifiers<16;++modifiers){auto value=sequence(VK_F10|(modifiers<<16));keys=keys&&native_modifiers(value[0].keyboardModifiers())==modifiers&&virtual_key(value[0].key())==VK_F10;}for(int vk=VK_NUMPAD0;vk<=VK_DIVIDE;++vk){int raw=vk|((MOD_CONTROL|MOD_WIN)<<16);auto value=sequence(raw);keys=keys&&value[0].keyboardModifiers().testFlag(Qt::KeypadModifier)&&native_combination(value[0])==raw;}
    for(auto key:{Qt::Key_Question,Qt::Key_Plus,Qt::Key_Asterisk,Qt::Key_Colon}){SHORT mapped=VkKeyScanW(wchar_t(key));if(mapped!=-1){int raw=native_combination(QKeyCombination(Qt::ControlModifier,key));int expected=(mapped&255)|((MOD_CONTROL|((mapped>>8)&1?MOD_SHIFT:0)|((mapped>>8)&2?MOD_CONTROL:0)|((mapped>>8)&4?MOD_ALT:0))<<16);keys=keys&&raw==expected&&native_combination(sequence(raw)[0])==raw;}}
    report["shortcut_roundtrip"]=keys;ok=keys&&ok;
    bool empty_online=online_->selection_test();report["online_empty_selection_disabled"]=empty_online;ok=empty_online&&ok;
    static int previewStops=0;previewStops=0;auto originalPreview=api.preview;api.preview=[](int index,uintptr_t){if(index<0)++previewStops;};if(!items_.isEmpty())select(0);api.preview=originalPreview;bool ownership=previewStops==0;report["hidden_local_selection_does_not_stop_other_preview"]=ownership;ok=ownership&&ok;
    if(items_.size()>5) { select(5);preview_->host->show();preview_->play->hide();suspend_preview();bool reset=preview_->host->isHidden()&&!preview_->play->isHidden();report["hidden_preview_restores_play_action"]=reset;ok=reset&&ok;select(0); }
    auto focusPage=new FocusPage;focusPage->resize(880,610);focusPage->ensurePolished();focusPage->layout()->activate();bool focus=focusPage->fixture_tests(directory);delete focusPage;report["focus_ui"]=focus;ok=focus&&ok;
    auto filePage=new FileWorkbench;bool files=filePage->fixture_tests(directory);delete filePage;report["file_previews"]=files;ok=files&&ok;
    {
        bool scalable=true;QJsonArray timings;
        for(int count:{100,1000,10000}){
            plus::RotationModel model;QElapsedTimer timer;timer.start();
            for(int i=0;i<count;++i)model.add(QString::number(i),"C:/Demo/"+QString::number(i)+".jpg",i,i%3,{});
            QSortFilterProxyModel proxy;proxy.setSourceModel(&model);proxy.setDynamicSortFilter(false);
            auto build=timer.nsecsElapsed()/1000;timer.restart();
            proxy.setFilterFixedString(QString::number(count-1));scalable&=proxy.rowCount()==1;
            auto search=timer.nsecsElapsed()/1000;timer.restart();
            scalable&=proxy.setData(proxy.index(0,0),Qt::Checked,Qt::CheckStateRole)&&model.total()==1;
            auto check=timer.nsecsElapsed()/1000;
            proxy.setFilterFixedString("");scalable&=proxy.rowCount()==count&&model.files().size()==1;
            model.clearSelection();scalable&=model.total()==0;
            timings.append(QJsonObject{{"items",count},{"build_us",int(build)},{"search_us",int(search)},{"toggle_us",int(check)}});
        }
        report["rotation_costs"]=timings;report["rotation_model"]=scalable;ok=scalable&&ok;
        auto old=plus::assetId("test.png"),next=plus::assetId("new.jpg");
        QJsonObject original{{"*",old},{"~",old+"\n"+next},{"+one",old},{"+two",old}};
        auto moved=plus::relinkAlbums(original,old,next);bool relink=original["*"].toString()==old;
        for(auto key:original.keys())relink&=moved[key].toString()==next;
        report["album_relink"]=relink;ok=relink&&ok;
        bool scoped=true;
        // Count calls at the ABI boundary without instrumenting production timers.
        static int reads;static decltype(api.setting) readSetting;
        readSetting=api.setting;
        api.setting=[](int id,UiSetting* value){++reads;return readSetting(id,value);};
        QJsonArray readsByPage;bool limited=true;
        for(int page:{1,2,3,4,5,0}){
            navigate(page);update_context();reads=0;
            refresh_state();
            readsByPage.append(reads);
            if(page==5)limited&=reads==0;
            if(page==0)limited&=reads>=2;
            if(page&&status_->text().contains("选择壁纸"))scoped&=status_->isHidden();
        }
        api.setting=readSetting;
        report["settings_reads_by_page_123450"]=readsByPage;
        report["skip_hidden_settings"]=limited;
        ok=ok&&limited;
        auto prior=selected_;
        for(int n=0;n<items_.size();++n){
            selected_=n;update_context();scoped&=(monitor_->isHidden()==(items_[n].kind==0));
            if(n>=10)break;
        }
        selected_=prior;update_context();report["wallpaper_scoped_controls"]=scoped;ok=scoped&&ok;
    }
    navigate(1);
    bool backup_ok=backup::fixture_tests();report["backup_roundtrip_reject_traversal_and_rollback"]=backup_ok;ok=backup_ok&&ok;
    auto title=pages_->widget(5)->findChild<QToolButton*>("releaseHistory");
    bool history=title&&title->isChecked();
    if(history){
        bool versionFound=false,older=false;
        for(auto entry:pages_->widget(5)->findChildren<QLabel*>()){
            if(entry->text().startsWith("v" LB_VERSION_UTF8 " ·")||entry->text().startsWith("v" LB_VERSION_UTF8 "  ·"))versionFound=true;
            else if(entry->text().startsWith("v2.1.3"))older=true;
        }
        title->click();history=versionFound&&!older&&!title->isChecked();title->click();history=history&&title->isChecked();
    }
    report["bundled_release_history_toggle"]=history;ok=history&&ok;
    if(plus::backend()&&!items_.isEmpty()){
        int look[48]{};auto apiLook=plus::backend()->appearance;auto n=apiLook(look,48,0);
        bool valid=n==21&&apiLook(look,n,1)==1;
        look[1]=999;valid=valid&&apiLook(look,n,1)==0;report["appearance_schema_and_reject_invalid"]=valid;ok=valid&&ok;
        auto restoreAlbum=albumsData_;auto prior=plus::read();
        // A replacement test may have already favorited this asset.
        albumsData_.remove("*");albumsData_.remove("+qa");
        bool isolated=sets::save(this,"albums",albumsData_);
        auto id=plus::assetId(items_.first().path);
        auto linked=prior;linked["rotation"]=0;linked["albumLink"]="+qa";linked["rotationSet"]="";plus::save(linked,718);
        change_album("+qa",id);
        bool playlist=isolated&&sets::read("albums").value("+qa").toString()==id&&plus::read()["rotationSet"].toString()==id;
        auto daily=plus::read();daily["rotation"]=3;daily["daySet"]=id;daily["nightSet"]="@1111111111111111";plus::save(daily,717);
        change_album("+qa",id);
        bool preserved=plus::read()["rotation"].toInt()==3&&plus::read()["daySet"]==id;
        report["day_night_independent_from_album"]=preserved;ok=ok&&preserved;
        playlist=playlist&&!plus::read().contains("albumLink")&&plus::read()["rotationSet"].toString().isEmpty();
        change_album("*",id);album_="*";cards();playlist=playlist&&local_grid_->model()->rowCount()==1;album_.clear();
        auto source=items_.first().path;
        auto prefs=plus::read();prefs["wallpaperNames"]=QJsonObject{{plus::nameKey(source),"fixture"}};
        prefs["rotationSet"]=id;prefs["albumLink"]="*";plus::save(prefs,717);
        auto data=albumsData_;data["~"]=id;data["+qa"]=id;sets::save(this,"albums",data);
        bool erased=forget_wallpaper(source)==2;auto now=plus::read();
        erased=erased&&now["rotation"].toInt()==3&&now["daySetEmpty"].toInt()==1&&now["nightSet"].toString()=="@1111111111111111"
            &&now["rotationSetEmpty"].toInt()==1&&!now.contains("albumLink")&&now["wallpaperNames"].toObject().isEmpty();
        for(auto key:{"*","~","+qa"})erased=erased&&sets::read("albums").value(key).toString().isEmpty();
        report["deleted_wallpaper_no_dangling_references"]=erased;ok=ok&&erased;
        albumsData_=restoreAlbum;sets::save(this,"albums",albumsData_);cards();plus::save(prior,718);
        auto query=search_->text();search_->setText("__never_matches_any_local_wallpaper__");refresh_state();
        bool empty=selected_==-1&&!apply_wallpaper_->isEnabled()&&preview_->title.isEmpty()&&!emptyLibrary_->isHidden();
        search_->setText(query);cards();empty=empty&&local_grid_->contains_index(selected_)&&emptyLibrary_->isHidden();
        report["filtered_library_clears_stale_selection"]=empty;ok=ok&&empty;
        report["favorites_and_live_album_rotation"]=playlist;ok=playlist&&ok;
        QJsonObject patterns{{"Batch","{n:03}-{name}{ext}"}};
        bool presets=sets::save(this,"rename-presets",patterns)&&sets::read("rename-presets")==patterns;
        report["rename_preset_roundtrip"]=presets;ok=presets&&ok;
    }
    {
        auto dir=s(state.data)+"/notes";QDir().mkpath(dir);
        QTemporaryFile note(dir+"/note-XXXXXX.txt");bool ready=note.open();
        auto file=note.fileName();note.close();auto f=task_link::service();UiFocusState running{};
        bool started=ready&&f&&task_link::start(file,5);
        task_link::stop(file+"-other");
        bool kept=started&&f->read(&running)&&running.stage==1&&
            QDir::fromNativeSeparators(task_link::linked(running))==QDir::fromNativeSeparators(file);
        bool completed=kept&&finish_linked_note(task_link::linked(running))&&f->read(&running)&&!running.stage&&
            QSettings(file+".ini",QSettings::IniFormat).value("note/done").toBool();
        if(started&&!completed)task_link::stop(file);
        if(ready)QFile::remove(file+".ini");
        report["note_focus_session_isolation_and_completion"]=completed;ok=completed&&ok;
    }
    bool extra=plus::fixtures(report);report["extended_features"]=extra;ok=extra&&ok;
    bool storage_ok=storage::fixture_tests();report["storage_measure_and_safe_cover_cleanup"]=storage_ok;ok=storage_ok&&ok;
    bool local_library=LocalLibraryView::fixture_tests(directory);report["local_library_virtualization"]=local_library;ok=local_library&&ok;
    // The decoration fixture owns its theme while it pumps Qt events. A Main
    // refresh would legitimately replace that theme from the backend and break
    // the unchanged-decoration upload count. Exercise this with the opposite
    // service theme and a ready refresh timer, then isolate only that timer's
    // signal; retain all native paints, visibility and cache assertions.
    bool preview_dark=state.dark!=0;if(preview_dark){api.action(601);refresh_state();}
    int preview_interval=refresh_.interval();refresh_.setInterval(0);
    bool preview_overlay=false;{
        QSignalBlocker isolated_theme(refresh_);
        preview_overlay=Preview::fixture_tests(directory);
    }
    refresh_.setInterval(preview_interval);if(preview_dark){api.action(601);refresh_state();}
    report["native_preview_decorations"]=preview_overlay;ok=preview_overlay&&ok;
    bool coalesced=ImageLoader::fixture_tests(directory);report["bounded_image_decoder_requests"]=coalesced;ok=coalesced&&ok;
    bool clipboard=ClipboardPage::fixture_tests(directory);report["clipboard_previews"]=clipboard;ok=clipboard&&ok;
    bool launcher=launcher_fixture_tests(directory);report["launcher_ui"]=launcher;ok=launcher&&ok;
    bool notes=notes_ui_tests(directory);report["note_ui"]=notes;ok=notes&&ok;
    bool capture_tools=::LightBlockCaptureUiExports()->tests(w(directory))!=0;report["capture_ui"]=capture_tools;ok=capture_tools&&ok;
    bool scroll_tools=::LightBlockScrollUiExports()->tests(w(directory))!=0;report["scroll_capture_ui"]=scroll_tools;ok=scroll_tools&&ok;
    bool recording_tools=::LightBlockRecordingUiExports()->tests(w(directory))!=0;report["recording_ui"]=recording_tools;ok=recording_tools&&ok;
    bool pointer=pointer_settings_&&pointer_settings_->fixture_tests(directory);report["pointer_previews"]=pointer;ok=pointer&&ok;
    bool online=online_&&online_->fixture_tests(directory);report["online_previews"]=online;ok=online&&ok;
    auto snapshot=[&](QString name) { root_->layout()->activate();qApp->processEvents();QImage frame(size(),QImage::Format_ARGB32);frame.fill(Qt::transparent);render(&frame);ok=frame.save(directory+"/"+name+".png")&&ok; };
    api.action(601);refresh_state();navigate(4);snapshot("cpp-light-settings");api.action(602);refresh_state();navigate(1);snapshot("cpp-english-appearance");api.action(602);refresh_state();api.action(601);refresh_state();
    // Four independent language/theme states, including a language rebuild after
    // a theme switch, exercise geometry and glyph coverage rather than just hashes.
    bool originalEnglish=state.english,originalDark=state.dark,chrome=true,titles=true,glyphs=true,sections=true,discrete=true,rowsAligned=true;QJsonArray variants;
    auto checkRows=[&](QWidget* page){qApp->processEvents(QEventLoop::ExcludeUserInputEvents);for(auto frame:page->findChildren<QFrame*>())if(auto row=dynamic_cast<SettingsRow*>(frame);row&&row->isVisibleTo(page)){auto name=row->name;auto value=row->value;auto labelRect=QRect(name->mapTo(row,QPoint()),name->size());auto valueRect=QRect(value->mapTo(row,QPoint()),value->size());rowsAligned=rowsAligned&&row->minimumHeight()>=64&&labelRect.right()<valueRect.left()&&valueRect.right()<row->width();}};
    bool aboutLinks=true,groupInk=true;
    for(bool english:{false,true})for(bool dark:{true,false}){
        if(bool(state.english)!=english){api.action(602);refresh_state();}
        if(bool(state.dark)!=dark){api.action(601);refresh_state();}
        QString variant=QString(english?"en":"zh")+"-"+(dark?"dark":"light");
        navigate(1);root_->layout()->activate();qApp->processEvents();
        auto remove=pages_->widget(1)->findChild<QPushButton*>("removeGroup");
        groupInk=groupInk&&remove&&remove->palette().color(QPalette::Active,QPalette::ButtonText)==QColor(dark?"#ffa69f":"#a13734");
        for(auto control:{theme_,language_}){QStyleOptionButton option;option.initFrom(control);option.rect=control->rect();auto contents=control->style()->subElementRect(QStyle::SE_PushButtonContents,&option,control);chrome=chrome&&control->width()>=(control==language_?47:38)&&contents.width()>=control->fontMetrics().horizontalAdvance(control->text())&&contents.height()>=control->fontMetrics().height();}
        for(int id:{5,14})if(fields_.contains(id)){auto toggle=fields_[id];auto title=dynamic_cast<SectionButton*>(toggle->parentWidget()->findChild<QToolButton*>());sections=sections&&title&&title->geometry().right()<toggle->geometry().left()&&title->width()>=title->sizeHint().width();}
        auto sizeSlider=qobject_cast<QSlider*>(fields_[8]->property("slider").value<QObject*>());discrete=discrete&&sizeSlider&&sizeSlider->minimum()==0&&sizeSlider->maximum()==2&&sizeSlider->singleStep()==1&&sizeSlider->orientation()==Qt::Horizontal;
        auto raw=QRawFont::fromFont(heading_->font());glyphs=glyphs&&raw.isValid();for(auto ch:heading_->text())if(ch.unicode()>=0x4e00&&ch.unicode()<=0x9fff)glyphs=glyphs&&raw.supportsCharacter(ch);
        QStringList zhTitles{"壁纸","美化","截屏与录屏","工具","设置","关于"},enTitles{"Wallpapers","Appearance","Capture and recording","Tools","Settings","About"};for(int n=0;n<6;++n){navigate(n);titles=titles&&heading_->text()==(english?enTitles:zhTitles)[n];}
        navigate(1);snapshot("appearance-"+variant);auto appearance=qobject_cast<QScrollArea*>(pages_->widget(1));for(auto button:appearance->findChildren<QToolButton*>())if(auto title=dynamic_cast<SectionButton*>(button))title->setChecked(true);appearance->verticalScrollBar()->setValue(0);snapshot("appearance-expanded-"+variant);checkRows(pages_->widget(1));navigate(2);snapshot("capture-settings-"+variant);checkRows(pages_->widget(2));navigate(4);snapshot("settings-"+variant);checkRows(pages_->widget(4));navigate(5);snapshot("about-"+variant);
        auto home=pages_->widget(5)->findChild<QPushButton*>("aboutWebsite");
        auto guide=pages_->widget(5)->findChild<QPushButton*>("aboutGuide");
        aboutLinks=aboutLinks&&home&&guide&&home->isVisibleTo(pages_->widget(5))&&guide->isVisibleTo(pages_->widget(5))
            &&home->toolTip()==(english?"https://light-block-desktop.vercel.app/en/":"https://light-block-desktop.vercel.app/?lang=zh")
            &&guide->toolTip()==(english?"https://light-block-desktop.vercel.app/en/guide/":"https://light-block-desktop.vercel.app/guide/")
            &&home->geometry().right()<guide->geometry().left()&&guide->geometry().right()<github_->geometry().left();
        open_media();snapshot("media-studio-"+variant);
        auto back=tool_pages_[710]->findChild<QPushButton*>("toolBack");if(back)back->click();
        bool origin=back&&page_==2&&pages_->currentIndex()==2;report["media_returns_to_capture"]=origin;ok=ok&&origin;
        variants.append(QJsonObject{{"language",english?"en":"zh"},{"theme",dark?"dark":"light"},{"device_pixel_ratio",devicePixelRatioF()},{"font_family",QFontInfo(heading_->font()).family()}});
    }
    if(bool(state.english)!=originalEnglish){api.action(602);refresh_state();}if(bool(state.dark)!=originalDark){api.action(601);refresh_state();}
    report["about_localized_website_guide"]=aboutLinks;ok=aboutLinks&&ok;
    report["settings_rows_left_label_right_control"]=rowsAligned;ok=rowsAligned&&ok;bool distinctSettings=!fields_.contains(0)&&!fields_.contains(1);int mediaCards=0;for(auto label:tools_->widget(0)->findChildren<QLabel*>())if(label->text()==t("媒体工作台","Media studio"))++mediaCards;report["wallpaper_options_not_duplicated_in_settings"]=distinctSettings;report["media_entry_only_on_capture_page"]=mediaCards==0;ok=distinctSettings&&mediaCards==0&&ok;report["group_action_follows_theme"]=groupInk;ok=groupInk&&ok;report["theme_language_variants"]=variants;report["compact_controls_fit"]=chrome;report["github_logo_available"]=github_&&!github_->icon().isNull();ok=ok&&github_&&!github_->icon().isNull();report["page_specific_headings"]=titles;report["cjk_heading_glyphs_present"]=glyphs;report["section_left_title_right_toggle"]=sections;report["organizer_size_discrete_slider"]=discrete;ok=chrome&&titles&&glyphs&&sections&&discrete&&ok;
    // Rebuild language while hidden: no live gallery cover requests or media
    // playback are needed to verify navigation/filter/selection restoration.
    bool wasVisible=isVisible(),wasPolling=refresh_.isActive();int savedPage=page_,savedFilter=filter_,savedMode=library_stack_->currentIndex();QString savedSearch=search_->text();auto savedOnline=online_->view_state();hide();navigate(0);filter_=1;search_->setText("language-fixture");library_stack_->setCurrentIndex(1);library_tabs_[1]->setChecked(true);auto chosenOnline=online_->view_state();api.action(602);refresh_state();bool languageState=library_stack_->currentIndex()==1&&library_tabs_[1]->isChecked()&&search_->text()=="language-fixture"&&filter_==1&&online_->view_state().id==chosenOnline.id;bool selectedPill=false;for(auto button:library_stack_->widget(0)->findChildren<QPushButton*>())if(button->text()=="GIF"&&button->isChecked())selectedPill=true;languageState=languageState&&selectedPill;api.action(602);refresh_state();languageState=languageState&&library_stack_->currentIndex()==1&&search_->text()=="language-fixture";filter_=savedFilter;search_->setText(savedSearch);online_->restore_view(savedOnline);library_stack_->setCurrentIndex(savedMode);library_tabs_[savedMode]->setChecked(true);cards();navigate(savedPage);if(wasVisible)show();if(wasPolling)refresh_.start();report["language_keeps_library_mode_filter_search_selection"]=languageState;ok=languageState&&ok;
    static int nightReason=LB_NIGHTLIGHT_AVAILABLE;static SystemAppearanceUiApi const fakeAppearance{LB_APPEARANCE_ABI,sizeof(SystemAppearanceUiApi),[]{return nightReason;}};auto originalExtension=api.extension;api.extension=[](int id)->void const*{return id==7?&fakeAppearance:nullptr;};bool nightGate=true;for(int reason=0;reason<=4;++reason){nightReason=reason;auto control=night_light_button();nightGate=nightGate&&control->isEnabled()==(reason==LB_NIGHTLIGHT_AVAILABLE)&&!control->toolTip().isEmpty();delete control;}api.extension=originalExtension;report["night_light_capability_gate"]=nightGate;ok=nightGate&&ok;
    bool steps=true;for(bool dark:{true,false}){
        QWidget controls;QFile css(s(state.directory)+(dark?"/ui/dark.qss":"/ui/light.qss"));if(css.open(QIODevice::ReadOnly))controls.setStyleSheet(QString::fromUtf8(css.readAll()));auto layout=new QHBoxLayout(&controls);auto integer=new SettingsSpinBox;integer->setRange(0,10);integer->setValue(5);auto decimal=new SettingsDoubleSpinBox;decimal->setRange(0,10);decimal->setSingleStep(.25);decimal->setValue(5.);layout->addWidget(integer);layout->addWidget(decimal);controls.resize(420,70);controls.ensurePolished();layout->activate();
        auto click=[&](auto box,bool up){auto area=box->stepArea(up);steps=steps&&area.width()>=16&&area.height()>=10;QPointF point=area.center(),global=box->mapToGlobal(area.center());QMouseEvent press(QEvent::MouseButtonPress,point,global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QMouseEvent release(QEvent::MouseButtonRelease,point,global,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(box,&press);QApplication::sendEvent(box,&release);};
        click(integer,true);steps=steps&&integer->value()==6;click(integer,false);steps=steps&&integer->value()==5;click(decimal,true);steps=steps&&qFuzzyCompare(decimal->value(),5.25);click(decimal,false);steps=steps&&qFuzzyCompare(decimal->value(),5.);QImage image(controls.size(),QImage::Format_ARGB32);image.fill(dark?QColor("#11151c"):QColor("#f3f7f4"));controls.render(&image);steps=image.save(directory+(dark?"/spin-controls-dark.png":"/spin-controls-light.png"))&&steps;
    }report["spin_chevron_hit_regions_and_stepping"]=steps;ok=steps&&ok;
    bool metadata=true;if(!items_.isEmpty()){
        auto original=items_[0];int chosen=selected_;QImage sample(64,32,QImage::Format_RGB32);sample.fill(QColor("#6acbab"));QString path=directory+"/local-metadata-fixture.png";metadata=sample.save(path);items_[0].kind=0;items_[0].path=path;items_[0].title="Metadata fixture";select(0);auto waitMetadata=[&]{QElapsedTimer timer;timer.start();while(apply_wallpaper_->property("metadataPending").toBool()&&timer.elapsed()<10000){qApp->processEvents(QEventLoop::ExcludeUserInputEvents);QThread::msleep(1);}return !apply_wallpaper_->property("metadataPending").toBool();};metadata=waitMetadata()&&apply_wallpaper_->isEnabled()&&meta_->text().contains("64 × 32")&&meta_->text().contains("MB")&&meta_->text().contains("PNG")&&metadata;
        items_[0].path=directory+"/does-not-exist-wallpaper.png";select(0);metadata=waitMetadata()&&!apply_wallpaper_->isEnabled()&&!apply_wallpaper_->toolTip().isEmpty()&&metadata;items_[0]=original;select(std::clamp(chosen,0,int(items_.size())-1));waitMetadata();
    }report["async_wallpaper_metadata_and_missing_file_gate"]=metadata;ok=metadata&&ok;
    bool applyOrder=true;if(selected_>=0&&selected_<items_.size()){static QStringList calls;calls.clear();auto oldAction=api.action;auto oldPreview=api.preview;auto oldBlocked=blocked_preview_path_;int oldKind=items_[selected_].kind;items_[selected_].kind=1;bool enabled=apply_wallpaper_->isEnabled();api.action=[](int action){calls<<QString("action:%1").arg(action);};api.preview=[](int index,uintptr_t){calls<<QString("preview:%1").arg(index);};apply_wallpaper_->setEnabled(true);apply_wallpaper_->click();applyOrder=calls==QStringList{"preview:-1","action:501"}&&blocked_preview_path_==items_[selected_].path;select(selected_);applyOrder=applyOrder&&!preview_->play->isHidden();play_preview();applyOrder=applyOrder&&calls.size()==2;play_preview(true);applyOrder=applyOrder&&calls.size()==3&&calls.last()==QString("preview:%1").arg(selected_);preview_->host->hide();apply_wallpaper_->setEnabled(enabled);blocked_preview_path_=oldBlocked;items_[selected_].kind=oldKind;api.action=oldAction;api.preview=oldPreview;select(selected_);}report["apply_stops_preview_until_explicit_play"]=applyOrder;ok=applyOrder&&ok;
    bool modalGuard=true;auto oldColorPicker=dialogs::color_fixture;auto oldPathPicker=dialogs::path_fixture;
    {auto panel=new PointerSettings;QPointer<PointerSettings> alive(panel);dialogs::color_fixture=[](QColor const&,QWidget* owner,QString const&){delete owner;return QColor("#ff1234");};bool found=false;for(auto button:panel->findChildren<QPushButton*>())if(button->accessibleName()==ui::tr("指针颜色","Cursor color")){found=true;button->click();break;}modalGuard=modalGuard&&found&&alive.isNull();if(alive)delete panel;}
    {auto panel=new MediaStudioPage;QPointer<MediaStudioPage> alive(panel);dialogs::path_fixture=[](int,QWidget* owner){delete owner;return QString("C:/modal-fixture-no-file.mp4");};bool found=false;for(auto button:panel->findChildren<QPushButton*>())if(button->text()==ui::tr("选择素材…","Choose media…")){found=true;button->setEnabled(true);button->click();break;}modalGuard=modalGuard&&found&&alive.isNull();if(alive)delete panel;}
    {auto panel=new FileWorkbench;QPointer<FileWorkbench> alive(panel);bool found=false;for(auto button:panel->findChildren<QPushButton*>())if(button->text()==ui::tr("选择文件夹…","Choose folder…")){found=true;button->setEnabled(true);button->click();break;}modalGuard=modalGuard&&found&&alive.isNull();if(alive)delete panel;}
    dialogs::color_fixture=oldColorPicker;dialogs::path_fixture=oldPathPicker;report["modal_return_after_owner_destroyed"]=modalGuard;ok=modalGuard&&ok;
    bool no_save=true;for(auto b:findChildren<QPushButton*>()) if(b->text().contains("保存并应用")||b->text().contains("Save and apply",Qt::CaseInsensitive)) no_save=false;report["no_save_apply_button"]=no_save;ok=no_save&&ok;
    memory_sample("after_functional_fixtures");bool memory_visible=isVisible();int memory_page=page_;hide();for(int pass=0;pass<10;++pass){for(int page=0;page<6;++page)navigate(page);api.action(602);refresh_state();api.action(601);refresh_state();for(int n=0;n<4;++n){qApp->sendPostedEvents(nullptr,QEvent::DeferredDelete);qApp->processEvents(QEventLoop::ExcludeUserInputEvents);}memory_sample(QString("page_theme_language_cycle_%1").arg(pass+1));}navigate(memory_page);if(memory_visible)show();qApp->sendPostedEvents(nullptr,QEvent::DeferredDelete);qApp->processEvents(QEventLoop::ExcludeUserInputEvents);memory_sample("temporary_tools_released");QJsonObject memory_report{{"fixture_only",true},{"notes","Hidden synthetic UI workload, including fixture images and decoder metadata. Not steady-state desktop memory; no EmptyWorkingSet was used."},{"samples",memory_samples}};QSaveFile memory_file(directory+"/ui-memory.json");auto memory_bytes=QJsonDocument(memory_report).toJson();bool memory_saved=memory_file.open(QIODevice::WriteOnly)&&memory_file.write(memory_bytes)==memory_bytes.size()&&memory_file.commit();report["ui_memory_evidence_written"]=memory_saved;ok=memory_saved&&ok;
    report["passed"]=ok;QSaveFile file(directory+"/ui-checks.json");if(!file.open(QIODevice::WriteOnly)) return false;auto bytes=QJsonDocument(report).toJson();return file.write(bytes)==bytes.size()&&file.commit()&&ok;
}
