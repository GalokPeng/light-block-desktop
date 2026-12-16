#pragma once
#include "ui.hpp"
namespace ui::sets {
inline QString path(QString const& name){return s(state.data)+"/"+name+".json";}
inline QJsonObject read(QString const& name){
    QFile file(path(name));
    if(!file.open(QIODevice::ReadOnly)||file.size()>8*1024*1024)return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
inline bool save(QWidget* owner,QString const& name,QJsonObject const& data){
    QByteArray bytes=QJsonDocument(data).toJson(QJsonDocument::Compact);
    QSaveFile file(path(name));
    if(bytes.size()<=8*1024*1024&&file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit())return true;
    QMessageBox::warning(owner,tr("无法保存","Save failed"),tr("请检查剩余空间和写入权限。","Check free space and write access."));return false;
}
inline QString ask(QWidget* owner,QString title,QJsonObject const& existing){
    auto n=QInputDialog::getText(owner,title,tr("名称（最多 40 字）","Name (up to 40 characters)")).trimmed();
    if(n.isEmpty()||n.size()>40)return {};
    if(existing.contains(n)&&QMessageBox::question(owner,title,tr("覆盖同名方案？","Replace existing preset?"))!=QMessageBox::Yes)return {};
    return n;
}
}
