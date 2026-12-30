/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "EnlargedArt.h"

#include "ImageMgr.h"
#include "PluginMgr.h"
#include "ResourceManager.h"

#include "Logging/Logging.h"

#include <memory>
#include <unordered_set>

namespace GemRB {

namespace EnlargedArt {

	struct Pack {
		int factor;
		ResourceManager files;
		std::unordered_set<std::string> names; // a game has many files without a picture here
	};
	static std::vector<std::unique_ptr<Pack>> packs;

	static std::string BaseName(StringView file)
	{
		std::string name(file.c_str(), file.length());
		name = name.substr(0, name.find('.'));
		for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return name;
	}

	void Open(const path_t& folder, int density)
	{
		Close();
		if (folder.empty() || density < 2) return;
		// first the correct size, then the larger sizes, then the smaller sizes
		std::vector<int> factors;
		for (int factor = density; factor <= 4; ++factor) factors.push_back(factor);
		for (int factor = density - 1; factor > 1; --factor) factors.push_back(factor);
		for (int factor : factors) {
			const path_t path = PathJoin(folder, fmt::format("x{}", factor));
			DirectoryIterator it(path);
			if (!it) continue;
			auto pack = std::make_unique<Pack>();
			pack->factor = factor;
			do {
				const path_t name = it.GetName();
				if (name.length() > 4 && name.substr(name.length() - 4) == ".png") pack->names.insert(BaseName(name));
			} while (++it);
			if (pack->names.empty() || !pack->files.AddSource(path, "Enlarged art", PLUGIN_RESOURCE_CACHEDDIRECTORY)) continue;
			Log(MESSAGE, "EnlargedArt", "{} pictures in {}", pack->names.size(), path);
			packs.push_back(std::move(pack));
		}
	}

	void Close()
	{
		packs.clear();
	}

	Holder<Sprite2D> Load(StringView file, int& factor)
	{
		if (packs.empty()) return nullptr;
		const std::string name = BaseName(file);
		for (const auto& pack : packs) {
			if (!pack->names.count(name)) continue;
			auto image = pack->files.GetResourceHolder<ImageMgr>(StringView(name), true);
			Holder<Sprite2D> picture = image ? image->GetSprite2D() : nullptr;
			if (!picture) continue;
			factor = pack->factor;
			return picture;
		}
		return nullptr;
	}

	void Attach(const Holder<Sprite2D>& sprite, StringView file)
	{
		if (packs.empty() || !sprite || sprite->Frame.size.IsInvalid()) return;
		int factor = 1;
		const Holder<Sprite2D> picture = Load(file, factor);
		if (!picture) return;
		// a mod can replace the picture of the game with a different one
		if (picture->Frame.w != sprite->Frame.w * factor || picture->Frame.h != sprite->Frame.h * factor) {
			Log(WARNING, "EnlargedArt", "{}: the enlarged picture does not have the correct size.", file);
			return;
		}
		sprite->SetEnlarged(picture);
	}

	void Attach(const std::vector<Holder<Sprite2D>>& frames, StringView file)
	{
		if (packs.empty()) return;
		const std::string name = BaseName(file);
		for (size_t i = 0; i < frames.size(); ++i) {
			Attach(frames[i], StringView(fmt::format("{}-{}", name, i)));
		}
	}

}

}
