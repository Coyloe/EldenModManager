//! The C functions rs_bridge.cpp exports. Only `ui` calls these.

use std::ffi::c_char;

/// The few settings of the "Davranış" page; same layout as EmmSettings in rs_bridge.h.
#[repr(C)]
#[derive(Clone, Copy, PartialEq)]
pub struct Settings {
    pub text_size: i32,
    pub after_launch: i32,
    pub confirm_delete: i32,
    pub animations: i32,
    pub auto_backup: i32,
    pub backup_keep: i32,
    pub detail_width: f32,
}

#[repr(C)]
pub struct ModBackupState {
    pub busy: bool,
    pub can_run: bool,
    pub game_running: bool,
    pub rows: i32,
}

#[repr(C)]
pub struct ModBackupRow {
    pub when: *const c_char,
    pub size: *const c_char,
    pub asking: bool,
}

#[repr(C)]
pub struct SelfUpdate {
    pub repo: *const c_char,
    pub status: *const c_char,
    pub busy: bool,
    pub newer: bool,
    pub status_bad: bool,
}

unsafe extern "C" {
    pub fn emm_mod_backup_poll();
    pub fn emm_mod_backup_state(out: *mut ModBackupState);
    pub fn emm_mod_backup_row(index: i32, out: *mut ModBackupRow) -> bool;
    pub fn emm_mod_backup_start();
    pub fn emm_mod_backup_restore_click(index: i32);
    pub fn emm_mod_backup_show(index: i32);

    pub fn emm_self_update_state(out: *mut SelfUpdate);
    pub fn emm_self_update_set_repo(typed: *const c_char);
    pub fn emm_self_update_check();
    pub fn emm_self_update_open_page();
}

unsafe extern "C" {
    pub fn emm_english() -> bool;
    pub fn emm_settings_get(out: *mut Settings);
    pub fn emm_settings_set(value: *const Settings);
    pub fn emm_guide_show();

    pub fn emm_begin_setting(id: *const c_char, name: *const c_char, explanation: *const c_char);
    pub fn emm_end_card();
    pub fn emm_segmented(id: *const c_char, current: *mut i32, labels: *const *const c_char, count: i32) -> bool;
    pub fn emm_toggle(id: *const c_char, on: bool) -> bool;
    pub fn emm_button(label: *const c_char) -> bool;
    pub fn emm_button_enabled(label: *const c_char, enabled: bool) -> bool;
    pub fn emm_primary_button(label: *const c_char) -> bool;
    pub fn emm_input_text_hint(id: *const c_char, hint: *const c_char, buffer: *mut c_char, size: i32) -> bool;
    pub fn emm_text_disabled(text: *const c_char);
    pub fn emm_text_wrapped(text: *const c_char, red: bool);
    pub fn emm_push_id(id: i32);
    pub fn emm_pop_id();
    pub fn emm_align_text_to_frame();
    pub fn emm_wrapped_button(label: *const c_char, enabled: bool) -> bool;
    pub fn emm_danger_button(label: *const c_char) -> bool;
    pub fn emm_title(text: *const c_char, wrap_font_units: f32);
    pub fn emm_text(text: *const c_char);
    pub fn emm_text2(text: *const c_char);

    pub fn emm_same_line();
    pub fn emm_dummy(width: f32, height: f32);
    pub fn emm_frame_height() -> f32;
    pub fn emm_text_line_height() -> f32;
    pub fn emm_cursor_y() -> f32;
    pub fn emm_set_cursor_y(y: f32);

    pub fn emm_open_popup(id: *const c_char);
    pub fn emm_modal_begin(id: *const c_char) -> bool;
    pub fn emm_modal_end(opened: bool);
    pub fn emm_close_popup();
    pub fn emm_escape_pressed() -> bool;

    pub fn emm_folder_ready(which: i32) -> bool;
    pub fn emm_open_folder(which: i32);
}
