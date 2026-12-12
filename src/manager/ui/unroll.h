#pragma once
// Lists that open like a scroll: they unroll downwards in 240 ms (ease-out quint), rows fading in 25 ms apart, with a
// thin gold edge at the rolling end, and roll back up in 160 ms. Off with the animation switch.
#include <imgui.h>

namespace ui {

inline constexpr float k_unroll_open = 0.24f, k_unroll_close = 0.16f; // seconds

float unroll_ease(float p, bool opening);             // p: 0 rolled up .. 1 open, running linearly with the clock
void unroll_edge(float x0, float x1, float y, float alpha); // the gold line at the rolling end

// Drop-in for ImGui's calls of the same names; close each with its end_ twin only when it returned true.
bool begin_combo(const char* label, const char* preview);
void end_combo();
bool begin_popup(const char* id);
bool begin_popup_context_item(const char* id);
void end_popup();
bool begin_menu(const char* label);
void end_menu();

} // namespace ui
