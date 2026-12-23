#pragma once
#include "releases.h"
#include <windows.h>
namespace plusmenu::update {
INT_PTR showDialog(HWND owner, const Releases& releases);
}
