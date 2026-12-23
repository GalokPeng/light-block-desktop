// Lazy thumbnails keep large local libraries inexpensive while the picker is open.
class RotationTile final:public QStyledItemDelegate {
    mutable QCache<QString,QPixmap> cache_{64};
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(const QStyleOptionViewItem&,const QModelIndex&) const override{return {184,133};}
    void paint(QPainter* p,const QStyleOptionViewItem& option,const QModelIndex& index)const override{
        auto box=option.rect.adjusted(4,4,-4,-4);
        auto image=box.adjusted(3,3,-3,-28);
        auto path=index.data(Qt::UserRole).toString();
        auto chosen=index.data(Qt::CheckStateRole).toInt()==Qt::Checked;
        auto accent=QColor(state.dark?"#9fe3cb":"#14745c");
        p->save();p->setRenderHint(QPainter::Antialiasing);
        p->setPen(QPen(chosen?accent:option.palette.mid().color(),chosen?2:1));
        p->setBrush(option.state&QStyle::State_MouseOver?option.palette.alternateBase():option.palette.base());
        p->drawRoundedRect(box,10,10);
        auto pix=cache_.object(path);
        if(!pix&&api.thumbnail){
            int n=index.data(Qt::UserRole+1).toInt();UiItem item{};
            if(api.item(n,&item)&&s(item.path)==path){
                auto frame=bitmap(api.thumbnail(n));
                if(!frame.isNull()){
                    pix=new QPixmap(QPixmap::fromImage(frame.scaled(340,188,Qt::KeepAspectRatioByExpanding,Qt::SmoothTransformation)));
                    cache_.insert(path,pix);
                }
            }
        }
        QPainterPath crop;crop.addRoundedRect(image,8,8);p->save();p->setClipPath(crop);p->fillRect(image,QColor("#314255"));
        if(pix){QRect src(0,0,340,188);src.moveCenter(pix->rect().center());p->drawPixmap(image,*pix,src);}
        p->restore();
        auto badge=QRect(image.left()+7,image.top()+7,20,20);
        p->setBrush(chosen?accent:QColor(0,0,0,110));p->setPen(QPen(Qt::white,1));p->drawRoundedRect(badge,6,6);
        if(chosen){p->setPen(QPen(state.dark?QColor("#0e332b"):Qt::white,2));auto c=badge.center();p->drawLine(c+QPoint(-4,0),c+QPoint(0,4));p->drawLine(c+QPoint(0,4),c+QPoint(6,-4));}
        auto type=index.data(Qt::UserRole+2).toString();auto tag=QRect(image.right()-57,image.top()+7,50,20);
        p->setPen(Qt::NoPen);p->setBrush(QColor(0,0,0,160));p->drawRoundedRect(tag,8,8);p->setPen(Qt::white);p->drawText(tag,Qt::AlignCenter,type);
        p->setPen(option.palette.text().color());
        p->drawText(box.adjusted(9,box.height()-28,-9,0),Qt::AlignVCenter|Qt::AlignLeft,option.fontMetrics.elidedText(index.data().toString(),Qt::ElideRight,box.width()-18));
        p->restore();
    }
    bool editorEvent(QEvent* e,QAbstractItemModel* m,const QStyleOptionViewItem&,const QModelIndex& idx)override{
        if((e->type()==QEvent::MouseButtonRelease&&static_cast<QMouseEvent*>(e)->button()==Qt::LeftButton)||
            (e->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(e)->key()==Qt::Key_Space)){
            return m->setData(idx,idx.data(Qt::CheckStateRole).toInt()==Qt::Checked?Qt::Unchecked:Qt::Checked,Qt::CheckStateRole);
        }
        return false;
    }
};
class RotationModel final:public QAbstractListModel {
    struct Tile {QString name,path,id;int index,kind;};
    QVector<Tile> tiles;
    QSet<QString> selected;
public:
    using QAbstractListModel::QAbstractListModel;
    void add(QString name,QString path,int index,int kind,QSet<QString> const& initial){
        auto id=assetId(path);
        if(initial.contains(id))selected.insert(id);
        tiles.append({std::move(name),std::move(path),std::move(id),index,kind});
    }
    int rowCount(QModelIndex const& parent={})const override{return parent.isValid()?0:int(tiles.size());}
    QVariant data(QModelIndex const& idx,int role) const override{
        if(!idx.isValid()||idx.row()>=tiles.size())return {};
        auto& tile=tiles[idx.row()];
        switch(role){
        case Qt::DisplayRole:return tile.name;
        case Qt::UserRole:return tile.path;
        case Qt::UserRole+1:return tile.index;
        case Qt::UserRole+2:return tile.kind==0?ui::tr("静态","Image"):tile.kind==1?QString("GIF"):ui::tr("视频","Video");
        case Qt::CheckStateRole:return int(selected.contains(tile.id)?Qt::Checked:Qt::Unchecked);
        case Qt::ToolTipRole:return tile.name+"\n"+tile.path;
        default:return {};
        }
    }
    Qt::ItemFlags flags(QModelIndex const& idx)const override{return QAbstractListModel::flags(idx)|Qt::ItemIsUserCheckable;}
    bool setData(QModelIndex const& idx,QVariant const& value,int role)override{
        if(role!=Qt::CheckStateRole||!idx.isValid()||idx.row()>=tiles.size())return false;
        auto id=tiles[idx.row()].id;if(value.toInt()==Qt::Checked)selected.insert(id);else selected.remove(id);
        emit dataChanged(idx,idx,{role});return true;
    }
    void clearSelection(){
        if(selected.isEmpty())return;
        selected.clear();emit dataChanged(index(0),index(rowCount()-1),{Qt::CheckStateRole});
    }
    int total()const{return int(selected.size());}
    QStringList files()const{
        QStringList result;for(auto& tile:tiles)if(selected.contains(tile.id))result.append(tile.id);return result;
    }
};
inline void pickRotation(QWidget* pick,QString title,QString key){
    QDialog choose(pick);choose.resize(630,500);choose.setWindowTitle(title);
    auto v=new QVBoxLayout(&choose);v->setContentsMargins(20,18,20,18);v->setSpacing(10);
    auto bar=new QHBoxLayout;auto search=new QLineEdit;search->setPlaceholderText(tr("搜索壁纸名称","Search by name"));search->setClearButtonEnabled(true);
    auto clear=new QPushButton(tr("清空选择","Clear selection"));bar->addWidget(search,1);bar->addWidget(clear);v->addLayout(bar);
    auto list=new QListView;v->addWidget(list,1);
    list->setObjectName("rotationGallery");list->setViewMode(QListView::IconMode);list->setMovement(QListView::Static);
    list->setResizeMode(QListView::Adjust);list->setGridSize({184,133});list->setUniformItemSizes(true);list->setMouseTracking(true);
    list->setItemDelegate(new RotationTile(list));list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    auto json=read();auto names=json["wallpaperNames"].toObject();
    auto paths=selectionIds(json[key].toString());QSet<QString> selected(paths.begin(),paths.end());
    UiState snapshot{};api.state(&snapshot);
    auto model=new RotationModel(list);
    for(int i=0;i<snapshot.count;++i){
        UiItem item{};if(!api.item(i,&item))continue;
        auto path=s(item.path);auto name=displayName(LocalWallpaper::from(item,i),names);
        model->add(name,path,i,item.kind,selected);
    }
    auto filter=new QSortFilterProxyModel(list);filter->setSourceModel(model);
    filter->setFilterCaseSensitivity(Qt::CaseInsensitive);filter->setDynamicSortFilter(false);
    list->setLayoutMode(QListView::Batched);list->setBatchSize(128);list->setModel(filter);
    auto count=label("","muted",true);v->addWidget(count);
    auto refresh=[=]{
        int n=model->total();
        count->setText(n?tr("已勾选 %1 张，仅轮播其中已点亮的类型。","%1 selected. Only enabled types will play.").arg(n):tr("未勾选时，使用已点亮类型的全部壁纸。","No selection uses all wallpapers of the enabled types."));
    };
    refresh();QObject::connect(model,&QAbstractItemModel::dataChanged,list,refresh);
    QObject::connect(clear,&QPushButton::clicked,model,&RotationModel::clearSelection);
    auto debounce=new QTimer(list);debounce->setSingleShot(true);
    QObject::connect(search,&QLineEdit::textChanged,list,[=]{debounce->start(120);});
    QObject::connect(debounce,&QTimer::timeout,list,[=]{filter->setFilterFixedString(search->text().trimmed());});
    auto actions=new QHBoxLayout;actions->addStretch();actions->addWidget(button(tr("取消","Cancel"),[&]{choose.reject();}));actions->addWidget(button(tr("确定","Done"),[&]{choose.accept();},nullptr,"primary"));v->addLayout(actions);
    QTimer timer;timer.setInterval(450);QObject::connect(&timer,&QTimer::timeout,list,[list,rev=snapshot.thumbnail_revision]()mutable{
        UiState snap{};api.state(&snap);if(rev!=snap.thumbnail_revision){rev=snap.thumbnail_revision;list->viewport()->update();}
    });timer.start();
    if(choose.exec()!=QDialog::Accepted)return;
    auto files=model->files();
    auto prefs=read();if(key=="rotationSet")prefs.remove("albumLink");prefs.remove(key+"Empty");prefs[key]=files.join('\n');save(prefs,718);
}
