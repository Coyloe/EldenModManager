//! "Ayarlar" > "Mod yedeği": a zip of the mod folder and loader settings, and putting it back.

use crate::ui::{self, tx};

pub fn draw() {
    ui::mod_backup_poll();
    ui::begin_setting(
        c"set_mod_backup",
        tx(c"Mod yedeği", c"Mod backup"),
        tx(
            c"Mod klasörünü ve loader ayarını tek bir zip dosyasına toplar. Oyun dosyaları ve kayıtlar dahil değildir. Geri yüklerken aynı adlı dosyaların üstüne yazılır, yedekte olmayan modlar silinmez.",
            c"Packs the mod folder and loader settings into one zip file. Game files and saves are not included. Restoring overwrites files with the same name; mods that are not in the backup are not deleted.",
        ),
    );
    let state = ui::mod_backup_state();
    let label = if state.busy { tx(c"Çalışıyor…", c"Working…") } else { tx(c"Modları yedekle", c"Back up mods") };
    ui::align_text_to_frame(); // the note beside the button sits on its centre line
    if ui::button_enabled(label, state.can_run) {
        ui::mod_backup_start();
    }
    if state.game_running {
        ui::same_line();
        ui::text_disabled(tx(c"Oyun açıkken kullanılamaz.", c"Not available while the game is running."));
    }
    for i in 0..state.rows {
        let Some(row) = ui::mod_backup_row(i) else { continue };
        ui::with_id(i, || {
            ui::align_text_to_frame();
            ui::text(&ui::c_text(&format!("{}  ·  {}", row.when, row.size)));
            ui::same_line();
            let restore = if row.asking { tx(c"Emin misin? Evet", c"Are you sure? Yes") } else { tx(c"Geri yükle", c"Restore") };
            if ui::button_enabled(restore, state.can_run) {
                ui::mod_backup_restore_click(i);
            }
            ui::same_line();
            if ui::button(tx(c"Klasörde göster", c"Show in folder")) {
                ui::mod_backup_show(i);
            }
        });
    }
    ui::end_card();
}

/// Called by settings_view.cpp in place of the C++ page.
#[unsafe(no_mangle)]
pub extern "C" fn emm_draw_settings_mod_backup() {
    draw();
}
