//! "Ayarlar" > "Davranış": what happens when the game starts, delete confirmation, animations, guide, reset.

use crate::ui::{self, Settings, tx};

/// The options of this page only: the game folder, mods, favorites, folders and profiles stay.
fn reset(s: &mut Settings) {
    s.text_size = 100;
    s.after_launch = 0;
    s.confirm_delete = 1;
    s.animations = 1;
    s.backup_keep = 5;
    s.auto_backup = 0;
    s.detail_width = 0.0;
}

fn reset_dialog() {
    ui::modal(c"beh_reset_dialog", || {
        ui::title(tx(c"Ayarlar sıfırlansın mı?", c"Reset the settings?"), 30.0);
        ui::text2(tx(
            c"Oyun klasörü, modlar, favoriler, klasörler ve profiller değişmez.",
            c"The game folder, mods, favorites, folders and profiles do not change.",
        ));
        ui::dummy(0.0, 4.0);
        let ok = ui::danger_button(tx(c"Sıfırla", c"Reset"));
        if ok {
            let mut s = ui::settings();
            reset(&mut s);
            ui::set_settings(&s);
        }
        ui::same_line();
        if ui::button(tx(c"Vazgeç", c"Cancel")) || ui::escape_pressed() || ok {
            ui::close_popup();
        }
    });
}

pub fn draw() {
    let mut s = ui::settings();
    let before = s;

    ui::begin_setting(
        c"beh_launch",
        tx(c"Oyun açılınca", c"When the game starts"),
        tx(
            c"Oyun açıldıktan yaklaşık 15 saniye sonra bu pencereye ne olacağı. Tepsiye indirilen pencere, oyun kapanınca geri gelir.",
            c"What happens to this window about 15 seconds after the game starts. A window sent to the tray comes back when the game closes.",
        ),
    );
    let after = [
        tx(c"Açık kalsın", c"Keep open"),
        tx(c"Simge durumuna küçült", c"Minimize"),
        tx(c"Kapat", c"Close"),
        tx(c"Tepsiye indir", c"Send to tray"),
    ];
    ui::segmented(c"beh_after_launch", &mut s.after_launch, &after);
    ui::end_card();

    ui::begin_setting(
        c"beh_confirm",
        tx(c"Silmeden önce sor", c"Ask before deleting"),
        tx(
            c"Bir modu kaldırmadan önce onay ister. Dosyalar her durumda Geri Dönüşüm Kutusu'na taşınır.",
            c"Asks for confirmation before removing a mod. Files always go to the Recycle Bin.",
        ),
    );
    if ui::on_off(c"beh_confirm_delete", s.confirm_delete != 0) {
        s.confirm_delete ^= 1;
    }
    ui::end_card();

    ui::begin_setting(
        c"beh_motion",
        tx(c"Animasyonlar", c"Animations"),
        tx(
            c"Geçiş ve kayma hareketleri. Windows'ta animasyonlar kapalıysa burada açık olsa da oynamaz.",
            c"Fades and slides. If animations are off in Windows, they do not play even when on here.",
        ),
    );
    if ui::on_off(c"beh_animations", s.animations != 0) {
        s.animations ^= 1;
    }
    ui::end_card();

    // What the cards above changed is saved before the buttons below run, which read the settings again.
    if s != before {
        ui::set_settings(&s);
    }

    ui::begin_setting(
        c"beh_guide",
        tx(c"Başlangıç rehberi", c"Setup guide"),
        tx(
            c"Oyun klasörü, loader ve ilk mod için üç adımlık rehberi yeniden açar.",
            c"Reopens the three-step guide for the game folder, loader and first mod.",
        ),
    );
    if ui::button(tx(c"Rehberi göster", c"Show guide")) {
        ui::show_guide();
    }
    ui::end_card();

    ui::begin_setting(
        c"beh_reset",
        tx(c"Ayarları sıfırla", c"Reset settings"),
        tx(
            c"Bu sayfadaki seçenekleri ve panel genişliğini ilk hâline döndürür.",
            c"Restores the options on this page and the panel width to their defaults.",
        ),
    );
    if ui::button(tx(c"Ayarları sıfırla", c"Reset settings")) {
        ui::open_popup(c"beh_reset_dialog");
    }
    reset_dialog();
    ui::end_card();
}

/// Called by settings_view.cpp in place of the C++ page.
#[unsafe(no_mangle)]
pub extern "C" fn emm_draw_settings_behavior() {
    draw();
}
