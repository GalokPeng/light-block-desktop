#pragma once
#include <windows.h>
#include <algorithm>
#include <array>
#include <string>
#include <sstream>
#include <iomanip>
namespace lb::capture {
struct Style {
    COLORREF color{RGB(247,91,86)};
    int opacity{50},watermark_position{},watermark_pixels{};
    int width{3},radius{},font_size{24},number{1},block_size{14};
    bool filled{},dashed{},bold{},italic{},underline{};
    int numbering{},path{},tips{2},marker{},zoom{2};
    int outline_width{2},outline_color{-1},back_color{-1},back_opacity{100},back_radius{5},back_padding{10};
    bool outline{},background{},box_erase{},multiply{},solid_mask{};
    std::wstring font{L"Segoe UI"};
    int text_margin() const {
        return std::max(background&&back_opacity?back_padding:0,outline?outline_width:0);
    }
    bool operator==(Style const&) const = default;
};
using Styles=std::array<Style,7>;
// Pure parser shared by the native tool and the Qt backup validator.
inline bool parse_styles(std::string_view bytes,Styles& styles){
    if(bytes.empty()||bytes.size()>8192||bytes.find(char(0))!=std::string_view::npos)return false;
    std::wstring text(bytes.size(),0);auto n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(bytes.size()),text.data(),int(text.size()));
    if(!n)return false;text.resize(n);std::wistringstream in(text);int version{};if(!(in>>version)||(version<1||version>3))return false;
    auto temp=styles;
    for(auto& st:temp){
        if(!(in>>st.color>>st.width>>st.radius>>st.font_size>>st.block_size>>st.filled>>st.dashed>>
            st.bold>>st.italic>>st.underline>>std::quoted(st.font)))return false;
        if(version>=2){
            if(!(in>>st.numbering>>st.path>>st.tips>>st.marker>>st.zoom>>st.outline>>st.background>>st.box_erase>>st.multiply>>st.solid_mask))return false;
            if(st.numbering<0||st.numbering>4||st.path<0||st.path>2||st.tips<0||st.tips>3||
               st.marker<0||st.marker>2||st.zoom<2||st.zoom>5)return false;
        }
        if(version>=3){
            if(!(in>>st.outline_width>>st.outline_color>>st.back_color>>st.back_opacity>>st.back_radius>>st.back_padding))return false;
            if(st.outline_width<1||st.outline_width>20||st.outline_color< -1||st.outline_color>0xffffff||
               st.back_color< -1||st.back_color>0xffffff||st.back_opacity<0||st.back_opacity>100||
               st.back_radius<0||st.back_radius>64||st.back_padding<0||st.back_padding>64)return false;
        }
        if(st.font.empty()||st.font.size()>63||st.width<1||st.width>160||st.radius<0||st.radius>80||
           st.font_size<8||st.font_size>160||st.block_size<6||st.block_size>64||st.color>0xffffff)return false;
    }
    in>>std::ws;if(!in.eof())return false;
    styles=std::move(temp);return true;
}
}
