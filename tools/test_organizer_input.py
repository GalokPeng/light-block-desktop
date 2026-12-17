"""Run from Windows after building. Exercises only disposable data on a private desktop.

This test injects resume/display notifications and synthetic input. It doesn't
measure a physical high-refresh monitor or put the machine to sleep.
"""
import json
if not __debug__:
    raise SystemExit("Assertions required; run without -O.")

import os,sys,subprocess,time,ctypes as c,ctypes.wintypes as w
from pathlib import Path
from datetime import datetime
u=c.WinDLL("user32",use_last_error=True)
k=c.WinDLL('kernel32',use_last_error=True)
u.CreateDesktopW.restype=w.HANDLE
u.CreateDesktopW.argtypes=[w.LPCWSTR,w.LPCWSTR,c.c_void_p,w.DWORD,w.DWORD,c.c_void_p]
u.SetThreadDesktop.argtypes=[w.HANDLE]
u.CloseDesktop.argtypes=[w.HANDLE]
u.GetThreadDesktop.argtypes=[w.DWORD]
u.GetThreadDesktop.restype=w.HANDLE
u.GetDlgItem.restype=w.HWND
u.FindWindowW.restype=w.HWND
k.WaitForSingleObject.argtypes=[w.HANDLE,w.DWORD]
k.CloseHandle.argtypes=[w.HANDLE]
k.TerminateProcess.argtypes=[w.HANDLE,w.UINT]
class SI(c.Structure):
    _fields_=[('cb',w.DWORD),('reserved',w.LPWSTR),('desktop',w.LPWSTR),('title',w.LPWSTR),('args',w.DWORD*8),('show',w.WORD),('reserved2',w.WORD),('reserved3',c.c_void_p),('std',w.HANDLE*3)]
class PI(c.Structure):
    _fields_=[('process',w.HANDLE),('thread',w.HANDLE),('pid',w.DWORD),('tid',w.DWORD)]
class GUI(c.Structure):
    _fields_=[('size',w.DWORD),('flags',w.DWORD),('active',w.HWND),('focus',w.HWND),('capture',w.HWND),('menu',w.HWND),('move',w.HWND),('caret',w.HWND),('rect',w.RECT)]
def gui():
    t=GUI();t.size=c.sizeof(t)
    assert u.GetGUIThreadInfo(pi.tid,c.byref(t))
    return t
def rect(hwnd):
    r=w.RECT()
    assert u.GetWindowRect(hwnd,c.byref(r))
    return (r.left,r.top,r.right,r.bottom)
def valid(hwnd):
    owner=w.DWORD()
    if hwnd:u.GetWindowThreadProcessId(hwnd,c.byref(owner))
    return bool(hwnd) and owner.value==pi.pid
def click(hwnd,x,y):
    assert valid(hwnd)
    pos=(y<<16)+x
    u.SendMessageW(hwnd,0x201,1,pos)
    u.SendMessageW(hwnd,0x202,0,pos)
def content():
    buf=c.create_unicode_buffer(300)
    u.SendMessageW(edit,13,300,c.byref(buf))
    return buf.value
def typing(text):
    assert valid(edit) and gui().focus==edit
    for ch in text:
        u.SendMessageW(edit,0x102,ord(ch),0)
        time.sleep(.03)
    time.sleep(.15)
def key(code):
    assert valid(edit) and gui().focus==edit
    u.SendMessageW(edit,0x100,code,0)
    u.SendMessageW(edit,0x101,code,0)
    time.sleep(.12)
root=Path(__file__).resolve().parents[1]
folder=root/'.local'/('search-focus-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
data=folder/'sample-desktop'
data.mkdir(parents=True)
for i in range(1001):
    (data/('测试文档'+str(i)+'.txt')).write_text('test')
exe=str(root/'dist'/'LightBlockDesktop'/'轻块桌面.exe')
name='LightBlockUiFixture'+str(os.getpid())
previous=u.GetThreadDesktop(k.GetCurrentThreadId())
desk=u.CreateDesktopW(name,None,None,0,0x01ff,None)
assert desk and u.SetThreadDesktop(desk),c.get_last_error()
u.SetProcessDpiAwarenessContext(c.c_void_p(-4))
si=SI();si.cb=c.sizeof(si);si.desktop=name
si.args[7]=1;si.show=0
pi=PI()
command=c.create_unicode_buffer(subprocess.list2cmdline([exe,'--organizer-preview','--background','--data-dir',str(folder)]))
assert k.CreateProcessW(exe,command,None,None,False,0,None,str(root),c.byref(si),c.byref(pi)),c.get_last_error()
main=None
print(folder,flush=True)
try:
    for attempt in range(140):
        main=u.FindWindowW('LightBlockDesktopNative.Main.v1',None)
        shelf=u.FindWindowW('LightBlockDesktopNative.Organizer',None)
        if valid(main) and valid(shelf) and u.IsWindowVisible(shelf):break
        if k.WaitForSingleObject(pi.process,80)==0:break
    assert valid(main) and valid(shelf) and u.IsWindowVisible(shelf),(pi.pid,shelf,main)
    time.sleep(.35)
    edit=u.GetDlgItem(shelf,1)
    assert valid(edit)
    a,b,r,t=rect(shelf)
    dpi=u.GetDpiForWindow(shelf)
    px=lambda n: round(n*dpi/96)
    print("before",rect(shelf),dpi,"child",u.IsChild(shelf,edit),flush=True)
    click(shelf,r-a-px(52),px(45))
    time.sleep(.66)
    anchor=rect(edit);body=rect(shelf)
    print("expanded",body,"search",anchor,"focus",gui().focus==edit,"visible",u.IsWindowVisible(edit),"caret",gui().caret==edit,flush=True)
    assert gui().focus==edit and u.IsWindowVisible(edit) and u.IsChild(shelf,edit)
    def stable():
        assert gui().focus==edit and u.IsWindowVisible(edit) and rect(edit)==anchor and rect(shelf)==body
    typing('测试文档');stable()
    key(40);key(39);key(40);key(37);key(38);stable()
    for msg,wparam in [(0x218,18),(0x218,7),(0x7E,32)]:
        u.SendMessageW(shelf,msg,wparam,0)
        time.sleep(1.10)
        stable()
        assert content()=='测试文档'
    print('PASS simulated resume, screen change, 2D keys + retained focus')
    key(38);stable()
    for _ in range(5):
        u.SendMessageW(edit,0x20A,(-120 & 65535)<<16,0)
    time.sleep(.35);stable()
    typing('3');stable()
    assert content()=='测试文档3',content()
    typing('zzz');stable()
    key(13);stable()
    typing('\b\b\b');stable()
    assert content()=='测试文档3'
    key(40);key(40);key(38);stable()
    key(27);stable()
    assert not content()
    typing('Documents');stable()
    click(shelf,anchor[2]-body[0]+px(102),(anchor[3]+anchor[1])//2-body[1])
    time.sleep(.13)
    print("clear",repr(content()),"focus",gui().focus==edit,flush=True)
    assert not content()
    stable()
    typing('cswd');stable()
    for hz in [60,120,144]:
        start=time.perf_counter()
        for n in range(2*hz):
            u.SendMessageW(edit,0x20A,((-12 if (n//(hz//2))%2==0 else 12)&65535)<<16,0)
            time.sleep(max(0,start+(n+1)/hz-time.perf_counter()))
        time.sleep(.5);stable()
    print('PASS 60,120,144 Hz simulated wheel input')
    key(27);stable()
    typing('Doc');stable()
    u.SendMessageW(edit,0xb1,0,-1)
    typing('Photos');stable()
    assert content()=='Photos',content()
    u.SendMessageW(edit,0xb1,0,-1)
    typing('放大镜和长关键词' * 5);stable()
    assert len(content())==len("放大镜和长关键词")*5,content()
    key(27);key(27);time.sleep(.65)
    assert not u.IsWindowVisible(edit) and rect(shelf)==(a,b,r,t)
    print('PASS search focus, typing, no-match Enter, delete, keyboard selection, clear and collapse')
finally:
    if valid(main): u.PostMessageW(main,0x111,900,0)
    if k.WaitForSingleObject(pi.process,5000)!=0:k.TerminateProcess(pi.process,5);k.WaitForSingleObject(pi.process,2000)
    k.CloseHandle(pi.thread);k.CloseHandle(pi.process)
    u.SetThreadDesktop(previous)
    u.CloseDesktop(desk)

# Real local media, simulated passage of time while the worker is paused.
# The worker itself fails the probe if the decoder never wakes up.
for backend,asset in [('gif','startrail.gif'),('native','motion.mp4'),('qt','motion.mp4')]:
    report=folder/(backend+'.json')
    args=[exe,'--worker','--path',str(root/'assets'/asset),
          '--report',str(report),'--data-dir',str(folder/backend)]
    if backend=='qt':
        args.append('--qt-media')
    start=c.create_unicode_buffer(subprocess.list2cmdline(args))
    env=os.environ.copy()
    env['LIGHTBLOCK_MEDIA_SLEEP_PROBE']='1'
    block=c.create_unicode_buffer(''.join(k+'='+v+'\0' for k,v in sorted(env.items(),key=lambda x:x[0].upper()))+'\0')
    name='LightBlockDecodeCheck'+str(os.getpid())+backend
    private=u.CreateDesktopW(name,None,None,0,0x01ff,None)
    assert private
    si.desktop=name
    info=PI()
    try:
        assert k.CreateProcessW(exe,start,None,None,False,0x400,block,str(root),c.byref(si),c.byref(info)),c.get_last_error()
        if k.WaitForSingleObject(info.process,25000)!=0:
            k.TerminateProcess(info.process,5)
            k.WaitForSingleObject(info.process,3000)
            raise TimeoutError(backend)
        result=json.loads(report.read_text(encoding='utf-8-sig'))
        assert result['ready'] and result['error']==0,result
        assert result['image_changes' if backend=='gif' else 'video_frames']>1,result
        print('PASS decoder suspend + resume',backend,result,flush=True)
    finally:
        if info.thread:k.CloseHandle(info.thread)
        if info.process:k.CloseHandle(info.process)
        u.CloseDesktop(private)
