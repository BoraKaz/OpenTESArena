#pragma once

#include <filesystem>
#include <string>
#include <string_view>

// Paths stored by the engine are UTF-8. On Windows, constructing a
// std::filesystem::path from std::string or const char* interprets those bytes
// with the active ANSI code page, so accented paths have to be converted here.
namespace Path
{
	std::filesystem::path fromUtf8(const char *utf8Path);
	std::filesystem::path fromUtf8(std::string_view utf8Path);
	std::string toUtf8(const std::filesystem::path &path);
	std::string toUtf8Generic(const std::filesystem::path &path);

	bool isAbsolute(const char *path);
	bool isRelative(const char *path);
}
