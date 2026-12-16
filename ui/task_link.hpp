#pragma once
#include "ui.hpp"
#include "../src/focus_ui_api.h"
namespace ui::task_link {
inline UiFocusApi const* service(){
    auto f=api.extension?static_cast<UiFocusApi const*>(api.extension(3)):nullptr;
    return f&&f->version==LB_FOCUS_UI_ABI&&f->size==sizeof *f?f:nullptr;
}
inline QString linkFile(){return s(state.data)+"/note-focus.ini";}
inline QString linked(UiFocusState const& value){
    if(!value.session||value.stage!=1)return {};
    QSettings link(linkFile(),QSettings::IniFormat);
    if(link.value("session").toLongLong()!=value.session)return {};
    auto name=link.value("file").toString();
    if(name.isEmpty()||name.contains(':')||QFileInfo(name).fileName()!=name)return {};
    auto file=s(state.data)+"/notes/"+name;
    return QFileInfo(file).isFile()?file:QString{};
}
inline bool start(QString const& file,int minutes){
    auto f=service();UiFocusState now{};
    if(!f||!f->read(&now)||now.stage||!f->action(0,0,L"",minutes,now.rest,now.pause)||!f->read(&now)||!now.session)return false;
    QSettings link(linkFile(),QSettings::IniFormat);
    link.setValue("session",QString::number(now.session));link.setValue("file",QFileInfo(file).fileName());link.sync();
    if(link.status()==QSettings::NoError)return true;
    f->action(1,0,L"",0,0,0);return false;
}
inline void stop(QString const& file){
    auto f=service();UiFocusState now{};
    if(f&&f->read(&now)&&!file.isEmpty()&&QDir::fromNativeSeparators(file)==QDir::fromNativeSeparators(linked(now)))f->action(1,0,L"",0,0,0);
}
}
