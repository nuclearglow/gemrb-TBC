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

#include "KeyActions.h"

#include "Game.h"
#include "Interface.h"
#include "ScriptEngine.h"

#include "GUI/Button.h"
#include "GUI/GUIScriptInterface.h"
#include "GUI/GameControl.h"
#include "GUI/MapControl.h"
#include "GUI/Window.h"
#include "GUI/WindowManager.h"
#include "Video/Video.h"

#include <algorithm>
#include <cwctype>

namespace GemRB {

static uint32_t KeyId(KeyboardKey code, unsigned short mod)
{
	return static_cast<uint32_t>(mod) << 16 | code;
}

static bool IsModifier(KeyboardKey code)
{
	return code == GEM_ALT || code == KEY_CTRL || code == KEY_SHIFT;
}

// A modifier key does not modify itself.
static unsigned short Modifiers(const Event& event)
{
	unsigned short own = 0;
	if (event.keyboard.keycode == GEM_ALT) own = GEM_MOD_ALT;
	if (event.keyboard.keycode == KEY_CTRL) own = GEM_MOD_CTRL;
	if (event.keyboard.keycode == KEY_SHIFT) own = GEM_MOD_SHIFT;
	return event.mod & (GEM_MOD_SHIFT | GEM_MOD_CTRL | GEM_MOD_ALT) & ~own;
}

KeyActions::KeyActions(std::unique_ptr<Host> gameHost)
	: host(std::move(gameHost))
{
}

uint32_t KeyActions::PlacesFromLetters(const std::string& letters)
{
	static const std::map<char, uint32_t> places {
		{ 'R', Map }, { 'F', Fight }, { 'D', Dialog }, { 'S', Screen }, { 'A', AreaMap }, { 'L', SpellList }, { 'C', Cutscene }, { 'E', Always }, { 'T', Travel }
	};
	uint32_t result = 0;
	for (char letter : letters) {
		const auto it = places.find(letter);
		if (it != places.end()) result |= it->second;
	}
	return result;
}

void KeyActions::SetActions(std::vector<Action> newActions)
{
	ReleaseAll();
	actions = std::move(newActions);
	keys.clear();
	for (size_t i = 0; i < actions.size(); ++i) {
		if (actions[i].runner == Runner::Button) actions[i].places |= Modal;
		for (const Key& key : actions[i].keys) {
			if (key.code) keys.emplace(KeyId(key.code, key.mod), i);
		}
	}
}

bool KeyActions::HandleEvent(const Event& event)
{
	// the stick of a gamepad has no key that the player can change
	if (event.keyboard.gamepad) return false;
	if (listening && host->Listen(event)) return true;
	return event.type == Event::KeyDown ? KeyDown(event) : KeyUp(event);
}

// The actions for this key at this place, the best one first
std::vector<size_t> KeyActions::Candidates(KeyboardKey code, unsigned short mod, uint32_t place) const
{
	std::vector<size_t> found;
	auto add = [&](unsigned short mods) {
		const auto range = keys.equal_range(KeyId(code, mods));
		const uint32_t list = place & (Map | Fight) ? static_cast<uint32_t>(SpellList) : 0;
		for (const uint32_t wanted : { list, place, static_cast<uint32_t>(Always) }) {
			for (auto it = range.first; it != range.second; ++it) {
				if (!(actions[it->second].places & wanted)) continue;
				if (std::find(found.begin(), found.end(), it->second) == found.end()) found.push_back(it->second);
			}
		}
	};
	add(mod);
	// Shift or Alt can be down for a different purpose, for example to show the containers. The key alone works then too,
	// but not if the combination has an action here: Shift+F9 must not load the game when button 9 is empty.
	const bool own = std::any_of(found.begin(), found.end(), [&](size_t index) { return actions[index].places & (place | Always); });
	if (!mod || own || (mod & GEM_MOD_CTRL && !IsModifier(code))) return found;
	add(0);

	// The same applies to an engine action, for example the zoom, if the two actions have a common place:
	// Shift+Page Up changes the message window on the map. In a dialogue, it must not zoom.
	uint32_t ownPlaces = 0;
	const auto combination = keys.equal_range(KeyId(code, mod));
	for (auto it = combination.first; it != combination.second; ++it) {
		ownPlaces |= actions[it->second].places;
	}
	const auto refused = [&](size_t index) { return actions[index].runner == Runner::Engine && actions[index].places & ownPlaces; };
	found.erase(std::remove_if(found.begin(), found.end(), refused), found.end());
	return found;
}

bool KeyActions::KeyDown(const Event& event)
{
	const KeyboardKey code = event.keyboard.keycode;
	const auto held = started.find(code);
	if (held != started.end()) {
		const size_t index = held->second;
		if (event.keyboard.autoRepeat) {
			// One key press starts only one action. The next window must not get the same key press.
			const Action& action = actions[index];
			const bool again = action.type == Type::Repeat || action.type == Type::Hold;
			if (again && action.places & (host->CurrentPlace() | Always)) host->Run(action, true);
			return true;
		}
		// the key release did not come
		started.erase(held);
		End(index, false);
	}
	if (host->WritesText(event)) return false;
	// one key press must not close more than one window
	if (host->TakesKey(event)) return event.keyboard.autoRepeat;

	const uint32_t place = host->CurrentPlace();
	if (!event.keyboard.autoRepeat) {
		const bool listened = listening;
		for (const size_t index : Candidates(code, Modifiers(event), place)) {
			const Action action = actions[index];
			if (action.type != Type::Release && !host->Run(action, true)) continue;
			// the action can open the key window, then the window gets the key release
			if (listening == listened) started[code] = index;
			return true;
		}
	}
	const auto onMap = Candidates(code, Modifiers(event), Map | Fight);
	const bool hasAction = std::any_of(onMap.begin(), onMap.end(), [this](size_t index) { return actions[index].places & (Map | Fight | SpellList); });
	return host->FreeKey(event, place, hasAction);
}

bool KeyActions::KeyUp(const Event& event)
{
	const auto held = started.find(event.keyboard.keycode);
	if (held == started.end()) return false;
	const size_t index = held->second;
	started.erase(held);
	End(index, true);
	return true;
}

void KeyActions::End(size_t index, bool released)
{
	const Action action = actions[index];
	if (action.type == Type::Release && released && action.places & (host->CurrentPlace() | Always)) {
		host->Run(action, true);
	} else if (action.type == Type::Hold) {
		// the other key of the action can be down
		const bool other = std::any_of(started.begin(), started.end(), [index](const std::pair<const KeyboardKey, size_t>& key) { return key.second == index; });
		if (!other) host->Run(action, false);
	}
}

void KeyActions::SetListening(bool on)
{
	if (on) ReleaseAll();
	listening = on;
}

void KeyActions::ReleaseAll()
{
	while (!started.empty()) {
		const size_t index = started.begin()->second;
		started.erase(started.begin());
		End(index, false);
	}
}

void KeyActions::FocusLost()
{
	ReleaseAll();
	if (listening) host->Listen(EventMgr::CreateKeyEvent(0, false));
}

void KeyActions::SetButton(Button* button, const std::vector<std::string>& names)
{
	RemoveButton(button);
	for (const auto& name : names) {
		buttons.emplace(name, button);
	}
}

void KeyActions::RemoveButton(const Button* button)
{
	for (auto it = buttons.begin(); it != buttons.end();) {
		if (it->second == button) {
			it = buttons.erase(it);
		} else {
			++it;
		}
	}
}

bool KeyActions::PressButton(const std::string& name) const
{
	const Window* modal = core->GetWindowManager()->ModalWindow();
	const auto range = buttons.equal_range(name);
	for (auto it = range.first; it != range.second; ++it) {
		Button* button = it->second;
		if (modal && button->GetWindow() != modal) continue;
		// the press can delete the button
		if (button->IsReceivingEvents()) return button->Press();
	}
	return false;
}

String KeyActions::KeyText(const std::vector<std::string>& names) const
{
	String result;
	for (const auto& name : names) {
		for (const Action& action : actions) {
			if (action.name != name || action.text.empty()) continue;
			if (!result.empty()) result += u" / ";
			result += action.text;
		}
	}
	return result;
}

namespace {

	class GameHost : public KeyActions::Host {
	public:
		uint32_t CurrentPlace() const override
		{
			// the text field has the keys
			if (VideoDriver->InTextInput()) return 0;
			const WindowManager* wm = core->GetWindowManager();
			const GameControl* gc = core->GetGameControl();
			if (wm->ModalWindow()) return KeyActions::Modal;
			if (!gc) return 0;
			if (gc->GetScreenFlags().Test(ScreenFlags::Cutscene)) return KeyActions::Cutscene;

			const Window* gameWin = wm->GetGameWindow();
			// for example the text between two chapters
			if (!gameWin->IsVisible()) return 0;
			if (gameWin->IsDisabled()) {
				if (wm->ShowsWorldMap()) return KeyActions::Travel;
				return dynamic_cast<const MapControl*>(wm->GetFocusWindow()->FocusedView()) ? KeyActions::AreaMap : KeyActions::Screen;
			}
			if (gc->InDialog()) return KeyActions::Dialog;
			return core->IsTurnBased() ? KeyActions::Fight : KeyActions::Map;
		}

		bool WritesText(const Event& event) const override
		{
			if (!VideoDriver->InTextInput()) return false;
			const KeyboardKey code = event.keyboard.keycode;
			switch (code) {
				case GEM_LEFT:
				case GEM_RIGHT:
				case GEM_UP:
				case GEM_DOWN:
				case GEM_HOME:
				case GEM_END:
				case GEM_DELETE:
				case GEM_BACKSP:
				case GEM_RETURN:
					return true;
				default:
					break;
			}
			if (event.mod & (GEM_MOD_CTRL | GEM_MOD_ALT)) return false;
			// the characters and the number pad
			return code < 0x80 || (code >= 0xa0 && code < ScancodeKey(0)) || (code >= ScancodeKey(84) && code <= ScancodeKey(99));
		}

		bool TakesKey(const Event& event) const override
		{
			// Escape always means: back, or stop
			if (event.keyboard.keycode == GEM_ESCAPE) return true;
			// Enter presses the button OK of a window
			const WindowManager* wm = core->GetWindowManager();
			const Window* front = wm->GetFocusWindow();
			return front != wm->GetGameWindow() && front->HasHotKey(event.keyboard.keycode);
		}

		bool Run(const KeyActions::Action& action, bool begin) override
		{
			switch (action.runner) {
				case KeyActions::Runner::Button:
					return core->GetKeyActions()->PressButton(action.name);
				case KeyActions::Runner::Engine:
					{
						bool done = core->GetWindowManager()->RunKeyAction(action.name, begin);
						GameControl* gc = core->GetGameControl();
						if (gc && gc->RunKeyAction(action.name, begin)) done = true;
						return done;
					}
				default:
					return core->GetGUIScriptEngine()->RunFunction("KeyActions", "Run", action.name).Value<bool>();
			}
		}

		bool FreeKey(const Event& event, uint32_t place, bool hasAction) override
		{
			const KeyboardKey code = event.keyboard.keycode;
			if (place & (KeyActions::Map | KeyActions::Fight)) {
				// some scripts of the game use a letter key
				if (!hasAction && event.keyboard.character) core->GetGame()->SendHotKey(towupper(event.keyboard.character));
				return true;
			}
			// MapControl has fixed keys for a game without key files
			if (place == KeyActions::AreaMap) return code >= GEM_LEFT && code <= GEM_DOWN;
			return place & (KeyActions::Dialog | KeyActions::Cutscene);
		}

		bool Listen(const Event& event) override
		{
			const ScriptEngine::FunctionParameters params {
				ScriptEngine::Parameter(event.keyboard.keycode),
				ScriptEngine::Parameter(Modifiers(event)),
				ScriptEngine::Parameter(event.type == Event::KeyDown),
				ScriptEngine::Parameter(event.keyboard.autoRepeat)
			};
			return core->GetGUIScriptEngine()->RunFunction("KeyActions", "KeyEvent", params).Value<bool>();
		}
	};

}

std::unique_ptr<KeyActions> KeyActions::ForGame()
{
	return std::make_unique<KeyActions>(std::make_unique<GameHost>());
}

}
