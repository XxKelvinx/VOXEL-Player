// Interface texts (English).
#pragma once
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>

namespace vp {

struct Strings {
    const wchar_t *open, *add, *clear, *install, *update;
    const wchar_t *col_title, *col_artist, *col_album, *col_length;
    const wchar_t *empty_1, *empty_2;
    const wchar_t *decoding, *no_cover_jxl, *no_cover;
    const wchar_t *m_play, *m_remove, *m_show, *m_clear, *m_install;
    const wchar_t *filter_voxel, *filter_all, *dlg_open, *dlg_add;
    const wchar_t *unreadable, *installed, *installed_choose, *repeat_on, *repeat_off;
    const wchar_t *uninstall_q;
};

inline const Strings& strings() {
    static const Strings en{
        L"Open", L"Add", L"Clear", L"Install", L"Update",
        L"Title", L"Artist", L"Album", L"Length",
        L"No tracks", L"Drop .voxel files here or click “Open”.",
        L"decoding …", L"JPEG XL is not supported", L"Cover not readable",
        L"Play", L"Remove from list", L"Show in Explorer", L"Clear list", L"Install and open .voxel files with it",
        L".voxel music", L"All files", L"Open", L"Add",
        L"Not readable: ", L"Installed. .voxel files now open with VOXEL Player.",
        L"Installed. In the window that opened, choose “VOXEL Player” for .voxel.", L"Repeat: on", L"Repeat: off",
        L"Remove VOXEL Player?"};
    return en;
}

} // namespace vp
