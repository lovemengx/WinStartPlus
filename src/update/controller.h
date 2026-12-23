#pragma once
#include <windows.h>
namespace plusmenu::update {
inline constexpr UINT_PTR hourly = 20, poll = 21, openDialog = 22;
void start(HWND window);
void timer(HWND window, WPARAM id);
void prompt(HWND window);
bool restarting();
} // namespace plusmenu::update
