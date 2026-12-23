    QPushButton* albums_{};
    QString album_,lastWallpaper_;
    QJsonObject albumsData_=sets::read("albums");
    void appearance_menu(){
        if(!flush_pending()||!plus::backend())return;
        auto data=sets::read("appearance");
        QMenu menu(this);auto add=menu.addAction(t("保存当前美化方案…","Save current appearance…"));
        menu.addSeparator();for(auto name:data.keys())menu.addAction(name);
        auto del=menu.addMenu(t("删除方案","Delete preset"));del->setEnabled(!data.isEmpty());
        for(auto name:data.keys())del->addAction(name)->setData(name);
        auto a=menu.exec(QCursor::pos());if(!a)return;
        int buf[48]{};auto service=plus::backend();int size=service->appearance(buf,48,0);if(!size)return;
        auto snapshot=[&]{QJsonArray result;for(int i=0;i<size;++i)result.append(buf[i]);return result;};
        if(a==add){
            auto key=sets::ask(this,add->text(),data);if(key.isEmpty())return;
            data[key]=QJsonObject{{"format",1},{"dark",bool(state.dark)},{"values",snapshot()}};
        }else if(a->data().isValid())data.remove(a->data().toString());
        else{
            auto preset=data.value(a->text()).toObject();auto arr=preset.value("values").toArray();if(arr.size()!=size)return;
            QMessageBox confirm(QMessageBox::Question,a->text(),t("应用任务栏、收纳、指针和粒子样式？默认保留当前布局。","Apply these styles? Your current layout is kept by default."),QMessageBox::Ok|QMessageBox::Cancel,this);
            auto includeLayout=new QCheckBox(t("同时覆盖收纳开关、对齐、排列和图标大小","Include organizer visibility, alignment, view and icon size"));
            confirm.setCheckBox(includeLayout);
            if(confirm.exec()!=QMessageBox::Ok)return;
            for(int i=includeLayout->isChecked()?0:4;i<size;++i)buf[i]=arr[i].toInt(-1);
            if(!service->appearance(buf,size,1))QMessageBox::warning(this,a->text(),t("应用失败，请检查是否有其他实例正在美化桌面。","Could not apply. Check whether another instance owns desktop styling."));
            else if(preset["dark"].toBool(state.dark)!=bool(state.dark))api.action(601);
            values_.clear();refresh_state();return;
        }
        sets::save(this,"appearance",data);
    }
    QString album_title(QString key){
        if(key=="*")return t("★ 收藏夹","★ Favorites");
        if(key=="~")return t("最近使用","Recently used");
        return key.isEmpty()?t("所有合集","All collections"):key.mid(1);
    }
    void show_album(QString key){
        album_=key;album_label();cards();

    }
    void album_label(){albums_->setText(albums_->fontMetrics().elidedText(album_title(album_),Qt::ElideRight,132)+" ▾");albums_->setToolTip(album_title(album_));}
    void observe_wallpaper(){
        if(!plus::backend()||!local_grid_)return;
        auto current=s(plus::backend()->active_path());if(current==lastWallpaper_)return;
        lastWallpaper_=current;if(current.isEmpty())return;
        auto id=plus::assetId(current);auto list=albumsData_["~"].toString().split('\n',Qt::SkipEmptyParts);
        if(list.value(0)==id)return;
        list.removeAll(id);list.prepend(id);auto data=albumsData_;data["~"]=list.mid(0,60).join('\n');
        if(sets::save(this,"albums",data)){albumsData_=data;if(album_=="~")cards();}
    }
    void change_album(QString key,QString id,bool remove=false){
        auto next=albumsData_;auto ids=next.value(key).toString().split('\n',Qt::SkipEmptyParts);
        if(remove)next.remove(key);
        else{if(ids.contains(id))ids.removeAll(id);else if(!id.isEmpty())ids.prepend(id);next[key]=ids.join('\n');}
        auto config=plus::read();auto original=config;bool linked=config["albumLink"].toString()==key;
        if(linked){
            if(remove||ids.isEmpty()){config.remove("albumLink");if(config["rotation"].toInt()!=3)config["rotation"]=0;config["rotationSet"]="";config["rotationSetEmpty"]=1;}
            else{config["rotationSet"]=ids.join('\n');config.remove("rotationSetEmpty");}
            if(!plus::save(config,718))return;
        }
        if(!sets::save(this,"albums",next)){if(linked)plus::save(original,718);return;}
        albumsData_=next;if(remove&&album_==key)album_.clear();show_album(album_);
    }
    void new_album(QString id){
        auto key=QInputDialog::getText(this,t("新建合集","New collection"),t("名称","Name")).trimmed();
        if(key.isEmpty()||key.size()>40||albumsData_.contains("+"+key))return;
        change_album("+"+key,id);
    }
    void collection_actions(QMenu& menu,QString path){
        auto id=plus::assetId(path);
        auto star=menu.addAction(albumsData_.value("*").toString().split('\n').contains(id)?t("取消收藏","Unfavorite"):t("★ 收藏","★ Favorite"));
        connect(star,&QAction::triggered,this,[this,id]{change_album("*",id);});
        auto sub=menu.addMenu(t("加入 / 移出合集","Collections"));
        for(auto k:albumsData_.keys())if(k.startsWith('+')){
            auto a=sub->addAction(album_title(k));a->setCheckable(true);a->setChecked(albumsData_.value(k).toString().split('\n').contains(id));
            connect(a,&QAction::triggered,this,[this,k,id]{change_album(k,id);});
        }
        connect(sub->addAction(t("新建合集…","New collection…")),&QAction::triggered,this,[this,id]{new_album(id);});
        menu.addSeparator();
    }
    void albums_menu(){
        QMenu menu(this);QStringList keys={"","*","~"};
        for(auto k:albumsData_.keys())if(k.startsWith('+'))keys<<k;
        for(auto k:keys){auto a=menu.addAction(album_title(k));a->setCheckable(true);a->setChecked(album_==k);
            connect(a,&QAction::triggered,this,[this,k]{show_album(k);});}
        menu.addSeparator();
        if(!album_.isEmpty()&&album_!="~"&&!albumsData_.value(album_).toString().isEmpty()){
            auto config=plus::read();bool linked=config["albumLink"].toString()==album_;
            connect(menu.addAction(linked?t("解除轮播关联","Unlink rotation"):t("用此合集轮播…","Rotate this collection…")),&QAction::triggered,this,[this,linked]{
                auto json=plus::read();if(linked){json.remove("albumLink");plus::save(json,718);return;}
                if(json["rotation"].toInt()==3&&QMessageBox::question(this,album_title(album_),t("改为顺序轮播？昼夜图库与类型选择都会保留。","Switch to sequential playback? Day/night lists and type filters are kept."),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
                json["albumLink"]=album_;json["rotationSet"]=albumsData_.value(album_);json.remove("rotationSetEmpty");
                if(json["rotation"].toInt()==3)json["rotation"]=1;
                if(plus::save(json,718))plus::rotation(this);
            });
        }
        connect(menu.addAction(t("新建合集…","New collection…")),&QAction::triggered,this,[this]{new_album({});});
        if(album_.startsWith('+'))connect(menu.addAction(t("删除合集，保留壁纸","Delete collection only")),&QAction::triggered,this,[this]{
            if(QMessageBox::question(this,album_title(album_),t("删除此合集？原壁纸会保留。","Delete this collection? Wallpapers are kept."))==QMessageBox::Yes)change_album(album_,{},true);
        });
    }
