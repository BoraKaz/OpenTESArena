#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "components/utilities/Buffer.h"
#include "components/utilities/Directory.h"
#include "components/utilities/File.h"
#include "components/utilities/KeyValueFile.h"
#include "components/utilities/Path.h"
#include "components/vfs/manager.hpp"

namespace
{
	int g_failures = 0;

	void Check(bool condition, const char *message)
	{
		if (!condition)
		{
			std::cerr << message << '\n';
			g_failures++;
		}
	}

	bool EndsWithPath(const std::string &value, const std::string &expected)
	{
		if (value == expected)
		{
			return true;
		}

		if (value.size() < expected.size())
		{
			return false;
		}

		const size_t offset = value.size() - expected.size();
		if (value.compare(offset, expected.size(), expected) != 0)
		{
			return false;
		}

		return (offset == 0) || (value[offset - 1] == '/');
	}

	bool HasPath(const std::vector<std::string> &values, const std::string &expected)
	{
		for (int i = 0; i < static_cast<int>(values.size()); i++)
		{
			if (EndsWithPath(values[i], expected))
			{
				return true;
			}
		}

		return false;
	}

	bool ContainsPath(const std::vector<std::string> &values, const std::string &expected)
	{
		if (HasPath(values, expected))
		{
			return true;
		}

		std::cerr << "Missing \"" << expected << "\". Found:\n";
		for (int i = 0; i < static_cast<int>(values.size()); i++)
		{
			std::cerr << "  " << values[i] << '\n';
		}

		return false;
	}

	const char *Jatek()
	{
		return "J\xC3\xA1t\xC3\xA9kok";
	}

	const char *Igry()
	{
		return "\xD0\x98\xD0\xB3\xD1\x80\xD1\x8B";
	}

	void TestPathRoundTrip()
	{
		const std::string combined = std::string("D:/") + Jatek() + "/" + Igry() + "/options/options-default.txt";
		const std::filesystem::path fsPath = Path::fromUtf8(combined);
		const std::string generic = Path::toUtf8Generic(fsPath);
		Check(generic == combined, "Path generic UTF-8 round trip");

		const std::string native = Path::toUtf8(fsPath);
		Check(native.find(Jatek()) != std::string::npos, "Path native keeps accented characters");
		Check(native.find(Igry()) != std::string::npos, "Path native keeps Cyrillic characters");
		Check(Path::isRelative(Jatek()), "Accented relative path");

#ifdef _WIN32
		const std::string absolute = std::string("C:/") + Jatek() + "/options-default.txt";
		Check(Path::isAbsolute(absolute.c_str()), "Windows accented path is absolute");
		Check(Path::isAbsolute(combined.c_str()), "Windows drive path is absolute");
#else
		const std::string absolute = std::string("/tmp/") + Jatek() + "/options-default.txt";
		Check(Path::isAbsolute(absolute.c_str()), "Absolute accented path");
		Check(Path::isRelative(combined.c_str()), "Drive-looking path is relative off Windows");
#endif
	}

	void TestFilesAndVfs()
	{
		const std::filesystem::path tempRoot = std::filesystem::temp_directory_path();
		const std::string folderName = std::string("opentesarena-utf8-") + Jatek();
		const std::string root = Path::toUtf8Generic(tempRoot / Path::fromUtf8(folderName));
		const std::string nested = root + "/" + Igry();

		std::error_code cleanupCode;
		std::filesystem::remove_all(Path::fromUtf8(root), cleanupCode);

		Directory::createRecursively(nested.c_str());
		Check(Directory::exists(root.c_str()), "Accented directory exists");
		Check(Directory::exists(nested.c_str()), "Cyrillic directory exists");

		const std::string optionsPath = root + "/options-default.txt";
		const std::string optionsText = std::string("[Graphics]\nScreenWidth=1280\nArenaPaths=D:/") + Jatek() + "/ARENA\n";
		Check(File::writeAllText(optionsPath.c_str(), optionsText.c_str()), "Write options-default.txt");
		Check(File::exists(optionsPath.c_str()), "options-default.txt exists");
		Check(File::readAllText(optionsPath.c_str()) == optionsText, "Read options-default.txt");

		const Buffer<std::byte> optionBytes = File::readAllBytes(optionsPath.c_str());
		const std::string optionBytesText(reinterpret_cast<const char*>(optionBytes.begin()), static_cast<size_t>(optionBytes.getCount()));
		Check(optionBytesText == optionsText, "Read options-default.txt bytes");

		const std::string copiedPath = root + "/options-copy.txt";
		File::copy(optionsPath.c_str(), copiedPath.c_str());
		Check(File::readAllText(copiedPath.c_str()) == optionsText, "Copy accented file");

		const std::string notePath = root + "/note.TXT";
		Check(File::writeAllText(notePath.c_str(), "hello"), "Write note.TXT");
		const std::string nestedRelative = std::string(Igry()) + "/level.TXT";
		const std::string nestedPath = root + "/" + nestedRelative;
		Check(File::writeAllText(nestedPath.c_str(), "dungeon"), "Write nested level.TXT");

		const std::vector<std::string> listed = Directory::getFilesWithExtension(root.c_str(), ".TXT");
		Check(ContainsPath(listed, "note.TXT"), "Directory listing finds note.TXT");
		Check(!HasPath(listed, nestedRelative), "Directory listing is not recursive");
		Check(Directory::getFileCount(root.c_str()) >= 3, "Directory file count");

		KeyValueFile keyValueFile;
		Check(keyValueFile.init(optionsPath.c_str()), "KeyValueFile loads accented path");
		const KeyValueFileSection *section = keyValueFile.findSection("Graphics");
		Check(section != nullptr, "KeyValueFile section");
		int screenWidth = 0;
		std::string_view arenaPaths;
		if (section != nullptr)
		{
			Check(section->tryGetInteger("ScreenWidth", screenWidth), "ScreenWidth key");
			Check(section->tryGetString("ArenaPaths", arenaPaths), "ArenaPaths key");
		}

		Check(screenWidth == 1280, "ScreenWidth value");
		Check(arenaPaths.find(Jatek()) != std::string_view::npos, "ArenaPaths keeps accented characters");

		VFS::Manager &manager = VFS::Manager::get();
		manager.addDataPath(std::string(root));

		bool inBsa = true;
		Buffer<std::byte> bytes;
		Check(manager.exists(nestedRelative.c_str()), "VFS exists nested file");
		Check(manager.read(nestedRelative.c_str(), &bytes, &inBsa), "VFS read nested file");
		Check(inBsa == false, "VFS read is a loose file");
		const std::string readNested(reinterpret_cast<const char*>(bytes.begin()), static_cast<size_t>(bytes.getCount()));
		Check(readNested == "dungeon", "VFS bytes");

		const std::vector<std::string> vfsFiles = manager.listFilesWithExtension("TXT");
		Check(ContainsPath(vfsFiles, "note.TXT"), "VFS lists note.TXT");
		Check(ContainsPath(vfsFiles, nestedRelative), "VFS lists nested Cyrillic file");

		std::filesystem::remove_all(Path::fromUtf8(root), cleanupCode);
		Check(!cleanupCode, "Cleanup temp directory");
	}
}

int main()
{
	TestPathRoundTrip();
	TestFilesAndVfs();

	if (g_failures != 0)
	{
		std::cerr << g_failures << " utf8 path test(s) failed\n";
		return 1;
	}

	std::cout << "utf8 path tests passed\n";
	return 0;
}
