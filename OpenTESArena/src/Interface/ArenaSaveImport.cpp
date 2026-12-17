#include <algorithm>
#include <cctype>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

#include "ArenaSaveImport.h"
#include "GameWorldUiState.h"
#include "../Assets/BinaryAssetLibrary.h"
#include "../Assets/ExeData.h"
#include "../Audio/MusicLibrary.h"
#include "../Audio/MusicUtils.h"
#include "../Game/Game.h"
#include "../Player/ArenaPlayerUtils.h"
#include "../Sky/SkyGeneration.h"
#include "../Sky/SkyUtils.h"
#include "../Stats/ArenaStatUtils.h"
#include "../Stats/CharacterClassLibrary.h"
#include "../Stats/CharacterRaceLibrary.h"
#include "../Stats/PrimaryAttribute.h"
#include "../Time/ArenaDateUtils.h"
#include "../Weather/ArenaWeatherUtils.h"
#include "../Weather/WeatherDefinition.h"
#include "../World/ArenaWildUtils.h"
#include "../World/MapDefinition.h"
#include "../World/MapGeneration.h"
#include "../World/MapType.h"
#include "../WorldMap/ArenaLocationUtils.h"
#include "../WorldMap/ProvinceLibrary.h"

#include "components/debug/Debug.h"

namespace
{
	struct MatchedCity
	{
		ProvinceDefinitionID provinceDefID;
		int locationIndex;
	};

	template<size_t T>
	std::string ReadSaveString(const std::array<char, T> &chars)
	{
		size_t length = 0;
		while ((length < chars.size()) && (chars[length] != '\0'))
		{
			length++;
		}

		while ((length > 0) && (chars[length - 1] == ' '))
		{
			length--;
		}

		return std::string(chars.data(), length);
	}

	bool EqualsIgnoreCase(const std::string &a, const std::string &b)
	{
		if (a.size() != b.size())
		{
			return false;
		}

		for (size_t i = 0; i < a.size(); i++)
		{
			const unsigned char aChar = static_cast<unsigned char>(a[i]);
			const unsigned char bChar = static_cast<unsigned char>(b[i]);
			if (std::tolower(aChar) != std::tolower(bChar))
			{
				return false;
			}
		}

		return true;
	}

	int ClampToInt(uint32_t value)
	{
		if (value > static_cast<uint32_t>(std::numeric_limits<int>::max()))
		{
			return std::numeric_limits<int>::max();
		}

		return static_cast<int>(value);
	}

	std::optional<MatchedCity> FindCity(const std::string &cityName, int provinceID)
	{
		if (cityName.empty())
		{
			return std::nullopt;
		}

		const ProvinceLibrary &provinceLibrary = ProvinceLibrary::getInstance();
		std::optional<MatchedCity> nameOnly;

		for (int provinceIndex = 0; provinceIndex < provinceLibrary.getProvinceCount(); provinceIndex++)
		{
			const ProvinceDefinition &provinceDef = provinceLibrary.getDefinition(provinceIndex);
			for (int locationIndex = 0; locationIndex < static_cast<int>(provinceDef.locations.size()); locationIndex++)
			{
				const LocationDefinition &locationDef = provinceDef.locations[locationIndex];
				if (locationDef.type != LocationDefinitionType::City)
				{
					continue;
				}

				if (!EqualsIgnoreCase(locationDef.name, cityName))
				{
					continue;
				}

				MatchedCity match;
				match.provinceDefID = provinceIndex;
				match.locationIndex = locationIndex;
				if (provinceDef.originalProvinceIndex == provinceID)
				{
					return match;
				}

				if (!nameOnly.has_value())
				{
					nameOnly = match;
				}
			}
		}

		return nameOnly;
	}

	bool FindStartDungeon(ProvinceDefinitionID *outProvinceDefID, int *outLocationIndex)
	{
		const ProvinceLibrary &provinceLibrary = ProvinceLibrary::getInstance();
		const ProvinceDefinitionID centerProvinceDefID = provinceLibrary.findDefinitionIdIf(
			[](const ProvinceDefinition &provinceDef)
		{
			return provinceDef.originalProvinceIndex == ArenaLocationUtils::CENTER_PROVINCE_INDEX;
		});

		if (centerProvinceDefID < 0)
		{
			return false;
		}

		const ProvinceDefinition &provinceDef = provinceLibrary.getDefinition(centerProvinceDefID);
		for (int locationIndex = 0; locationIndex < static_cast<int>(provinceDef.locations.size()); locationIndex++)
		{
			const LocationDefinition &locationDef = provinceDef.locations[locationIndex];
			const bool isStartDungeon = (locationDef.type == LocationDefinitionType::MainQuestDungeon) &&
				(locationDef.mainQuest.type == LocationMainQuestDungeonDefinitionType::Start);
			if (isStartDungeon)
			{
				*outProvinceDefID = centerProvinceDefID;
				*outLocationIndex = locationIndex;
				return true;
			}
		}

		return false;
	}

	void ApplyDate(GameState &gameState, const ArenaTypes::SaveEngine::PlayerData &playerData)
	{
		const ExeData &exeData = BinaryAssetLibrary::getInstance().getExeData();
		const uint16_t year = playerData.dateTime[0];
		const uint16_t month = playerData.dateTime[1];
		const uint16_t day = playerData.dateTime[2];
		const uint16_t hour = playerData.dateTime[3];
		const uint16_t minute = playerData.dateTime[4];

		const bool hasCalendar = (year >= ArenaDateUtils::INITIAL_YEAR) && (year < 1000) &&
			(month >= 1) && (month <= ArenaDateUtils::MONTHS_PER_YEAR) &&
			(day >= 1) && (day <= ArenaDateUtils::DAYS_PER_MONTH);

		ArenaDateMinutes minutes = ArenaDateUtils::INITIAL_MINUTES;
		if (hasCalendar)
		{
			const int monthIndex = month - 1;
			const int dayIndex = day - 1;
			minutes = ArenaDateUtils::getDateFromModern(year, monthIndex, dayIndex, exeData);
			minutes += (static_cast<int>(hour) * 60) + static_cast<int>(minute);
		}
		else if (playerData.gameTime != 0)
		{
			minutes = static_cast<ArenaDateMinutes>(std::min(playerData.gameTime,
				static_cast<uint32_t>(std::numeric_limits<ArenaDateMinutes>::max())));
		}

		gameState.getDateTime().init(minutes);
	}

	ArenaWeatherType GetSavedWeather(uint8_t weatherFlags)
	{
		if ((weatherFlags & 0x80) == 0)
		{
			return ArenaWeatherType::Clear;
		}

		if ((weatherFlags & 0x02) != 0)
		{
			return ArenaWeatherType::Snow;
		}

		return ArenaWeatherType::Rain;
	}

	WeatherDefinition MakeWeather(Game &game, ArenaWeatherType weatherType, ArenaClimateType climateType, int currentDay)
	{
		const ArenaWeatherType filteredWeatherType = ArenaWeatherUtils::getFilteredWeatherType(weatherType, climateType);
		WeatherDefinition weatherDef;
		weatherDef.initFromClassic(filteredWeatherType, currentDay, game.random);
		return weatherDef;
	}

	bool QueueCity(Game &game, const MatchedCity &match, ArenaWeatherType weatherType)
	{
		const ProvinceLibrary &provinceLibrary = ProvinceLibrary::getInstance();
		const ProvinceDefinition &provinceDef = provinceLibrary.getDefinition(match.provinceDefID);
		const LocationDefinition &locationDef = provinceDef.locations[match.locationIndex];
		const LocationCityDefinition &cityDef = locationDef.city;

		MapGenerationCityInfo cityGenInfo;
		cityGenInfo.init(cityDef, provinceDef.originalProvinceIndex);

		const int currentDay = game.gameState.getDateTime().getDay();
		const WeatherDefinition weatherDef = MakeWeather(game, weatherType, cityDef.climateType, currentDay);
		const int starCount = SkyUtils::getStarCountFromDensity(game.options.getMisc_StarDensity());

		SkyGenerationExteriorInfo skyGenInfo;
		skyGenInfo.init(cityDef.climateType, weatherDef, currentDay, starCount, cityDef.citySeed,
			cityDef.skySeed, provinceDef.hasAnimatedDistantLand);

		MapDefinition mapDefinition;
		if (!mapDefinition.initCity(cityGenInfo, skyGenInfo, game.textureManager))
		{
			DebugLogErrorFormat("Couldn't init city \"%s\" from a saved game.", locationDef.name.c_str());
			return false;
		}

		const GameState::WorldMapLocationIDs worldMapLocationIDs(match.provinceDefID, match.locationIndex);
		game.gameState.queueMapDefChange(std::move(mapDefinition), std::nullopt, std::nullopt, VoxelInt2::Zero, worldMapLocationIDs, true, weatherDef);
		return true;
	}

	bool QueueWilderness(Game &game, const MatchedCity &match, const ArenaTypes::SaveEngine::PlayerData &playerData, ArenaWeatherType weatherType)
	{
		const ProvinceLibrary &provinceLibrary = ProvinceLibrary::getInstance();
		const ProvinceDefinition &provinceDef = provinceLibrary.getDefinition(match.provinceDefID);
		const LocationDefinition &locationDef = provinceDef.locations[match.locationIndex];
		const LocationCityDefinition &cityDef = locationDef.city;

		MapGenerationWildInfo wildGenInfo;
		wildGenInfo.init(cityDef, cityDef.citySeed);

		const int currentDay = game.gameState.getDateTime().getDay();
		const WeatherDefinition weatherDef = MakeWeather(game, weatherType, cityDef.climateType, currentDay);
		const int starCount = SkyUtils::getStarCountFromDensity(game.options.getMisc_StarDensity());

		SkyGenerationExteriorInfo skyGenInfo;
		skyGenInfo.init(cityDef.climateType, weatherDef, currentDay, starCount, cityDef.citySeed,
			cityDef.skySeed, provinceDef.hasAnimatedDistantLand);

		MapDefinition mapDefinition;
		if (!mapDefinition.initWild(wildGenInfo, skyGenInfo, game.textureManager))
		{
			DebugLogErrorFormat("Couldn't init wilderness \"%s\" from a saved game.", locationDef.name.c_str());
			return false;
		}

		int chunkX = ArenaWildUtils::WILD_WIDTH / 2;
		int chunkY = ArenaWildUtils::WILD_HEIGHT / 2;
		if ((playerData.wildBlockX < ArenaWildUtils::WILD_WIDTH) && (playerData.wildBlockY < ArenaWildUtils::WILD_HEIGHT))
		{
			chunkX = playerData.wildBlockX;
			chunkY = playerData.wildBlockY;
		}

		const CoordInt2 startCoord(ChunkInt2(chunkX, chunkY), VoxelInt2::Zero);
		const GameState::WorldMapLocationIDs worldMapLocationIDs(match.provinceDefID, match.locationIndex);
		game.gameState.queueMapDefChange(std::move(mapDefinition), startCoord, std::nullopt, VoxelInt2::Zero, worldMapLocationIDs, true, weatherDef);
		return true;
	}

	bool QueueInterior(Game &game, const std::string &mifName, const std::string &displayName, ProvinceDefinitionID provinceDefID, int locationIndex)
	{
		MapGenerationInteriorInfo interiorGenInfo;
		const std::optional<bool> rulerIsMale;
		const std::optional<uint16_t> doorVoxelOffset;
		interiorGenInfo.initPrefab(mifName, ArenaInteriorType::Dungeon, rulerIsMale, displayName, doorVoxelOffset);

		MapDefinition mapDefinition;
		if (!mapDefinition.initInterior(interiorGenInfo, game.textureManager))
		{
			DebugLogErrorFormat("Couldn't init interior \"%s\" from a saved game.", mifName.c_str());
			return false;
		}

		const GameState::WorldMapLocationIDs worldMapLocationIDs(provinceDefID, locationIndex);
		game.gameState.queueMapDefChange(std::move(mapDefinition), std::nullopt, std::nullopt, VoxelInt2::Zero, worldMapLocationIDs, true);
		return true;
	}

	bool QueueStartDungeon(Game &game)
	{
		ProvinceDefinitionID provinceDefID = -1;
		int locationIndex = -1;
		if (!FindStartDungeon(&provinceDefID, &locationIndex))
		{
			return false;
		}

		const ProvinceDefinition &provinceDef = ProvinceLibrary::getInstance().getDefinition(provinceDefID);
		const LocationDefinition &locationDef = provinceDef.locations[locationIndex];
		const std::string mifName = locationDef.mainQuest.mapFilename;
		return QueueInterior(game, mifName, locationDef.name, provinceDefID, locationIndex);
	}

	CharacterRaceDefinitionID FindRaceDefID(int originalRaceIndex)
	{
		const CharacterRaceLibrary &raceLibrary = CharacterRaceLibrary::getInstance();
		const CharacterRaceDefinitionID raceDefID = raceLibrary.findDefinitionIdIf(
			[originalRaceIndex](const CharacterRaceDefinition &raceDef)
		{
			return raceDef.originalRaceIndex == originalRaceIndex;
		});

		if (raceDefID >= 0)
		{
			return raceDefID;
		}

		return 0;
	}

	void ApplyPlayer(Game &game, const ArenaTypes::SaveEngine::NPCData &npc, const ArenaTypes::SaveEngine::PlayerData &playerData, const ArenaTypes::GameState &savedLevel)
	{
		const BinaryAssetLibrary &binaryAssetLibrary = BinaryAssetLibrary::getInstance();
		const ExeData &exeData = binaryAssetLibrary.getExeData();
		const CharacterClassLibrary &charClassLibrary = CharacterClassLibrary::getInstance();

		int originalRaceIndex = npc.raceID;
		if (originalRaceIndex >= 0x60)
		{
			originalRaceIndex -= 0x60;
		}

		const CharacterRaceDefinitionID raceDefID = FindRaceDefID(originalRaceIndex);
		int charClassDefID = npc.classID;
		if ((charClassDefID < 0) || (charClassDefID >= charClassLibrary.getDefinitionCount()))
		{
			charClassDefID = 0;
		}

		const bool male = npc.isFemale == 0;
		int portraitID = npc.face;
		if ((portraitID < 0) || (portraitID > 9))
		{
			portraitID = 0;
		}

		PrimaryAttributes attributes;
		attributes.init(raceDefID, male, exeData);
		Span<PrimaryAttribute> attributeView = attributes.getView();
		const int attributeCount = std::min(static_cast<int>(attributeView.getCount()), static_cast<int>(npc.currentAttributes.size()));
		for (int i = 0; i < attributeCount; i++)
		{
			attributeView[i].maxValue = ArenaStatUtils::scale256To100(npc.currentAttributes[i]);
		}

		int maxHealth = npc.maxHP;
		if (maxHealth <= 0)
		{
			maxHealth = 1;
		}

		int maxStamina = npc.stamina;
		if (maxStamina <= 0)
		{
			maxStamina = ArenaPlayerUtils::calculateMaxStamina(attributes.strength.maxValue, attributes.endurance.maxValue);
		}

		int maxSpellPoints = npc.maxSpellPoints;
		if (maxSpellPoints < 0)
		{
			maxSpellPoints = 0;
		}

		uint32_t goldValue = playerData.gold;
		if ((goldValue == 0) && (npc.gold != 0))
		{
			goldValue = npc.gold;
		}

		const std::string displayName = ReadSaveString(npc.name);
		Player &player = game.player;
		player.freePhysicsBody(game.physicsSystem);
		player.init(displayName, male, raceDefID, charClassDefID, portraitID, attributes, maxHealth, maxStamina, maxSpellPoints,
			ClampToInt(goldValue), game.options.getMisc_GhostMode(), exeData, game.physicsSystem);

		player.level = (npc.level > 0) ? npc.level : 1;
		player.experience = ClampToInt(npc.experience);
		if (npc.hp > 0)
		{
			player.currentHealth = npc.hp;
		}

		if (npc.stamina > 0)
		{
			player.currentStamina = npc.stamina;
		}

		player.currentSpellPoints = npc.spellPoints;

		for (size_t i = 0; i < playerData.keyRing.size(); i++)
		{
			const uint8_t keyID = playerData.keyRing[i];
			if ((keyID != 0) && (keyID != 0xFF))
			{
				player.addToKeyInventory(keyID);
			}
		}

		const uint16_t rawAngle = (savedLevel.playerAngle != 0) ? savedLevel.playerAngle : playerData.angle;
		const Degrees yaw = (static_cast<double>(rawAngle) * 360.0) / 4096.0;
		player.setCameraFrameFromAngles(yaw, 0.0);
	}

	void QueueMusic(GameState &gameState)
	{
		GameState::SceneChangeMusicFunc musicFunc = [](Game &game)
		{
			const MusicLibrary &musicLibrary = MusicLibrary::getInstance();
			GameState &gameState = game.gameState;
			const MapType mapType = gameState.getActiveMapType();
			const bool isExterior = (mapType == MapType::City) || (mapType == MapType::Wilderness);

			const MusicDefinition *musicDef = nullptr;
			if (isExterior)
			{
				musicDef = MusicUtils::getExteriorMusicDefinition(gameState.getWeatherDefinition(), gameState.getDateTimeClock(), game.random);
			}
			else
			{
				const MapSubDefinition &mapSubDef = gameState.getActiveMapDef().getSubDefinition();
				const ArenaInteriorType interiorType = mapSubDef.interior.interiorType;
				const InteriorMusicType interiorMusicType = MusicUtils::getInteriorMusicType(interiorType);
				musicDef = musicLibrary.getRandomMusicDefinitionIf(MusicType::Interior,
					game.random, [interiorMusicType](const MusicDefinition &def)
				{
					DebugAssert(def.type == MusicType::Interior);
					const InteriorMusicDefinition &interiorMusicDef = def.interior;
					return interiorMusicDef.type == interiorMusicType;
				});
			}

			return musicDef;
		};

		GameState::SceneChangeMusicFunc jingleMusicFunc = [](Game &game)
		{
			const MusicLibrary &musicLibrary = MusicLibrary::getInstance();
			GameState &gameState = game.gameState;
			const MapType mapType = gameState.getActiveMapType();
			const LocationDefinition &locationDef = gameState.getLocationDefinition();
			const bool isCity = (mapType == MapType::City) && (locationDef.type == LocationDefinitionType::City);

			const MusicDefinition *musicDef = nullptr;
			if (isCity)
			{
				const LocationCityDefinition &cityDef = locationDef.city;
				musicDef = musicLibrary.getRandomMusicDefinitionIf(MusicType::Jingle,
					game.random, [&cityDef](const MusicDefinition &def)
				{
					DebugAssert(def.type == MusicType::Jingle);
					const JingleMusicDefinition &jingleMusicDef = def.jingle;
					return (jingleMusicDef.cityType == cityDef.type) && (jingleMusicDef.climateType == cityDef.climateType);
				});
			}

			return musicDef;
		};

		gameState.queueMusicOnSceneChange(musicFunc, jingleMusicFunc);
	}
}

std::string ArenaSaveImport::tryEnterGame(Game &game, const ArenaTypes::SaveEngine &saveEngine, const ArenaTypes::SaveGame &saveGame)
{
	const ArenaTypes::SaveEngine::NPCData &npc = saveEngine.player;
	const ArenaTypes::SaveEngine::PlayerData &playerData = saveEngine.playerData;
	const ArenaTypes::GameState &savedLevel = saveGame.gameState;
	const std::string characterName = ReadSaveString(npc.name);
	const std::string cityName = ReadSaveString(playerData.currentCity.cityName);
	const std::string savedMifName = ReadSaveString(savedLevel.mifName);
	const std::optional<MatchedCity> city = FindCity(cityName, playerData.currentCity.provinceID);

	const bool inStartDungeon = playerData.flags7 == 1;
	const bool inWilderness = (savedLevel.flags4 & 0x0200) != 0;
	const bool inDungeon = ((playerData.flags2 & 0x0800) != 0) && !inStartDungeon && !inWilderness;

	game.gameState.init(game.arenaRandom);
	ApplyDate(game.gameState, playerData);

	const ArenaWeatherType weatherType = GetSavedWeather(savedLevel.weatherFlags);
	bool queued = false;
	if (inStartDungeon)
	{
		queued = QueueStartDungeon(game);
	}
	else if (inWilderness && city.has_value())
	{
		queued = QueueWilderness(game, *city, playerData, weatherType);
	}
	else if (inDungeon && !savedMifName.empty())
	{
		ProvinceDefinitionID provinceDefID = -1;
		int locationIndex = -1;
		if (city.has_value())
		{
			provinceDefID = city->provinceDefID;
			locationIndex = city->locationIndex;
		}
		else if (!FindStartDungeon(&provinceDefID, &locationIndex))
		{
			provinceDefID = -1;
		}

		if (provinceDefID >= 0)
		{
			const std::string levelName = ReadSaveString(savedLevel.levelName);
			queued = QueueInterior(game, savedMifName, levelName, provinceDefID, locationIndex);
		}
	}

	if (!queued && city.has_value())
	{
		queued = QueueCity(game, *city, weatherType);
	}

	if (!queued)
	{
		const std::string who = characterName.empty() ? std::string("this character") : characterName;
		if (!cityName.empty())
		{
			return "Decoded " + who + "\nbut \"" + cityName + "\" is not on the world map.";
		}

		return "Decoded " + who + "\nbut the saved location is not available.";
	}

	ApplyPlayer(game, npc, playerData, savedLevel);
	QueueMusic(game.gameState);
	game.setNextContext(GameWorldUI::ContextName);
	return std::string();
}
