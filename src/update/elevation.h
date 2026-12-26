#pragma once
#include "releases.h"
#include <windows.h>
namespace plusmenu::update {
enum class Install {
    Direct,
    Pending,
    Ready,
    Cancelled,
    Failed
};
Install startInstall(HWND owner, const Release& release);
Install pollInstall(int& progress);
HANDLE takeRetiredImage();
bool finishInstall(bool commit);
bool rollback();
int installWorker(const wchar_t* args);
} // namespace plusmenu::update
