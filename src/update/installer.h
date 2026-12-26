#pragma once
#include "releases.h"
#include <filesystem>
namespace plusmenu::update {
namespace fs = std::filesystem;
fs::path executable();
bool validImage(const fs::path& path, Version version);
bool replace(const fs::path& target, const fs::path& backup, const Release& r, std::string_view bytes);
bool restore(const fs::path& target, const fs::path& backup);
bool removeCommittedBackup(const fs::path& backup);
void restart();
void cleanupPrevious(const wchar_t* args);
fs::path previous();
} // namespace plusmenu::update
