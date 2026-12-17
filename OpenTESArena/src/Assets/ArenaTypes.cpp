#include <algorithm>
#include <tuple>

#include "ArenaTypes.h"

#include "components/debug/Debug.h"
#include "components/utilities/Bytes.h"

namespace
{
	// Walks a save record without copying a padded C++ struct.
	class SaveCursor
	{
	private:
		const uint8_t *ptr;
	public:
		SaveCursor(const uint8_t *ptr)
		{
			this->ptr = ptr;
		}

		const uint8_t *get() const
		{
			return this->ptr;
		}

		uint8_t readU8()
		{
			const uint8_t value = *this->ptr;
			this->ptr++;
			return value;
		}

		uint16_t readU16()
		{
			const uint16_t value = Bytes::getLE16(this->ptr);
			this->ptr += sizeof(uint16_t);
			return value;
		}

		uint32_t readU32()
		{
			const uint32_t value = Bytes::getLE32(this->ptr);
			this->ptr += sizeof(uint32_t);
			return value;
		}

		void readBytes(uint8_t *dst, size_t count)
		{
			std::copy(this->ptr, this->ptr + count, dst);
			this->ptr += count;
		}

		void readChars(char *dst, size_t count)
		{
			std::copy(this->ptr, this->ptr + count, reinterpret_cast<uint8_t*>(dst));
			this->ptr += count;
		}

		void skip(size_t count)
		{
			this->ptr += count;
		}
	};

	void AssertConsumed(const uint8_t *start, const SaveCursor &cursor, size_t size)
	{
		DebugAssert(static_cast<size_t>(cursor.get() - start) == size);
	}
}

void ArenaTypes::Rect16::init(Span<const std::byte> exeBytes, int exeAddress)
{
	DebugAssert(exeBytes.isValidRange(exeAddress, ArenaTypes::Rect16::SIZE));
	const uint8_t *ptr = reinterpret_cast<const uint8_t*>(exeBytes.begin()) + exeAddress;
	this->x = Bytes::getLE16(ptr);
	this->y = Bytes::getLE16(ptr + sizeof(int16_t));
	this->w = Bytes::getLE16(ptr + (sizeof(int16_t) * 2));
	this->h = Bytes::getLE16(ptr + (sizeof(int16_t) * 3));
}

void ArenaTypes::List::init(Span<const std::byte> exeBytes, int exeAddress)
{
	DebugAssert(exeBytes.isValidRange(exeAddress, ArenaTypes::List::SIZE));
	this->buttonUp.init(exeBytes, exeAddress);
	this->buttonDown.init(exeBytes, exeAddress + ArenaTypes::Rect16::SIZE);
	this->scrollBar.init(exeBytes, exeAddress + (ArenaTypes::Rect16::SIZE * 2));
	this->area.init(exeBytes, exeAddress + (ArenaTypes::Rect16::SIZE * 3));

	const uint8_t *ptr = reinterpret_cast<const uint8_t*>(exeBytes.begin()) + exeAddress;
	this->flags = Bytes::getLE16(ptr + (ArenaTypes::Rect16::SIZE * 4));
}

void ArenaTypes::Light::init(const uint8_t *data)
{
	this->x = Bytes::getLE16(data);
	this->y = Bytes::getLE16(data + 2);
	this->radius = Bytes::getLE16(data + 4);
}

void ArenaTypes::MIFHeader::init(const uint8_t *data)
{
	this->unknown1 = *data;
	this->entryCount = *(data + 1);

	const uint8_t *startXStart = data + 2;
	const uint8_t *startYStart = data + 10;
	for (int i = 0; i < MIFHeader::START_POINT_COUNT; i++)
	{
		this->startX[i] = Bytes::getLE16(startXStart + (i * 2));
		this->startY[i] = Bytes::getLE16(startYStart + (i * 2));
	}

	this->startingLevelIndex = *(data + 18);
	this->levelCount = *(data + 19);
	this->unknown2 = *(data + 20);
	this->mapWidth = Bytes::getLE16(data + 21);
	this->mapHeight = Bytes::getLE16(data + 23);

	const uint8_t *unknown3Start = data + 25;
	const uint8_t *unknown3End = unknown3Start + std::size(this->unknown3);
	std::copy(unknown3Start, unknown3End, std::begin(this->unknown3));
}

void ArenaTypes::MIFLock::init(const uint8_t *data)
{
	this->x = *data;
	this->y = *(data + 1);
	this->lockLevel = *(data + 2);
}

void ArenaTypes::MIFTarget::init(const uint8_t *data)
{
	this->x = *data;
	this->y = *(data + 1);
}

void ArenaTypes::MIFTrigger::init(const uint8_t *data)
{
	this->x = *data;
	this->y = *(data + 1);
	this->textIndex = *(data + 2);
	this->soundIndex = *(data + 3);
}

void ArenaTypes::DynamicTrigger::init(const uint8_t *data)
{
	std::copy(data, data + this->unknown.size(), this->unknown.begin());
}

void ArenaTypes::GameState::init(const uint8_t *data)
{
	const uint8_t *start = data;
	SaveCursor cursor(data);

	this->junk1 = cursor.readU8();
	this->weatherFlags = cursor.readU8();
	this->playerFloor = cursor.readU8();
	this->oldFloor = cursor.readU8();
	cursor.readBytes(this->junk2.data(), this->junk2.size());
	this->lightsCount = cursor.readU16();

	for (size_t i = 0; i < this->lights.size(); i++)
	{
		this->lights[i].init(cursor.get());
		cursor.skip(Light::SIZE);
	}

	this->junk3 = cursor.readU32();
	cursor.readChars(this->levelName.data(), this->levelName.size());
	cursor.readChars(this->infName.data(), this->infName.size());
	cursor.readBytes(this->junk4.data(), this->junk4.size());
	this->levelHeader.init(cursor.get());
	cursor.skip(MIFHeader::SIZE);
	cursor.readChars(this->mifName.data(), this->mifName.size());
	this->junk5 = cursor.readU32();
	this->walkSpeed = cursor.readU16();
	this->turnSpeed = cursor.readU16();
	this->junk6 = cursor.readU32();
	this->flags5 = cursor.readU16();
	this->flags4 = cursor.readU16();
	cursor.readBytes(this->junk7.data(), this->junk7.size());
	this->levelEntryX = cursor.readU16();
	this->levelEntryY = cursor.readU16();
	this->playerX = cursor.readU16();
	this->playerZ = cursor.readU16();
	this->playerY = cursor.readU16();
	this->unknown1 = cursor.readU32();
	this->playerAngle = cursor.readU16();
	cursor.readBytes(this->junk8.data(), this->junk8.size());
	this->lightRadius = cursor.readU16();
	cursor.readBytes(this->junk9.data(), this->junk9.size());

	for (size_t i = 0; i < this->locks.size(); i++)
	{
		this->locks[i].init(cursor.get());
		cursor.skip(MIFLock::SIZE);
	}

	this->lockCount = cursor.readU8();

	for (size_t i = 0; i < this->targets.size(); i++)
	{
		this->targets[i].init(cursor.get());
		cursor.skip(MIFTarget::SIZE);
	}

	this->targetCount = cursor.readU8();

	for (size_t i = 0; i < this->triggers.size(); i++)
	{
		this->triggers[i].init(cursor.get());
		cursor.skip(MIFTrigger::SIZE);
	}

	this->triggerCount = cursor.readU8();
	cursor.readBytes(this->junk10.data(), this->junk10.size());
	AssertConsumed(start, cursor, GameState::SIZE);
}

void ArenaTypes::SaveGame::init(const uint8_t *data)
{
	const uint8_t *screenBufferStart = data;
	const uint8_t *screenBufferEnd = screenBufferStart + this->screenBuffer.size();
	std::copy(screenBufferStart, screenBufferEnd, this->screenBuffer.begin());

	const uint8_t *paletteStart = screenBufferEnd;
	const uint8_t *paletteEnd = paletteStart + this->palette.size();
	std::copy(paletteStart, paletteEnd, this->palette.begin());

	const uint8_t *gameStateStart = paletteEnd;
	const uint8_t *gameStateEnd = gameStateStart + GameState::SIZE;
	this->gameState.init(gameStateStart);

	const uint8_t *gameLevelStart = gameStateEnd;
	for (int i = 0; i < static_cast<int>(this->gameLevel.size()); i++)
	{
		this->gameLevel[i] = Bytes::getLE16(gameLevelStart + (i * 2));
	}
}

void ArenaTypes::InventoryItem::init(const uint8_t *data)
{
	this->slotID = *data;
	this->weight = Bytes::getLE16(data + 1);
	this->hands = *(data + 3);
	this->param1 = *(data + 4);
	this->param2 = *(data + 5);
	this->health = Bytes::getLE16(data + 6);
	this->maxHealth = Bytes::getLE16(data + 8);
	this->price = Bytes::getLE32(data + 10);
	this->flags = *(data + 14);
	this->x = *(data + 15);
	this->material = *(data + 16);
	this->y = *(data + 17);
	this->attribute = *(data + 18);
}

void ArenaTypes::SaveEngine::CreatureData::init(const uint8_t *data)
{
	std::copy(data, data + this->unknown.size(), this->unknown.begin());
}

void ArenaTypes::SaveEngine::LootItem::init(const uint8_t *data)
{
	this->unknown1 = Bytes::getLE16(data);
	this->containerPosition = Bytes::getLE16(data + 2);
	this->floor = *(data + 4);
	this->goldValue = Bytes::getLE16(data + 5);
	this->unknown2 = Bytes::getLE16(data + 7);

	const uint8_t *inventoryItemStart = data + 8;
	this->inventoryItem.init(inventoryItemStart);
}

void ArenaTypes::SaveEngine::NPCData::init(const uint8_t *data)
{
	const uint8_t *start = data;
	SaveCursor cursor(data);

	this->randomSeed = cursor.readU32();
	this->raceID = cursor.readU8();
	this->classID = cursor.readU8();
	this->level = cursor.readU8();
	this->isFemale = cursor.readU8();
	this->homeCityID = cursor.readU8();
	cursor.readChars(this->name.data(), this->name.size());
	cursor.readBytes(this->currentAttributes.data(), this->currentAttributes.size());
	cursor.readBytes(this->baseAttributes.data(), this->baseAttributes.size());

	for (size_t i = 0; i < this->actorValues.size(); i++)
	{
		this->actorValues[i] = cursor.readU16();
	}

	this->hp = cursor.readU16();
	this->maxHP = cursor.readU16();
	this->stamina = cursor.readU16();
	cursor.readBytes(this->misc.data(), this->misc.size());
	this->spellPoints = cursor.readU16();
	this->maxSpellPoints = cursor.readU16();
	this->misc2 = cursor.readU8();
	this->face = cursor.readU8();
	cursor.readBytes(this->misc3.data(), this->misc3.size());

	for (size_t i = 0; i < this->inventory.size(); i++)
	{
		this->inventory[i].init(cursor.get());
		cursor.skip(InventoryItem::SIZE);
	}

	this->knownSpellCount = cursor.readU8();
	cursor.readBytes(this->knownSpellIDs.data(), this->knownSpellIDs.size());
	this->gold = cursor.readU16();
	this->experience = cursor.readU32();
	this->statusFlags = cursor.readU16();
	cursor.readBytes(this->statusCounters.data(), this->statusCounters.size());
	this->encumbranceMod = cursor.readU8();
	this->activeEffects = cursor.readU16();
	this->shieldValue = cursor.readU16();
	AssertConsumed(start, cursor, NPCData::SIZE);
}

void ArenaTypes::SaveEngine::CityGenData::init(const uint8_t *data)
{
	const char *cityNameStart = reinterpret_cast<const char*>(data);
	const char *cityNameEnd = cityNameStart + this->cityName.size();
	std::copy(cityNameStart, cityNameEnd, this->cityName.begin());

	const char *mifNameStart = cityNameEnd;
	const char *mifNameEnd = mifNameStart + this->mifName.size();
	std::copy(mifNameStart, mifNameEnd, this->mifName.begin());

	this->citySize = *(data + 33);
	this->blockOffset = Bytes::getLE16(data + 34);
	this->provinceID = *(data + 36);
	this->cityType = *(data + 37);
	this->localX = Bytes::getLE16(data + 38);
	this->localY = Bytes::getLE16(data + 40);
	this->cityID = *(data + 42);
	this->unknown = *(data + 43);
	this->absLatitude = Bytes::getLE16(data + 44);
	this->terrainType = *(data + 46);
	this->quarter = *(data + 47);
	this->rulerSeed = Bytes::getLE32(data + 48);
	this->citySeed = Bytes::getLE32(data + 52);
}

void ArenaTypes::SaveEngine::Buff::init(const uint8_t *data)
{
	std::copy(data, data + this->unknown.size(), this->unknown.begin());
}

void ArenaTypes::SaveEngine::NPCSprite::init(const uint8_t *data)
{
	this->x = Bytes::getLE16(data);
	this->z = Bytes::getLE16(data + 2);
	this->y = Bytes::getLE16(data + 4);
	this->pDynamicLight = Bytes::getLE16(data + 6);
	this->speed = Bytes::getLE16(data + 8);
	this->angle = Bytes::getLE16(data + 10);
	this->flat = *(data + 12);
	this->frame = *(data + 13);
	this->param1 = *(data + 14);
	this->flags = Bytes::getLE16(data + 15);
	this->param2 = *(data + 17);
	this->data = Bytes::getLE16(data + 18);
	this->param3 = Bytes::getLE16(data + 20);
	this->unknown1 = Bytes::getLE16(data + 22);
	this->unknown2 = Bytes::getLE16(data + 24);
	this->param4 = Bytes::getLE16(data + 26);
}

void ArenaTypes::SaveEngine::BaseQuest::init(const uint8_t *data)
{
	this->questSeed = Bytes::getLE32(data);
	this->location1 = Bytes::getLE16(data + 4);
	this->item1 = Bytes::getLE16(data + 6);
	this->startDate = Bytes::getLE32(data + 8);
	this->dueDate = Bytes::getLE32(data + 12);
	this->tavernData = Bytes::getLE32(data + 16);
	this->destinationData = Bytes::getLE32(data + 20);
	this->reward = Bytes::getLE32(data + 24);
	this->portrait = Bytes::getLE16(data + 28);
	this->questGiverSeed = Bytes::getLE32(data + 30);
	this->opponentFaction = Bytes::getLE16(data + 34);
	this->destinationCityID = *(data + 36);
	this->questCityID = *(data + 37);
	this->unknown = *(data + 38);
	this->relationship = *(data + 39);
	this->escorteeIsFemale = *(data + 40);
}

void ArenaTypes::SaveEngine::ExtQuest::init(const uint8_t *data)
{
	const uint8_t *baseQuestStart = data;
	const uint8_t *baseQuestEnd = baseQuestStart + BaseQuest::SIZE;
	this->baseQuest.init(baseQuestStart);

	const uint8_t *unknownStart = baseQuestEnd;
	const uint8_t *unknownEnd = unknownStart + this->unknown.size();
	std::copy(unknownStart, unknownEnd, this->unknown.begin());

	this->faction = *(data + 46);
	this->npcRace = *(data + 47);
	this->monsterRace = *(data + 48);
	this->locationName = *(data + 49);
	this->locNameTemplate = *(data + 50);
	this->padding = *(data + 51);
}

void ArenaTypes::SaveEngine::MainQuestData::init(const uint8_t *data)
{
	this->canHaveVision = *data;
	this->nextStep = *(data + 1);
	this->dungeonLocationKnown = *(data + 2);
	this->acceptedKeyQuest = *(data + 3);
	this->hadVision = *(data + 4);
	this->talkedToRuler = *(data + 5);
	this->stepDone = *(data + 6);
	this->hasKeyItem = *(data + 7);
	this->hasStaffPiece = *(data + 8);
	this->showKey = *(data + 9);
}

void ArenaTypes::SaveEngine::ArtifactQuestData::init(const uint8_t *data)
{
	this->currentArtifact = *data;
	this->tavernLocation = Bytes::getLE32(data + 1);
	this->mapDungeonID = *(data + 5);
	this->mapProvinceID = *(data + 6);
	this->artifactDungeonID = *(data + 7);
	this->artifactProvinceID = *(data + 8);
	this->artifactQuestFlags = *(data + 9);
	this->artifactBitMask = Bytes::getLE16(data + 10);
	this->artifactQuestStarted = Bytes::getLE32(data + 12);
	this->artifactDays = *(data + 16);
	this->artifactPriceOrOffset = Bytes::getLE16(data + 17);
}

void ArenaTypes::SaveEngine::PlayerData::init(const uint8_t *data)
{
	const uint8_t *start = data;
	SaveCursor cursor(data);

	this->gold = cursor.readU32();
	this->blessing = cursor.readU16();
	this->flags2 = cursor.readU16();
	this->gameOptions = cursor.readU16();
	this->gameTime = cursor.readU32();

	for (size_t i = 0; i < this->dateTime.size(); i++)
	{
		this->dateTime[i] = cursor.readU16();
	}

	this->junk1 = cursor.readU32();
	this->movementAngle = cursor.readU16();
	this->flags6 = cursor.readU16();
	this->junk2 = cursor.readU8();
	this->jumpPhase = cursor.readU8();
	this->flags7 = cursor.readU8();
	cursor.readBytes(this->junk3.data(), this->junk3.size());
	this->randomDungeonSeed = cursor.readU32();
	this->wildX = cursor.readU16();
	this->wildY = cursor.readU16();
	cursor.readBytes(this->wildBlocks.data(), this->wildBlocks.size());
	this->wildBlockX = cursor.readU16();
	this->wildBlockY = cursor.readU16();

	for (size_t i = 0; i < this->unknownCoord.size(); i++)
	{
		this->unknownCoord[i] = cursor.readU16();
	}

	this->angle = cursor.readU16();
	this->wildSeed = cursor.readU32();
	cursor.readBytes(this->junk4.data(), this->junk4.size());

	for (size_t i = 0; i < this->dynamicTriggers.size(); i++)
	{
		this->dynamicTriggers[i].init(cursor.get());
		cursor.skip(DynamicTrigger::SIZE);
	}

	cursor.readBytes(this->keyRing.data(), this->keyRing.size());

	for (size_t i = 0; i < this->buffs.size(); i++)
	{
		this->buffs[i].init(cursor.get());
		cursor.skip(this->buffs[i].unknown.size());
	}

	cursor.readBytes(this->junk5.data(), this->junk5.size());
	this->currentCity.init(cursor.get());
	cursor.skip(CityGenData::SIZE);
	cursor.readBytes(this->weather.data(), this->weather.size());
	cursor.readBytes(this->junk6.data(), this->junk6.size());

	for (size_t i = 0; i < this->npcs.size(); i++)
	{
		this->npcs[i].init(cursor.get());
		cursor.skip(NPCSprite::SIZE);
	}

	for (size_t i = 0; i < this->enemies.size(); i++)
	{
		this->enemies[i].init(cursor.get());
		cursor.skip(NPCSprite::SIZE);
	}

	cursor.readBytes(this->junk7.data(), this->junk7.size());

	for (size_t i = 0; i < this->cityQuests.size(); i++)
	{
		this->cityQuests[i].init(cursor.get());
		cursor.skip(BaseQuest::SIZE);
	}

	for (size_t i = 0; i < this->palaceQuests.size(); i++)
	{
		this->palaceQuests[i].init(cursor.get());
		cursor.skip(ExtQuest::SIZE);
	}

	this->rumorsBuffer.init(cursor.get());
	cursor.skip(ExtQuest::SIZE);
	this->unknown = cursor.readU32();
	this->mainQuest.init(cursor.get());
	cursor.skip(MainQuestData::SIZE);
	cursor.readBytes(this->junk8.data(), this->junk8.size());

	for (size_t i = 0; i < this->pickedLocks.size(); i++)
	{
		this->pickedLocks[i] = cursor.readU16();
	}

	cursor.readBytes(this->junk9.data(), this->junk9.size());
	this->worldX = cursor.readU16();
	this->worldY = cursor.readU16();
	this->junk10 = cursor.readU16();
	cursor.readBytes(this->portrait.data(), this->portrait.size());
	this->artifactQuest.init(cursor.get());
	cursor.skip(ArtifactQuestData::SIZE);
	cursor.readBytes(this->junk11.data(), this->junk11.size());
	this->lootRecordCount = cursor.readU8();
	AssertConsumed(start, cursor, PlayerData::SIZE);
}

void ArenaTypes::SaveEngine::InternalState::init(const uint8_t *data)
{
	std::copy(data, data + this->unknown.size(), this->unknown.begin());
}

void ArenaTypes::SaveEngine::init(const uint8_t *data)
{
	auto unscramble = [](uint8_t *bytes, size_t length)
	{
		uint16_t buffer = static_cast<uint16_t>(length);
		for (size_t i = 0; i < length; i++)
		{
			const uint8_t key = Bytes::ror(buffer, buffer & 0xF) & 0xFF;
			bytes[i] ^= key;
			buffer--;
		}
	};

	// The player record and player data are scrambled together in one pass. Do that on a
	// byte buffer so struct padding cannot change the key stream.
	constexpr size_t scrambledSize = NPCData::SIZE + PlayerData::SIZE;
	static_assert(scrambledSize <= 65535);
	std::array<uint8_t, scrambledSize> scrambled;
	const uint8_t *scrambledStart = data;
	const uint8_t *scrambledEnd = scrambledStart + scrambled.size();
	std::copy(scrambledStart, scrambledEnd, scrambled.begin());
	unscramble(scrambled.data(), scrambled.size());
	this->player.init(scrambled.data());
	this->playerData.init(scrambled.data() + NPCData::SIZE);

	const uint8_t *enemiesStart = scrambledEnd;
	const uint8_t *enemiesEnd = enemiesStart + (NPCData::SIZE * this->enemies.size());
	for (size_t i = 0; i < this->enemies.size(); i++)
	{
		this->enemies[i].init(enemiesStart + (NPCData::SIZE * i));
	}

	const uint8_t *lootStart = enemiesEnd;
	const uint8_t *lootEnd = lootStart + (LootItem::SIZE * this->loot.size());
	for (size_t i = 0; i < this->loot.size(); i++)
	{
		this->loot[i].init(lootStart + (LootItem::SIZE * i));
	}

	const uint8_t *gameState2Start = lootEnd;
	this->gameState2.init(gameState2Start);
}

void ArenaTypes::MQLevelState::HashTable::init(const uint8_t *data)
{
	this->triggerCount = *data;

	const uint8_t *triggersStart = data + 1;
	const uint8_t *triggersEnd = triggersStart + (MIFTrigger::SIZE * this->triggers.size());
	for (size_t i = 0; i < this->triggers.size(); i++)
	{
		this->triggers[i].init(triggersStart + (MIFTrigger::SIZE * i));
	}

	this->lockCount = *(data + 257);

	const uint8_t *locksStart = data + 258;
	for (size_t i = 0; i < this->locks.size(); i++)
	{
		this->locks[i].init(locksStart + (MIFLock::SIZE * i));
	}
}

void ArenaTypes::MQLevelState::init(const uint8_t *data)
{
	const uint8_t *hashTablesStart = data;
	for (size_t i = 0; i < this->hashTables.size(); i++)
	{
		this->hashTables[i].init(hashTablesStart + (HashTable::SIZE * i));
	}
}

void ArenaTypes::SpellData::init(const uint8_t *data)
{
	for (size_t i = 0; i < this->params.size(); i++)
	{
		auto &param = this->params[i];
		const size_t offset = i * 6;

		for (size_t j = 0; j < param.size(); j++)
		{
			param[j] = Bytes::getLE16(data + offset + (j * 2));
		}
	}

	this->targetType = *(data + 36);
	this->unknown = *(data + 37);
	this->element = *(data + 38);
	this->flags = Bytes::getLE16(data + 39);

	constexpr size_t arrSize = 3;
	for (size_t i = 0; i < arrSize; i++)
	{
		static_assert(std::tuple_size<decltype(this->effects)>::value == arrSize);
		static_assert(std::tuple_size<decltype(this->subEffects)>::value == arrSize);
		static_assert(std::tuple_size<decltype(this->affectedAttributes)>::value == arrSize);

		this->effects[i] = *(data + 41 + i);
		this->subEffects[i] = *(data + 44 + i);
		this->affectedAttributes[i] = *(data + 47 + i);
	}

	this->cost = Bytes::getLE16(data + 50);

	const char *nameStart = reinterpret_cast<const char*>(data + 52);
	const char *nameEnd = nameStart + this->name.size();
	std::copy(nameStart, nameEnd, this->name.begin());
}

void ArenaTypes::Tavern::init(const uint8_t *data)
{
	this->remainingHours = Bytes::getLE16(data);
	this->timeLimit = Bytes::getLE32(data + 2);
}

void ArenaTypes::Repair::Job::init(const uint8_t *data)
{
	this->valid = *data;
	this->dueTo = Bytes::getLE32(data + 1);
	this->item.init(data + 5);
}

void ArenaTypes::Repair::init(const uint8_t *data)
{
	const uint8_t *jobsStart = data;
	for (size_t i = 0; i < this->jobs.size(); i++)
	{
		this->jobs[i].init(jobsStart + (Job::SIZE * i));
	}
}

void ArenaTypes::Automap::FogOfWarCache::Note::init(const uint8_t *data)
{
	this->x = Bytes::getLE16(data);
	this->y = Bytes::getLE16(data + 2);

	const char *textStart = reinterpret_cast<const char*>(data + 4);
	const char *textEnd = textStart + this->text.size();
	std::copy(textStart, textEnd, this->text.begin());
}

void ArenaTypes::Automap::FogOfWarCache::init(const uint8_t *data)
{
	this->levelHash = Bytes::getLE32(data);

	const uint8_t *notesStart = data + 4;
	const uint8_t *notesEnd = notesStart + (Note::SIZE * this->notes.size());
	for (size_t i = 0; i < this->notes.size(); i++)
	{
		this->notes[i].init(notesStart + (Note::SIZE * i));
	}

	const uint8_t *bitmapStart = notesEnd;
	const uint8_t *bitmapEnd = bitmapStart + this->bitmap.size();
	std::copy(bitmapStart, bitmapEnd, this->bitmap.begin());
}

void ArenaTypes::Automap::init(const uint8_t *data)
{
	const uint8_t *cachesStart = data;
	for (size_t i = 0; i < this->caches.size(); i++)
	{
		this->caches[i].init(cachesStart + (FogOfWarCache::SIZE * i));
	}
}

void ArenaTypes::Log::Entry::init(const std::string &data)
{
	// Split the title and body on the first newline (there are no carriage returns).
	const char delimiter = '\n';
	const size_t index = data.find(delimiter);

	this->title = data.substr(0, index);
	this->body = data.substr(index + 1);
}

void ArenaTypes::Log::init(const std::string &data)
{
	const std::string delimiter = " *";
	size_t offset = 0;
	size_t index = data.find(delimiter);
	while (index != std::string::npos)
	{
		// Leave out the ampersand at the start of each entry.
		const std::string entryStr = data.substr(offset + 1, index - offset - 1);
		this->entries.emplace_back(Entry());
		this->entries.back().init(entryStr);

		offset = index + delimiter.size();
		index = data.find(delimiter, offset);
	}
}

void ArenaTypes::Names::Entry::init(const uint8_t *data)
{
	const char *nameStart = reinterpret_cast<const char*>(data);
	const char *nameEnd = nameStart + this->name.size();
	std::copy(nameStart, nameEnd, this->name.begin());
}

void ArenaTypes::Names::init(const uint8_t *data)
{
	const uint8_t *entriesStart = data;
	for (size_t i = 0; i < this->entries.size(); i++)
	{
		this->entries[i].init(entriesStart + (Entry::SIZE * i));
	}
}

ArenaBuildingType ArenaTypes::interiorTypeToBuildingType(ArenaInteriorType interiorType)
{
	constexpr std::pair<ArenaInteriorType, ArenaBuildingType> interiorTypeMappings[] =
	{
		{ ArenaInteriorType::Crypt, ArenaBuildingType::Crypt },
		{ ArenaInteriorType::Dungeon, ArenaBuildingType::None },
		{ ArenaInteriorType::Equipment, ArenaBuildingType::Equipment },
		{ ArenaInteriorType::House, ArenaBuildingType::House },
		{ ArenaInteriorType::MagesGuild, ArenaBuildingType::MagesGuild },
		{ ArenaInteriorType::Noble, ArenaBuildingType::Noble },
		{ ArenaInteriorType::Palace, ArenaBuildingType::Palace },
		{ ArenaInteriorType::Tavern, ArenaBuildingType::Tavern },
		{ ArenaInteriorType::Temple, ArenaBuildingType::Temple },
		{ ArenaInteriorType::Tower, ArenaBuildingType::Tower }
	};

	const auto mappingsBegin = std::begin(interiorTypeMappings);
	const auto mappingsEnd = std::end(interiorTypeMappings);
	const auto iter = std::find_if(mappingsBegin, mappingsEnd,
		[interiorType](const std::pair<ArenaInteriorType, ArenaBuildingType> &pair)
	{
		return pair.first == interiorType;
	});

	DebugAssert(iter != mappingsEnd);
	return iter->second;
}

std::string ArenaTypes::voxelTypeToString(ArenaVoxelType voxelType)
{
	switch (voxelType)
	{
	case ArenaVoxelType::None:
		return "None";
	case ArenaVoxelType::Wall:
		return "Wall";
	case ArenaVoxelType::Floor:
		return "Floor";
	case ArenaVoxelType::Ceiling:
		return "Ceiling";
	case ArenaVoxelType::Raised:
		return "Raised";
	case ArenaVoxelType::Diagonal:
		return "Diagonal";
	case ArenaVoxelType::TransparentWall:
		return "TransparentWall";
	case ArenaVoxelType::Edge:
		return "Edge";
	case ArenaVoxelType::Chasm:
		return "Chasm";
	case ArenaVoxelType::Door:
		return "Door";
	default:
		return "";
	}
}
