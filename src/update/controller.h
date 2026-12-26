#pragma once
#include <windows.h>
namespace plusmenu::update {
inline constexpr UINT_PTR hourly = 20, poll = 21, openDialog = 22;
void start(HWND window);
void cancelCheck();
bool canCheckNow();
void checkNow(HWND window, void (*notify)(const wchar_t*));
void timer(HWND window, WPARAM id);
void prompt(HWND window);
bool restarting();
} // namespace plusmenu::update
