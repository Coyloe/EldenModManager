// Manager entry point: the shared host (host.cpp) plus OLE drag-and-drop for installing mods.
#include "app.h"
#include "host.h"

void coop_update_shutdown(); // coop_update_view.cpp

#include <ole2.h>
#include <shellapi.h>

// OLE drop target: unlike WM_DROPFILES it reports the drag entering and leaving, for the "Bırak, kurulsun" overlay.
struct DropTarget : IDropTarget {
    ULONG refs = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override
    {
        if (id == IID_IUnknown || id == IID_IDropTarget) {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { return --refs; } // static lifetime
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override
    {
        FORMATETC fmt { CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
        files = data->QueryGetData(&fmt) == S_OK;
        *effect = files ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        app_drag_over(files);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override
    {
        *effect = files ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override
    {
        app_drag_over(false);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override
    {
        app_drag_over(false);
        FORMATETC fmt { CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
        STGMEDIUM med {};
        if (data->GetData(&fmt, &med) != S_OK) {
            *effect = DROPEFFECT_NONE;
            return S_OK;
        }
        auto paths = dropped_paths((HDROP)med.hGlobal);
        ReleaseStgMedium(&med);
        *effect = DROPEFFECT_COPY;
        app_drop(paths);
        return S_OK;
    }
    bool files = false;
};
static DropTarget g_drop;

static void init(HWND hwnd)
{
    DragAcceptFiles(hwnd, TRUE);
    RegisterDragDrop(hwnd, &g_drop);
    app_init(hwnd);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int)
{
    return run_host(inst, { L"Elden Mod Manager", 1400, 900, true, init, app_frame, app_drop, [] {
        coop_update_shutdown();
        shutdown_preview();
    }, shutdown_preview, app_background });
}
