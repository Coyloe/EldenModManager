#pragma once
// UI state shared by app.cpp (frame, header, status cards), mod_view.cpp (my mods: detail), mod_list.cpp (my mods: list),
// actions.cpp (install, loader, launch, log, overlay, modals) and external_view.cpp (other mods).
#include "app.h"
#include "manager/core/manager_core.h"
#include "manager/core/save_core.h"

enum Tab { TabMods, TabOther, TabSaves, TabItems, TabCoop, TabLog, TabSettings };

// One line of the log tab: a Turkish tag and sentence made from the loader's line, which raw keeps for copying.
struct LogLine {
    std::string tag;
    std::string text;
    std::string raw;
    uint32_t color = 0; // ImU32 of the tag
    int repeat = 1;     // identical lines in a row are shown once with a count
};

struct AppState {
    HWND hwnd = nullptr;
    fs::path exe_dir;
    fs::path settings;
    std::optional<fs::path> game_dir;
    uint64_t bundled_version = 0; // dinput8.dll shipped next to the manager
    std::string game_version;     // as the game shows it ("1.16.1")
    std::string game_exe_version; // eldenring.exe's file version, for the tooltip
    mgr::LoaderState loader = mgr::LoaderState::Missing;
    mgr::EacStatus eac { mgr::EacState::Off, "" };
    bool running = false;
    double next_refresh = 0;
    std::string message;
    int tab = TabMods;
    bool drag_over = false; // files are being dragged over the window

    Ini ini;
    mgr::SessionLog log;
    std::vector<mgr::ModEntry> mods;
    std::vector<mgr::ModEntry> coop_mods; // mods as the co-op list switches them
    std::map<std::string, size_t> coop_conflict_count;
    mgr::Conflicts conflicts, coop_conflicts;
    std::map<std::string, size_t> conflict_count; // file mod name -> clashing files
    std::map<std::string, std::vector<fs::path>> disabled_files; // file mod name -> its switched-off files
    std::map<std::string, std::vector<std::string>> part_lines;   // file mod name -> one line per skin file
    std::string selected; // mod name; kind breaks ties between "X.dll" and folder "X"
    mgr::ModKind selected_kind = mgr::ModKind::Dll;
    mgr::Library library;   // favorites and folders; saved after every change
    fs::path library_file;  // %APPDATA%\EldenModManager\library.ini
    float detail_width = 0; // manager.ini: detail panel of both mod lists, px at scale 1.0; 0 = not dragged yet
    std::string log_text;                 // last session of mod_loader_log.txt, for the log tab
    std::vector<LogLine> log_lines;       // log_text explained (build_log_lines)
    std::vector<mgr::InstallPlan> pending; // installs waiting for an overwrite answer
    fs::file_time_type stamps[3]; // mods\, config, log: a change triggers a rescan

    std::vector<mgr::ExternalMod> external; // "Harici Modlar", rescanned while that tab is open
    std::string ext_selected;
    mgr::ExternalKind ext_selected_kind = mgr::ExternalKind::Tool;
    bool show_libs = false; // library rows (XeSS, FidelityFX...) hidden by default

    fs::path save_root;    // %APPDATA%\EldenRing
    fs::path backups_root; // %APPDATA%\EldenModManager\save_backups
    fs::path previews_dir; // %APPDATA%\EldenModManager\previews
    std::vector<save::SaveFile> saves; // "Kayıtlar", newest first
    size_t save_index = 0;
    std::vector<save::Backup> backups;  // of saves[save_index]
    fs::path backup_selected;
    bool auto_backup = false; // manager.ini: back up before "Oyunu Başlat"
    bool coop_check = true;   // manager.ini: look for a Seamless Co-op update at start
    int text_size = 100;      // manager.ini: 90, 100 or 115 percent, on top of Windows scaling
    int after_launch = 0;     // manager.ini: once the game starts, 0 stay open, 1 minimize, 2 close
    bool confirm_delete = true; // manager.ini: ask before deleting a mod
    std::string update_repo;    // manager.ini: "owner/repo" of the manager's own releases ("" = no update check)
    bool guide_done = false;    // manager.ini: the first-run guide was finished or dismissed for good
    int backup_keep = 5;      // manager.ini: automatic save backups kept (3 to 20)
};

extern AppState g;

// app.cpp
void choose_game_dir();
// A detail panel with nothing picked: the app mark, a title, one sentence and what the panel offers, centred.
void set_language(bool english); // saves the choice and rebuilds every text kept from the old language
void coop_update_forget_status();
void self_update_forget_status();
void updates_forget_status();
std::string upper_tr(const std::string& s); // for Turkish headings in the display serif
void draw_empty_state(float height, const char* title, const std::string& sentence, const std::vector<std::string>& rows);
void save_settings(); // manager.ini

// mod_view.cpp
fs::path config_path();
void refresh_clicked();      // app.cpp: the "Yenile" button and F5
extern bool want_search_focus; // app.cpp: Ctrl+F; the search box of the open tab takes the focus once
void rescan_mods();          // re-reads config, log and mods\ now
void rescan_mods_if_changed();
void draw_mods(float height);
void draw_coop_mods(float height); // the same page over the co-op switches
void draw_coop_friends(float height); // invite code, friend check, save copy
void draw_settings_restore(); // restore points
void draw_settings_loader();  // the loader's own options
void draw_history(float height); // past sessions, on the log tab
// List, draggable divider, detail panel; both pages share the remembered width.
void draw_split(float height, void (*list)(float width, float height), void (*detail)(float height));
bool is_selected(const mgr::ModEntry& m);
const char* kind_label(const mgr::ModEntry& m);
void last_pill(const mgr::ModEntry& m, bool centered = false); // how it did in the last session
void draw_mod_files(const mgr::ModEntry& m); // mod_scan.cpp: "Dosyalar (n)", opens to the full list
void draw_preview(const mgr::ModEntry& m); // preview_view.cpp: the mod's 3D model view, when it has models

// mod_list.cpp
void draw_mod_list(float width, float height, bool coop = false); // search box, favorites, folders, mods; coop: the co-op switches
std::wstring fold(const std::string& s);         // lower case for searching, Turkish-aware
float draw_search_box(char* query, size_t size, float width); // "Mod ara…"; returns the height it took
void ask_delete_mod(const mgr::ModEntry& m);    // mod_dialogs.cpp: opens the delete confirmation
void apply_mod_dialog();                        // mod_dialogs.cpp: carries out a confirmed popup; before the panels are drawn
void draw_config_buttons(const mgr::ModEntry& m); // config_view.cpp: one button per settings file of the mod
void draw_config_editor();                        // config_view.cpp: the editor popup
void draw_mod_dialogs();                        // mod_dialogs.cpp: rename / new folder / delete popups

// model_view.cpp
std::vector<fs::path> mod_models(const mgr::ModEntry& m);              // its part / chr models (low-detail copies left out)
void draw_model_view(const mgr::ModEntry& m, float width, float height); // the mod's 3D models, when it has any
void shutdown_model_view();                                              // closing: wait for loads, free all GPU objects
void release_model_view();                                               // GPU objects; before the device goes away

// actions.cpp
std::vector<fs::path> pick_paths(bool folders, const wchar_t* title, bool images = false); // images: one picture
void install_paths(const std::vector<fs::path>& paths);
void draw_install_progress(); // installs run in the background; also collects their results
void draw_add_button();
void start_easter_egg(); // easter_egg.cpp: the pixel scene behind the brand mark
void draw_easter_egg();
const char* launch_label(); // "Oyunu Başlat" or "Steam bekleniyor…"
void draw_launch_button();
void draw_loader_action();
void draw_log(float height);
void build_log_lines(); // g.log_text -> g.log_lines; after rescan_mods
void reveal_path(const fs::path& p); // Explorer with the file or folder selected
void draw_drop_overlay();
void draw_modals();
void loader_action_clicked(); // what the loader card's button does (install, update, or ask about a foreign dinput8.dll)
std::string build_report();   // text for "Sorun bildir": versions, mod list and the last session, without the user's folder names

// guide.cpp: the first-run guide
void draw_guide();
void guide_show(); // Ayarlar: open it again

// updates_view.cpp: mods linked to a GitHub repository, checked for newer releases
void self_update_poll();                         // self_update_view.cpp: each frame
void updates_poll();                           // each frame: loads the links once, takes in finished checks
bool mod_has_update(const mgr::ModEntry& m);
void draw_update_section(const mgr::ModEntry& m); // detail panel
void launch_clicked();   // what the "Oyunu Başlat" button does (backup, Steam, start)
bool launch_waiting();   // waiting for Steam to come up
void launch_coop_clicked(); // the same, started with Seamless Co-op's launcher

// coop_view.cpp
void draw_coop(float height);
void coop_reload(); // F5: read ersc_settings.ini again, dropping unsaved changes
std::string coop_store(); // writes unsaved changes; "" or why not

// coop_update_view.cpp
void coop_update_poll();      // each frame: the check at start, finished checks and installs
void draw_coop_update_card(); // on the Co-op tab
bool coop_updating();         // an install is running
bool coop_has_update();
void coop_update_shutdown();   // closing: stop a running download

// crash_hunt.cpp: "Çökmeyi bul", finds the crashing mod by switching half of the suspects off
void crash_hunt_start(bool coop = false);
void crash_hunt_resume(); // at startup: a hunt left open by closing the manager
bool crash_hunt_active();
void draw_crash_hunt();
void open_mods_folder();

// external_view.cpp
void rescan_external();
void draw_other_mods(float height);

// saves_view.cpp
void rescan_saves();
std::string auto_backup_before_launch(); // "" or why the backup failed
void draw_saves(float height);
void draw_characters(float height, const save::SaveFile& file); // save_editor_view.cpp

// items_view.cpp
void draw_items(float height); // "Eşya ver": item search and give, to the running game
// "Karaktere ver" (the shown model) and "Hepsini ver" (every item of the mod's models) under the 3D view.
void draw_give_model(const std::vector<fs::path>& model_files, size_t shown, float width);

// settings_view.cpp
void draw_settings(float height);

// eac_view.cpp
void draw_eac_toggle();
void draw_eac_modal();
