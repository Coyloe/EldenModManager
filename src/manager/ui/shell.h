// The window's frame, drawn like the game's menu: a dark ground with gold haze and embers, a centred row of
// engraved page titles on top, and a bar of state and actions at the bottom.
#pragma once
#include <imgui.h>

void open_tab(int tab);
void draw_backdrop();                      // first thing in the frame, behind everything
float draw_header();                       // returns its height in px; call at the window's top-left
float footer_height();
void draw_footer(float height);            // call at the window's bottom
void draw_page_veil(ImVec2 p0, ImVec2 p1, float strength); // the ground over a page that is changing (0..1)
