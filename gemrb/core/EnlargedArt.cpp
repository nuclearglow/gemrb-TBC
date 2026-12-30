/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "EnlargedArt.h"

#include "GameData.h"
#include "ImageMgr.h"
#include "PluginMgr.h"
#include "ResourceManager.h"
#include "ResourceSource.h"

#include "Logging/Logging.h"

#include <memory>
#include <unordered_set>

namespace GemRB {

namespace EnlargedArt {

	struct Pack {
		int factor;
		std::string set; // the folder: "" for the game, "icons" and "graphics" for a set that the player can select
		ResourceManager files;
		std::unordered_set<std::string> names; // a game has many files without a picture here
	};
	static std::vector<std::unique_ptr<Pack>> packs;
	static bool loading = false; // an enlarged picture has no enlarged picture

	static std::string BaseName(StringView file)
	{
		std::string name(file.c_str(), file.length());
		name = name.substr(0, name.find('.'));
		for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return name;
	}

	static void OpenFolder(const path_t& path, int factor, const std::string& set)
	{
		DirectoryIterator it(path);
		if (!it) return;
		auto pack = std::make_unique<Pack>();
		pack->factor = factor;
		pack->set = set;
		do {
			const path_t name = it.GetName();
			if (name.length() > 4 && name.substr(name.length() - 4) == ".png") pack->names.insert(BaseName(name));
		} while (++it);
		if (pack->names.empty() || !pack->files.AddSource(path, "Enlarged art", PLUGIN_RESOURCE_CACHEDDIRECTORY)) return;
		Log(MESSAGE, "EnlargedArt", "{} pictures in {}", pack->names.size(), path);
		packs.push_back(std::move(pack));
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
			OpenFolder(PathJoin(folder, fmt::format("x{}", factor)), factor, "");
			OpenFolder(PathJoin(folder, fmt::format("x{}", factor), "icons"), factor, "icons");
			OpenFolder(PathJoin(folder, fmt::format("x{}", factor), "graphics"), factor, "graphics");
		}
	}

	void Close()
	{
		packs.clear();
	}

	/** The picture with this name and the correct size, or nullptr. */
	static Holder<Sprite2D> Load(const std::string& name, const Size& size, const std::string& set)
	{
		for (const auto& pack : packs) {
			if (pack->set != set || !pack->names.count(name)) continue;
			loading = true;
			auto image = pack->files.GetResourceHolder<ImageMgr>(StringView(name), true);
			Holder<Sprite2D> picture = image ? image->GetSprite2D() : nullptr;
			loading = false;
			if (!picture) continue;
			// a mod can replace the picture of the game with a different one
			if (picture->Frame.w == size.w * pack->factor && picture->Frame.h == size.h * pack->factor) return picture;
			Log(WARNING, "EnlargedArt", "{}: the enlarged picture does not have the correct size.", name);
		}
		return nullptr;
	}

	/** The set that gives the game file at this moment. */
	static std::string SetOf(const std::string& name, const char* source, SClass_ID type, const char* set)
	{
		ResourceSource* files = gamedata->GetSource(source);
		return files && files->enabled && files->HasResource(StringView(name), type) ? set : "";
	}

	static bool CanAttach(const Holder<Sprite2D>& sprite)
	{
		return !packs.empty() && !loading && sprite && !sprite->Frame.size.IsInvalid();
	}

	void Attach(const Holder<Sprite2D>& sprite, StringView file)
	{
		if (!CanAttach(sprite)) return;
		const std::string name = BaseName(file);
		const Holder<Sprite2D> picture = Load(name, sprite->Frame.size, SetOf(name, "Enhanced graphics", IE_MOS_CLASS_ID, "graphics"));
		if (picture) sprite->SetEnlarged(picture);
	}

	void Attach(const std::vector<Holder<Sprite2D>>& frames, StringView file)
	{
		if (packs.empty()) return;
		const std::string name = BaseName(file);
		const std::string set = SetOf(name, "Improved icons", IE_BAM_CLASS_ID, "icons");
		for (size_t i = 0; i < frames.size(); ++i) {
			if (!CanAttach(frames[i])) continue;
			const Holder<Sprite2D> picture = Load(fmt::format("{}-{}", name, i), frames[i]->Frame.size, set);
			if (picture) frames[i]->SetEnlarged(picture);
		}
	}

	void AttachColored(const Holder<Sprite2D>& sprite, StringView file, const std::function<Color(uint8_t, uint8_t)>& color)
	{
		if (!CanAttach(sprite)) return;
		const Holder<Sprite2D> picture = Load(BaseName(file) + "-colors", sprite->Frame.size, "");
		if (!picture) return;
		auto it = picture->GetIterator();
		const auto end = PixelFormatIterator::end(it);
		for (; it != end; ++it) {
			const Color part = it.ReadRGBA();
			if (part.a == 0) continue;
			Color c = color(part.g, part.r);
			c.a = static_cast<uint8_t>(c.a * part.a / 255);
			it.WriteRGBA(c.r, c.g, c.b, c.a);
		}
		sprite->SetEnlarged(picture);
	}
}

}
