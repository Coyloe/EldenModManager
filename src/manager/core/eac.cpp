// Built-in EAC switch (spec/SPEC-delta-v3.md §1). Uses the Anti-cheat Toggler's file layout so both tools read
// each other's state: start_protected_game.exe(.original), steam_appid.txt / _steam_appid.txt, winhttp.dll / _winhttp.dll.
// Only these names and our own dinput8.dll are ever touched; every change runs as one undoable transaction.
#include "manager/lang.h"
#include "manager/core/manager_core.h"

namespace mgr {

namespace {

constexpr uintmax_t k_stub_max = 1'000'000;      // the Toggler's rule: smaller is a stub
constexpr uintmax_t k_game_copy_min = 40'000'000; // someone copied eldenring.exe over the launcher
const wchar_t* k_trash_suffix = L".emm-old";      // a file being replaced waits under this name until commit

uintmax_t size_of(const fs::path& p)
{
    std::error_code ec;
    const uintmax_t n = fs::file_size(p, ec);
    return ec ? 0 : n;
}

bool present(const fs::path& p)
{
    std::error_code ec;
    return fs::exists(p, ec);
}

// The Toggler's proxy has no version resource; a real winhttp.dll (or anything else) does: never ours to rename.
bool is_toggler_winhttp(const fs::path& p)
{
    auto v = read_file_version(p);
    return present(p) && (!v || v->product.empty());
}

bool is_our_loader(const fs::path& p)
{
    auto v = read_file_version(p);
    return v && v->product == L"Elden Mod Loader";
}

// Records each step; rollback undoes them newest first, commit deletes the files set aside.
class Transaction {
public:
    bool move(const fs::path& from, const fs::path& to)
    {
        if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) { // never overwrites
            return fail(from);
        }
        steps_.push_back({ Kind::Move, from, to });
        return true;
    }
    bool copy(const fs::path& from, const fs::path& to)
    {
        if (!CopyFileW(from.c_str(), to.c_str(), TRUE)) {
            return fail(from);
        }
        steps_.push_back({ Kind::Copy, from, to });
        return true;
    }
    // Moves p out of the way; it is deleted on commit and put back on rollback.
    bool set_aside(const fs::path& p)
    {
        fs::path trash = p;
        trash += k_trash_suffix;
        if (present(trash) && !DeleteFileW(trash.c_str())) { // leftover of a crash in an earlier run
            return fail(trash);
        }
        if (!move(p, trash)) {
            return false;
        }
        trash_.push_back(trash);
        return true;
    }
    void rollback()
    {
        for (auto it = steps_.rbegin(); it != steps_.rend(); ++it) {
            bool ok = it->kind == Kind::Move ? MoveFileExW(it->to.c_str(), it->from.c_str(), MOVEFILE_WRITE_THROUGH)
                                              : DeleteFileW(it->to.c_str());
            if (!ok) {
                undo_failed_.push_back(u8(it->to.filename().native()));
            }
        }
        steps_.clear();
        trash_.clear();
    }
    void commit()
    {
        for (const auto& t : trash_) {
            DeleteFileW(t.c_str()); // shortcut: a set-aside file that cannot be deleted stays as *.emm-old, harmless
        }
        steps_.clear();
        trash_.clear();
    }
    std::string error() const
    {
        std::string e = error_;
        if (!undo_failed_.empty()) {
            e += tx(" Geri alınamayan dosyalar:", " Files that could not be restored:");
            for (const auto& f : undo_failed_) {
                e += " " + f;
            }
            e += tx(". Steam'den oyun dosyalarını doğrula.", ". Verify the game files in Steam.");
        }
        return e;
    }

private:
    enum class Kind { Move, Copy };
    struct Step {
        Kind kind;
        fs::path from, to;
    };
    bool fail(const fs::path& p)
    {
        error_ = u8(p.filename().native()) + tx(" değiştirilemedi (dosya kullanımda veya izin yok); hiçbir şey değişmedi.", " could not be changed (file in use or no permission); nothing changed.");
        return false;
    }
    std::vector<Step> steps_;
    std::vector<fs::path> trash_;
    std::vector<std::string> undo_failed_;
    std::string error_;
};

struct Names {
    fs::path launcher, original, appid, appid_off, winhttp, winhttp_off, loader, loader_off;
    explicit Names(const fs::path& g)
        : launcher(g / L"start_protected_game.exe"), original(g / L"start_protected_game.exe.original"),
          appid(g / L"steam_appid.txt"), appid_off(g / L"_steam_appid.txt"), winhttp(g / L"winhttp.dll"),
          winhttp_off(g / L"_winhttp.dll"), loader(g / L"dinput8.dll"), loader_off(g / L"dinput8.dll.disabled") { }
};

// EAC on -> off. The real launcher becomes .original (a stale .original is replaced only if everything succeeds).
bool turn_off(const Names& n, const fs::path& stub, Transaction& t)
{
    if (present(n.original) && !t.set_aside(n.original)) {
        return false;
    }
    if (!t.move(n.launcher, n.original) || !t.copy(stub, n.launcher)) {
        return false;
    }
    if (present(n.appid_off) && !present(n.appid) && !t.move(n.appid_off, n.appid)) {
        return false;
    }
    if (is_toggler_winhttp(n.winhttp_off) && !present(n.winhttp) && !t.move(n.winhttp_off, n.winhttp)) {
        return false;
    }
    if (is_our_loader(n.loader_off) && !present(n.loader) && !t.move(n.loader_off, n.loader)) {
        return false;
    }
    return true;
}

// Our loader -> .disabled. A .disabled one already there is an older copy of ours, or another mod's: then ours goes,
// and "Install" brings it back.
bool loader_off(const Names& n, Transaction& t)
{
    if (!is_our_loader(n.loader)) {
        return true;
    }
    if (present(n.loader_off) && !is_our_loader(n.loader_off)) {
        return t.set_aside(n.loader);
    }
    return (!present(n.loader_off) || t.set_aside(n.loader_off)) && t.move(n.loader, n.loader_off);
}

// EAC off -> on: no mods under EAC, so our loader goes off too; the stub is deleted only after the launcher is back.
bool turn_on(const Names& n, Transaction& t)
{
    if (!loader_off(n, t)) {
        return false;
    }
    if (is_toggler_winhttp(n.winhttp) && !present(n.winhttp_off) && !t.move(n.winhttp, n.winhttp_off)) {
        return false;
    }
    if (present(n.appid) && !present(n.appid_off) && !t.move(n.appid, n.appid_off)) {
        return false;
    }
    return t.set_aside(n.launcher) && t.move(n.original, n.launcher);
}

} // namespace

EacStatus eac_state(const fs::path& game_dir)
{
    const Names n(game_dir);
    if (!present(n.launcher)) {
        return { EacState::Broken, tx("start_protected_game.exe yok. Steam'den oyun dosyalarını doğrula.", "start_protected_game.exe is missing. Verify the game files in Steam.") };
    }
    const uintmax_t size = size_of(n.launcher);
    if (size >= k_game_copy_min) {
        return { EacState::Broken, tx("start_protected_game.exe yerine oyunun kendisi kopyalanmış. Steam'den oyun dosyalarını doğrula.", "The game itself was copied over start_protected_game.exe. Verify the game files in Steam.") };
    }
    if (size >= k_stub_max) {
        return { EacState::On, "" };
    }
    if (size_of(n.original) < k_stub_max) {
        return { EacState::Broken, tx("EAC kapalı ama asıl başlatıcının yedeği (start_protected_game.exe.original) yok. Steam'den oyun dosyalarını doğrula.", "EAC is off but the backup of the real launcher (start_protected_game.exe.original) is missing. Verify the game files in Steam.") };
    }
    return { EacState::Off, "" };
}

bool loader_active_under_eac(const fs::path& game_dir)
{
    return is_our_loader(game_dir / L"dinput8.dll") && eac_state(game_dir).state == EacState::On;
}

std::string turn_loader_off(const fs::path& game_dir)
{
    Transaction t;
    if (loader_off(Names(game_dir), t)) {
        t.commit();
        return "";
    }
    t.rollback();
    return t.error();
}

std::string set_eac(const fs::path& game_dir, bool on, const fs::path& stub)
{
    const EacStatus s = eac_state(game_dir);
    if (s.state == EacState::Broken) {
        return s.detail;
    }
    if ((s.state == EacState::On) == on) {
        return on ? tx("EAC zaten açık.", "EAC is already on.") : tx("EAC zaten kapalı.", "EAC is already off.");
    }
    if (!on && (!present(stub) || size_of(stub) >= k_stub_max)) {
        return tx("eac_off_stub.exe yöneticinin yanında yok; yöneticiyi yeniden kur.", "eac_off_stub.exe is not next to the manager; reinstall the manager.");
    }
    const Names n(game_dir);
    Transaction t;
    if (on ? turn_on(n, t) : turn_off(n, stub, t)) {
        t.commit();
        return "";
    }
    t.rollback();
    return t.error();
}

} // namespace mgr
