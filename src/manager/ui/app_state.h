#pragma once
// UI state shared by app.cpp (frame, header, status cards), mod_view.cpp (my mods: detail), mod_list.cpp (my mods: list),
// actions.cpp (install, loader, launch, log, overlay, modals) and external_view.cpp (other mods).
#include "app.h"
#include "manager/core/load_help.h"
#include "manager/core/manager_core.h"
#include "manager/core/merged_mod.h"
#include "manager/core/save_core.h"
#include "theme.h"

enum Tab { TabMods, TabOther, TabSaves, TabItems, TabCoop, TabLog, TabSettings };

// One line of the log tab: a Turkish tag and sentence made from the loader's line, which raw keeps for copying.
struct LogLine {
    std::string tag;
    std::string text;
    std::string raw;
    uint32_t color = 0; // ImU32 of the tag
    int repeat = 1;     // identical lines in a row are shown once with a count
};

// A package whose user has to choose between its options before it installs (option_view.cpp).
struct PendingChoice {
    fs::path path;
    mgr::InstallPlan plan;
};

// A package no mod was recognized in: the user is shown what is in it (package_view.cpp).
struct UnknownPackage {
    fs::path path;
    mgr::InstallPlan plan;
    bool downloaded = false; // by this program, into its temporary folder
};

// Save files the user wants a character from: one of theirs, or those of a package (save_import_view.cpp).
struct SaveImport {
    std::vector<fs::path> files;
    mgr::InstallPlan plan; // the unpacked package they are in, deleted once the window closes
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
    unsigned scans = 0; // counts rescan_mods(), for work on another thread that began with an older list
    std::vector<mgr::ModEntry> coop_mods; // mods as the co-op list switches them
    std::map<std::string, size_t> coop_conflict_count;
    mgr::Conflicts conflicts, coop_conflicts;
    std::map<std::string, size_t> conflict_count; // file mod name -> clashing files
    std::set<std::string> combined, coop_combined; // file mods whose shared files the combined mod settles
    std::map<std::string, std::vector<fs::path>> disabled_files; // file mod name -> its switched-off files
    std::map<std::string, std::string> dll_versions; // DLL mod name -> its file version, when it has one
    std::map<std::pair<mgr::ModKind, std::string>, mgr::LoadHelp> load_help; // mods that failed in the last session: what to do
    std::map<std::string, std::vector<std::string>> part_lines;   // file mod name -> one line per skin file
    std::string selected; // mod name; kind breaks ties between "X.dll" and folder "X"
    mgr::ModKind selected_kind = mgr::ModKind::Dll;
    mgr::Library library;   // favorites and folders; saved after every change
    fs::path library_file;  // %APPDATA%\EldenModManager\library.ini
    float detail_width = 0; // manager.ini: detail panel of both mod lists, px at scale 1.0; 0 = not dragged yet
    std::string log_text;                 // last session of mod_loader_log.txt, for the log tab
    std::vector<LogLine> log_lines;       // log_text explained (build_log_lines)
    std::vector<mgr::InstallPlan> pending; // installs waiting for an overwrite answer
    std::vector<PendingChoice> choosing;   // and for a choice between their options
    std::vector<UnknownPackage> unknown;
    std::vector<SaveImport> imports;
    fs::file_time_type stamps[3]; // mods\, config, log: a change triggers a rescan

    std::vector<mgr::ExternalMod> external; // "Harici Modlar", rescanned while that tab is open
    std::string ext_selected;
    mgr::ExternalKind ext_selected_kind = mgr::ExternalKind::Tool;
    bool show_libs = false; // library rows (XeSS, FidelityFX...) hidden by default

    fs::path save_root;    // %APPDATA%\EldenRing
    fs::path backups_root; // %APPDATA%\EldenModManager\save_backups
    fs::path previews_dir; // %APPDATA%\EldenModManager\previews
    fs::path originals_dir; // %APPDATA%\EldenModManager\originals: the game's data files of other versions (originals.h)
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
    float toast_lift = 0;       // set by the open page each frame: height of its bottom buttons, which a toast must not cover
    bool guide_done = false;    // manager.ini: the first-run guide was finished or dismissed for good
    int backup_keep = 5;      // manager.ini: automatic save backups kept (3 to 20)
    std::vector<std::string> eac_off_mods; // manager.ini: DLL mods turning EAC on switched off; back on when it goes off
};

extern AppState g;

// app.cpp
void choose_game_dir();
void set_language(const char* code); // "tr", "en" or "zh"; saves the choice and rebuilds every text kept from the old language
void coop_update_forget_status();
void self_update_forget_status();
void updates_forget_status();
std::string upper_tr(const std::string& s); // for Turkish headings in the display serif
struct EmptyRow { // one line under the sentence, its gem in the colour of what it says
    std::string text;
    ui::Tone tone = ui::Tone::Info;
    EmptyRow(const char* t, ui::Tone c = ui::Tone::Info) : text(t), tone(c) {}
    EmptyRow(std::string t, ui::Tone c = ui::Tone::Info) : text(std::move(t)), tone(c) {}
};
// A panel with nothing in it: the app mark, a title, one sentence and what the panel offers, every line centred in the
// space from the cursor down. mark: false leaves the emblem out (lists); below: height to keep free for buttons under it.
void draw_empty_state(const char* title, const std::string& sentence, const std::vector<EmptyRow>& rows = {}, bool mark = true, float below = 0);
void save_settings(); // manager.ini

// mod_view.cpp
fs::path config_path();
void refresh_clicked();      // app.cpp: the "Yenile" button and F5
extern bool want_search_focus; // app.cpp: Ctrl+F; the search box of the open tab takes the focus once
void rescan_mods();          // re-reads config, log and mods\ now
void rescan_mods_if_changed();
void update_conflicts();     // mod_scan.cpp: again, when the combined mod became current or out of date
void draw_mods(float height);
void draw_coop_mods(float height); // the same page over the co-op switches
void draw_coop_friends(float height); // invite code, friend check, save copy
void draw_settings_restore(); // restore points
void draw_settings_loader();  // the loader's own options
void draw_history(float height); // past sessions, on the log tab
// List, draggable divider, detail panel; both pages share the remembered width.
float list_width(const char* id);                  // mod_view.cpp: the width of a scrolling list table
void note_scroll(struct ImGuiStorage* storage, unsigned key); // called inside that table (key: an ImGuiID)
void begin_detail_body(const char* id, float actions_h); // the scrolling part of a detail panel, above its buttons; end with EndChild
void draw_split(float height, void (*list)(float width, float height), void (*detail)(float height));
bool is_selected(const mgr::ModEntry& m);
const char* kind_label(const mgr::ModEntry& m);
void last_pill(const mgr::ModEntry& m, bool centered = false); // how it did in the last session
bool mods_held(bool coop); // app.cpp: EAC keeps every mod from loading, whatever its switch says
std::string held_text();   // "0 mods active  ·  EAC on"
std::string shown_name(const mgr::ModEntry& m); // the folder name, or a plain one for the merged mod
void draw_mod_files(const mgr::ModEntry& m); // mod_scan.cpp: "Dosyalar (n)", opens to the full list
bool draw_preview(const mgr::ModEntry& m); // preview_view.cpp: the mod's 3D model view; false: it has no models, for certain
void draw_mod_facts(const mgr::ModEntry& m, size_t conflicts, bool combined); // facts_view.cpp: what the mod changes, one line each

// page_view.cpp: the mod's picture and description from its Nexus page
void draw_page_card(const mgr::ModEntry& m);
void release_page_picture(); // GPU object; before the device goes away
void page_shutdown();        // closing: stop a running fetch

// mod_list.cpp
void draw_mod_list(float width, float height, bool coop = false); // search box, favorites, folders, mods; coop: the co-op switches
std::wstring fold(const std::string& s);         // lower case for searching, Turkish-aware
struct SearchBox {
    float height;  // taken, with the gap under it
    bool changed;
    bool active;   // being typed in
};
SearchBox draw_search_box(char* query, size_t size, float width, const char* hint = nullptr); // hint: "Mod ara…" when null
void ask_delete_mod(const mgr::ModEntry& m);    // mod_dialogs.cpp: opens the delete confirmation
void apply_mod_dialog();                        // mod_dialogs.cpp: carries out a confirmed popup; before the panels are drawn
void draw_config_buttons(const mgr::ModEntry& m); // config_view.cpp: one button per settings file of the mod
void draw_config_editor();                        // config_view.cpp: the editor popup
void draw_mod_dialogs();                        // mod_dialogs.cpp: rename / new folder / delete popups

// model_view.cpp
std::vector<fs::path> mod_models(const mgr::ModEntry& m);              // its part / chr models (low-detail copies left out)
bool mod_models_known(const mgr::ModEntry& m);                          // false while mod_models still looks for them
void draw_model_view(const mgr::ModEntry& m, float width, float height); // the mod's 3D models, when it has any
void shutdown_model_view();                                              // closing: wait for loads, free all GPU objects
void release_model_view();                                               // GPU objects; before the device goes away

// merge_view.cpp: the "Combine mods" window and the state of the merged mod (checked once a second)
void open_merge_window();
void draw_merge_window();
void merge_launch_begin(); // before the game starts: an out of date merged mod is made again or switched off, which can take seconds
bool merge_launch_ready(std::string& said); // each frame after that: true once it is through; what to tell, if anything
void merge_shutdown();     // closing: let running work end
mgr::MergedState merge_state();
size_t merge_source_count();
const mgr::MergedInfo* merged_info(); // what the merged mod was made from; null when unknown
std::string mod_made_for(const std::string& mod); // the game version a file mod's data is for, when the installed game is another; else ""
std::string installed_data_version();             // the game's own

// option_view.cpp: the window for g.choosing.front(). The options to install once answered, an empty set: cancelled.
std::optional<std::set<size_t>> draw_option_chooser();
void release_option_pictures(); // GPU objects; before the device goes away
struct ID3D11ShaderResourceView* make_texture(const mgr::Image& image); // the caller releases it; null when it failed

// actions.cpp
bool mods_busy(); // an install, a mod backup restore or the combined mods for a start: mods\ is being written, nothing else may change it or start the game
std::vector<fs::path> pick_paths(bool folders, const wchar_t* title, bool saves = false); // saves: a save file or its archive
void install_paths(const std::vector<fs::path>& paths);
void import_paths(const std::vector<fs::path>& paths); // only the save files in them count
void install_nexus_file(const fs::path& file, int mod, const std::string& version); // a finished download; the file is deleted when it is no longer needed
void draw_install_progress(); // installs run in the background; also collects their results
void start_easter_egg(); // easter_egg.cpp: the pixel scene behind the brand mark
void draw_easter_egg();
const char* launch_label(const char* idle = nullptr); // "Oyunu Başlat" (or idle), or what the start is waiting for
void draw_launch_button();
void draw_loader_action();
bool loader_action_shown();
bool loader_active_with_eac(); // EAC is on but our loader is still in the game folder
void draw_log(float height);
void build_log_lines(); // g.log_text -> g.log_lines; after rescan_mods
void reveal_path(const fs::path& p); // Explorer with the file or folder selected
void draw_drop_overlay();
void draw_modals();
void loader_action_clicked(); // what the loader card's button does (install, update, or ask about a foreign dinput8.dll)
std::string build_report();   // text for "Sorun bildir": versions, mod list and the last session, without the user's folder names

// package_view.cpp
void draw_add_button();      // "Mod ekle" and its menu, with the mods waiting in the Downloads folder
bool draw_menu_row(const std::string& name, const std::string& under, const std::string& hint, float width); // a row of it: a name over a quiet line; true when clicked
void draw_unknown_package(); // the window for g.unknown.front()
void downloads_shutdown();   // closing: stop looking through the Downloads folder

// guide.cpp: the first-run guide
void draw_guide();
void guide_show(); // Ayarlar: open it again

// nexus_view.cpp: "Mod Manager Download" links, the API key and the download window
bool nexus_link(const std::wstring& url); // from the browser, at start or from a second start of the program; false: another program took it
void nexus_poll();                        // each frame
void draw_nexus_dialog();
bool draw_unfinished_downloads(float width); // in the "Add mod" menu; true when one was clicked
void nexus_shutdown();                    // closing: stop a running download

// previous_view.cpp: the version an update replaced
bool draw_previous_button(const mgr::ModEntry& m); // "Önceki sürüm", when one is kept; true: it was drawn
void draw_previous_dialog();
void previous_forget(); // rescan_mods: look again

// updates_view.cpp: a mod's version and page (Nexus or GitHub), checked for newer releases
std::string mod_version(const mgr::ModEntry& m); // "v1.2", "" when nobody knows
bool mod_has_page(const mgr::ModEntry& m);
int mod_nexus_page(const mgr::ModEntry& m); // its number on Nexus, 0 when it is not linked to a page there
struct InstalledMod {
    std::string name, version; // "" when nobody knows the version
    int nexus = 0;             // its number there, 0 when it is not linked to one
    bool on = true;
};
std::vector<InstalledMod> installed_mods(); // the mods in the list
void open_mod_page(const mgr::ModEntry& m, bool files = true); // files: its downloads when there is an update; else the page itself
void updates_installed(mgr::ModKind kind, const std::string& name, int nexus_mod, const std::string& version);
void updates_swap_version(const mgr::ModEntry& m, const std::string& now);
void self_update_poll();                         // self_update_view.cpp: each frame
void updates_poll();                           // each frame: loads the links once, takes in finished checks
bool mod_has_update(const mgr::ModEntry& m);
void draw_update_section(const mgr::ModEntry& m); // detail panel
void draw_changes(const mgr::ModEntry& m, bool open); // the author's notes about the versions the user does not have yet; open: until the user folds them
void updates_rename_mod(const mgr::ModEntry& m, const std::string& new_name); // the link goes with the mod
void updates_remove_mod(const mgr::ModEntry& m);
void launch_poll();      // each frame, and while minimized: waiting for Steam, a game that quits at once
void launch_clicked();   // what the "Oyunu Başlat" button does (backup, Steam, start)
bool launch_waiting();   // the combined mods are being made ready, or Steam is coming up
void launch_coop_clicked(); // the same, started with Seamless Co-op's launcher

// coop_view.cpp
void draw_coop(float height);
bool coop_wide_page(); // the open part scrolls as a whole: its scrollbar goes into the page margin
float page_scroll_width(bool scrolls); // the width of such a part, beside or without its scrollbar
void coop_reload(); // F5: read ersc_settings.ini again, dropping unsaved changes
std::string coop_store(); // writes unsaved changes; "" or why not

// coop_update_view.cpp
void coop_update_poll();      // each frame: the check at start, finished checks and installs
void draw_coop_update_card(); // on the Co-op tab
bool coop_updating();         // an install is running
bool coop_has_update();
void coop_update_shutdown();   // closing: stop a running download

// mod_backup_view.cpp
bool mod_restore_running();

// crash_hunt.cpp: "Çökmeyi bul", finds the crashing mod by switching half of the suspects off
void crash_hunt_start(bool coop = false);
void crash_hunt_resume(); // at startup: a hunt left open by closing the manager
bool crash_hunt_active();
void crash_hunt_poll(); // each frame, and while minimized: did the round's game open and close?
void draw_crash_hunt();
void open_mods_folder();

// external_view.cpp
void rescan_external();
void draw_other_mods(float height);

// saves_view.cpp
void rescan_saves();
std::string auto_backup_before_launch(); // "" or why the backup failed
void draw_saves(float height);
std::string save_label(const save::SaveFile& s);         // "Normal game (.sl2)  ·  76561..."
void show_character(const fs::path& file, int slot);     // opens the page with this one chosen
void draw_characters(float height, const save::SaveFile& file); // save_editor_view.cpp
void select_character(int slot);

// randomizer_view.cpp: a mod made by a program in its own folder
void randomizer_rescan();                       // at the end of rescan_mods: which mods have one
void randomizer_poll();                         // each frame, and while minimized: takes a finished run over
std::string randomizer_before_launch(bool coop); // the same at once, and its DLLs; what to tell, if anything
bool has_randomizer(const mgr::ModEntry& m);
void draw_randomizer(const mgr::ModEntry& m, bool coop); // its part of the details panel; coop: by the co-op switches

// save_import_view.cpp: a character of another save file goes into one of the user's
bool is_save_file(const fs::path& p); // by its ending
void draw_save_import();              // the window for g.imports.front()

// items_view.cpp
void draw_items(float height); // "Eşya ver": item search and give, to the running game
// "Karaktere ver" (the shown model) and "Hepsini ver" (every item of the mod's models) under the 3D view.
void draw_give_model(const std::vector<fs::path>& model_files, size_t shown, float width);

// settings_view.cpp
void draw_settings(float height);

// eac_view.cpp
void draw_eac_toggle();
void draw_eac_modal();
