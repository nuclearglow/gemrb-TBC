// SPDX-FileCopyrightText: 2026 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "../../core/KeyActions.h"

#include <algorithm>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace GemRB {

constexpr KeyboardKey F5 = GEM_FUNCTIONX(5);

struct FakeHost : KeyActions::Host {
	uint32_t place = KeyActions::Map;
	KeyboardKey windowKey = 0; // the front window has this key
	bool textField = false;
	KeyboardKey listenerKey = 0; // the key window does not use this key
	std::string refused = "PAGE_NEXT"; // this action is not possible now
	std::vector<std::string>& calls;

	explicit FakeHost(std::vector<std::string>& log)
		: calls(log) {}

	uint32_t CurrentPlace() const override { return place; }
	bool WritesText(const Event&) const override { return textField; }
	bool TakesKey(const Event& event) const override { return event.keyboard.keycode == windowKey; }

	bool Run(const KeyActions::Action& action, bool begin) override
	{
		if (action.name == refused) return false;
		calls.push_back((begin ? "" : "end ") + action.name);
		return true;
	}

	bool FreeKey(const Event&, uint32_t, bool hasAction) override
	{
		calls.push_back(hasAction ? "free, has action" : "free");
		return place & (KeyActions::Map | KeyActions::Fight);
	}

	bool Listen(const Event& event) override
	{
		if (listenerKey && event.keyboard.keycode == listenerKey) return false;
		calls.push_back("key " + std::to_string(event.keyboard.keycode) + (event.type == Event::KeyDown ? " down" : " up"));
		return true;
	}
};

class KeyActionsTest : public testing::Test {
protected:
	std::vector<std::string> calls;
	FakeHost* host = new FakeHost(calls);
	KeyActions keyActions { std::unique_ptr<KeyActions::Host>(host) };

	using Type = KeyActions::Type;
	using Runner = KeyActions::Runner;

	void SetUp() override
	{
		keyActions.SetActions({
			Row("INVENTORY", "RFSA", Type::Press, { { 'i', 0 } }),
			Row("QUICK_SAVE", "RF", Type::Press, { { F5, 0 } }),
			Row("BAR_5", "RF", Type::Press, { { F5, GEM_MOD_SHIFT } }, Runner::Button),
			Row("TEST", "RF", Type::Press, { { 'j', GEM_MOD_CTRL } }),
			Row("PAUSE", "R", Type::Press, { { ' ', 0 } }),
			Row("END_TURN", "F", Type::Release, { { ' ', 0 }, { 'e', 0 } }),
			Row("ZOOM_IN", "RFDA", Type::Repeat, { { GEM_PGUP, 0 } }),
			Row("SCROLL_LEFT", "RFA", Type::Hold, { { GEM_LEFT, 0 }, { 'b', 0 } }),
			Row("SHOW_CONTAINERS", "RFD", Type::Hold, { { GEM_ALT, 0 }, { KEY_CTRL, 0 } }),
			Row("SHOW_HIT_POINTS", "E", Type::Hold, { { GEM_TAB, 0 } }),
			Row("REPLY_1", "D", Type::Press, { { '1', 0 } }),
			Row("MEMBER_1", "RFSA", Type::Press, { { '1', 0 } }, Runner::Button),
			Row("PAGE_NEXT", "SL", Type::Press, { { GEM_LEFT, 0 }, { 'b', GEM_MOD_SHIFT } }, Runner::Button),
			Row("CONTINUE", "D", Type::Press, { { GEM_RETURN, 0 } }, Runner::Button),
		});
	}

	static KeyActions::Action Row(const char* name, const char* places, Type type, std::vector<KeyActions::Key> keys, Runner runner = Runner::Script)
	{
		KeyActions::Action action;
		action.name = name;
		action.places = KeyActions::PlacesFromLetters(places);
		action.type = type;
		action.runner = runner;
		action.keys = std::move(keys);
		action.text = StringFromASCII(name);
		return action;
	}

	static String StringFromASCII(const std::string& text) { return String(text.begin(), text.end()); }

	bool Send(KeyboardKey key, bool down, int mod = 0, bool repeat = false)
	{
		Event event = EventMgr::CreateKeyEvent(key, down, static_cast<unsigned short>(mod));
		event.keyboard.autoRepeat = repeat;
		return keyActions.HandleEvent(event);
	}
	bool Down(KeyboardKey key, int mod = 0) { return Send(key, true, mod); }
	bool Again(KeyboardKey key, int mod = 0) { return Send(key, true, mod, true); }
	bool Up(KeyboardKey key, int mod = 0) { return Send(key, false, mod); }

	// the calls since the last look
	std::vector<std::string> Calls()
	{
		std::vector<std::string> result;
		result.swap(calls);
		return result;
	}
	using List = std::vector<std::string>;
};

TEST_F(KeyActionsTest, OnePressStartsOneAction)
{
	EXPECT_TRUE(Down('i'));
	EXPECT_EQ(Calls(), List { "INVENTORY" });
	// the key is still down, also when the action opened a window
	host->place = KeyActions::Screen;
	EXPECT_TRUE(Again('i'));
	EXPECT_TRUE(Again('i'));
	EXPECT_TRUE(Up('i'));
	EXPECT_EQ(Calls(), List {});
	EXPECT_TRUE(Down('i'));
	EXPECT_EQ(Calls(), List { "INVENTORY" });
}

TEST_F(KeyActionsTest, TheTravelMapHasOnlyItsActions)
{
	host->place = KeyActions::Travel;
	Down('i');
	Down('1');
	Down('1', GEM_MOD_SHIFT);
	// no action: the key goes on to the window
	EXPECT_EQ(Calls(), (List { "free, has action", "free, has action", "free, has action" }));
	Down(GEM_TAB);
	EXPECT_EQ(Calls(), List { "SHOW_HIT_POINTS" });
}

TEST_F(KeyActionsTest, RepeatRunsAgainWhileTheKeyIsDown)
{
	Down(GEM_PGUP);
	Again(GEM_PGUP);
	Again(GEM_PGUP);
	EXPECT_EQ(Calls(), (List { "ZOOM_IN", "ZOOM_IN", "ZOOM_IN" }));
	// not at a different place
	host->place = KeyActions::Screen;
	EXPECT_TRUE(Again(GEM_PGUP));
	EXPECT_TRUE(Up(GEM_PGUP));
	EXPECT_EQ(Calls(), List {});
}

TEST_F(KeyActionsTest, ReleaseRunsAtTheKeyRelease)
{
	host->place = KeyActions::Fight;
	EXPECT_TRUE(Down(' '));
	EXPECT_TRUE(Again(' '));
	EXPECT_EQ(Calls(), List {});
	EXPECT_TRUE(Up(' '));
	EXPECT_EQ(Calls(), List { "END_TURN" });
}

TEST_F(KeyActionsTest, ReleaseNeedsTheSamePlace)
{
	// the key press ended a dialogue: no key press of this action
	host->place = KeyActions::Dialog;
	Down(' ');
	Calls();
	host->place = KeyActions::Fight;
	EXPECT_FALSE(Up(' '));
	EXPECT_EQ(Calls(), List {});

	// a window opened while the key was down
	Down(' ');
	host->place = KeyActions::Modal;
	EXPECT_TRUE(Up(' '));
	EXPECT_EQ(Calls(), List {});
}

TEST_F(KeyActionsTest, PauseDoesNotBecomeEndTurn)
{
	// the fight starts while the key is down
	Down(' ');
	EXPECT_EQ(Calls(), List { "PAUSE" });
	host->place = KeyActions::Fight;
	Up(' ');
	EXPECT_EQ(Calls(), List {});
}

TEST_F(KeyActionsTest, HoldLastsUntilTheLastKeyIsUp)
{
	Down(GEM_LEFT);
	Down('b');
	EXPECT_EQ(Calls(), (List { "SCROLL_LEFT", "SCROLL_LEFT" }));
	Up(GEM_LEFT);
	EXPECT_EQ(Calls(), List {});
	Up('b');
	EXPECT_EQ(Calls(), List { "end SCROLL_LEFT" });
}

TEST_F(KeyActionsTest, HoldEndsAtADifferentPlace)
{
	Down(GEM_LEFT);
	host->place = KeyActions::Dialog;
	Up(GEM_LEFT);
	EXPECT_EQ(Calls(), (List { "SCROLL_LEFT", "end SCROLL_LEFT" }));
}

TEST_F(KeyActionsTest, FocusLossEndsAllHolds)
{
	Down(GEM_LEFT);
	Down(GEM_TAB);
	host->place = KeyActions::Fight;
	Down('e');
	Calls();
	keyActions.FocusLost();
	const List ended = Calls();
	EXPECT_EQ(ended.size(), 2U);
	EXPECT_NE(std::find(ended.begin(), ended.end(), "end SCROLL_LEFT"), ended.end());
	EXPECT_NE(std::find(ended.begin(), ended.end(), "end SHOW_HIT_POINTS"), ended.end());
	// the key release comes later
	EXPECT_FALSE(Up('e'));
	EXPECT_FALSE(Up(GEM_LEFT));
	EXPECT_EQ(Calls(), List {});
}

TEST_F(KeyActionsTest, ALostKeyReleaseEndsAtTheNextPress)
{
	Down(GEM_LEFT);
	Down(GEM_LEFT);
	EXPECT_EQ(Calls(), (List { "SCROLL_LEFT", "end SCROLL_LEFT", "SCROLL_LEFT" }));
	Down('i');
	Down('i');
	EXPECT_EQ(Calls(), (List { "INVENTORY", "INVENTORY" }));
}

TEST_F(KeyActionsTest, TheExactModifiersGoFirst)
{
	Down(F5, GEM_MOD_SHIFT);
	Up(F5);
	EXPECT_EQ(Calls(), List { "BAR_5" });
	Down(F5);
	Up(F5);
	EXPECT_EQ(Calls(), List { "QUICK_SAVE" });
}

TEST_F(KeyActionsTest, ACombinationWithAnActionDoesNotStartTheKeyAlone)
{
	// button 5 is empty: the game must not save
	host->refused = "BAR_5";
	EXPECT_TRUE(Down(F5, GEM_MOD_SHIFT));
	Up(F5);
	EXPECT_EQ(Calls(), List { "free, has action" });
	// the action bar shows no list: the map scrolls
	host->refused = "PAGE_NEXT";
	Down('b', GEM_MOD_SHIFT);
	Up('b');
	EXPECT_EQ(Calls(), (List { "SCROLL_LEFT", "end SCROLL_LEFT" }));
}

TEST_F(KeyActionsTest, ACombinationForTheMapDoesNotZoomAtADifferentPlace)
{
	keyActions.SetActions({
		Row("ZOOM_IN", "RFDA", Type::Repeat, { { GEM_PGUP, 0 } }, Runner::Engine),
		Row("ZOOM_OUT", "RFDA", Type::Repeat, { { GEM_PGDOWN, 0 } }, Runner::Engine),
		Row("MESSAGES_LARGER", "RF", Type::Press, { { GEM_PGUP, GEM_MOD_SHIFT } }),
		Row("REPLY_1", "D", Type::Press, { { '1', 0 } }, Runner::Engine),
		Row("MEMBER_1", "RFSA", Type::Press, { { '1', 0 } }, Runner::Button),
		Row("BAR_1", "RF", Type::Press, { { '1', GEM_MOD_SHIFT } }, Runner::Button),
	});
	auto press = [this](KeyboardKey key, int mod) {
		Down(key, mod);
		Up(key, mod);
		return Calls();
	};
	EXPECT_EQ(press(GEM_PGUP, GEM_MOD_SHIFT), List { "MESSAGES_LARGER" });
	for (const auto place : { KeyActions::Dialog, KeyActions::AreaMap }) {
		host->place = place;
		EXPECT_EQ(press(GEM_PGUP, GEM_MOD_SHIFT), List { "free, has action" });
		EXPECT_EQ(press(GEM_PGUP, 0), List { "ZOOM_IN" });
		// no action has these combinations
		EXPECT_EQ(press(GEM_PGUP, GEM_MOD_ALT), List { "ZOOM_IN" });
		EXPECT_EQ(press(GEM_PGDOWN, GEM_MOD_SHIFT), List { "ZOOM_OUT" });
	}
	// Shift does not stop the keys of the replies and of the characters
	EXPECT_EQ(press('1', GEM_MOD_SHIFT), List { "MEMBER_1" });
	host->place = KeyActions::Dialog;
	EXPECT_EQ(press('1', GEM_MOD_SHIFT), List { "REPLY_1" });
}

TEST_F(KeyActionsTest, ShiftAndAltDoNotStopAKeyButCtrlDoes)
{
	Down('i', GEM_MOD_SHIFT);
	Up('i');
	Down('i', GEM_MOD_ALT);
	Up('i');
	EXPECT_EQ(Calls(), (List { "INVENTORY", "INVENTORY" }));
	Down('i', GEM_MOD_CTRL);
	Up('i');
	Down('i', GEM_MOD_CTRL | GEM_MOD_SHIFT);
	Up('i');
	EXPECT_EQ(Calls(), (List { "free", "free" }));
	Down('j', GEM_MOD_CTRL);
	Up('j');
	Down('j');
	Up('j');
	EXPECT_EQ(Calls(), (List { "TEST", "free" }));
}

TEST_F(KeyActionsTest, AModifierCanBeTheKeyOfAnAction)
{
	Down(GEM_ALT, GEM_MOD_ALT);
	Up(GEM_ALT);
	EXPECT_EQ(Calls(), (List { "SHOW_CONTAINERS", "end SHOW_CONTAINERS" }));
	Down(KEY_CTRL, GEM_MOD_CTRL);
	Up(KEY_CTRL);
	EXPECT_EQ(Calls(), (List { "SHOW_CONTAINERS", "end SHOW_CONTAINERS" }));
	// with a different modifier
	Down(GEM_ALT, GEM_MOD_ALT | GEM_MOD_SHIFT);
	Up(GEM_ALT, GEM_MOD_SHIFT);
	Down(GEM_ALT, GEM_MOD_ALT | GEM_MOD_CTRL);
	Up(GEM_ALT, GEM_MOD_CTRL);
	EXPECT_EQ(Calls(), (List { "SHOW_CONTAINERS", "end SHOW_CONTAINERS", "SHOW_CONTAINERS", "end SHOW_CONTAINERS" }));
}

TEST_F(KeyActionsTest, TheSameKeyAtDifferentPlaces)
{
	Down('1');
	Up('1');
	host->place = KeyActions::Dialog;
	Down('1');
	Up('1');
	EXPECT_EQ(Calls(), (List { "MEMBER_1", "REPLY_1" }));
	host->place = KeyActions::Screen;
	Down('1');
	Up('1');
	host->place = KeyActions::Cutscene;
	Down('1');
	Up('1');
	EXPECT_EQ(Calls(), (List { "MEMBER_1", "free, has action" }));
}

TEST_F(KeyActionsTest, AlwaysWorksAtEachPlace)
{
	for (const uint32_t place : { 0U, 1U, 2U, 4U, 8U, 16U, 64U, 128U }) {
		host->place = place;
		EXPECT_TRUE(Down(GEM_TAB));
		EXPECT_TRUE(Up(GEM_TAB));
		EXPECT_EQ(Calls(), (List { "SHOW_HIT_POINTS", "end SHOW_HIT_POINTS" }));
	}
	host->place = 0;
	EXPECT_FALSE(Down('i'));
	EXPECT_EQ(Calls(), List { "free, has action" });
}

TEST_F(KeyActionsTest, OnlyButtonsWorkInAModalWindow)
{
	host->place = KeyActions::Modal;
	Down('1');
	Up('1');
	EXPECT_EQ(Calls(), List { "MEMBER_1" });
	EXPECT_FALSE(Down('i'));
	Up('i');
	EXPECT_EQ(Calls(), List { "free, has action" });
}

TEST_F(KeyActionsTest, AListOnTheActionBarGoesFirst)
{
	host->refused.clear();
	Down(GEM_LEFT);
	Up(GEM_LEFT);
	EXPECT_EQ(Calls(), List { "PAGE_NEXT" });
	// no list: the map scrolls
	host->refused = "PAGE_NEXT";
	Down(GEM_LEFT);
	Up(GEM_LEFT);
	EXPECT_EQ(Calls(), (List { "SCROLL_LEFT", "end SCROLL_LEFT" }));
	// not in a dialogue
	host->place = KeyActions::Dialog;
	Down(GEM_LEFT);
	EXPECT_EQ(Calls(), List { "free, has action" });
}

TEST_F(KeyActionsTest, AnActionThatIsNotPossibleLeavesTheKey)
{
	host->refused = "INVENTORY";
	EXPECT_TRUE(Down('i'));
	EXPECT_FALSE(Up('i'));
	EXPECT_EQ(Calls(), List { "free, has action" });
}

TEST_F(KeyActionsTest, TheFrontWindowKeepsItsKeys)
{
	host->windowKey = 'i';
	EXPECT_FALSE(Down('i'));
	EXPECT_FALSE(Up('i'));
	EXPECT_EQ(Calls(), List {});
	// the key of an action that started before the window opened
	host->windowKey = 0;
	Down(GEM_LEFT);
	host->windowKey = GEM_LEFT;
	EXPECT_TRUE(Again(GEM_LEFT));
	EXPECT_TRUE(Up(GEM_LEFT));
	EXPECT_EQ(Calls(), (List { "SCROLL_LEFT", "SCROLL_LEFT", "end SCROLL_LEFT" }));
}

TEST_F(KeyActionsTest, OnePressClosesOneWindow)
{
	host->windowKey = GEM_ESCAPE;
	host->place = KeyActions::Screen;
	EXPECT_FALSE(Down(GEM_ESCAPE));
	EXPECT_TRUE(Again(GEM_ESCAPE));
	EXPECT_FALSE(Up(GEM_ESCAPE));
	// a text field needs the repeated keys
	host->textField = true;
	EXPECT_FALSE(Down(GEM_BACKSP));
	EXPECT_FALSE(Again(GEM_BACKSP));
	EXPECT_FALSE(Again(GEM_ESCAPE));
	EXPECT_EQ(Calls(), List {});
}

TEST_F(KeyActionsTest, FreeKeys)
{
	EXPECT_TRUE(Down('q'));
	EXPECT_FALSE(Up('q'));
	EXPECT_EQ(Calls(), List { "free" });
	host->place = KeyActions::Screen;
	EXPECT_FALSE(Down('q'));
	EXPECT_EQ(Calls(), List { "free" });
	// the action CONTINUE is only in a dialogue: the key is free on the map
	host->place = KeyActions::Map;
	Down(GEM_RETURN);
	EXPECT_EQ(Calls(), List { "free" });
}

TEST_F(KeyActionsTest, TheKeyWindowGetsAllKeys)
{
	Down(GEM_TAB);
	Calls();
	host->listenerKey = GEM_TAB;
	keyActions.SetListening(true);
	EXPECT_EQ(Calls(), List { "end SHOW_HIT_POINTS" });
	// a key that the window does not use works as usual
	EXPECT_TRUE(Down(GEM_TAB));
	EXPECT_TRUE(Up(GEM_TAB));
	EXPECT_EQ(Calls(), (List { "SHOW_HIT_POINTS", "end SHOW_HIT_POINTS" }));
	host->windowKey = GEM_ESCAPE;
	EXPECT_TRUE(Down('i'));
	EXPECT_TRUE(Up('i'));
	EXPECT_TRUE(Down(GEM_ESCAPE));
	EXPECT_EQ(Calls(), (List { "key 105 down", "key 105 up", "key 140 down" }));
	keyActions.FocusLost();
	EXPECT_EQ(Calls(), List { "key 0 up" });
	keyActions.SetListening(false);
	EXPECT_TRUE(Down('i'));
	EXPECT_EQ(Calls(), List { "INVENTORY" });
	keyActions.FocusLost();
	EXPECT_EQ(Calls(), List {});
}

TEST_F(KeyActionsTest, NewKeysWorkAtOnce)
{
	Down(GEM_TAB);
	Calls();
	keyActions.SetActions({ Row("INVENTORY", "RFSA", Type::Press, { { 'k', 0 }, { 0, 0 } }) });
	EXPECT_EQ(Calls(), List { "end SHOW_HIT_POINTS" });
	Down('k');
	Up('k');
	EXPECT_EQ(Calls(), List { "INVENTORY" });
	Down('i');
	EXPECT_EQ(Calls(), List { "free" });
}

TEST_F(KeyActionsTest, AGamepadKeepsItsKeys)
{
	Event event = EventMgr::CreateKeyEvent(GEM_LEFT, true);
	event.keyboard.gamepad = true;
	EXPECT_FALSE(keyActions.HandleEvent(event));
	EXPECT_EQ(Calls(), List {});
}

TEST_F(KeyActionsTest, KeyTextOfAButtonWithTwoActions)
{
	EXPECT_EQ(keyActions.KeyText({ "BAR_5" }), u"BAR_5");
	EXPECT_EQ(keyActions.KeyText({ "BAR_5", "ATTACK", "TEST" }), u"BAR_5 / TEST");
	EXPECT_EQ(keyActions.KeyText({}), u"");
}

TEST(KeyActionsPlaces, Letters)
{
	EXPECT_EQ(KeyActions::PlacesFromLetters("RFDSALCE"), 0x17FU);
	EXPECT_EQ(KeyActions::PlacesFromLetters("T"), 0x200U);
	EXPECT_EQ(KeyActions::PlacesFromLetters("R F"), 3U);
	EXPECT_EQ(KeyActions::PlacesFromLetters(""), 0U);
}

TEST(KeyActionsPlaces, KeyCodesDoNotTouchCharactersOrFunctionKeys)
{
	EXPECT_EQ(ScancodeKey(73), 0xe049); // Insert
	EXPECT_NE(KEY_CTRL, KEY_SHIFT);
	EXPECT_GT(ScancodeKey(0), GEM_FUNCTIONX(16));
}

}
