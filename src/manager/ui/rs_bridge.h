#pragma once
// The seam between the C++ window and the screens written in Rust (ui_rs\). Rust calls the emm_* functions below;
// C++ calls the emm_draw_* functions Rust exports. Plain C types only, texts are UTF-8 and end with a zero.
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// --- exported by Rust ---
void emm_draw_settings_behavior(void);
void emm_draw_settings_backups(void);
void emm_draw_settings_mod_backup(void);
void emm_draw_settings_self_update(void); // online edition only: offline_views.cpp has no such page

// --- exported by rs_bridge.cpp ---
// The settings of "Ayarlar" > "Davranış". emm_settings_set applies what changed (text size) and saves manager.ini.
typedef struct EmmSettings {
    int32_t text_size;
    int32_t after_launch;
    int32_t confirm_delete;
    int32_t animations;
    int32_t auto_backup;
    int32_t backup_keep;
    float detail_width;
} EmmSettings;

const char* emm_tx(const char* tr, const char* en); // the one for the language on screen; lives as long as the program
void emm_settings_get(EmmSettings* out);
void emm_settings_set(const EmmSettings* value);
void emm_guide_show(void);

void emm_begin_setting(const char* id, const char* name, const char* explanation);
void emm_end_card(void);
bool emm_segmented(const char* id, int32_t* current, const char* const* labels, int32_t count);
bool emm_toggle(const char* id, bool on);
bool emm_button(const char* label);
// A button that stays on the current row while it fits, else starts the next one.
bool emm_wrapped_button(const char* label, bool enabled);
bool emm_danger_button(const char* label);
bool emm_button_enabled(const char* label, bool enabled);
// A one-line input filling the card's width; true when the user finished editing (left the box or pressed Enter after a change).
bool emm_input_text_hint(const char* id, const char* hint, char* buffer, int32_t size);
void emm_text_disabled(const char* text);
void emm_text_wrapped(const char* text, bool red); // grey, or red for an error
void emm_push_id(int32_t id);
void emm_pop_id(void);
void emm_align_text_to_frame(void);
void emm_title(const char* text, float wrap_font_units);
void emm_text(const char* text);
void emm_text2(const char* text);

void emm_same_line(void);
void emm_dummy(float width, float height);
float emm_frame_height(void);
float emm_text_line_height(void);
float emm_cursor_y(void);
void emm_set_cursor_y(float y);

void emm_open_popup(const char* id);
bool emm_modal_begin(const char* id);
void emm_modal_end(bool opened);
void emm_close_popup(void);
bool emm_escape_pressed(void);

// The places "Klasörleri aç" opens in File Explorer.
enum { EMM_FOLDER_GAME, EMM_FOLDER_MODS, EMM_FOLDER_SAVE_BACKUPS, EMM_FOLDER_GAME_SAVES, EMM_FOLDER_LOADER_LOG };
bool emm_folder_ready(int32_t which); // false: it does not exist (yet), the button is greyed
void emm_open_folder(int32_t which);

// --- mod_backup_view.cpp: "Mod yedeği" ---
typedef struct EmmModBackupState {
    bool busy;         // a backup or restore is running
    bool can_run;      // not busy and the game is closed
    bool game_running;
    int32_t rows;      // the newest backups shown, at most 3
} EmmModBackupState;
typedef struct EmmModBackupRow {
    const char* when;  // the texts stay valid until the next emm_mod_backup_row call
    const char* size;
    bool asking;       // "Geri yükle" was clicked once and waits for the second click
} EmmModBackupRow;
void emm_mod_backup_poll(void); // each frame before drawing: takes in a finished job, rereads the list
void emm_mod_backup_state(EmmModBackupState* out);
bool emm_mod_backup_row(int32_t index, EmmModBackupRow* out);
void emm_mod_backup_start(void);
void emm_mod_backup_restore_click(int32_t index);
void emm_mod_backup_show(int32_t index);

// --- self_update_view.cpp: "Yönetici güncellemesi" (the offline edition has empty stand-ins) ---
typedef struct EmmSelfUpdate {
    const char* repo;   // "owner/repo" or ""; the texts stay valid until the next call
    const char* status; // "" when there is nothing to say
    bool busy;
    bool newer;         // a newer release than this build exists
    bool status_bad;
} EmmSelfUpdate;
void emm_self_update_state(EmmSelfUpdate* out);
void emm_self_update_set_repo(const char* typed); // owner/repo or a link; stored and saved
void emm_self_update_check(void);
void emm_self_update_open_page(void);

#ifdef __cplusplus
}
#endif
