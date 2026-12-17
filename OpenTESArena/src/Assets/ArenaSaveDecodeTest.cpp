#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "ArenaSave.h"
#include "ArenaTypes.h"

#include "components/utilities/Bytes.h"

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

	void WriteU16(uint8_t *dst, uint16_t value)
	{
		dst[0] = static_cast<uint8_t>(value);
		dst[1] = static_cast<uint8_t>(value >> 8);
	}

	void WriteU32(uint8_t *dst, uint32_t value)
	{
		dst[0] = static_cast<uint8_t>(value);
		dst[1] = static_cast<uint8_t>(value >> 8);
		dst[2] = static_cast<uint8_t>(value >> 16);
		dst[3] = static_cast<uint8_t>(value >> 24);
	}

	void Scramble(uint8_t *bytes, size_t length)
	{
		uint16_t buffer = static_cast<uint16_t>(length);
		for (size_t i = 0; i < length; i++)
		{
			const uint8_t key = Bytes::ror(buffer, buffer & 0xF) & 0xFF;
			bytes[i] ^= key;
			buffer--;
		}
	}

	void TestGameState()
	{
		constexpr int weatherOffset = 1;
		constexpr int levelNameOffset = 1934;
		constexpr int mifNameOffset = 2167;
		constexpr int flags4Offset = 2194;
		constexpr int playerXOffset = 2248;
		constexpr int playerZOffset = 2250;
		constexpr int playerYOffset = 2252;
		constexpr int playerAngleOffset = 2258;
		constexpr int triggerCountOffset = 3422;

		std::array<uint8_t, ArenaTypes::GameState::SIZE> buffer{};
		buffer[weatherOffset] = 0x82;
		buffer[2] = 3;
		std::memcpy(buffer.data() + levelNameOffset, "Test Level", 10);
		std::memcpy(buffer.data() + mifNameOffset, "START.MIF", 9);
		WriteU16(buffer.data() + flags4Offset, 0x0200);
		WriteU16(buffer.data() + playerXOffset, 0x1234);
		WriteU16(buffer.data() + playerZOffset, 0x0010);
		WriteU16(buffer.data() + playerYOffset, 0x5678);
		WriteU16(buffer.data() + playerAngleOffset, 1024);
		buffer[triggerCountOffset] = 9;

		ArenaTypes::GameState gameState;
		gameState.init(buffer.data());

		Check(gameState.weatherFlags == 0x82, "GameState weather flags");
		Check(gameState.playerFloor == 3, "GameState floor");
		Check(std::strcmp(gameState.levelName.data(), "Test Level") == 0, "GameState level name");
		Check(std::strcmp(gameState.mifName.data(), "START.MIF") == 0, "GameState mif name");
		Check(gameState.flags4 == 0x0200, "GameState wilderness flag");
		Check(gameState.playerX == 0x1234, "GameState player X");
		Check(gameState.playerZ == 0x0010, "GameState player Z");
		Check(gameState.playerY == 0x5678, "GameState player Y");
		Check(gameState.playerAngle == 1024, "GameState player angle");
		Check(gameState.triggerCount == 9, "GameState trigger count");
	}

	void TestNpcSprite()
	{
		std::array<uint8_t, ArenaTypes::SaveEngine::NPCSprite::SIZE> buffer{};
		buffer[12] = 7;
		WriteU16(buffer.data() + 15, 0x4000);

		ArenaTypes::SaveEngine::NPCSprite sprite;
		sprite.init(buffer.data());
		Check(sprite.flat == 7, "NPC sprite flat");
		Check(sprite.flags == 0x4000, "NPC sprite flags");
	}

	void TestNames()
	{
		std::array<uint8_t, ArenaTypes::Names::SIZE> buffer{};
		const char *name = "Jagar Tharn";
		const int entryIndex = 3;
		std::memcpy(buffer.data() + (ArenaTypes::Names::Entry::SIZE * entryIndex), name, std::strlen(name));

		ArenaTypes::Names names;
		names.init(buffer.data());
		Check(std::strcmp(names.entries[entryIndex].name.data(), name) == 0, "NAMES.DAT entry");
	}

	void TestSaveEngineRoundTrip()
	{
		constexpr size_t scrambledSize = ArenaTypes::SaveEngine::NPCData::SIZE + ArenaTypes::SaveEngine::PlayerData::SIZE;
		constexpr int nameOffset = 9;
		constexpr int npcGoldOffset = 1031;
		constexpr int experienceOffset = 1033;
		constexpr int playerGoldOffset = ArenaTypes::SaveEngine::NPCData::SIZE;
		constexpr int cityNameOffset = playerGoldOffset + 1120;
		constexpr int lootCountOffset = playerGoldOffset + 2608;

		std::array<uint8_t, ArenaTypes::SaveEngine::SIZE> buffer{};
		buffer[4] = 0x62;
		buffer[5] = 4;
		buffer[6] = 7;
		buffer[7] = 1;
		std::memcpy(buffer.data() + nameOffset, "Ria Silmane", 11);
		WriteU16(buffer.data() + npcGoldOffset, 250);
		WriteU32(buffer.data() + experienceOffset, 1000);
		WriteU32(buffer.data() + playerGoldOffset, 123456);
		std::memcpy(buffer.data() + cityNameOffset, "Imperial City", 13);
		buffer[lootCountOffset] = 9;
		Scramble(buffer.data(), scrambledSize);

		ArenaTypes::SaveEngine saveEngine;
		saveEngine.init(buffer.data());

		Check(saveEngine.player.raceID == 0x62, "scrambled race");
		Check(saveEngine.player.classID == 4, "scrambled class");
		Check(saveEngine.player.level == 7, "scrambled level");
		Check(saveEngine.player.isFemale == 1, "scrambled sex");
		Check(std::strcmp(saveEngine.player.name.data(), "Ria Silmane") == 0, "scrambled name");
		Check(saveEngine.player.gold == 250, "scrambled npc gold");
		Check(saveEngine.player.experience == 1000, "scrambled experience");
		Check(saveEngine.playerData.gold == 123456, "scrambled player gold");
		Check(std::strcmp(saveEngine.playerData.currentCity.cityName.data(), "Imperial City") == 0, "scrambled city");
		Check(saveEngine.playerData.lootRecordCount == 9, "player data end byte");
	}

	void TestShortFileIsRejected()
	{
		const std::filesystem::path directory = "/tmp/arena-save-decode-test";
		std::filesystem::create_directories(directory);
		const std::filesystem::path savePath = directory / "SAVEGAME.00";
		std::ofstream output(savePath, std::ios::binary | std::ios::trunc);
		const char bytes[] = { 'x', 'y' };
		output.write(bytes, sizeof(bytes));
		output.close();

		const std::unique_ptr<ArenaTypes::SaveGame> saveGame = ArenaSave::loadSAVEGAME(directory.string() + "/", 0);
		Check(saveGame == nullptr, "short SAVEGAME should be rejected");
	}
}

int main()
{
	TestGameState();
	TestNpcSprite();
	TestNames();
	TestSaveEngineRoundTrip();
	TestShortFileIsRejected();

	if (g_failures != 0)
	{
		std::cerr << g_failures << " save decode checks failed\n";
		return 1;
	}

	std::cout << "arena save decode tests passed\n";
	return 0;
}
