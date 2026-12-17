#pragma once

#include <cstddef>
#include <string>

#include "Buffer.h"

namespace File
{
	std::string readAllText(const char *filename);
	bool writeAllText(const char *filename, const char *text);
	Buffer<std::byte> readAllBytes(const char *filename);

	bool exists(const char *filename);

	void copy(const char *srcFilename, const char *dstFilename);
}
