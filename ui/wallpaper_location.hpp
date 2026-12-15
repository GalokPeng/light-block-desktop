#pragma once
#include "ui.hpp"
#include <shlobj.h>

namespace ui {
inline QAction* location_action(QMenu& menu,QString const& path,bool available=true){
    auto action=menu.addAction(ui::tr("打开壁纸所在位置","Show wallpaper in Explorer"));
    action->setData(path);
    action->setEnabled(available&&!path.isEmpty());
    if(!available)action->setToolTip(ui::tr("下载后可打开所在位置","Download this wallpaper first"));
    return action;
}
inline void reveal_wallpaper(QWidget* owner, QString path) {
    auto native = QDir::toNativeSeparators(path);
    if (QFileInfo(path).isFile()) {
        auto id = ILCreateFromPathW(w(native));
        if (id) {
            auto result = SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
            ILFree(id);
            if (SUCCEEDED(result)) return;
        }
    }
    QMessageBox::information(owner, ui::tr("打开壁纸所在位置", "Show wallpaper in Explorer"),
        ui::tr("文件已移动或无法打开所在文件夹。", "The file moved or its folder could not be opened.") + "\n" + native);
}
}
