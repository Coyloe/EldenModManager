#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <string>
#include <vector>

void app_init(HWND hwnd);
void app_frame(); // one frame of UI, inside ImGui::NewFrame()/Render()
void app_background(); // instead of frames while the window is minimized
void app_drop(const std::vector<std::wstring>& paths); // files dropped on the window: install them
void app_drag_over(bool over);                         // files are being dragged over the window
void shutdown_preview();                               // preview_view.cpp: closing, frees every GPU object
void release_preview();                                // preview_view.cpp: drops the cached texture
