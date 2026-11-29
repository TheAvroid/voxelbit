#pragma once
#include <filesystem>
namespace Falcor { inline std::filesystem::path getRuntimeDirectory() { return std::filesystem::current_path(); } }
