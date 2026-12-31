#include <shobjidl.h>
namespace shortcut_check {
enum Status { available, missing, denied, offline, network, special, unrecognized, cloud };
struct Result {Status status;QString path;};
Result probe(QString path){
    if(path.startsWith("shell:",Qt::CaseInsensitive)||path.startsWith("::{"))return {special,path};
    for(int level=0;level<2;++level){
        path=QDir::toNativeSeparators(path);
        if(path.startsWith("\\\\"))return {network,path};
        if(path.size()<3||path[1]!=':'||path[2]!='\\')return {unrecognized,path};
        auto root=path.left(3);
        switch(GetDriveTypeW(ui::w(root))){
        case DRIVE_REMOTE:return {network,path};
        case DRIVE_UNKNOWN:case DRIVE_NO_ROOT_DIR:return {offline,path};
        }
        auto flags=GetFileAttributesW(ui::w(path));
        if(flags==INVALID_FILE_ATTRIBUTES){
            auto err=GetLastError();
            if(err==ERROR_NOT_READY||err==ERROR_BAD_NETPATH||err==ERROR_DEVICE_NOT_CONNECTED)return {offline,path};
            return {err==ERROR_ACCESS_DENIED?denied:(err==ERROR_FILE_NOT_FOUND||err==ERROR_PATH_NOT_FOUND?missing:unrecognized),path};
        }
        if(flags&FILE_ATTRIBUTE_OFFLINE)return {cloud,path};
        if(flags&FILE_ATTRIBUTE_REPARSE_POINT)return {special,path};
        if(!path.endsWith(".lnk",Qt::CaseInsensitive)){
            return {path.endsWith(".url",Qt::CaseInsensitive)||path.endsWith(".appref-ms",Qt::CaseInsensitive)?special:available,path};
        }
        if(level)return {special,path};
        // Never call Resolve or Save. Do not launch the target or probe remote paths.
        auto init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        if(FAILED(init))return {unrecognized,path};
        IShellLinkW* link{};IPersistFile* file{};wchar_t target[32768]{};
        if(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))){
            if(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)))){
                if(SUCCEEDED(file->Load(ui::w(path),STGM_READ)))
                    link->GetPath(target,int(std::size(target)),nullptr,SLGP_RAWPATH);
                file->Release();
            }
            link->Release();
        }
        CoUninitialize();
        if(!*target)return {unrecognized,path};
        wchar_t expanded[32768]{};
        auto length=ExpandEnvironmentStringsW(target,expanded,DWORD(std::size(expanded)));
        if(!length||length>std::size(expanded))return {unrecognized,path};
        path=QString::fromWCharArray(expanded);
    }
    return {unrecognized,path};
}
bool tests(QString const& directory){
    auto root=QDir(directory).absolutePath();
    QTemporaryDir tmp(root+"/lnk-check-XXXXXX");
    if(!tmp.isValid())return false;
    const auto name=tmp.filePath("原文件.txt"),shortcut=tmp.filePath("示例.lnk");
    QFile source(name);
    if(!source.open(QIODevice::WriteOnly)||source.write("sample")!=6)return false;
    source.close();if(!QFile::link(name,shortcut))return false;
    auto contents=[&]{QFile link(shortcut);return link.open(QIODevice::ReadOnly)?link.readAll():QByteArray{};};
    auto inspect=[&]{return QtConcurrent::run(probe,shortcut).result();};
    auto initial=contents();
    if(initial.isEmpty()||inspect().status!=available||!source.rename(tmp.filePath("已移动.txt")))return false;
    if(inspect().status!=missing||contents()!=initial)return false;
    for(int i=25;i>=0;--i){
        QString volume=QString(QChar('A'+i))+":\\";
        if(GetDriveTypeW(ui::w(volume))==DRIVE_NO_ROOT_DIR){if(probe(volume+"file.lnk").status!=offline)return false;break;}
    }
    return probe("shell:MyComputerFolder").status==special&&probe("::{abc}").status==special&&
        probe("//example.invalid/never-open").status==network&&probe(root).status==available&&probe(root+"/absent-link.lnk").status==missing;
}
}
extern "C" __declspec(dllexport) void LightBlockInspectItem(wchar_t const* path){
    using namespace ui;
    using namespace shortcut_check;
    static QPointer<QDialog> previous;
    if(previous)previous->close();
    auto src=s(path);
    auto view=new QDialog(nullptr,Qt::WindowStaysOnTopHint|Qt::Tool);
    previous=view;view->setAttribute(Qt::WA_DeleteOnClose);
    view->setWindowTitle(ui::tr("只读检查 · 桌面项目","Read-only check · Desktop item"));
    view->resize(510,200);auto box=new QVBoxLayout(view);
    auto status=label({},"section",true),target=label({},"muted",true);
    target->setTextFormat(Qt::PlainText);target->setTextInteractionFlags(Qt::TextSelectableByMouse);
    box->addWidget(status);box->addWidget(target,1);
    box->addWidget(label(ui::tr("不会运行目标、修改文件或移除图标。","No launch, changes or removal.")));
    auto row=new QHBoxLayout;box->addLayout(row);
    auto retry=new QPushButton(ui::tr("重新检查","Recheck"));row->addWidget(retry);
    auto folder=button(ui::tr("打开所在目录","Show folder"),[target]{
        auto dir=QFileInfo(target->text()).absolutePath();QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    },view);row->addWidget(folder);
    row->addWidget(button(ui::tr("复制位置","Copy path"),[target]{QApplication::clipboard()->setText(target->text());},view));
    row->addWidget(button(ui::tr("关闭","Close"),[view]{view->close();},view));
    static QThreadPool* pool=[](){auto p=new QThreadPool(qApp);p->setMaxThreadCount(1);p->setExpiryTimeout(5000);return p;}();
    QObject::connect(retry,&QPushButton::clicked,view,[=]{
        folder->setEnabled(false);retry->setEnabled(false);target->setText(src);
        status->setText(ui::tr("正在检查…","Checking…"));
        auto task=new QFutureWatcher<Result>(view);
        QObject::connect(task,&QFutureWatcherBase::finished,view,[=]{
            auto r=task->result();task->deleteLater();
            QStringList messages{
                ui::tr("本地目标存在，未测试启动","Target exists. Launch not tested."),
                ui::tr("未找到本地目标，可能已移动","Local target missing or moved"),
                ui::tr("访问受限，请检查权限","Access denied. Check permissions."),
                ui::tr("驱动器未连接或尚未就绪","Drive unavailable or not ready"),
                ui::tr("网络位置，请确认连接后再试","Network path. Check your connection."),
                ui::tr("系统或特殊项目，保留原入口","System or special item. Original preserved."),
                ui::tr("无法确定目标，请查看 Windows 属性","Unknown target. See Windows Properties."),
                ui::tr("云文件暂未在本机可用","Cloud file currently offline")};
            status->setText(messages.value(r.status));target->setText(r.path);
            folder->setEnabled(r.status==available||r.status==missing);retry->setEnabled(true);
        });
        QTimer::singleShot(3000,task,[=]{
            if(!task->isFinished())status->setText(ui::tr("检查较慢，可安全关闭此窗口","Check taking longer. You may close this window."));
        });
        pool->clear();task->setFuture(QtConcurrent::run(pool,probe,src));
    });
    view->show();retry->click();
}
