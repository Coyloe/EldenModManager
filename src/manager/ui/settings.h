#pragma once
// The sections of "Ayarlar" (settings_view.cpp draws them in this order), one file each.

// Card with the setting's name and one grey line on what it does; the control goes under them. Close with ui::end_card().
void begin_setting(const char* id, const char* name, const char* explanation);
// A grey heading over a group of cards.
void settings_heading(const char* text);

// After launch, confirm delete, animations, reset: drawn from Rust (ui_rs\src\settings_behavior.rs, see rs_bridge.h).
// Automatic save backup, how many to keep, open folders: drawn from Rust (ui_rs\src\settings_backups.rs).
// "Mod yedeği" (zip of mods\ + config, restore): drawn from Rust (ui_rs\src\settings_mod_backup.rs); state and jobs in mod_backup_view.cpp.
void draw_settings_nexus();       // nexus_view.cpp: API key, and who opens "Mod Manager Download" links
void draw_settings_self_update(); // self_update_view.cpp: the manager's own GitHub release check
void draw_settings_profiles(); // settings_profiles.cpp: mod profiles, export / import
void reload_profiles();        // profiles.ini changed elsewhere (a mod was renamed): read it again before showing it
