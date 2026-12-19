//! "Ayarlar" > "Yedekler ve klasörler": automatic save backup, how many to keep, the folders that open in Explorer.

use crate::ui::{self, tx};

/// The choices of "Tutulacak otomatik yedek sayısı".
const KEEP_COUNTS: [i32; 4] = [3, 5, 10, 20];

fn keep_count() {
    ui::begin_setting(
        c"set_backup_keep",
        tx(c"Tutulacak otomatik yedek sayısı", c"Automatic backups to keep"),
        tx(
            c"Fazlası, bir sonraki otomatik yedekte en eskiden başlayarak Geri Dönüşüm Kutusu'na taşınır. Elle aldığın yedeklere dokunulmaz.",
            c"Extra ones move to the Recycle Bin, oldest first, at the next automatic backup. Backups you make by hand are not touched.",
        ),
    );
    let mut s = ui::settings();
    // A hand-edited number in between shows as the choice below it.
    let mut current = 0;
    for (i, count) in KEEP_COUNTS.iter().enumerate().skip(1) {
        if s.backup_keep >= *count {
            current = i as i32;
        }
    }
    if ui::segmented(c"backup_keep", &mut current, &[c"3", c"5", c"10", c"20"]) {
        s.backup_keep = KEEP_COUNTS[current as usize];
        ui::set_settings(&s);
    }
    ui::end_card();
}

fn open_folders() {
    ui::begin_setting(
        c"set_folders",
        tx(c"Klasörleri aç", c"Open folders"),
        tx(
            c"Oyunun, modların ve yedeklerin durduğu yerler Dosya Gezgini'nde açılır.",
            c"Opens the places where the game, mods and backups are kept in File Explorer.",
        ),
    );
    if ui::button(tx(c"Oyun klasörü", c"Game folder")) {
        ui::open_folder(ui::FOLDER_GAME);
    }
    let rest = [
        (tx(c"Mod klasörü", c"Mod folder"), ui::FOLDER_MODS),
        (tx(c"Kayıt yedekleri", c"Save backups"), ui::FOLDER_SAVE_BACKUPS),
        (tx(c"Oyun kayıtları", c"Game saves"), ui::FOLDER_GAME_SAVES),
        (tx(c"Yükleyici günlüğü", c"Loader log"), ui::FOLDER_LOADER_LOG),
    ];
    for (label, which) in rest {
        if ui::wrapped_button(label, ui::folder_ready(which)) {
            ui::open_folder(which);
        }
    }
    ui::end_card();
}

pub fn draw() {
    let mut s = ui::settings();
    let explanation = format!(
        "{}{}{}",
        tx(c"Oyunu başlattığında kaydının yedeği alınır; son ", c"Your save is backed up when you start the game; the last ").to_str().unwrap_or(""),
        s.backup_keep,
        tx(c" otomatik yedek saklanır.", c" automatic backups are kept.").to_str().unwrap_or(""),
    );
    let explanation = ui::c_text(&explanation);
    ui::begin_setting(c"set_backup", tx(c"Kayıtları otomatik yedekle", c"Back up saves automatically"), &explanation);
    // The same setting as the switch on "Kayıtlar".
    if ui::on_off(c"auto_backup", s.auto_backup != 0) {
        s.auto_backup ^= 1;
        ui::set_settings(&s);
    }
    ui::end_card();

    keep_count();
    open_folders();
}

/// Called by settings_view.cpp in place of the C++ page.
#[unsafe(no_mangle)]
pub extern "C" fn emm_draw_settings_backups() {
    draw();
}
