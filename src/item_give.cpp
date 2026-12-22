// Live item giving: the manager drops "<full item id hex> <quantity>" files into <game>\item_give\*.req; a loader
// thread hands each to the game's own item-give function (the call kh0nsu/EldenRingTool and Cheat Engine tables use).
#include "contract.h"
#include "loader.h"

#include <cstring>
#include <fstream>

using ItemGiveFn = void (*)(void* map_item_man, void* items, void* out, uint64_t zero);

static ItemGiveFn g_give;
static void** g_map_item_man; // global holding the MapItemMan pointer; null until a character is loaded

// The struct the game reads (data + 0x20 in the reference tool): count, then one entry. The 0x20 bytes before it are
// passed as the output area.
struct GiveCall {
    uint8_t out[0x20] {};
    uint32_t count = 1;
    uint32_t id = 0;
    uint32_t quantity = 1;
    uint32_t unused = 0;
    uint32_t ash_of_war = 0xFFFFFFFF;
    uint8_t spare[0x40] {};
};

bool give_item(uint32_t id, uint32_t quantity)
{
    void* man = *g_map_item_man;
    if (!man) {
        return false;
    }
    GiveCall c;
    c.id = id;
    c.quantity = quantity;
    g_give(man, &c.count, c.out, 0);
    return true;
}

static DWORD WINAPI item_thread(void* param)
{
    const fs::path dir = *(fs::path*)param;
    for (;;) {
        Sleep(250);
        std::error_code ec;
        if (!*g_map_item_man || !fs::is_directory(dir, ec)) {
            continue; // no character yet: requests wait
        }
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            if (e.path().extension() != L".req") {
                continue;
            }
            uint32_t id = 0, qty = 0;
            {
                std::ifstream f(e.path());
                f >> std::hex >> id >> std::dec >> qty;
            }
            if (!fs::remove(e.path(), ec)) {
                continue; // still held by another program: given once it can be deleted, or it would be given again and again
            }
            if (qty == 0 || qty > 999) {
                continue;
            }
            const bool ok = give_item(id, qty);
            log_line(LOG_ITEM "\t%08X\t%u\t%s", id, qty, ok ? "ok" : "no character");
        }
    }
}

void start_item_give(const fs::path& game_dir)
{
    uint8_t* hit = scan_game(ITEM_GIVE_AOB);
    uint8_t* man = scan_game(MAP_ITEM_MAN_AOB);
    uint8_t* fn = hit ? hit - ITEM_GIVE_OFFSET : nullptr;
    static const uint8_t prologue[] = { 0x40, 0x55, 0x56, 0x57, 0x41, 0x54 }; // guards against a moved pattern
    if (!fn || !man || memcmp(fn, prologue, sizeof(prologue)) != 0) {
        log_line("Item giving not available: game code not found");
        return;
    }
    g_give = (ItemGiveFn)fn;
    g_map_item_man = (void**)(man + 7 + *(int32_t*)(man + 3));

    static fs::path dir = game_dir / L"item_give";
    std::error_code ec;
    fs::remove_all(dir, ec); // requests from a session that never gave them are dropped, not given later
    fs::create_directories(dir, ec);
    if (HANDLE t = CreateThread(nullptr, 0, item_thread, &dir, 0, nullptr)) {
        CloseHandle(t);
    }
}
