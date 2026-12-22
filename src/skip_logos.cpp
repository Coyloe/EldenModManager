#include "contract.h"
#include "loader.h"

#include <MinHook.h>
#include <thread>

// The title screen is a list of steps the game builds in its data while it starts: function, name, function, name...
// The logo step is the one named below. Writing the next step's function over the logo function makes the game go
// from boot straight to the title. The list is not in the exe file, so we wait for it to appear.

// "TitleStep::STEP_BeginLogo" in UTF-16.
static constexpr const char* LOGO_STEP_NAME = "54 00 69 00 74 00 6c 00 65 00 53 00 74 00 65 00 70 00 3a 00 3a 00 53 00 54 00 45 00 50 00 5f 00 42 00 65 00 67 00 69 00 6e 00 4c 00 6f 00 67 00 6f 00";

struct Image {
    uintptr_t base;
    uintptr_t size;
    bool has(uintptr_t p) const { return p >= base && p - base < size; }
};

static Image game_image()
{
    auto* base = (uint8_t*)GetModuleHandleW(nullptr);
    auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    return { (uintptr_t)base, nt->OptionalHeader.SizeOfImage };
}

// Tries once. The step list is in memory the game writes while it starts, so any writable page of the exe will do:
// plain read-write is not a given, the game's own protection can leave pages executable or copy-on-write.
// With report set nothing is changed: every place in readable memory that holds the name is logged instead.
static bool skip_logo_step(uintptr_t name, bool report = false)
{
    constexpr DWORD k_writable = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    constexpr DWORD k_readable = k_writable | PAGE_READONLY | PAGE_EXECUTE_READ;
    const Image img = game_image();
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t at = img.base; img.has(at) && VirtualQuery((void*)at, &mbi, sizeof(mbi)); at = (uintptr_t)mbi.BaseAddress + mbi.RegionSize) {
        if (mbi.State != MEM_COMMIT || (mbi.Protect & PAGE_GUARD) || !(mbi.Protect & (report ? k_readable : k_writable))) {
            continue;
        }
        auto* first = (uintptr_t*)(((uintptr_t)mbi.BaseAddress + 7) & ~uintptr_t(7));
        auto* last = (uintptr_t*)(((uintptr_t)mbi.BaseAddress + mbi.RegionSize) & ~uintptr_t(7));
        for (auto* hit = find_pointer_slot(first, last - first, name); hit; hit = find_pointer_slot(hit + 1, last - (hit + 1), name)) {
            // Something that merely holds the name's address has no function pointers around it.
            const bool is_step = hit > first && hit + 1 < last && img.has(hit[-1]) && img.has(hit[1]);
            if (report) {
                log_line("skip_logos: name held at exe+0x%llx, page protection 0x%lx, step shape %s",
                         (unsigned long long)((uintptr_t)hit - img.base), mbi.Protect, is_step ? "yes" : "no");
            } else if (is_step) {
                hit[-1] = hit[1];
                return true;
            }
        }
    }
    return false;
}

static void wait_and_skip()
{
    const auto* name = scan_game(LOGO_STEP_NAME);
    if (!name) {
        log_line(LOG_HOOKFAIL "\tskip_logos\tstep name not found");
        return;
    }
    // The list is built long before the logos play; give up after about a minute.
    for (int tries = 0; tries < 3000; ++tries, Sleep(20)) {
        if (skip_logo_step((uintptr_t)name)) {
            log_line("Logos skipped");
            return;
        }
    }
    log_line(LOG_HOOKFAIL "\tskip_logos\tstep list not found");
    skip_logo_step((uintptr_t)name, true);
}

// The game's window class has a white background, which flashes for a moment before the first frame. Black does not.
static decltype(&RegisterClassExW) real_register_class;

static ATOM WINAPI register_class_black(const WNDCLASSEXW* wc)
{
    if (wc && wc->hInstance == GetModuleHandleW(nullptr)) { // the game's own classes, not a mod's windows
        WNDCLASSEXW black = *wc;
        black.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        return real_register_class(&black);
    }
    return real_register_class(wc);
}

static void use_black_background()
{
    if (MH_CreateHookApi(L"user32", "RegisterClassExW", (void*)&register_class_black, (void**)&real_register_class) != MH_OK
        || MH_EnableHook((void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "RegisterClassExW")) != MH_OK) {
        log_line(LOG_HOOKFAIL "\tskip_logos\twindow background hook failed");
    }
}

void start_skip_logos()
{
    use_black_background();
    std::thread(wait_and_skip).detach();
}
