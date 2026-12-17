#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "File.h"
#include "Path.h"
#include "../debug/Debug.h"

std::string File::readAllText(const char *filename)
{
	std::ifstream ifs(Path::fromUtf8(filename), std::ios::in | std::ios::binary);
	if (!ifs.is_open())
	{
		DebugLogErrorFormat("Couldn't open file \"%s\".", filename);
		return std::string();
	}

	ifs.seekg(0, std::ios::end);
	std::string text(ifs.tellg(), '\0');
	ifs.seekg(0, std::ios::beg);
	ifs.read(text.data(), text.size());
	
	return text;
}

bool File::writeAllText(const char *filename, const char *text)
{
	if ((filename == nullptr) || (text == nullptr))
	{
		DebugLogError("Couldn't write text file.");
		return false;
	}

	std::ofstream ofs(Path::fromUtf8(filename), std::ios::out | std::ios::binary | std::ios::trunc);
	if (!ofs.is_open())
	{
		DebugLogErrorFormat("Couldn't open file \"%s\" for writing.", filename);
		return false;
	}

	ofs.write(text, static_cast<std::streamsize>(std::strlen(text)));
	return ofs.good();
}

Buffer<std::byte> File::readAllBytes(const char *filename)
{
	std::ifstream ifs(Path::fromUtf8(filename), std::ios::in | std::ios::binary);
	if (!ifs.is_open())
	{
		DebugLogErrorFormat("Couldn't open file \"%s\".", filename);
		return Buffer<std::byte>();
	}

	ifs.seekg(0, std::ios::end);
	Buffer<std::byte> bytes(ifs.tellg());
	ifs.seekg(0, std::ios::beg);
	ifs.read(reinterpret_cast<char*>(bytes.begin()), bytes.getCount());

	return bytes;
}

bool File::exists(const char *filename)
{
	const std::filesystem::path path = Path::fromUtf8(filename);
	std::error_code code;
	bool success = std::filesystem::exists(path, code);
	if (code)
	{
		DebugLogWarning("Couldn't determine if path \"" + std::string(filename) + "\" exists: " + code.message());
		return false;
	}

	if (!success)
	{
		// Path doesn't point to anything.
		return false;
	}

	success = std::filesystem::is_regular_file(path, code);
	if (code)
	{
		DebugLog("Error determining if path \"" + std::string(filename) + "\" is a file: " + code.message());
		return false;
	}

	return success;
}

void File::copy(const char *srcFilename, const char *dstFilename)
{
	std::ifstream ifs(Path::fromUtf8(srcFilename), std::ios::binary);
	std::ofstream ofs(Path::fromUtf8(dstFilename), std::ios::binary);

	DebugAssertMsg(ifs.is_open(), "Cannot open \"" + std::string(srcFilename) + "\" for copying.");

	// Copy the source file to the destination.
	ofs << ifs.rdbuf();
}
