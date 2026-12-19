//! "Ayarlar" > "Yönetici güncellemesi": the GitHub repository the manager is published in, and a check for a newer release.
//! Only drawn by the online edition; the check itself runs on the C++ side.

use crate::ui::{self, tx};
use std::cell::RefCell;
use std::ffi::CStr;

const INPUT_SIZE: usize = 160;

struct Input {
    buffer: [u8; INPUT_SIZE],
    loaded: bool,
}

impl Input {
    fn set(&mut self, text: &str) {
        let bytes = text.as_bytes();
        let n = bytes.len().min(INPUT_SIZE - 1);
        self.buffer[..n].copy_from_slice(&bytes[..n]);
        self.buffer[n..].fill(0);
    }

    fn typed(&self) -> &CStr {
        CStr::from_bytes_until_nul(&self.buffer).unwrap_or_default()
    }
}

thread_local! {
    static INPUT: RefCell<Input> = const { RefCell::new(Input { buffer: [0; INPUT_SIZE], loaded: false }) };
}

pub fn draw() {
    INPUT.with_borrow_mut(|input| {
        if !input.loaded {
            input.set(&ui::self_update().repo);
            input.loaded = true;
        }
        ui::begin_setting(
            c"set_self_update",
            tx(c"Yönetici güncellemesi", c"Manager updates"),
            tx(
                c"Bu programın yayınlandığı GitHub deposunu yaz (sahip/depo ya da bağlantı). Başlangıçta yeni sürüm varsa haber verilir; kurulum otomatik yapılmaz, indirme sayfası açılır.",
                c"Enter the GitHub repository this program is published in (owner/repo or a link). You are told at start-up if there is a new version; nothing installs by itself, the download page opens.",
            ),
        );
        if ui::input_hint(c"##update_repo", tx(c"ör. kullanici/EldenModManager", c"e.g. user/EldenModManager"), &mut input.buffer) {
            ui::self_update_set_repo(input.typed());
            input.set(&ui::self_update().repo); // shown the way it was understood
        }
        let state = ui::self_update();
        if ui::button_enabled(tx(c"Şimdi kontrol et", c"Check now"), !state.busy && !state.repo.is_empty()) {
            ui::self_update_check();
        }
        if state.newer {
            ui::same_line();
            if ui::primary_button(tx(c"İndirme sayfasını aç", c"Open download page")) {
                ui::self_update_open_page();
            }
        }
        if !state.status.is_empty() {
            ui::text_wrapped(&ui::c_text(&state.status), state.status_bad);
        }
        ui::end_card();
    });
}

/// Called by self_update_view.cpp in place of the C++ page.
#[unsafe(no_mangle)]
pub extern "C" fn emm_draw_settings_self_update() {
    draw();
}
