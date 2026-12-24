#pragma once
// Win32 window + Direct3D 11 + ImGui loop shared by the manager and the installer (after imgui/examples/example_win32_directx11).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h> // HDROP

#include <string>
#include <vector>

struct HostApp {
    const wchar_t* title;
    int width, height;  // at 100% scaling
    bool resizable;
    void (*init)(HWND); // after ImGui and the theme are set up
    void (*frame)();    // one frame, inside ImGui::NewFrame()/Render()
    void (*drop)(const std::vector<std::wstring>&) = nullptr; // WM_DROPFILES, when the app accepts files
    void (*shutdown)() = nullptr; // after the last frame, while the D3D device still exists (release textures)
    void (*device_lost)() = nullptr; // the graphics driver was reset: give back every D3D object; new ones come from host_device()
    bool (*link)(const std::wstring&) = nullptr; // text sent by host_send_link of a second start; true: show the window
    void (*background)() = nullptr;  // about once a second while minimized, when no frames are drawn; outside NewFrame()/Render()
};
// Initializes OLE/COM on the thread and runs until the window closes. Icon 1 of the exe is the window icon.
int run_host(HINSTANCE inst, const HostApp& app);
struct ID3D11Device* host_device(); // for app textures; valid between init and shutdown
// Text and layout size on top of Windows scaling (1 = normal). Safe to call mid-frame: applied before the next one.
void set_text_scale(float scale);
std::vector<std::wstring> dropped_paths(HDROP drop);
// System tray: the window hides and an icon stays by the clock (click or "Aç" brings it back, "Çıkış" closes the app).
// To a window of this same exe that is already open: gives it the text and brings it to the front. False when there is none.
bool host_send_link(const wchar_t* title, const std::wstring& text);
void host_to_tray();
void host_from_tray();
bool host_in_tray();
