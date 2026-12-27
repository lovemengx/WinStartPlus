#pragma once
#include <windows.h>

namespace plusmenu::update {
inline constexpr wchar_t migrationCommand[] = L"--migrate-admin ";
enum class Migration { Updated, Cancelled, Unchanged, Restored, Failed };
bool canMigrate(HWND prior);
Migration migrate(HWND prior);
int migrationWorker(const wchar_t* args);
} // namespace plusmenu::update
