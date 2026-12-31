#pragma once
#include <stdint.h>
#include <wchar.h>
// Plain values only: Qt/GCC and the native engine use independent C++ runtimes.
enum { LB_CAPTURE_UI_ABI=9 };
enum UiCaptureCommand {
    CaptureSelectTool=1,CaptureUndo,CaptureRedo,CapturePin,CaptureSave,CaptureCopy,
    CaptureClose,CaptureRecord,CaptureLongshot,CaptureReset,CaptureFull,CaptureSmart,CaptureOcr,
    CaptureRecall,CaptureLoupe,CaptureHelp,CaptureSpot,CaptureWatermark,CaptureJPEG,CaptureQuickSave,
    CaptureColor=100,CaptureWidth,CaptureRadius,CaptureFill,CaptureDash,CaptureFont,
    CaptureFontSize,CaptureBold,CaptureItalic,CaptureNumber,CaptureBlockSize,CaptureUnderline,
    CaptureCrop,CaptureCropApply,CaptureCropCancel,CaptureNumbering,CapturePath,CaptureTips,CaptureMarker,
    CaptureMultiply,CaptureOutline,CaptureBackground,CaptureEraseMode,CaptureClear,
    CaptureSolidMask,CaptureMagnifier,CaptureZoom,
    CaptureOutlineWidth,CaptureOutlineColor,CaptureBackColor,CaptureBackOpacity,CaptureBackRadius,CaptureBackPadding,
    CaptureEndPath,CaptureCancelPath,CaptureStepBack,CaptureLineTool,CaptureStyleDrag,CaptureNote,CapturePrivacyCopy
};
// Same physical shortcuts in the session and toolbar. No global registration.
struct CaptureKey { int key,tool; const wchar_t *zh,*en; };
inline constexpr CaptureKey capture_keys[]={
    {'V',0,L"选择",L"Select"},{'R',1,L"矩形",L"Rectangle"},{'O',2,L"椭圆",L"Ellipse"},
    {'L',3,L"直线",L"Line"},{'A',4,L"箭头",L"Arrow"},{'P',5,L"画笔",L"Pen"},
    {'H',6,L"高亮",L"Highlight"},{'T',7,L"文字",L"Text"},{'N',8,L"编号",L"Number"},
    {'M',9,L"马赛克",L"Mosaic"},{'E',11,L"橡皮",L"Eraser"}
};
struct UiWatermark {
    int position,opacity,pixels,color,outline;
    wchar_t font[64];
    wchar_t text[65];
};
struct UiCaptureState {
    UiWatermark watermark;
    int spot_opacity,has_spot;
    int outline_width,outline_color,back_color,back_opacity,back_radius,back_padding;
    int path_count;
    int english,mode,tool,smart,can_undo,can_redo;
    int color,width,radius,filled,dashed,font_size,bold,italic,number,block_size;
    int left,top,right,bottom;
    wchar_t font[64];
    int underline;
    int cropping,loupe,recall;
    int numbering,path,tips,marker,multiply,outline,background,box_erase,solid_mask,zoom;
};
using UiCaptureCallback=void (*)(uintptr_t owner,int command,int value,wchar_t const* text,UiWatermark const* watermark);
struct UiPrivacyBox { int x,y,w,h; };
struct UiCaptureExports {
    uint32_t version,size;
    uintptr_t (*create)(uintptr_t owner,UiCaptureCallback,UiCaptureState const*);
    void (*update)(uintptr_t handle,UiCaptureState const*);
    void (*destroy)(uintptr_t handle);
    int (*owns_focus)(uintptr_t handle,uintptr_t focus);
    int (*tests)(wchar_t const* directory);
    int (*shift_tool)(uintptr_t handle,int key);
    int (*pin_menu)(uintptr_t owner,int flags,int physical_x,int physical_y);
    int (*review_copy)(uintptr_t bitmap,int english,UiPrivacyBox*,int capacity);
};
using GetCaptureUiExports=UiCaptureExports const* (*)();
