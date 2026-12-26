/* GemRB - Infinity Engine Emulator
 * Copyright (C) 2026 The GemRB Project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 */

#ifndef KEYACTIONS_H
#define KEYACTIONS_H

#include "exports.h"

#include "GUI/EventMgr.h"
#include "Strings/String.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace GemRB {

class Button;

/** The code of a key that has no character and no GEM_ code. scancode: the number of the key in the USB table. */
constexpr KeyboardKey ScancodeKey(int scancode)
{
	return static_cast<KeyboardKey>(0xe000 + scancode);
}
/** The codes of the two keys Ctrl and of the two keys Shift. The two keys Alt have the code GEM_ALT. */
constexpr KeyboardKey KEY_CTRL = ScancodeKey(224);
constexpr KeyboardKey KEY_SHIFT = ScancodeKey(225);

/**
 * @class KeyActions
 * The keys that the player can change (configuration: KeymapFile).
 * KeyActions.py reads the key files and gives the actions with their keys. This class gets each key event before
 * the other parts of the game, finds the action for the place and starts it.
 * Without KeymapFile, the game has no KeyActions. It uses keymap.ini and the hot keys of the buttons.
 */
class GEM_EXPORT KeyActions {
public:
	/** The places where a key works. Two actions can have the same key if they have no common place. */
	enum Place : uint32_t {
		Map = 1, // the map, not in a turn-based fight
		Fight = 2, // the map, in a turn-based fight
		Dialog = 4, // the map, in a dialogue
		Screen = 8, // a window covers the map, for example the inventory
		AreaMap = 16, // the window with the map of the area
		SpellList = 32, // the map, while the action bar shows a list with more pages. These actions go first.
		Cutscene = 64,
		Modal = 128, // a window that must close first. Only its own buttons work.
		Always = 256, // each place, also the main menu
		LoadScreen = 512 // the picture that shows for a moment after a load. The buttons and the window keys work.
	};

	enum class Type : uint8_t {
		Press, // the action starts at the key press
		Repeat, // it starts again while the player holds the key
		Release, // it starts at the key release. The key press must be at a correct place too.
		Hold // it lasts from the key press to the key release
	};

	enum class Runner : uint8_t {
		Button, // the button that has this action (Button::SetKeyAction)
		Engine, // GameControl::RunKeyAction or WindowManager::RunKeyAction
		Script // KeyActions.py
	};

	struct Key {
		KeyboardKey code = 0;
		unsigned short mod = 0;
	};

	struct Action {
		std::string name;
		uint32_t places = 0;
		Type type = Type::Press;
		Runner runner = Runner::Script;
		std::vector<Key> keys;
		String text; // the keys for a tooltip
	};

	/** The game, as this class sees it. The unit test has its own. */
	struct GEM_EXPORT Host {
		virtual ~Host() noexcept = default;
		/** The place of the player now. 0: only the actions for each place are possible. */
		virtual uint32_t CurrentPlace() const = 0;
		/** True if a text field is active and the key writes or edits the text. */
		virtual bool WritesText(const Event& event) const = 0;
		/** True if the key is for the front window, also when an action has it. */
		virtual bool TakesKey(const Event& event) const = 0;
		/** Start an action, or end an action of the type Hold. Returns false if it is not possible now. */
		virtual bool Run(const Action& action, bool begin) = 0;
		/** No action started. hasAction: an action for the map has this key. Returns true if no other part gets the key. */
		virtual bool FreeKey(const Event& event, uint32_t place, bool hasAction) = 0;
		/** The key window gets each key event. The key 0: the game window lost the keyboard. Returns false if it does not use the key. */
		virtual bool Listen(const Event& event) = 0;
	};

	explicit KeyActions(std::unique_ptr<Host> host);
	/** The key actions of the running game. */
	static std::unique_ptr<KeyActions> ForGame();
	/** The places of a row of KeyActions.py: R, F, D, S, A, L, C, E in the order of the enum, without Modal and LoadScreen. */
	static uint32_t PlacesFromLetters(const std::string& letters);

	void SetActions(std::vector<Action> newActions);
	/** The place of the player now, or 0. */
	uint32_t Place() const { return host->CurrentPlace(); }
	/** Returns true if no other part of the game gets the event. */
	bool HandleEvent(const Event& event);
	/** The key window gets all keys first. */
	void SetListening(bool on);
	/** Stop the actions of the keys that are down. */
	void ReleaseAll();
	/** The game window lost the keyboard. */
	void FocusLost();

	/** A button can have more than one action, for example its place on the action bar and its use. */
	void SetButton(Button* button, const std::vector<std::string>& names);
	void RemoveButton(const Button* button);
	/** Press the button of an action. Returns false if no such button is on the screen and ready. */
	bool PressButton(const std::string& name) const;
	/** The keys of these actions for a tooltip, for example "Space / E". */
	String KeyText(const std::vector<std::string>& names) const;

private:
	std::unique_ptr<Host> host;
	std::vector<Action> actions;
	std::multimap<uint32_t, size_t> keys; // key and modifiers: index of the action
	std::map<KeyboardKey, size_t> started; // the keys that are down and the action that each key started
	std::multimap<std::string, Button*> buttons;
	bool listening = false;

	std::vector<size_t> Candidates(KeyboardKey code, unsigned short mod, uint32_t place) const;
	bool KeyDown(const Event& event);
	bool KeyUp(const Event& event);
	void End(size_t index, bool released);
};

}

#endif
