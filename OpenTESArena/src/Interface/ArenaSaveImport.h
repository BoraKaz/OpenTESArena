#pragma once

#include <string>

#include "../Assets/ArenaTypes.h"

class Game;

// Applies an original Arena save to the live player and world map location.
namespace ArenaSaveImport
{
	// Empty string means the slot was imported and the game world is queued.
	// Otherwise the string is a message for the load screen.
	std::string tryEnterGame(Game &game, const ArenaTypes::SaveEngine &saveEngine, const ArenaTypes::SaveGame &saveGame);
}
