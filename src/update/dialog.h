#pragma once
#include "releases.h"
#include <windows.h>
namespace plusmenu::update {
enum class Refresh {
    Pending,
    Newer,
    Unchanged,
    Retained,
    Failed,
    Withdrawn
};
using ReviewPoll = Refresh (*)(HWND);
enum class Confirmation {
    DisableStartup,
    ExitAndClean,
    EnableAdmin
};
bool confirm(HWND owner, Confirmation action);
void showAbout(HWND owner);
INT_PTR showDialog(HWND owner, const Releases& releases, ReviewPoll pollReview);
} // namespace plusmenu::update
