#pragma once
#include "releases.h"
#include <filesystem>
namespace plusmenu::update {
namespace fs = std::filesystem;
fs::path executable();
bool validImage(const fs::path& path, Version version);
bool install(const Release& release, std::string_view bytes);
void restart();
void cleanupPrevious(const wchar_t* args);
} // namespace plusmenu::update
