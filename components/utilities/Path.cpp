#include <string>

#include "Path.h"

std::filesystem::path Path::fromUtf8(const char *utf8Path)
{
	if (utf8Path == nullptr)
	{
		return std::filesystem::path();
	}

	return Path::fromUtf8(std::string_view(utf8Path));
}

std::filesystem::path Path::fromUtf8(std::string_view utf8Path)
{
	if (utf8Path.empty())
	{
		return std::filesystem::path();
	}

	// char8_t construction is defined as UTF-8 on every platform, including
	// Windows where path(std::string) would use the ANSI code page.
	const char8_t *utf8Bytes = reinterpret_cast<const char8_t*>(utf8Path.data());
	return std::filesystem::path(utf8Bytes, utf8Bytes + utf8Path.size());
}

std::string Path::toUtf8(const std::filesystem::path &path)
{
	const std::u8string utf8 = path.u8string();
	return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
}

std::string Path::toUtf8Generic(const std::filesystem::path &path)
{
	const std::u8string utf8 = path.generic_u8string();
	return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
}

bool Path::isAbsolute(const char *path)
{
	return Path::fromUtf8(path).is_absolute();
}

bool Path::isRelative(const char *path)
{
	return Path::fromUtf8(path).is_relative();
}
