// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SAVEGAMEMGR_H
#define SAVEGAMEMGR_H

#include "Game.h"
#include "Plugin.h"

#include "Scriptable/Actor.h"

#include <memory>
#include <vector>

namespace GemRB {

class GEM_EXPORT SaveGameMgr : public ImporterBase {
public:
	virtual std::unique_ptr<Game> LoadGame(std::unique_ptr<Game> newGame, GAMVersion verOverride = GAMVersion::GemRB) = 0;

	/** Loads only the party members, without a change of the current game */
	virtual std::vector<std::unique_ptr<Actor>> LoadPCs() = 0;

	virtual int GetStoredFileSize(const Game* game) = 0;
	virtual int PutGame(DataStream* stream, Game* game) const = 0;
};

}

#endif
