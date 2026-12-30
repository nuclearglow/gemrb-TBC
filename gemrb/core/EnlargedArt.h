/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * bgturn: the pictures of the game with more pixels, for a GUI with a density of more than 1.
 */

#ifndef ENLARGEDART_H
#define ENLARGEDART_H

#include "exports.h"

#include "Holder.h"
#include "Sprite2D.h"

#include "Strings/StringView.h"
#include "System/VFS.h"

#include <string>
#include <vector>

namespace GemRB {

class ResourceManager;

/**
 * The files are in the folder x2, x3 or x4 of the setting EnlargedArtPath. The name of a file is the name of the
 * game file, for a frame of a BAM file with "-" and the number of the frame: guiwlsp8.png, guirspor-0.png.
 */
namespace EnlargedArt {
	/** Read the names of the files. density: the pixels of the GUI */
	GEM_EXPORT void Open(const path_t& folder, int density);
	GEM_EXPORT void Close();
	/** Give the sprite its picture with more pixels, if there is one with the correct size. */
	GEM_EXPORT void Attach(const Holder<Sprite2D>& sprite, StringView file);
	GEM_EXPORT void Attach(const std::vector<Holder<Sprite2D>>& frames, StringView file);
	/** The picture with this name, or nullptr. factor: how many times larger than the picture of the game */
	GEM_EXPORT Holder<Sprite2D> Load(StringView file, int& factor);
}

}

#endif
