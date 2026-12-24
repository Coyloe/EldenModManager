#pragma once
// "Lands Between" theme: the game's own menu look. Near-black warm brown ground, thin gold-grey frames, pale-gold text,
// one bright tarnished gold for the active entry. Green / red / orange only for state.
// One colour, one job: accent (gold) = active and selected, green = loaded and healthy, red = failure, orange = warning.
#include <imgui.h>
#include <initializer_list>
#include <string>

namespace ui {

inline bool animations = true; // "Ayarlar" switch; off: motion snaps, as when Windows animations are off

namespace col {
inline constexpr ImU32 window = IM_COL32(0x07, 0x07, 0x06, 255);      // the ground
inline constexpr ImU32 card = IM_COL32(0x0C, 0x0B, 0x0A, 255);        // panel body
inline constexpr ImU32 card_top = IM_COL32(0x10, 0x0F, 0x0C, 255);    // panel gradient, top
inline constexpr ImU32 card_foot = IM_COL32(0x09, 0x09, 0x08, 255);   // panel gradient, foot
inline constexpr ImU32 control = IM_COL32(0x1F, 0x1D, 0x18, 255);     // separators, input frames
inline constexpr ImU32 control_hot = IM_COL32(0x2B, 0x28, 0x21, 255);
inline constexpr ImU32 control_press = IM_COL32(0x39, 0x35, 0x2B, 255);
inline constexpr ImU32 lead = IM_COL32(0x1F, 0x1D, 0x18, 255);
inline constexpr ImU32 field = IM_COL32(0x07, 0x07, 0x06, 255);       // inside of inputs, lists and sliders: darker than the panel
inline constexpr ImU32 frame = IM_COL32(0x7E, 0x75, 0x58, 255);       // the thin gold-grey line around panels
inline constexpr ImU32 text = IM_COL32(0xDC, 0xD5, 0xC1, 255);        // pale gold
inline constexpr ImU32 text2 = IM_COL32(0x8E, 0x88, 0x75, 255);
inline constexpr ImU32 accent = IM_COL32(0xCF, 0xAC, 0x5E, 255);      // tarnished gold: active, selected
inline constexpr ImU32 accent_hot = IM_COL32(0xE6, 0xC5, 0x7C, 255);
inline constexpr ImU32 accent_press = IM_COL32(0x9C, 0x82, 0x40, 255);
inline constexpr ImU32 accent_ink = IM_COL32(0x14, 0x11, 0x0A, 255);  // text on gold
inline constexpr ImU32 rose = IM_COL32(0xC9, 0x8F, 0x7A, 255);        // rose gold, the rare accent
inline constexpr ImU32 green = IM_COL32(0x78, 0xB8, 0x8C, 255);
inline constexpr ImU32 red = IM_COL32(0xD9, 0x60, 0x4A, 255);
inline constexpr ImU32 orange = IM_COL32(0xE0, 0x90, 0x3C, 255);      // warnings
inline constexpr ImU32 info = IM_COL32(0xB4, 0xAD, 0x96, 255);        // neutral labels (kind, origin)
inline constexpr ImU32 gold = IM_COL32(0xEC, 0xDA, 0xA2, 255);        // the emblem and wordmark
inline constexpr ImU32 sidebar = IM_COL32(0x0A, 0x0A, 0x09, 255);     // header and footer bars, top
inline constexpr ImU32 sidebar_foot = IM_COL32(0x05, 0x05, 0x05, 255); // header and footer bars, bottom
inline constexpr ImU32 hairline = IM_COL32(0xDC, 0xD5, 0xC1, 20);     // borders: text colour at ~8%
inline constexpr ImU32 gold_line = IM_COL32(0xCF, 0xAC, 0x5E, 60);    // the active or focused edge
inline constexpr ImU32 selection = IM_COL32(0xCF, 0xAC, 0x5E, 30);    // selected list row: faint gold light
} // namespace col

enum class Tone { Green, Red, Orange, Grey, Info };
ImU32 tone_color(Tone t);

void apply_theme(float scale);
void load_fonts(float scale); // body (default), title, value, small
// Letters of names from outside (mods, characters) the fonts do not hold yet, Japanese for one: noted here, loaded by
// the host before the next frame.
void need_glyphs(const std::string& utf8);
bool fonts_outdated(); // also after a change to or from Chinese
bool has_chinese();    // is there a Chinese font on this PC?
ImFont* title_font(); // Segoe UI Semibold 20px (mod names, card titles)
ImFont* value_font(); // status pane values: Segoe UI Semibold 20px
ImFont* small_font();
float small_drop(); // how far below the top of a line in the current font small text starts, to stand on the same baseline
ImFont* brand_font(); // sidebar brand: embedded Cinzel 24px
ImFont* page_font();  // page titles: the display serif, large
void set_next_button_width(float w); // the next button fills w instead of fitting its label
// Every popup, modal and tooltip gets the panel frame by itself (apply_theme hooks it). frame_window draws it at once on
// the current popup, for the lists that unroll and keep a copy of themselves.
void frame_window();
// In a popup or tooltip with no wrap set: wraps at the dialog width. True when pushed (then call PopTextWrapPos).
bool push_dialog_wrap();
void tooltip(const char* text);      // wrapped tooltip
void item_tooltip(const char* text); // the same, when the last item is hovered

bool primary_button(const char* label, bool enabled = true);   // solid amber; in a dialog Enter presses it too
bool button(const char* label, bool enabled = true);           // quiet surface with a hairline
bool cancel_button(const char* label);                         // in a dialog: a quiet button that Escape presses too
ImVec2 dialog_padding();                                       // the inner margin of every dialog, at the text size in use
bool arrow_button(const char* id, bool up, bool enabled = true); // square button with an up or down arrow
bool danger_button(const char* label, bool enabled = true);    // quiet surface, red text
bool toggle(const char* id, bool on, bool enabled = true);     // switch, emerald when on; true when clicked
void pill(const char* text, Tone tone, bool centered = false); // tinted capsule; centered: in the table column
float pill_width(const char* text);
void dot(Tone tone);                                           // small status dot, on the current line
void bullet_text(const char* text);                            // a quiet diamond and a wrapped line
void chevron(ImDrawList* dl, ImVec2 c, float r, float angle, ImU32 color); // thin arrow: 0 points right, pi / 2 down
bool section_header(const char* id, const char* label, bool default_open = false); // small grey heading that opens; true: open
void row_label(const char* text, float column);                // label left of a control, which then starts column px further
float label_column(std::initializer_list<const char*> labels); // wide enough for the longest of them
bool slider_int(const char* id, int* v, int lo, int hi, float width); // Ctrl+click types any value
void progress_bar(float done);                                 // 0..1, across the panel
// Tabs with a sliding amber underline; badges[i] > 0 draws a count capsule after label i.
bool segmented(const char* id, int* current, const char* const* labels, int count, const int* badges = nullptr);
float segmented_height();
float beside_tabs_y();                                         // how much lower a button starts so its text is level with the tabs'
void table_headers(unsigned centered = 0);                     // non-interactive header row; bit i set: column i centred
void text2_centered(const char* text);                         // secondary text centred in the table column
// The row the arrow keys, Page Up/Down, Home and End move to in a list of n rows; current -1: none yet. -1: no key for it.
// typing: the list's own search box has the keyboard, where Home and End belong to the text.
int list_key(int current, int n, bool typing = false);
bool list_enter();                                             // Enter for the chosen row
void row_hover(bool selected = false);                         // after a row's Selectable: faint tint while hovered; selected: gold edge
void field(const char* label, const std::string& value);     // small grey label over wrapped value (detail panels)
void text2(const char* text);                                  // secondary (grey) text
void text2_clipped(const std::string& text, float width);     // secondary text cut with an ellipsis; full text on hover
void text_clipped(const std::string& text, float width);      // the same in the primary colour (list row names)
std::string cut(const std::string& text, float width);        // text, or as much of it as fits with an ellipsis
void title(const std::string& text, float wrap_x = 0);        // display serif heading, wrapped (0: at the panel edge)
// Label over a path or value: clicking the value returns true (the caller opens it), "Kopyala" copies it.
bool link_field(const char* label, const std::string& value);
void begin_card(const char* id, ImVec2 size = ImVec2(0, 0), bool auto_height = false);
void end_card();
// Status pane: a card lit from behind in the tone's colour (Grey = unlit); the light eases to a new tone.
void begin_pane(const char* id, ImVec2 size, Tone tone);
void end_pane();
void app_mark(float size, float alpha = 1.0f);                 // the app icon motif, drawn inline
ImU32 with_alpha(ImU32 c, float a);                              // c with its alpha set to a (0..1)
ImU32 mix(ImU32 a, ImU32 b, float t);                            // opaque blend, t = 0 gives a, 1 gives b
void diamond(ImDrawList* dl, ImVec2 c, float r, ImU32 fill);     // small cut gem
void chamfer_rect(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float cut, ImU32 fill, ImU32 line); // corners cut at 45 degrees; 0 alpha skips a part
// Panel: dark gradient, thin gold-grey frame with an inner hairline and gold corner brackets; light 0..1 warms the frame.
void frame_box(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float alpha, float light, bool fill = true);
// Letter-spaced text (the engraved capitals of titles and the menu): spacing in px after each letter.
float tracked_width(ImFont* f, float size, const char* text, float spacing);
void tracked_text(ImDrawList* dl, ImFont* f, float size, ImVec2 pos, ImU32 color, const char* text, float spacing);
// Staggered entrance: restart when a page opens; each item i then fades in 45 ms after the one before (350 ms long,
// ease-out). Returns 0..1; always 1 when animations are off.
void reveal_restart();
float reveal(int index);
// Eases a stored value toward target (frame-rate independent). moves: snaps when Windows animations are off.
float ease(ImGuiID key, float target, float rate = 16.0f, bool moves = true);
// A damped spring toward target (stiffness k, damping c; state under key and key + 1). Returns the position, speed in *vel.
float spring(ImGuiID key, float target, float k, float c, float* vel = nullptr);
// The gold bar under an open tab (two springs, stretches while it travels); x0 and x1 are the tab's text edges.
void stretch_bar(ImGuiID id, float x0, float x1, float y);
// Soft light around a rounded rect: 3 rings fading out (alpha 34/18/8 at full strength).
void glow(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 color, float strength, float rounding);
// Rounded rect with a vertical gradient.
void gradient_rect(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 top, ImU32 bottom, float rounding);

} // namespace ui
