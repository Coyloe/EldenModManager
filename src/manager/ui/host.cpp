// Win32 + Direct3D 11 host for the ImGui UI (host.h).
#include "manager/lang.h"
#include "host.h"
#include "theme.h"

#include <algorithm>
#include <d3d11.h>
#include <dwmapi.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>
#include <ole2.h>
#include <shellapi.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

std::vector<std::wstring> dropped_paths(HDROP drop)
{
    std::vector<std::wstring> paths;
    const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < n; ++i) {
        std::wstring p(DragQueryFileW(drop, i, nullptr, 0), L'\0');
        DragQueryFileW(drop, i, p.data(), (UINT)p.size() + 1);
        paths.push_back(std::move(p));
    }
    return paths;
}

static const HostApp* g_app;
static ID3D11Device* g_device;

ID3D11Device* host_device()
{
    return g_device;
}
static ID3D11DeviceContext* g_context;
static IDXGISwapChain* g_swapchain;
static ID3D11RenderTargetView* g_rtv;
static UINT g_resize_w, g_resize_h;
static bool g_lost; // the graphics driver was reset or updated: everything on the old device is dead

static void create_rtv()
{
    ID3D11Texture2D* back = nullptr;
    if (SUCCEEDED(g_swapchain->GetBuffer(0, IID_PPV_ARGS(&back)))) {
        g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
        back->Release();
    }
    g_lost = g_lost || !g_rtv;
}

static void release_rtv()
{
    if (g_rtv) {
        g_rtv->Release();
        g_rtv = nullptr;
    }
}

static bool create_device(HWND hwnd)
{
    DXGI_SWAP_CHAIN_DESC sd {};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; // the modern path: on hybrid-GPU laptops the old blt copy left stray specks

    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL got;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
        D3D11_SDK_VERSION, &sd, &g_swapchain, &g_device, &got, &g_context);
    if (FAILED(hr) && hr != DXGI_ERROR_UNSUPPORTED) { // an older system without flip model
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
            D3D11_SDK_VERSION, &sd, &g_swapchain, &g_device, &got, &g_context);
    }
    if (hr == DXGI_ERROR_UNSUPPORTED) { // no usable GPU: software rasterizer
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2,
            D3D11_SDK_VERSION, &sd, &g_swapchain, &g_device, &got, &g_context);
    }
    if (FAILED(hr)) {
        return false;
    }
    create_rtv();
    return true;
}

static void destroy_device()
{
    release_rtv();
    if (g_context) { // the window takes a new swap chain only once the old one is really gone
        g_context->ClearState();
        g_context->Flush();
    }
    if (g_swapchain) g_swapchain->Release();
    if (g_context) g_context->Release();
    if (g_device) g_device->Release();
    g_swapchain = nullptr;
    g_context = nullptr;
    g_device = nullptr;
}

// A new device after the old one was lost; false while the driver is still coming back.
static bool replace_device(HWND hwnd)
{
    if (g_device) {
        if (g_app->device_lost) {
            g_app->device_lost();
        }
        ImGui_ImplDX11_Shutdown();
        destroy_device();
    }
    g_lost = false;
    if (!create_device(hwnd) || g_lost) {
        destroy_device();
        g_lost = true;
        return false;
    }
    ImGui_ImplDX11_Init(g_device, g_context);
    return true;
}

static bool g_sizing; // inside Windows' modal move/size loop, which blocks run_host's loop
static bool g_ready;  // ImGui and the app are set up: WM_PAINT may draw
static float g_scale = 1; // Windows DPI scaling
static float g_text_scale = 1, g_applied_text_scale = 1; // set_text_scale: asked for, and what fonts and style use

void set_text_scale(float scale)
{
    g_text_scale = scale;
}

// Below 90% of the opening size (grown with the text) the cards and the two panels get cramped.
static POINT min_window_size()
{
    RECT work {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0); // never larger than the screen
    const float s = 0.9f * g_scale * g_applied_text_scale;
    return { std::min((LONG)(g_app->width * s), work.right - work.left),
        std::min((LONG)(g_app->height * s), work.bottom - work.top) };
}

// Rebuilds style and fonts from scratch at the new size (never on top of the old one), between two frames.
static void apply_text_scale(HWND hwnd)
{
    g_applied_text_scale = g_text_scale;
    ImGui_ImplDX11_InvalidateDeviceObjects(); // drops the font texture; ImGui_ImplDX11_NewFrame uploads the new one
    ImGui::GetIO().Fonts->Clear();
    ui::apply_theme(g_scale * g_applied_text_scale);
    ui::load_fonts(g_scale * g_applied_text_scale);

    // A window now under the minimum grows to it, staying on its screen.
    MONITORINFO mon { sizeof(mon) };
    RECT r {};
    if (!g_app->resizable || IsZoomed(hwnd) || !GetWindowRect(hwnd, &r)
        || !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mon)) {
        return;
    }
    const POINT min = min_window_size();
    const LONG w = std::max(r.right - r.left, min.x), h = std::max(r.bottom - r.top, min.y);
    if (w != r.right - r.left || h != r.bottom - r.top) {
        const LONG x = std::max(mon.rcWork.left, std::min(r.left, mon.rcWork.right - w));
        const LONG y = std::max(mon.rcWork.top, std::min(r.top, mon.rcWork.bottom - h));
        SetWindowPos(hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

// One UI frame: resize the back buffer if asked, draw, present.
static void render_frame(HWND hwnd)
{
    static bool in_frame; // a file dialog opened by the frame pumps messages: WM_PAINT must not start a frame inside it
    if (in_frame) {
        return;
    }
    in_frame = true;
    if (g_lost && !replace_device(hwnd)) {
        Sleep(250);
        in_frame = false;
        return;
    }
    if (g_text_scale != g_applied_text_scale || ui::fonts_outdated()) {
        apply_text_scale(hwnd);
    }
    if (g_resize_w) {
        release_rtv();
        g_swapchain->ResizeBuffers(0, g_resize_w, g_resize_h, DXGI_FORMAT_UNKNOWN, 0);
        g_resize_w = g_resize_h = 0;
        create_rtv();
        if (g_lost) {
            in_frame = false;
            return;
        }
    }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    g_app->frame();
    ImGui::Render();

    const float black[4] = { 0x10 / 255.0f, 0x0D / 255.0f, 0x09 / 255.0f, 1 }; // ui::col::window
    g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
    g_context->ClearRenderTargetView(g_rtv, black);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    const HRESULT shown = g_swapchain->Present(1, 0); // vsync: no busy loop
    g_lost = shown == DXGI_ERROR_DEVICE_REMOVED || shown == DXGI_ERROR_DEVICE_RESET;
    in_frame = false;
}

namespace {
constexpr UINT k_tray_msg = WM_APP + 1;
constexpr UINT k_tray_open = 1, k_tray_exit = 2;
bool g_tray = false;
HWND g_tray_hwnd = nullptr;

UINT taskbar_created_msg() // Explorer restarted: its tray is empty again
{
    static const UINT m = RegisterWindowMessageW(L"TaskbarCreated");
    return m;
}

NOTIFYICONDATAW tray_data(HWND hwnd)
{
    NOTIFYICONDATAW n {};
    n.cbSize = sizeof n;
    n.hWnd = hwnd;
    n.uID = 1;
    return n;
}

void tray_menu(HWND hwnd)
{
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, k_tray_open, tx(L"A\u00e7", L"Open"));
    AppendMenuW(menu, MF_STRING, k_tray_exit, tx(L"\u00c7\u0131k\u0131\u015f", L"Exit"));
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd); // else the menu does not close when clicking elsewhere
    const UINT cmd = (UINT)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    if (cmd == k_tray_open) {
        host_from_tray();
    } else if (cmd == k_tray_exit) {
        host_from_tray();
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }
}
} // namespace

void host_to_tray()
{
    if (g_tray || !g_tray_hwnd) {
        return;
    }
    NOTIFYICONDATAW n = tray_data(g_tray_hwnd);
    n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    n.uCallbackMessage = k_tray_msg;
    n.hIcon = (HICON)SendMessageW(g_tray_hwnd, WM_GETICON, ICON_SMALL, 0);
    if (!n.hIcon) {
        n.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    }
    wcscpy_s(n.szTip, L"Elden Mod Manager");
    if (Shell_NotifyIconW(NIM_ADD, &n)) {
        g_tray = true;
        ShowWindow(g_tray_hwnd, SW_HIDE);
    }
}

void host_from_tray()
{
    if (!g_tray) {
        return;
    }
    NOTIFYICONDATAW n = tray_data(g_tray_hwnd);
    Shell_NotifyIconW(NIM_DELETE, &n);
    g_tray = false;
    ShowWindow(g_tray_hwnd, SW_SHOW);
    ShowWindow(g_tray_hwnd, SW_RESTORE);
    SetForegroundWindow(g_tray_hwnd);
}

bool host_in_tray()
{
    return g_tray;
}

constexpr ULONG_PTR k_link_tag = 0x4C4D4D45; // "EMML"

static std::wstring exe_of(DWORD pid)
{
    wchar_t path[MAX_PATH * 4];
    DWORD size = (DWORD)std::size(path);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    const bool ok = p && QueryFullProcessImageNameW(p, 0, path, &size);
    if (p) {
        CloseHandle(p);
    }
    return ok ? std::wstring(path, size) : L"";
}

bool host_send_link(const wchar_t* title, const std::wstring& text)
{
    const std::wstring me = exe_of(GetCurrentProcessId());
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, title, nullptr));) {
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (me.empty() || _wcsicmp(exe_of(pid).c_str(), me.c_str()) != 0) {
            continue;
        }
        AllowSetForegroundWindow(pid);
        COPYDATASTRUCT c { k_link_tag, (DWORD)(text.size() * sizeof(wchar_t)), (void*)text.data() };
        DWORD_PTR took = 0;
        if (SendMessageTimeoutW(w, WM_COPYDATA, 0, (LPARAM)&c, SMTO_ABORTIFHUNG, 10000, &took) && took) {
            return true;
        }
    }
    return false;
}

static LRESULT WINAPI wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (g_tray && msg == taskbar_created_msg()) { // the hidden window would be lost without its icon
        g_tray = false;
        host_to_tray();
        return 0;
    }
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) {
        return true;
    }
    switch (msg) {
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) {
            g_resize_w = LOWORD(lp);
            g_resize_h = HIWORD(lp);
            if (g_sizing) { // follow the cursor while the border is dragged, not only on release
                render_frame(hwnd);
            }
        }
        return 0;
    // While the window is dragged or resized Windows runs its own loop: a timer keeps frames coming, so parts
    // dragged off screen and back are redrawn at once.
    case WM_ENTERSIZEMOVE:
        g_sizing = true;
        SetTimer(hwnd, 1, USER_TIMER_MINIMUM, nullptr);
        return 0;
    case WM_EXITSIZEMOVE:
        g_sizing = false;
        KillTimer(hwnd, 1);
        return 0;
    case WM_TIMER:
        if (wp == 1 && g_sizing) {
            render_frame(hwnd);
        }
        return 0;
    case WM_GETMINMAXINFO:
        if (g_app && g_app->resizable) {
            ((MINMAXINFO*)lp)->ptMinTrackSize = min_window_size();
        }
        return 0;
    // No background erase: Windows would paint parts dragged back on screen black until the next frame.
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        if (g_ready) {
            render_frame(hwnd);
            ValidateRect(hwnd, nullptr);
            return 0;
        }
        break;
    case WM_SYSCOMMAND:
        if ((wp & 0xfff0) == SC_KEYMENU) { // no ALT application menu
            return 0;
        }
        break;
    case WM_DROPFILES: { // posted drops (and systems without OLE drag)
        auto paths = dropped_paths((HDROP)wp);
        DragFinish((HDROP)wp);
        if (g_app->drop) {
            g_app->drop(paths);
        }
        return 0;
    }
    case WM_COPYDATA: {
        const auto* c = (const COPYDATASTRUCT*)lp;
        if (!g_app->link || !c || c->dwData != k_link_tag || !c->lpData || c->cbData > 4096 || c->cbData % sizeof(wchar_t)) {
            return FALSE;
        }
        if (!g_app->link(std::wstring((const wchar_t*)c->lpData, c->cbData / sizeof(wchar_t)))) {
            return TRUE;
        }
        if (g_tray) {
            host_from_tray();
        } else if (IsIconic(hwnd)) {
            ShowWindow(hwnd, SW_RESTORE);
        }
        SetForegroundWindow(hwnd);
        return TRUE;
    }
    case k_tray_msg:
        if (LOWORD(lp) == WM_LBUTTONUP || LOWORD(lp) == WM_LBUTTONDBLCLK) {
            host_from_tray();
        } else if (LOWORD(lp) == WM_RBUTTONUP) {
            tray_menu(hwnd);
        }
        return 0;
    case WM_DESTROY:
        if (g_tray) {
            NOTIFYICONDATAW n = tray_data(hwnd);
            Shell_NotifyIconW(NIM_DELETE, &n);
            g_tray = false;
        }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Dark caption matching the window colour, rounded corners, app icon visible (Windows 11; older systems ignore these).
static void dark_title_bar(HWND hwnd)
{
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    const COLORREF caption = RGB(0x07, 0x07, 0x06), text = RGB(0xDC, 0xD5, 0xC1), border = RGB(0x1F, 0x1D, 0x18);
    DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, 36 /* DWMWA_TEXT_COLOR */, &text, sizeof(text));
    DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
    const DWORD round = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &round, sizeof(round));
}

int run_host(HINSTANCE inst, const HostApp& app)
{
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32); // later LoadLibrary-by-name calls (ImGui's xinput) too
    g_app = &app;
    OleInitialize(nullptr); // COM (file dialogs, shortcuts) + OLE drag-and-drop
    ImGui_ImplWin32_EnableDpiAwareness();
    const float scale = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT { 0, 0 }, MONITOR_DEFAULTTOPRIMARY));
    g_scale = scale;

    // Icon 1 of the exe, big for Alt-Tab and taskbar, small for the caption.
    HICON icon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    HICON icon_sm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    WNDCLASSEXW wc { sizeof(wc), CS_CLASSDC, wnd_proc, 0, 0, inst, icon, LoadCursorW(nullptr, IDC_ARROW),
        nullptr, nullptr, app.title, icon_sm };
    RegisterClassExW(&wc);
    const DWORD style = app.resizable ? WS_OVERLAPPEDWINDOW : WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    // Opening size, cut to the screen's work area, centred on it.
    RECT work {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int win_w = std::min((int)(app.width * scale), (int)(work.right - work.left));
    const int win_h = std::min((int)(app.height * scale), (int)(work.bottom - work.top));
    HWND hwnd = CreateWindowW(wc.lpszClassName, app.title, style, work.left + (work.right - work.left - win_w) / 2,
        work.top + (work.bottom - work.top - win_h) / 2, win_w, win_h, nullptr, nullptr, inst, nullptr);
    g_tray_hwnd = hwnd;

    if (!create_device(hwnd)) {
        destroy_device();
        MessageBoxW(nullptr, tx(L"Direct3D 11 başlatılamadı.", L"Could not start Direct3D 11."), app.title, MB_OK | MB_ICONERROR);
        return 1;
    }
    dark_title_bar(hwnd);
    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr; // no imgui.ini next to the exe
    ui::apply_theme(scale);
    ui::load_fonts(scale);
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);
    app.init(hwnd);
    g_ready = true;

    bool done = false;
    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            done |= msg.message == WM_QUIT;
        }
        if (done) {
            break;
        }
        if (g_tray) { // hidden: keep the app's polling alive (it brings the window back when the game ends), cheaply
            render_frame(hwnd);
            Sleep(250);
            continue;
        }
        if (IsIconic(hwnd)) {
            static ULONGLONG next;
            if (app.background && GetTickCount64() >= next) {
                app.background();
                next = GetTickCount64() + 1000;
            }
            Sleep(50);
            continue;
        }
        render_frame(hwnd);
    }

    g_ready = false;
    if (app.shutdown) {
        app.shutdown();
    }
    if (g_device) {
        ImGui_ImplDX11_Shutdown();
    }
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    destroy_device();
    RevokeDragDrop(hwnd); // no-op unless the app registered a drop target
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, inst);
    OleUninitialize();
    return 0;
}
