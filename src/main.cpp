// VOXEL Player: a plain black and white player for .voxel music (LX-VOXEL 0.65 container: albums without gaps,
// covers). One window: cover and track information on the left, the play list on the right, transport at the bottom.
#include "cover_decode.hpp"
#include "engine.hpp"
#include "install.hpp"
#include "strings.hpp"

#include <windowsx.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <cstdarg>
#include <climits>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace vp;

namespace {

// ---------------------------------------------------------------- colours (black and white only)
constexpr COLORREF BG = RGB(0, 0, 0), FG = RGB(255, 255, 255), TXT = RGB(205, 205, 205), DIM = RGB(150, 150, 150),
                   FAINT = RGB(95, 95, 95), LINE = RGB(36, 36, 36), TRACK = RGB(64, 64, 64), HOVER = RGB(18, 18, 18),
                   SEL = RGB(40, 40, 40);

constexpr UINT WM_COVER = WM_APP + 2;
constexpr wchar_t kClass[] = L"VOXELPlayerWindow";
constexpr ULONG_PTR CD_OPEN = 1, CD_ADD = 2;
WTA_OPTIONS kNoIcon{WTNCA_NODRAWICON | WTNCA_NOSYSMENU, WTNCA_NODRAWICON | WTNCA_NOSYSMENU};

enum Hit { H_NONE, H_OPEN, H_ADD, H_CLEAR, H_INSTALL, H_SEEK, H_PREV, H_PLAY, H_NEXT, H_REPEAT, H_VOLICON, H_VOL, H_ROW, H_SCROLL, H_LIST };

Engine E;
const Strings& T = strings();

struct Layout {
    int W = 0, H = 0, topH = 0, botTop = 0, rowH = 0;
    RECT bOpen{}, bAdd{}, bClear{}, bInstall{};
    RECT left{}, cover{}, info{};
    RECT list{}, head{}, body{};
    RECT seek{}, bPrev{}, bPlay{}, bNext{}, bRepeat{}, bVolIcon{}, vol{}, status{};
    int colNum = 0, colTitle = 0, colArtist = 0, colAlbum = 0, colLen = 0, colEnd = 0;   // x positions
} L;

struct Ui {
    HWND hwnd = nullptr;
    double s = 1.0;
    HFONT fTitle = nullptr, fText = nullptr, fBold = nullptr, fSmall = nullptr, fIcon = nullptr, fIconBig = nullptr;
    std::wstring iconFace;
    HDC mem = nullptr;
    HBITMAP bb = nullptr;
    uint32_t* bits = nullptr;
    int bw = 0, bh = 0;

    int hover = H_NONE, hoverRow = -1, pressed = H_NONE;
    ULONGLONG hoverSince = 0;  // when the pointer came to rest on `hover` (tool tips)
    bool tip = false;
    int drag = 0;              // 1 seek, 2 volume, 3 scroll bar
    double dragFrac = 0;
    int dragGrab = 0, dragScroll0 = 0;
    int sel = -1, scroll = 0;
    bool tracking = false;

    std::vector<ItemP> items;
    Engine::Status st;
    ItemP shown;

    Picture pic, scaled;
    int coverGen = 0;
    std::vector<uint8_t> coverBytes;
    std::wstring coverInfo, coverNote;

    std::wstring msg;
    ULONGLONG msgUntil = 0, lastOpen = 0;
    bool silent = false;
} U;

int S(double v) { return int(std::lround(v * U.s)); }

std::wstring mmss(uint64_t samples, uint32_t rate) {
    const uint64_t t = rate ? samples / rate : 0;
    wchar_t b[32];
    if (t >= 3600) swprintf(b, 32, L"%u:%02u:%02u", unsigned(t / 3600), unsigned(t / 60 % 60), unsigned(t % 60));
    else swprintf(b, 32, L"%u:%02u", unsigned(t / 60), unsigned(t % 60));
    return b;
}

void say(const std::wstring& m, int ms = 6000) { U.msg = m; U.msgUntil = GetTickCount64() + ULONGLONG(ms); InvalidateRect(U.hwnd, nullptr, FALSE); }

// ---------------------------------------------------------------- fonts
int CALLBACK font_found(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lp) { *reinterpret_cast<bool*>(lp) = true; return 0; }
bool font_exists(const wchar_t* face) {
    HDC dc = GetDC(nullptr);
    LOGFONTW lf{}; lf.lfCharSet = DEFAULT_CHARSET; wcsncpy(lf.lfFaceName, face, LF_FACESIZE - 1);
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, font_found, LPARAM(&found), 0);
    ReleaseDC(nullptr, dc);
    return found;
}
HFONT font(const wchar_t* face, double px, int weight) {
    return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH, face);
}
void make_fonts() {
    for (HFONT* f : {&U.fTitle, &U.fText, &U.fBold, &U.fSmall, &U.fIcon, &U.fIconBig}) if (*f) { DeleteObject(*f); *f = nullptr; }
    if (U.iconFace.empty()) U.iconFace = font_exists(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    U.fTitle = font(L"Segoe UI", 19, FW_SEMIBOLD);
    U.fText = font(L"Segoe UI", 14, FW_NORMAL);
    U.fBold = font(L"Segoe UI", 14, FW_SEMIBOLD);
    U.fSmall = font(L"Segoe UI", 12, FW_NORMAL);
    U.fIcon = font(U.iconFace.c_str(), 16, FW_NORMAL);
    U.fIconBig = font(U.iconFace.c_str(), 18, FW_NORMAL);
}

// ---------------------------------------------------------------- drawing helpers
void fill(const RECT& r, COLORREF c) { SetDCBrushColor(U.mem, c); FillRect(U.mem, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH))); }
void frame(const RECT& r, COLORREF c) { SetDCBrushColor(U.mem, c); FrameRect(U.mem, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH))); }
void text(const std::wstring& s, RECT r, HFONT f, COLORREF c, UINT fl = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    SelectObject(U.mem, f); SetTextColor(U.mem, c);
    DrawTextW(U.mem, s.c_str(), int(s.size()), &r, fl | DT_NOPREFIX | DT_END_ELLIPSIS);
}
int text_w(const std::wstring& s, HFONT f) {
    SelectObject(U.mem, f);
    SIZE sz{}; GetTextExtentPoint32W(U.mem, s.c_str(), int(s.size()), &sz);
    return sz.cx;
}
// anti-aliased disc straight into the back buffer
void disc(double cx, double cy, double r, COLORREF c) {
    GdiFlush();
    const int x0 = std::max(0, int(std::floor(cx - r - 1))), x1 = std::min(U.bw - 1, int(std::ceil(cx + r + 1)));
    const int y0 = std::max(0, int(std::floor(cy - r - 1))), y1 = std::min(U.bh - 1, int(std::ceil(cy + r + 1)));
    const double cr = GetRValue(c), cg = GetGValue(c), cb = GetBValue(c);
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
        const double a = std::clamp(r - std::hypot(x + 0.5 - cx, y + 0.5 - cy) + 0.5, 0.0, 1.0);
        if (a <= 0) continue;
        uint32_t& p = U.bits[size_t(y) * size_t(U.bw) + size_t(x)];
        const double pr = (p >> 16) & 255, pg = (p >> 8) & 255, pb = p & 255;
        p = uint32_t(std::lround(pr + (cr - pr) * a)) << 16 | uint32_t(std::lround(pg + (cg - pg) * a)) << 8 | uint32_t(std::lround(pb + (cb - pb) * a));
    }
}
void glyph(wchar_t g, const RECT& r, HFONT f, COLORREF c) { text(std::wstring(1, g), r, f, c, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
RECT rc(int l, int t, int r, int b) { return RECT{l, t, r, b}; }
bool in(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

// ---------------------------------------------------------------- layout
int content_h() { return int(U.items.size()) * L.rowH; }
int max_scroll() { return std::max(0, content_h() - int(L.body.bottom - L.body.top)); }

void layout(int W, int H) {
    L.W = W; L.H = H;
    L.topH = S(44); L.rowH = S(32);
    const int pad = S(20), botH = S(104);
    L.botTop = H - botH;
    // top bar: text buttons
    int x = pad - S(8);
    auto tb = [&](RECT& r, const wchar_t* s) { const int w = text_w(s, U.fText) + S(16); r = rc(x, S(8), x + w, L.topH - S(8)); x += w + S(4); };
    tb(L.bOpen, T.open); tb(L.bAdd, T.add); tb(L.bClear, T.clear);
    L.bInstall = RECT{};
    if (!install::running_installed()) {
        const int w = text_w(install::is_installed() ? T.update : T.install, U.fText) + S(28);
        L.bInstall = rc(W - pad - w, S(9), W - pad, L.topH - S(9));
    }
    // left pane: cover and text
    const int midTop = L.topH, midH = std::max(1, L.botTop - midTop);
    const int textH = S(140);   // title, artist, album, info line and a gap to the line above the transport
    int side = std::min(midH - pad - textH, int(W * 0.40) - 2 * pad);
    side = std::max(side, S(120));
    const int lw = side + 2 * pad;
    L.left = rc(0, midTop, lw, L.botTop);
    L.cover = rc(pad, midTop + pad, pad + side, midTop + pad + side);
    L.info = rc(pad, L.cover.bottom + S(14), lw - pad, L.botTop - S(8));
    // list
    L.list = rc(lw + 1, midTop, W, L.botTop);
    L.head = rc(L.list.left, midTop + S(8), W, midTop + S(8) + S(30));
    L.body = rc(L.list.left, L.head.bottom + 1, W, L.botTop - 1);
    const int lx = L.list.left + S(16), rx = W - S(22);
    L.colNum = lx; L.colTitle = lx + S(40); L.colEnd = rx; L.colLen = rx - S(56);
    const int rem = L.colLen - S(12) - L.colTitle;
    if (rem >= S(380)) { L.colArtist = L.colTitle + rem * 46 / 100; L.colAlbum = L.colTitle + rem * 74 / 100; }
    else if (rem >= S(230)) { L.colArtist = L.colTitle + rem * 60 / 100; L.colAlbum = 0; }
    else { L.colArtist = 0; L.colAlbum = 0; }
    U.scroll = std::clamp(U.scroll, 0, max_scroll());
    // bottom: seek bar, times, transport, volume
    const int by = L.botTop;
    L.seek = rc(pad, by + S(12), W - pad, by + S(32));
    const int cy = by + S(68), cx = W / 2;
    L.bPlay = rc(cx - S(24), cy - S(24), cx + S(24), cy + S(24));
    L.bPrev = rc(cx - S(84), cy - S(20), cx - S(44), cy + S(20));
    L.bNext = rc(cx + S(44), cy - S(20), cx + S(84), cy + S(20));
    L.bRepeat = rc(cx - S(144), cy - S(20), cx - S(104), cy + S(20));
    L.vol = rc(W - pad - S(110), cy - S(10), W - pad, cy + S(10));
    L.bVolIcon = rc(L.vol.left - S(40), cy - S(20), L.vol.left - S(6), cy + S(20));
    L.status = rc(pad, cy - S(14), L.bRepeat.left - S(16), cy + S(14));
}

// ---------------------------------------------------------------- tool tips
const wchar_t* tip_text(int id) {
    switch (id) {
    case H_OPEN: return L"Open files (replaces the list)  ·  Ctrl+O";
    case H_ADD: return L"Add files to the end of the list";
    case H_CLEAR: return L"Clear the list";
    case H_INSTALL:
        return install::is_installed() ? L"Replace the installed VOXEL Player with this version"
                                       : L"Install VOXEL Player and open .voxel files with a double-click";
    case H_PREV: return L"Previous  ·  Ctrl+←";
    case H_PLAY: return U.st.playing ? L"Pause  ·  Space" : L"Play  ·  Space";
    case H_NEXT: return L"Next  ·  Ctrl+→";
    case H_REPEAT: return U.st.repeat ? L"Repeat the list: on" : L"Repeat the list: off";
    case H_VOLICON: return E.volume() <= 0.001f ? L"Sound on" : L"Mute";
    }
    return nullptr;
}
RECT hit_rect(int id) {
    switch (id) {
    case H_OPEN: return L.bOpen;
    case H_ADD: return L.bAdd;
    case H_CLEAR: return L.bClear;
    case H_INSTALL: return L.bInstall;
    case H_PREV: return L.bPrev;
    case H_PLAY: return L.bPlay;
    case H_NEXT: return L.bNext;
    case H_REPEAT: return L.bRepeat;
    case H_VOLICON: return L.bVolIcon;
    }
    return RECT{};
}

// ---------------------------------------------------------------- cover
std::wstring comp_name(uint8_t c) {
    using namespace lxvoxel::container;
    if (c == COMP_LOSSLESS) return L"lossless";
    if (c == COMP_LOSSY) return L"lossy";
    return {};
}

struct CoverJob { int gen; Picture pic; std::wstring how, why; };

void show_item(const ItemP& it) {
    U.shown = it;
    std::wstring title = L"VOXEL Player";
    if (it) title = it->title + (it->artist.empty() ? L"" : L" – " + it->artist) + L" – VOXEL Player";
    SetWindowTextW(U.hwnd, title.c_str());
    U.coverInfo.clear();
    const Cover* best = nullptr;
    if (it) {
        const auto& covers = it->t().covers;
        for (const auto& c : covers) if (c.picture_type == 3) { best = &c; break; }
        if (!best && !covers.empty()) best = &covers.front();
        std::wstring line = std::to_wstring(it->t().info.bitrate / 1000) + L" kbit/s  ·  " + std::to_wstring(it->rate / 1000) + L" kHz";
        if (best) {
            line += L"  ·  JPEG XL";
            if (const std::wstring c = comp_name(best->compression); !c.empty()) line += L" " + c;
            if (best->width) line += L" " + std::to_wstring(best->width) + L"×" + std::to_wstring(best->height);
        }
        U.coverInfo = line;
    }
    if (!best) { ++U.coverGen; U.pic = {}; U.scaled = {}; U.coverBytes.clear(); U.coverNote.clear(); return; }
    if (best->data == U.coverBytes) return;   // same picture (next track of the album)
    U.coverBytes = best->data;
    const int gen = ++U.coverGen;
    U.pic = {}; U.scaled = {}; U.coverNote.clear();
    std::thread([c = *best, gen, h = U.hwnd] {
        auto* job = new CoverJob{gen, {}, {}, {}};
        decode_cover(c, job->pic, job->how, job->why);
        if (!PostMessageW(h, WM_COVER, 0, LPARAM(job))) delete job;
    }).detach();
}

void refresh(bool force = false) {
    const Engine::Status st = E.status();
    const bool changed = st.item != U.st.item || st.index != U.st.index || st.playing != U.st.playing || st.ended != U.st.ended;
    U.st = st;
    if (st.item != U.shown) show_item(st.item);
    if (force || changed || st.playing) InvalidateRect(U.hwnd, nullptr, FALSE);
}

// ---------------------------------------------------------------- paint
void paint(HDC dc) {
    RECT cr; GetClientRect(U.hwnd, &cr);
    const int W = cr.right, H = cr.bottom;
    if (!U.mem) U.mem = CreateCompatibleDC(dc);
    if (W != U.bw || H != U.bh || !U.bb) {
        if (U.bb) DeleteObject(U.bb);
        BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = std::max(1, W); bi.bmiHeader.biHeight = -std::max(1, H);
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* p = nullptr;
        U.bb = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
        U.bits = static_cast<uint32_t*>(p); U.bw = std::max(1, W); U.bh = std::max(1, H);
        SelectObject(U.mem, U.bb);
    }
    SetBkMode(U.mem, TRANSPARENT);
    layout(W, H);
    fill(cr, BG);
    const Engine::Status& st = U.st;

    // top bar
    auto tbtn = [&](const RECT& r, const wchar_t* s, int id) {
        if (U.hover == id) fill(r, HOVER);
        text(s, r, U.fText, U.hover == id ? FG : TXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    };
    tbtn(L.bOpen, T.open, H_OPEN); tbtn(L.bAdd, T.add, H_ADD); tbtn(L.bClear, T.clear, H_CLEAR);
    if (L.bInstall.right) {
        if (U.hover == H_INSTALL) fill(L.bInstall, FG);
        else frame(L.bInstall, FG);
        text(install::is_installed() ? T.update : T.install, L.bInstall, U.fText, U.hover == H_INSTALL ? BG : FG, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    fill(rc(0, L.topH, W, L.topH + 1), LINE);

    // left: cover and text
    {
        const RECT& c = L.cover;
        const int side = c.right - c.left;
        if (!U.pic.empty()) {
            const double k = std::min(double(side) / U.pic.w, double(side) / U.pic.h);
            const uint32_t dw = std::max(1u, uint32_t(std::lround(U.pic.w * k))), dh = std::max(1u, uint32_t(std::lround(U.pic.h * k)));
            if (U.scaled.w != dw || U.scaled.h != dh) scale_picture(U.pic, dw, dh, U.scaled);
            if (!U.scaled.empty()) {
                BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = LONG(U.scaled.w); bi.bmiHeader.biHeight = -LONG(U.scaled.h);
                bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
                SetDIBitsToDevice(U.mem, c.left + (side - int(dw)) / 2, c.top + (side - int(dh)) / 2, dw, dh, 0, 0, 0, dh, U.scaled.bgra.data(), &bi, DIB_RGB_COLORS);
            }
        } else {
            frame(c, LINE);
            if (!U.coverNote.empty()) text(U.coverNote, rc(c.left + S(12), c.top, c.right - S(12), c.bottom), U.fSmall, FAINT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (U.shown) {
            // the info line (kbit/s, kHz, cover) sits a few pixels above the grey line of the transport bar at
            // every window size; title, artist and album flow from the cover down and stop above it
            const RECT inf = rc(L.info.left, L.botTop - S(10) - S(20), L.info.right, L.botTop - S(10));
            const int limit = inf.top - S(2);
            RECT r = L.info;
            r.bottom = r.top + S(28); if (r.bottom <= limit) text(U.shown->title, r, U.fTitle, FG);
            r.top = r.bottom + S(2); r.bottom = r.top + S(22); if (r.bottom <= limit) text(U.shown->artist, r, U.fText, TXT);
            r.top = r.bottom; r.bottom = r.top + S(22); if (r.bottom <= limit) text(U.shown->album, r, U.fText, DIM);
            text(U.coverInfo, inf, U.fSmall, FAINT);
        }
    }
    fill(rc(L.left.right, L.topH + 1, L.left.right + 1, L.botTop), LINE);

    // list
    {
        const RECT& h = L.head;
        auto head = [&](int x0, int x1, const wchar_t* s, UINT al = DT_LEFT) { if (x0 && x1 > x0) text(s, rc(x0, h.top, x1 - S(12), h.bottom), U.fSmall, FAINT, al | DT_VCENTER | DT_SINGLELINE); };
        head(L.colNum, L.colTitle, L"#");
        head(L.colTitle, L.colArtist ? L.colArtist : L.colLen, T.col_title);
        if (L.colArtist) head(L.colArtist, L.colAlbum ? L.colAlbum : L.colLen, T.col_artist);
        if (L.colAlbum) head(L.colAlbum, L.colLen, T.col_album);
        text(T.col_length, rc(L.colLen, h.top, L.colEnd, h.bottom), U.fSmall, FAINT, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        fill(rc(L.list.left + S(16), h.bottom, W - S(16), h.bottom + 1), LINE);

        const RECT& b = L.body;
        if (U.items.empty()) {
            const int my = (b.top + b.bottom) / 2;
            text(T.empty_1, rc(b.left, my - S(26), b.right, my), U.fText, DIM, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            text(T.empty_2, rc(b.left + S(16), my, b.right - S(16), my + S(24)), U.fSmall, FAINT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        const int save = SaveDC(U.mem);
        IntersectClipRect(U.mem, b.left, b.top, b.right, b.bottom);
        const int first = U.scroll / L.rowH, last = std::min(int(U.items.size()), int((U.scroll + (b.bottom - b.top)) / L.rowH + 1));
        for (int i = first; i < last; ++i) {
            const ItemP& it = U.items[size_t(i)];
            const int y = b.top + i * L.rowH - U.scroll;
            const RECT row = rc(L.list.left + S(8), y, W - S(12), y + L.rowH);
            const bool playing = i == st.index;
            if (i == U.sel) fill(row, SEL);
            else if (U.hover == H_ROW && U.hoverRow == i) fill(row, HOVER);
            const COLORREF c1 = playing ? FG : TXT, c2 = playing ? FG : DIM;
            HFONT f = playing ? U.fBold : U.fText;
            if (playing) glyph(st.playing ? L'' : L'', rc(L.colNum - S(4), y, L.colTitle - S(12), y + L.rowH), U.fIcon, FG);
            else text(it->number, rc(L.colNum, y, L.colTitle - S(8), y + L.rowH), U.fText, FAINT);
            const std::wstring title = it->error.empty() ? it->title : it->title + L"  (" + it->error + L")";
            text(title, rc(L.colTitle, y, (L.colArtist ? L.colArtist : L.colLen) - S(12), y + L.rowH), f, it->error.empty() ? c1 : FAINT);
            if (L.colArtist) text(it->artist, rc(L.colArtist, y, (L.colAlbum ? L.colAlbum : L.colLen) - S(12), y + L.rowH), U.fText, c2);
            if (L.colAlbum) text(it->album, rc(L.colAlbum, y, L.colLen - S(12), y + L.rowH), U.fText, c2);
            text(mmss(it->samples, it->rate), rc(L.colLen, y, L.colEnd, y + L.rowH), U.fText, c2, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        RestoreDC(U.mem, save);
        // scroll bar
        const int ch = content_h(), bh = b.bottom - b.top;
        if (ch > bh && bh > 0) {
            const int th = std::max(S(24), bh * bh / ch), ty = b.top + int(int64_t(bh - th) * U.scroll / std::max(1, max_scroll()));
            fill(rc(W - S(8), ty, W - S(5), ty + th), U.drag == 3 || U.hover == H_SCROLL ? DIM : TRACK);
        }
    }
    fill(rc(0, L.botTop, W, L.botTop + 1), LINE);

    // seek bar
    {
        const RECT& s = L.seek;
        const int y = (s.top + s.bottom) / 2;
        double frac = st.total ? double(st.pos) / double(st.total) : 0.0;
        if (U.drag == 1) frac = U.dragFrac;
        const int x = s.left + int(std::lround((s.right - s.left) * std::clamp(frac, 0.0, 1.0)));
        fill(rc(s.left, y - 1, s.right, y + 2), TRACK);
        fill(rc(s.left, y - 1, x, y + 2), FG);
        if (st.item && (U.hover == H_SEEK || U.drag == 1)) disc(x, y + 0.5, S(6), FG);
        const uint32_t rate = st.item ? st.item->rate : 48000;
        const uint64_t shown_pos = U.drag == 1 ? uint64_t(U.dragFrac * double(st.total)) : st.pos;
        if (st.item) {
            text(mmss(shown_pos, rate), rc(s.left, s.bottom, s.left + S(120), s.bottom + S(18)), U.fSmall, DIM);
            text(mmss(st.total, rate), rc(s.right - S(120), s.bottom, s.right, s.bottom + S(18)), U.fSmall, DIM, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }
    // transport
    {
        const int cx = (L.bPlay.left + L.bPlay.right) / 2, cy = (L.bPlay.top + L.bPlay.bottom) / 2;
        disc(cx, cy, S(U.hover == H_PLAY ? 23 : 22), FG);
        RECT pr = L.bPlay;
        if (!st.playing) OffsetRect(&pr, S(1), 0);   // the triangle looks centred a pixel to the right
        glyph(st.playing ? L'' : L'', pr, U.fIconBig, BG);
        glyph(L'', L.bPrev, U.fIcon, U.hover == H_PREV ? FG : TXT);
        glyph(L'', L.bNext, U.fIcon, U.hover == H_NEXT ? FG : TXT);
        glyph(L'', L.bRepeat, U.fIcon, st.repeat ? FG : (U.hover == H_REPEAT ? DIM : FAINT));
        if (st.repeat) disc((L.bRepeat.left + L.bRepeat.right) / 2.0, L.bRepeat.bottom - S(4), S(2), FG);
        // volume
        const float v = E.volume();
        glyph(v <= 0.001f ? L'' : L'', L.bVolIcon, U.fIcon, U.hover == H_VOLICON ? FG : TXT);
        const RECT& vr = L.vol;
        const int y = (vr.top + vr.bottom) / 2, x = vr.left + int(std::lround((vr.right - vr.left) * v));
        fill(rc(vr.left, y - 1, vr.right, y + 2), TRACK);
        fill(rc(vr.left, y - 1, x, y + 2), FG);
        disc(x, y + 0.5, S(U.hover == H_VOL || U.drag == 2 ? 6 : 5), FG);
        // status line
        std::wstring s;
        if (GetTickCount64() < U.msgUntil) s = U.msg;
        else if (st.waiting) s = T.decoding;
        if (!s.empty()) text(s, L.status, U.fSmall, DIM);
    }
    // tool tip of the button under the pointer
    if (const wchar_t* t = U.tip ? tip_text(U.hover) : nullptr) {
        const RECT r = hit_rect(U.hover);
        const int tw = text_w(t, U.fSmall) + S(16), th = S(24);
        int x = (r.left + r.right) / 2 - tw / 2;
        x = std::clamp(x, S(8), std::max(S(8), W - S(8) - tw));
        const int y = r.top < H / 2 ? r.bottom + S(6) : r.top - S(6) - th;
        const RECT box = rc(x, y, x + tw, y + th);
        fill(box, BG);
        frame(box, FAINT);
        text(t, box, U.fSmall, TXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    BitBlt(dc, 0, 0, W, H, U.mem, 0, 0, SRCCOPY);
}

// ---------------------------------------------------------------- input
int hit(int x, int y, int* row = nullptr) {
    if (in(L.bOpen, x, y)) return H_OPEN;
    if (in(L.bAdd, x, y)) return H_ADD;
    if (in(L.bClear, x, y)) return H_CLEAR;
    if (L.bInstall.right && in(L.bInstall, x, y)) return H_INSTALL;
    if (in(L.seek, x, y)) return H_SEEK;
    if (in(L.bPlay, x, y)) return H_PLAY;
    if (in(L.bPrev, x, y)) return H_PREV;
    if (in(L.bNext, x, y)) return H_NEXT;
    if (in(L.bRepeat, x, y)) return H_REPEAT;
    if (in(L.bVolIcon, x, y)) return H_VOLICON;
    RECT vh = L.vol; InflateRect(&vh, S(6), S(6));
    if (in(vh, x, y)) return H_VOL;
    if (in(L.body, x, y)) {
        if (x >= L.W - S(14) && content_h() > L.body.bottom - L.body.top) return H_SCROLL;
        const int r = (y - L.body.top + U.scroll) / L.rowH;
        if (r >= 0 && r < int(U.items.size())) { if (row) *row = r; return H_ROW; }
        return H_LIST;
    }
    return H_NONE;
}

void set_scroll(int v) { const int n = std::clamp(v, 0, max_scroll()); if (n != U.scroll) { U.scroll = n; InvalidateRect(U.hwnd, nullptr, FALSE); } }
void ensure_visible(int i) {
    if (i < 0) return;
    const int y = i * L.rowH, bh = L.body.bottom - L.body.top;
    if (y < U.scroll) set_scroll(y);
    else if (y + L.rowH > U.scroll + bh) set_scroll(y + L.rowH - bh);
}

void reload_items() {
    U.items = E.items();
    if (U.sel >= int(U.items.size())) U.sel = int(U.items.size()) - 1;
    U.scroll = std::clamp(U.scroll, 0, max_scroll());
}

// files and folders (recursively: *.voxel) to play-list items
void collect(const std::wstring& p, std::vector<std::wstring>& out, int depth = 0) {
    const DWORD a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) { out.push_back(p); return; }
    if (depth > 8) return;
    std::vector<std::wstring> sub;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((p + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        const std::wstring full = p + L"\\" + n;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) sub.push_back(full);
        else if (n.size() > 6 && _wcsicmp(n.c_str() + n.size() - 6, L".voxel") == 0) out.push_back(full);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (const auto& d : sub) collect(d, out, depth + 1);
}

void open_paths(const std::vector<std::wstring>& paths, bool add) {
    std::vector<std::wstring> files;
    for (const auto& p : paths) collect(p, files);
    std::vector<ItemP> items;
    std::wstring bad;
    for (const auto& f : files) {
        std::wstring err;
        auto v = load_items(f, err);
        if (v.empty()) { if (bad.empty()) bad = T.unreadable + f.substr(f.find_last_of(L"\\/") + 1) + L" (" + err + L")"; continue; }
        items.insert(items.end(), v.begin(), v.end());
    }
    if (!bad.empty()) say(bad, 9000);
    if (items.empty()) return;
    if (add) {
        const bool idle = !E.status().item;
        const int first = int(E.items().size());
        E.append(std::move(items));
        if (idle) E.play(first);
    } else {
        E.replace(std::move(items), true);
        U.sel = -1; U.scroll = 0;
    }
    reload_items();
    refresh(true);
}

std::vector<std::wstring> pick_files(bool add) {
    std::vector<std::wstring> out;
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return out;
    const COMDLG_FILTERSPEC spec[] = {{T.filter_voxel, L"*.voxel"}, {T.filter_all, L"*.*"}};
    d->SetFileTypes(2, spec);
    d->SetTitle(add ? T.dlg_add : T.dlg_open);
    DWORD o = 0; d->GetOptions(&o); d->SetOptions(o | FOS_ALLOWMULTISELECT | FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM);
    if (SUCCEEDED(d->Show(U.hwnd))) {
        IShellItemArray* a = nullptr;
        if (SUCCEEDED(d->GetResults(&a))) {
            DWORD n = 0; a->GetCount(&n);
            for (DWORD i = 0; i < n; ++i) {
                IShellItem* it = nullptr; PWSTR p = nullptr;
                if (SUCCEEDED(a->GetItemAt(i, &it)) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out.emplace_back(p); CoTaskMemFree(p); }
                if (it) it->Release();
            }
            a->Release();
        }
    }
    d->Release();
    return out;
}

void do_install() {
    std::wstring msg;
    if (!install::install(msg)) { say(msg, 12000); return; }
    if (!install::default_is_ours()) { install::open_default_settings(); say(T.installed_choose, 15000); }
    else say(msg.empty() ? T.installed : msg, 10000);
}

void row_menu(int row, POINT scr) {
    HMENU m = CreatePopupMenu();
    if (row >= 0) {
        AppendMenuW(m, MF_STRING, 1, T.m_play);
        AppendMenuW(m, MF_STRING, 2, T.m_remove);
        AppendMenuW(m, MF_STRING, 3, T.m_show);
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(m, MF_STRING | (U.items.empty() ? MF_GRAYED : 0), 4, T.m_clear);
    if (!install::running_installed()) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); AppendMenuW(m, MF_STRING, 5, T.m_install); }
    const int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, scr.x, scr.y, 0, U.hwnd, nullptr);
    DestroyMenu(m);
    if (c == 1) E.play(row);
    else if (c == 2) { E.remove(row); reload_items(); }
    else if (c == 3 && row >= 0 && row < int(U.items.size())) {
        if (PIDLIST_ABSOLUTE p = ILCreateFromPathW(U.items[size_t(row)]->path.c_str())) { SHOpenFolderAndSelectItems(p, 0, nullptr, 0); ILFree(p); }
    }
    else if (c == 4) { E.clear(); U.sel = -1; reload_items(); }
    else if (c == 5) do_install();
    refresh(true);
}

void action(int id) {
    switch (id) {
    case H_OPEN: { auto f = pick_files(false); if (!f.empty()) open_paths(f, false); break; }
    case H_ADD: { auto f = pick_files(true); if (!f.empty()) open_paths(f, true); break; }
    case H_CLEAR: E.clear(); U.sel = -1; reload_items(); break;
    case H_INSTALL: do_install(); break;
    case H_PLAY: E.toggle(); break;
    case H_PREV: E.prev(); break;
    case H_NEXT: E.next(); break;
    case H_REPEAT: E.set_repeat(!U.st.repeat); say(!U.st.repeat ? T.repeat_on : T.repeat_off, 2000); break;
    case H_VOLICON: {
        static float before = 0.8f;
        const float v = E.volume();
        if (v > 0.001f) { before = v; E.set_volume(0); } else E.set_volume(before > 0.001f ? before : 0.8f);
        break;
    }
    }
    refresh(true);
}

void volume_at(int x) { E.set_volume(float(std::clamp(double(x - L.vol.left) / double(L.vol.right - L.vol.left), 0.0, 1.0))); InvalidateRect(U.hwnd, nullptr, FALSE); }
double seek_frac(int x) { return std::clamp(double(x - L.seek.left) / double(L.seek.right - L.seek.left), 0.0, 1.0); }
void scroll_at(int y) {
    const int bh = L.body.bottom - L.body.top, ch = content_h();
    if (ch <= bh) return;
    const int th = std::max(S(24), bh * bh / ch);
    set_scroll(U.dragScroll0 + int(int64_t(y - U.dragGrab) * max_scroll() / std::max(1, bh - th)));
}

void key(WPARAM k) {
    const bool ctrl = GetKeyState(VK_CONTROL) < 0;
    const int n = int(U.items.size());
    switch (k) {
    case VK_SPACE: E.toggle(); break;
    case VK_LEFT: case VK_RIGHT:
        if (ctrl) { if (k == VK_LEFT) E.prev(); else E.next(); }
        else if (U.st.item) {
            const int64_t d = int64_t(U.st.item->rate) * 5 * (k == VK_LEFT ? -1 : 1);
            E.seek(uint64_t(std::max<int64_t>(0, int64_t(U.st.pos) + d)));
        }
        break;
    case VK_UP: case VK_DOWN:
        if (n) { U.sel = std::clamp((U.sel < 0 ? (U.st.index >= 0 ? U.st.index : 0) : U.sel) + (k == VK_UP ? -1 : 1), 0, n - 1); ensure_visible(U.sel); }
        break;
    case VK_HOME: if (n) { U.sel = 0; ensure_visible(0); } break;
    case VK_END: if (n) { U.sel = n - 1; ensure_visible(n - 1); } break;
    case VK_RETURN: if (U.sel >= 0) E.play(U.sel); break;
    case VK_DELETE: if (U.sel >= 0) { E.remove(U.sel); reload_items(); } break;
    case 'O': if (ctrl) action(H_OPEN); break;
    }
    refresh(true);
}

void media(int cmd) {
    if (cmd == APPCOMMAND_MEDIA_PLAY_PAUSE || cmd == APPCOMMAND_MEDIA_PLAY || cmd == APPCOMMAND_MEDIA_PAUSE) E.toggle();
    else if (cmd == APPCOMMAND_MEDIA_NEXTTRACK) E.next();
    else if (cmd == APPCOMMAND_MEDIA_PREVIOUSTRACK) E.prev();
    else if (cmd == APPCOMMAND_MEDIA_STOP) { if (U.st.playing) E.toggle(); }
    refresh(true);
}

void receive(ULONG_PTR kind, const wchar_t* p, size_t n) {
    std::vector<std::wstring> paths;
    std::wstring cur;
    for (size_t i = 0; i < n; ++i) { if (p[i] == L'\n') { if (!cur.empty()) paths.push_back(cur); cur.clear(); } else cur += p[i]; }
    if (!cur.empty()) paths.push_back(cur);
    if (IsIconic(U.hwnd)) ShowWindow(U.hwnd, SW_RESTORE);
    SetForegroundWindow(U.hwnd);
    if (paths.empty()) return;
    // Explorer starts one process per selected file: what arrives within 1.5 s belongs to the same "open"
    const ULONGLONG now = GetTickCount64();
    const bool add = kind == CD_ADD || now - U.lastOpen < 1500;
    if (kind == CD_OPEN) U.lastOpen = now;
    open_paths(paths, add);
}

void dark_menus() {
    // uxtheme ordinal 135 (SetPreferredAppMode) and 136 (FlushMenuThemes): dark context menus, if available
    if (HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        using SetMode = int(WINAPI*)(int);
        using Flush = void(WINAPI*)();
        auto set = reinterpret_cast<SetMode>(reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(135))));
        auto flush = reinterpret_cast<Flush>(reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(136))));
        if (set) set(2);
        if (flush) flush();
    }
}

void dark_title(HWND h) {
    const BOOL on = TRUE;
    DwmSetWindowAttribute(h, 20, &on, sizeof on);                 // DWMWA_USE_IMMERSIVE_DARK_MODE
    const COLORREF cap = BG, txt = FG, border = LINE;
    DwmSetWindowAttribute(h, 35, &cap, sizeof cap);               // DWMWA_CAPTION_COLOR (Windows 11)
    DwmSetWindowAttribute(h, 36, &txt, sizeof txt);               // DWMWA_TEXT_COLOR
    DwmSetWindowAttribute(h, 34, &border, sizeof border);         // DWMWA_BORDER_COLOR
}

LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_CREATE: {
        U.hwnd = h;
        U.s = GetDpiForWindow(h) / 96.0;
        make_fonts();
        dark_title(h);
        SetWindowThemeAttribute(h, WTA_NONCLIENT, &kNoIcon, sizeof kNoIcon);   // no icon in the title bar
        DragAcceptFiles(h, TRUE);
        RegisterHotKey(h, 1, MOD_NOREPEAT, VK_MEDIA_PLAY_PAUSE);
        RegisterHotKey(h, 2, MOD_NOREPEAT, VK_MEDIA_NEXT_TRACK);
        RegisterHotKey(h, 3, MOD_NOREPEAT, VK_MEDIA_PREV_TRACK);
        SetTimer(h, 1, 100, nullptr);
        return 0;
    }
    case WM_ENGINE: reload_items(); refresh(true); return 0;
    case WM_COVER: {
        auto* job = reinterpret_cast<CoverJob*>(lp);
        if (job->gen == U.coverGen) {
            U.pic = std::move(job->pic); U.scaled = {};
            U.coverNote = U.pic.empty() ? (job->why == L"jxl" ? T.no_cover_jxl : T.no_cover) : L"";
            InvalidateRect(h, nullptr, FALSE);
        }
        delete job;
        return 0;
    }
    case WM_TIMER:
        if (!U.tip && tip_text(U.hover) && GetTickCount64() >= U.hoverSince + 500) { U.tip = true; InvalidateRect(h, nullptr, FALSE); }
        refresh();
        return 0;
    case WM_HOTKEY:
        media(wp == 1 ? APPCOMMAND_MEDIA_PLAY_PAUSE : wp == 2 ? APPCOMMAND_MEDIA_NEXTTRACK : APPCOMMAND_MEDIA_PREVIOUSTRACK);
        return 0;
    case WM_APPCOMMAND: {
        const int c = GET_APPCOMMAND_LPARAM(lp);
        if (c == APPCOMMAND_MEDIA_PLAY_PAUSE || c == APPCOMMAND_MEDIA_PLAY || c == APPCOMMAND_MEDIA_PAUSE || c == APPCOMMAND_MEDIA_NEXTTRACK ||
            c == APPCOMMAND_MEDIA_PREVIOUSTRACK || c == APPCOMMAND_MEDIA_STOP) { media(c); return TRUE; }
        break;
    }
    case WM_COPYDATA: {
        const auto* cd = reinterpret_cast<const COPYDATASTRUCT*>(lp);
        receive(cd->dwData, static_cast<const wchar_t*>(cd->lpData), cd->cbData / sizeof(wchar_t));
        return TRUE;
    }
    case WM_DROPFILES: {
        HDROP d = reinterpret_cast<HDROP>(wp);
        std::vector<std::wstring> paths;
        const UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i) {
            const UINT len = DragQueryFileW(d, i, nullptr, 0);
            std::wstring p(len, L'\0'); DragQueryFileW(d, i, p.data(), len + 1);
            paths.push_back(p);
        }
        DragFinish(d);
        open_paths(paths, true);
        return 0;
    }
    case WM_KEYDOWN: key(wp); return 0;
    case WM_MOUSEMOVE: {
        const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (!U.tracking) { TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0}; TrackMouseEvent(&t); U.tracking = true; }
        if (U.drag == 1) { U.dragFrac = seek_frac(x); InvalidateRect(h, nullptr, FALSE); return 0; }
        if (U.drag == 2) { volume_at(x); return 0; }
        if (U.drag == 3) { scroll_at(y); return 0; }
        int row = -1;
        const int ht = hit(x, y, &row);
        if (ht != U.hover || row != U.hoverRow) {
            if (ht != U.hover) { U.hoverSince = GetTickCount64(); U.tip = false; }
            U.hover = ht; U.hoverRow = row;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE: U.tracking = false; U.hover = H_NONE; U.hoverRow = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            const bool hand = U.hover != H_NONE && U.hover != H_ROW && U.hover != H_LIST;
            SetCursor(LoadCursor(nullptr, hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: {
        SetFocus(h);
        U.tip = false; U.hoverSince = ULLONG_MAX / 2;   // a click hides the tip until the pointer moves on
        const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        int row = -1;
        const int ht = hit(x, y, &row);
        U.pressed = ht;
        if (ht == H_SEEK && U.st.item) { U.drag = 1; U.dragFrac = seek_frac(x); SetCapture(h); }
        else if (ht == H_VOL) { U.drag = 2; volume_at(x); SetCapture(h); }
        else if (ht == H_SCROLL) { U.drag = 3; U.dragGrab = y; U.dragScroll0 = U.scroll; SetCapture(h); }
        else if (ht == H_ROW) U.sel = row;
        else if (ht == H_LIST) U.sel = -1;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        const int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (U.drag) {
            if (U.drag == 1 && U.st.item) E.seek(uint64_t(seek_frac(x) * double(U.st.total)));
            U.drag = 0; ReleaseCapture(); refresh(true);
            return 0;
        }
        const int ht = hit(x, y);
        if (ht == U.pressed && ht != H_ROW && ht != H_LIST && ht != H_NONE) action(ht);
        U.pressed = H_NONE;
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        int row = -1;
        const int ht = hit(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), &row);
        if (ht == H_ROW) { E.play(row); refresh(true); }
        else if (ht == H_LIST && U.items.empty()) action(H_OPEN);
        else if (ht == H_PLAY || ht == H_PREV || ht == H_NEXT) action(ht);
        return 0;
    }
    case WM_RBUTTONUP: {
        int row = -1;
        const int ht = hit(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), &row);
        if (ht == H_ROW || ht == H_LIST) {
            if (ht == H_ROW) U.sel = row;
            InvalidateRect(h, nullptr, FALSE);
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; ClientToScreen(h, &p);
            row_menu(ht == H_ROW ? row : -1, p);
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; ScreenToClient(h, &p);
        const int d = GET_WHEEL_DELTA_WPARAM(wp);
        RECT vz = L.vol; vz.left = L.bVolIcon.left; InflateRect(&vz, S(6), S(10));
        if (in(vz, p.x, p.y)) { E.set_volume(E.volume() + (d > 0 ? 0.05f : -0.05f)); InvalidateRect(h, nullptr, FALSE); }
        else set_scroll(U.scroll - d * 3 * L.rowH / WHEEL_DELTA);
        return 0;
    }
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
        mm->ptMinTrackSize.x = S(620); mm->ptMinTrackSize.y = S(420);
        return 0;
    }
    case WM_DPICHANGED: {
        U.s = HIWORD(wp) / 96.0;
        make_fonts();
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        U.scaled = {};
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_SIZE: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); paint(dc); EndPaint(h, &ps); return 0; }
    case WM_CLOSE:
        if (!U.silent) {
            install::write_setting(L"Volume", unsigned(std::lround(E.volume() * 1000)));
            install::write_setting(L"Repeat", U.st.repeat ? 1u : 0u);
        }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------- start
bool forward_to_running(const std::vector<std::wstring>& files, bool add) {
    HWND other = nullptr;
    for (int i = 0; i < 40 && !other; ++i) { other = FindWindowW(kClass, nullptr); if (!other) Sleep(50); }
    if (!other) return false;
    std::wstring payload;
    for (const auto& f : files) {
        wchar_t full[32768];
        const DWORD n = GetFullPathNameW(f.c_str(), 32768, full, nullptr);
        payload += (n ? std::wstring(full, n) : f) + L"\n";
    }
    COPYDATASTRUCT cd{add ? CD_ADD : CD_OPEN, DWORD(payload.size() * sizeof(wchar_t)), payload.data()};
    DWORD pid = 0; GetWindowThreadProcessId(other, &pid);
    AllowSetForegroundWindow(pid);
    DWORD_PTR r = 0;
    SendMessageTimeoutW(other, WM_COPYDATA, 0, LPARAM(&cd), SMTO_ABORTIFHUNG, 5000, &r);
    return true;
}

// Messages of the command-line modes: to the inherited stderr (pipe or file), else to the console that started us.
HANDLE g_err = nullptr;
void attach_console() {
    g_err = GetStdHandle(STD_ERROR_HANDLE);
    if (!g_err || g_err == INVALID_HANDLE_VALUE || GetFileType(g_err) == FILE_TYPE_UNKNOWN) {
        g_err = nullptr;
        if (AttachConsole(ATTACH_PARENT_PROCESS))
            g_err = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    }
}
void eprint(const wchar_t* fmt, ...) {
    if (!g_err || g_err == INVALID_HANDLE_VALUE) return;
    wchar_t buf[2048];
    va_list ap; va_start(ap, fmt); vswprintf(buf, 2048, fmt, ap); va_end(ap);
    const std::string u = narrow(buf);
    DWORD w = 0; WriteFile(g_err, u.data(), DWORD(u.size()), &w, nullptr);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int show) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::vector<std::wstring> files;
    bool add = false, do_inst = false, do_uninst = false, quiet = false, silent = false, covers = false;
    std::wstring pcm, test_root;
    double start_at = -1;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--add") add = true;
        else if (a == L"--install") do_inst = true;
        else if (a == L"--uninstall") do_uninst = true;
        else if (a == L"--quiet") quiet = true;
        else if (a == L"--silent") silent = true;                       // test aid: plays without sound
        else if (a == L"--seek" && i + 1 < argc) start_at = _wtof(argv[++i]);   // test aid: start position in seconds
        else if (a == L"--pcm-out" && i + 1 < argc) pcm = argv[++i];    // test aid: samples to a file or "-"
        else if (a == L"--covers") covers = true;
        else if (a == L"--test-root" && i + 1 < argc) test_root = argv[++i];
        else if (!a.empty() && a[0] == L'-' && a.size() > 1) {}
        else files.push_back(a);
    }
    LocalFree(argv);
    if (!test_root.empty()) install::set_test_root(test_root);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    if (do_inst || do_uninst) {
        std::wstring msg;
        bool ok;
        if (do_uninst && !quiet && MessageBoxW(nullptr, T.uninstall_q, L"VOXEL Player", MB_YESNO | MB_ICONQUESTION) != IDYES) return 1;
        ok = do_inst ? install::install(msg) : install::uninstall(msg);
        if (do_inst && ok && msg.empty()) msg = T.installed;
        if (quiet) { attach_console(); eprint(L"%ls\n", msg.c_str()); }
        else MessageBoxW(nullptr, msg.c_str(), L"VOXEL Player", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONWARNING));
        if (do_inst && ok && !quiet && !install::default_is_ours()) install::open_default_settings();
        return ok ? 0 : 1;
    }

    if (covers) {   // test aid: decodes every cover and prints decoder, size, time and a pixel checksum
        attach_console();
        for (const auto& f : files) {
            std::wstring e;
            for (const auto& it : load_items(f, e))
                for (const auto& c : it->t().covers) {
                    Picture p; std::wstring how, why;
                    LARGE_INTEGER t0, t1, fq; QueryPerformanceFrequency(&fq); QueryPerformanceCounter(&t0);
                    const bool ok = decode_cover(c, p, how, why);
                    QueryPerformanceCounter(&t1);
                    uint64_t h = 1469598103934665603ull;
                    for (uint8_t v : p.bgra) h = (h ^ v) * 1099511628211ull;
                    eprint(L"%ls: %ls %ls %ux%u %.2f ms %016llx%ls\n", it->title.c_str(), L"JPEG XL", how.c_str(), p.w, p.h,
                                  double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(fq.QuadPart), static_cast<unsigned long long>(h), ok ? L"" : L" FAILED");
                }
        }
        return 0;
    }
    if (!pcm.empty()) {   // test aid: no window, no sound card
        attach_console();
        std::vector<ItemP> items;
        for (const auto& f : files) { std::wstring e; auto v = load_items(f, e); if (v.empty()) eprint(L"%ls: %ls\n", f.c_str(), e.c_str()); items.insert(items.end(), v.begin(), v.end()); }
        HANDLE out = pcm == L"-" ? GetStdHandle(STD_OUTPUT_HANDLE)
                                 : CreateFileW(pcm.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (out == INVALID_HANDLE_VALUE || items.empty()) return 1;
        Engine e;
        e.replace(items, false);
        const uint64_t n = e.render(out);
        if (pcm != L"-") CloseHandle(out);
        eprint(L"%llu samples\n", static_cast<unsigned long long>(n));
        TerminateProcess(GetCurrentProcess(), 0);
    }

    // one window: a second start hands its files to the running player
    HANDLE single = CreateMutexW(nullptr, TRUE, test_root.empty() ? L"Local\\VOXELPlayer.single" : L"Local\\VOXELPlayer.single.test");
    if (GetLastError() == ERROR_ALREADY_EXISTS && forward_to_running(files, add)) return 0;
    (void)single;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    dark_menus();
    U.silent = silent;
    E.set_silent(silent);
    E.set_volume(float(install::read_setting(L"Volume", 800)) / 1000.0f);
    E.set_repeat(install::read_setting(L"Repeat", 0) != 0);

    WNDCLASSEXW wc{sizeof wc};
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    const UINT dpi = GetDpiForSystem();
    const int w = MulDiv(1000, int(dpi), 96), hgt = MulDiv(640, int(dpi), 96);
    HWND h = CreateWindowExW(0, kClass, L"VOXEL Player", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, w, hgt, nullptr, nullptr, hi, nullptr);
    if (!h) return 1;
    E.start(h);
    if (!files.empty()) {
        U.lastOpen = GetTickCount64();
        open_paths(files, add);
        if (start_at > 0) { if (const auto st = E.status(); st.item) E.seek(uint64_t(start_at * st.item->rate)); }
    }
    ShowWindow(h, show);
    UpdateWindow(h);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    E.stop();
    // decoders that are still winding down run on their own threads: end without waiting for them
    TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}
