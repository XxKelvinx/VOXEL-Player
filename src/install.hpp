// Installation for the current user (no administrator rights): copies the program to
// %LOCALAPPDATA%\Programs\VOXEL Player, registers it for .voxel files, adds a Start-menu entry and an entry under
// Settings > Apps so it can be removed like any other program.
#pragma once
#include <string>

namespace vp::install {

std::wstring self_path();
std::wstring install_dir();
std::wstring installed_exe();
bool is_installed();            // the installed program exists
bool running_installed();       // this process is the installed program

// Copy (unless this already is the installed program) and register. `msg` explains a failure.
bool install(std::wstring& msg);
// Remove registration, Start-menu entry and (after this process ends) the program folder.
bool uninstall(std::wstring& msg);

// True when Windows already opens .voxel with this player, or no other program was chosen.
bool default_is_ours();
// Opens Settings > Default apps on the page of this player.
void open_default_settings();

// Tests: registry under HKCU\Software\VOXELPlayerTest, files under `dir`.
void set_test_root(const std::wstring& dir);

// Persistent settings (HKCU\Software\VOXEL Player\Settings)
unsigned read_setting(const wchar_t* name, unsigned dflt);
void write_setting(const wchar_t* name, unsigned value);

} // namespace vp::install
