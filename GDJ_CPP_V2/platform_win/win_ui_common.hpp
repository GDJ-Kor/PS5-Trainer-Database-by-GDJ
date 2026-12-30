#pragma once
// Windows Win32 다크모드 + GDI+ 라운드/그라데이션 모던 UI 공통 헬퍼
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shlobj.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <memory>
#include <string>
#include <vector>

#include "win_utils.hpp"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "dwmapi.lib")

namespace gdj::win {

inline void enable_dark_titlebar(HWND hwnd) {
    BOOL dark = TRUE;
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark)))) {
        DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));
    }
}

inline HFONT make_ui_font(int pt, bool bold = false, bool underline = false, const wchar_t* face = L"Malgun Gothic") {
    HDC hdc = GetDC(nullptr);
    int px = -MulDiv(pt, GetDeviceCaps(hdc, LOGPIXELSY), 72);
    ReleaseDC(nullptr, hdc);
    return CreateFontW(px, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, underline ? TRUE : FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

inline Gdiplus::Color to_gp_color(COLORREF c, BYTE a = 255) {
    return Gdiplus::Color(a, GetRValue(c), GetGValue(c), GetBValue(c));
}

inline void add_round_rect_path(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = r * 2.0f;
    if (d > w) d = w;
    if (d > h) d = h;
    if (d <= 0.5f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

inline void fill_round_rect(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, Gdiplus::Color fill, Gdiplus::Color border = Gdiplus::Color(0,0,0,0), float border_w = 1.0f) {
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::GraphicsPath path;
    add_round_rect_path(path, x, y, w, h, r);
    Gdiplus::SolidBrush br(fill);
    g.FillPath(&br, &path);
    if (border.GetAlpha() > 0) {
        Gdiplus::Pen pen(border, border_w);
        g.DrawPath(&pen, &path);
    }
}

inline void draw_ps5_led_bar(HDC hdc, int width, int y = 0, int height = 3) {
    Gdiplus::Graphics g(hdc);
    Gdiplus::LinearGradientBrush br(
        Gdiplus::Point(0, y),
        Gdiplus::Point(width > 0 ? width : 1, y),
        Gdiplus::Color(0, 47, 129, 247),
        Gdiplus::Color(0, 47, 129, 247)
    );
    Gdiplus::Color colors[5] = {
        Gdiplus::Color(0, 47, 129, 247),
        Gdiplus::Color(255, 47, 129, 247),
        Gdiplus::Color(255, 0, 212, 255),
        Gdiplus::Color(255, 47, 129, 247),
        Gdiplus::Color(0, 47, 129, 247)
    };
    Gdiplus::REAL pos[5] = { 0.0f, 0.22f, 0.5f, 0.78f, 1.0f };
    br.SetInterpolationColors(colors, pos, 5);
    g.FillRectangle(&br, 0, y, width, height);
}

struct DarkBtnStyle {
    COLORREF bg;
    COLORREF bg_hover;
    COLORREF bg_disabled;
    COLORREF fg;
    COLORREF border;
    HFONT font;
    bool gradient = false;
    COLORREF grad_end = RGB(0, 212, 255);
    float radius = 8.0f;
    bool dashed_border = false;
    COLORREF parent_bg = RGB(8, 12, 20);
};

inline void draw_dark_button(const DRAWITEMSTRUCT* dis, const DarkBtnStyle& st) {
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old_bmp = SelectObject(mem, bmp);

    HBRUSH pbr = CreateSolidBrush(st.parent_bg);
    RECT full = { 0, 0, w, h };
    FillRect(mem, &full, pbr);
    DeleteObject(pbr);

    {
        Gdiplus::Graphics g(mem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::GraphicsPath path;
        add_round_rect_path(path, 0.5f, 0.5f, static_cast<float>(w - 2), static_cast<float>(h - 2), st.radius);

        if (disabled) {
            Gdiplus::SolidBrush br(to_gp_color(st.bg_disabled));
            g.FillPath(&br, &path);
        } else if (st.gradient) {
            COLORREF c1 = pressed ? st.bg_hover : st.bg;
            COLORREF c2 = pressed ? st.bg : st.grad_end;
            Gdiplus::LinearGradientBrush br(
                Gdiplus::Point(0, 0),
                Gdiplus::Point(w > 0 ? w : 1, h > 0 ? h : 1),
                to_gp_color(c1),
                to_gp_color(c2)
            );
            g.FillPath(&br, &path);
        } else {
            COLORREF fill = pressed ? st.bg_hover : st.bg;
            Gdiplus::SolidBrush br(to_gp_color(fill));
            g.FillPath(&br, &path);
        }

        Gdiplus::Pen pen(disabled ? Gdiplus::Color(255, 48, 54, 61) : to_gp_color(st.border), st.dashed_border ? 1.5f : 1.0f);
        if (st.dashed_border) pen.SetDashStyle(Gdiplus::DashStyleDash);
        g.DrawPath(&pen, &path);
    }

    wchar_t text[256]{};
    GetWindowTextW(dis->hwndItem, text, 256);
    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, disabled ? RGB(139, 148, 158) : st.fg);
    HGDIOBJ old_f = SelectObject(mem, st.font);
    DrawTextW(mem, text, -1, &full, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(mem, old_f);

    BitBlt(hdc, rc.left, rc.top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old_bmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

inline std::string browse_folder_dialog(HWND owner, const std::wstring& title, const std::string& initial_dir) {
    std::string result;
    IFileOpenDialog* pfd = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pfd)))) {
        DWORD opts = 0;
        pfd->GetOptions(&opts);
        pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        pfd->SetTitle(title.c_str());
        if (!initial_dir.empty()) {
            IShellItem* psi = nullptr;
            std::wstring winit = utf8_to_wide(initial_dir);
            if (SUCCEEDED(SHCreateItemFromParsingName(winit.c_str(), nullptr, IID_PPV_ARGS(&psi)))) {
                pfd->SetFolder(psi);
                psi->Release();
            }
        }
        if (SUCCEEDED(pfd->Show(owner))) {
            IShellItem* psi_res = nullptr;
            if (SUCCEEDED(pfd->GetResult(&psi_res))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(psi_res->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    result = wide_to_utf8(path);
                    CoTaskMemFree(path);
                }
                psi_res->Release();
            }
        }
        pfd->Release();
    }
    return result;
}

inline std::vector<std::string> open_files_dialog(HWND owner, const std::wstring& title, const wchar_t* filter) {
    std::vector<std::string> out;
    std::vector<wchar_t> buf(65536, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf.data();
    ofn.nMaxFile = static_cast<DWORD>(buf.size());
    ofn.lpstrTitle = title.c_str();
    ofn.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        const wchar_t* p = buf.data();
        std::wstring dir = p;
        p += dir.size() + 1;
        if (*p == L'\0') {
            out.push_back(wide_to_utf8(dir));
        } else {
            while (*p != L'\0') {
                std::wstring fn = p;
                p += fn.size() + 1;
                out.push_back(wide_to_utf8(dir + L"\\" + fn));
            }
        }
    }
    return out;
}

inline HBITMAP decode_image_to_hbitmap(const std::vector<uint8_t>& bytes, int target_w, int target_h) {
    if (bytes.empty()) return nullptr;
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
    if (!hMem) return nullptr;
    void* ptr = GlobalLock(hMem);
    if (!ptr) { GlobalFree(hMem); return nullptr; }
    memcpy(ptr, bytes.data(), bytes.size());
    GlobalUnlock(hMem);

    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(hMem, TRUE, &stream))) {
        GlobalFree(hMem);
        return nullptr;
    }

    HBITMAP hbm = nullptr;
    {
        Gdiplus::Bitmap src(stream);
        if (src.GetLastStatus() == Gdiplus::Ok && src.GetWidth() > 0 && src.GetHeight() > 0) {
            Gdiplus::Bitmap dst(target_w, target_h, PixelFormat32bppPARGB);
            Gdiplus::Graphics g(&dst);
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

            // 라운드 코너(10px) 클리핑으로 모던한 게임 아이콘 스타일 적용
            Gdiplus::GraphicsPath clip_path;
            add_round_rect_path(clip_path, 0.0f, 0.0f, static_cast<float>(target_w), static_cast<float>(target_h), 10.0f);
            g.SetClip(&clip_path);

            UINT sw = src.GetWidth(), sh = src.GetHeight();
            double scale = (std::max)(static_cast<double>(target_w) / sw, static_cast<double>(target_h) / sh);
            double cw = target_w / scale, ch = target_h / scale;
            double sx = (sw - cw) * 0.5, sy = (sh - ch) * 0.5;
            g.DrawImage(&src,
                Gdiplus::RectF(0, 0, static_cast<Gdiplus::REAL>(target_w), static_cast<Gdiplus::REAL>(target_h)),
                static_cast<Gdiplus::REAL>(sx), static_cast<Gdiplus::REAL>(sy),
                static_cast<Gdiplus::REAL>(cw), static_cast<Gdiplus::REAL>(ch),
                Gdiplus::UnitPixel);
            dst.GetHBITMAP(Gdiplus::Color(0, 0, 0, 0), &hbm);
        }
    }
    stream->Release();
    return hbm;
}

inline std::string get_window_text_utf8(HWND hwnd) {
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return "";
    std::wstring w(len + 1, L'\0');
    GetWindowTextW(hwnd, w.data(), len + 1);
    w.resize(len);
    return wide_to_utf8(w);
}

inline void set_window_text_utf8(HWND hwnd, const std::string& s) {
    SetWindowTextW(hwnd, utf8_to_wide(s).c_str());
}

} // namespace gdj::win
