//! Safe wrappers over `ffi`: text is always a `&CStr`, so a missing terminator cannot happen.

use crate::ffi;
use std::ffi::{CStr, c_char};

pub use ffi::Settings;

fn p(s: &CStr) -> *const c_char {
    s.as_ptr()
}

/// Turkish or English, whichever the program is showing. Both texts are written out in the source.
pub fn tx(tr: &'static CStr, en: &'static CStr) -> &'static CStr {
    if unsafe { ffi::emm_english() } { en } else { tr }
}

pub fn settings() -> Settings {
    let mut s = std::mem::MaybeUninit::<Settings>::uninit();
    unsafe {
        ffi::emm_settings_get(s.as_mut_ptr());
        s.assume_init()
    }
}

/// Applies and saves.
pub fn set_settings(s: &Settings) {
    unsafe { ffi::emm_settings_set(s) }
}

pub fn show_guide() {
    unsafe { ffi::emm_guide_show() }
}

/// A card with the setting's name and one grey line; close with `end_card`.
pub fn begin_setting(id: &CStr, name: &CStr, explanation: &CStr) {
    unsafe { ffi::emm_begin_setting(p(id), p(name), p(explanation)) }
}

pub fn end_card() {
    unsafe { ffi::emm_end_card() }
}

/// Tabs; true when `current` changed.
pub fn segmented(id: &CStr, current: &mut i32, labels: &[&CStr]) -> bool {
    let ptrs: Vec<*const c_char> = labels.iter().map(|l| l.as_ptr()).collect();
    unsafe { ffi::emm_segmented(p(id), current, ptrs.as_ptr(), ptrs.len() as i32) }
}

/// A switch; true when clicked.
pub fn toggle(id: &CStr, on: bool) -> bool {
    unsafe { ffi::emm_toggle(p(id), on) }
}

pub fn button(label: &CStr) -> bool {
    unsafe { ffi::emm_button(p(label)) }
}

/// A button that stays on the current row while it fits, else starts the next one.
pub fn wrapped_button(label: &CStr, enabled: bool) -> bool {
    unsafe { ffi::emm_wrapped_button(p(label), enabled) }
}

/// A switch with "Açık" / "Kapalı" beside it; true when clicked.
pub fn on_off(id: &CStr, on: bool) -> bool {
    let toggle_h = frame_height() * 0.82; // the switch's height
    let y = cursor_y();
    let clicked = toggle(id, on);
    same_line();
    set_cursor_y(y + (toggle_h - text_line_height()) * 0.5);
    text(if on { tx(c"Açık", c"On") } else { tx(c"Kapalı", c"Off") });
    clicked
}

/// A button that can be greyed out.
pub fn button_enabled(label: &CStr, enabled: bool) -> bool {
    unsafe { ffi::emm_button_enabled(p(label), enabled) }
}

/// The solid gold button.
pub fn primary_button(label: &CStr) -> bool {
    unsafe { ffi::emm_primary_button(p(label)) }
}

/// A one-line input filling the card; `buffer` holds the text (zero ended). True when the user finished editing.
pub fn input_hint(id: &CStr, hint: &CStr, buffer: &mut [u8]) -> bool {
    unsafe { ffi::emm_input_text_hint(p(id), p(hint), buffer.as_mut_ptr().cast(), buffer.len() as i32) }
}

pub fn text_disabled(text: &CStr) {
    unsafe { ffi::emm_text_disabled(p(text)) }
}

/// Grey wrapped text, or red for an error.
pub fn text_wrapped(text: &CStr, red: bool) {
    unsafe { ffi::emm_text_wrapped(p(text), red) }
}

/// Gives the widgets drawn inside `body` their own identity (rows of a list).
pub fn with_id(id: i32, body: impl FnOnce()) {
    unsafe { ffi::emm_push_id(id) };
    body();
    unsafe { ffi::emm_pop_id() };
}

pub fn align_text_to_frame() {
    unsafe { ffi::emm_align_text_to_frame() }
}

pub fn danger_button(label: &CStr) -> bool {
    unsafe { ffi::emm_danger_button(p(label)) }
}

/// The display-serif heading, wrapped at `wrap_font_units` times the font size.
pub fn title(text: &CStr, wrap_font_units: f32) {
    unsafe { ffi::emm_title(p(text), wrap_font_units) }
}

pub fn text(text: &CStr) {
    unsafe { ffi::emm_text(p(text)) }
}

pub fn text2(text: &CStr) {
    unsafe { ffi::emm_text2(p(text)) }
}

pub fn same_line() {
    unsafe { ffi::emm_same_line() }
}

pub fn dummy(width: f32, height: f32) {
    unsafe { ffi::emm_dummy(width, height) }
}

pub fn frame_height() -> f32 {
    unsafe { ffi::emm_frame_height() }
}

pub fn text_line_height() -> f32 {
    unsafe { ffi::emm_text_line_height() }
}

pub fn cursor_y() -> f32 {
    unsafe { ffi::emm_cursor_y() }
}

pub fn set_cursor_y(y: f32) {
    unsafe { ffi::emm_set_cursor_y(y) }
}

pub fn open_popup(id: &CStr) {
    unsafe { ffi::emm_open_popup(p(id)) }
}

/// A centred dialog without a title bar. `body` runs only while it is open and gets a way to close it.
pub fn modal(id: &CStr, body: impl FnOnce()) {
    unsafe {
        let opened = ffi::emm_modal_begin(p(id));
        if opened {
            body();
        }
        ffi::emm_modal_end(opened);
    }
}

pub fn close_popup() {
    unsafe { ffi::emm_close_popup() }
}

pub fn escape_pressed() -> bool {
    unsafe { ffi::emm_escape_pressed() }
}

/// The places "Klasörleri aç" opens; the numbers are EMM_FOLDER_* in rs_bridge.h.
pub const FOLDER_GAME: i32 = 0;
pub const FOLDER_MODS: i32 = 1;
pub const FOLDER_SAVE_BACKUPS: i32 = 2;
pub const FOLDER_GAME_SAVES: i32 = 3;
pub const FOLDER_LOADER_LOG: i32 = 4;

pub fn folder_ready(which: i32) -> bool {
    unsafe { ffi::emm_folder_ready(which) }
}

pub fn open_folder(which: i32) {
    unsafe { ffi::emm_open_folder(which) }
}

/// A text from the C side, copied; empty for a null pointer.
fn owned(text: *const c_char) -> String {
    if text.is_null() { String::new() } else { unsafe { CStr::from_ptr(text) }.to_string_lossy().into_owned() }
}

/// Text built at run time, for the calls that take a `&CStr`. A zero byte inside cuts it there.
pub fn c_text(text: &str) -> std::ffi::CString {
    let end = text.find('\0').unwrap_or(text.len());
    std::ffi::CString::new(&text[..end]).unwrap_or_default()
}

// --- "Mod yedeği" ---

pub struct ModBackupState {
    pub busy: bool,
    pub can_run: bool,
    pub game_running: bool,
    pub rows: i32,
}

pub struct ModBackupRow {
    pub when: String,
    pub size: String,
    pub asking: bool,
}

/// Each frame before drawing: takes in a finished job and rereads the list.
pub fn mod_backup_poll() {
    unsafe { ffi::emm_mod_backup_poll() }
}

pub fn mod_backup_state() -> ModBackupState {
    let mut s = std::mem::MaybeUninit::<ffi::ModBackupState>::uninit();
    let s = unsafe {
        ffi::emm_mod_backup_state(s.as_mut_ptr());
        s.assume_init()
    };
    ModBackupState { busy: s.busy, can_run: s.can_run, game_running: s.game_running, rows: s.rows }
}

pub fn mod_backup_row(index: i32) -> Option<ModBackupRow> {
    let mut r = std::mem::MaybeUninit::<ffi::ModBackupRow>::uninit();
    unsafe {
        if !ffi::emm_mod_backup_row(index, r.as_mut_ptr()) {
            return None;
        }
        let r = r.assume_init();
        Some(ModBackupRow { when: owned(r.when), size: owned(r.size), asking: r.asking })
    }
}

pub fn mod_backup_start() {
    unsafe { ffi::emm_mod_backup_start() }
}

/// The first click asks, the second one restores.
pub fn mod_backup_restore_click(index: i32) {
    unsafe { ffi::emm_mod_backup_restore_click(index) }
}

pub fn mod_backup_show(index: i32) {
    unsafe { ffi::emm_mod_backup_show(index) }
}

// --- "Yönetici güncellemesi" ---

pub struct SelfUpdate {
    pub repo: String,
    pub status: String,
    pub busy: bool,
    pub newer: bool,
    pub status_bad: bool,
}

pub fn self_update() -> SelfUpdate {
    let mut s = std::mem::MaybeUninit::<ffi::SelfUpdate>::uninit();
    let s = unsafe {
        ffi::emm_self_update_state(s.as_mut_ptr());
        s.assume_init()
    };
    SelfUpdate { repo: owned(s.repo), status: owned(s.status), busy: s.busy, newer: s.newer, status_bad: s.status_bad }
}

/// What the user typed: owner/repo or a link. Stored and saved.
pub fn self_update_set_repo(typed: &CStr) {
    unsafe { ffi::emm_self_update_set_repo(p(typed)) }
}

pub fn self_update_check() {
    unsafe { ffi::emm_self_update_check() }
}

pub fn self_update_open_page() {
    unsafe { ffi::emm_self_update_open_page() }
}
