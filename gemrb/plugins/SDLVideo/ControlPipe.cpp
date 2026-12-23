// Commands, one for each line:
//   move X Y          move the mouse
//   click X Y [right] click a button
//   key [ctrl+|shift+]NAME   press and release a key (SDL key name)
//   hold NAME FRAMES  keep a key down
//   wheel X Y DY      move the mouse, then turn the wheel (DY greater than 0: up)
//   text STRING       type text
//   wait FRAMES       do nothing
//   shot NAME         save a screenshot
//   py ID CODE        run Python code and write the result to ID.json
//   quit              stop the game
#include "ControlPipe.h"

#include <sstream>

#ifndef _WIN32
	#include <fcntl.h>
	#include <unistd.h>
#endif

namespace GemRB {

static void Push(SDL_Event event)
{
	SDL_PushEvent(&event);
}

static void Motion(Uint32 windowID, int x, int y)
{
	SDL_Event e {};
	e.type = SDL_MOUSEMOTION;
	e.motion.windowID = windowID;
	e.motion.x = x;
	e.motion.y = y;
	Push(e);
}

static void Button(Uint32 windowID, int x, int y, Uint8 button, bool down)
{
	SDL_Event e {};
	e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
	e.button.windowID = windowID;
	e.button.button = button;
	e.button.state = down ? SDL_PRESSED : SDL_RELEASED;
	e.button.clicks = 1;
	e.button.x = x;
	e.button.y = y;
	Push(e);
}

static void Key(Uint32 windowID, SDL_Keycode code, bool down)
{
	SDL_Event e {};
	e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
	e.key.windowID = windowID;
	e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
	e.key.keysym.sym = code;
	e.key.keysym.scancode = SDL_GetScancodeFromKey(code);
	e.key.keysym.mod = SDL_GetModState();
	Push(e);
}

ControlPipe::~ControlPipe()
{
#ifndef _WIN32
	if (fd >= 0) close(fd);
#endif
}

void ControlPipe::Read()
{
#ifndef _WIN32
	char chunk[512];
	ssize_t n;
	while ((n = read(fd, chunk, sizeof(chunk))) > 0) {
		buffer.append(chunk, n);
	}
#endif
}

void ControlPipe::Wait(int frames)
{
	for (int i = 0; i < frames; i++) {
		steps.emplace_back([] {});
	}
}

void ControlPipe::Parse(const std::string& line, Uint32 windowID, const ShotFn& shot, const EvalFn& eval, const TextFn& type, const WheelFn& wheel)
{
	std::istringstream in(line);
	std::string command;
	in >> command;

	if (command == "move" || command == "click") {
		int x = 0;
		int y = 0;
		std::string which;
		in >> x >> y >> which;
		steps.emplace_back([=] { Motion(windowID, x, y); });
		if (command == "click") {
			Uint8 button = which == "right" ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
			Wait(3);
			steps.emplace_back([=] { Button(windowID, x, y, button, true); });
			Wait(3);
			steps.emplace_back([=] { Button(windowID, x, y, button, false); });
		}
	} else if (command == "wheel") {
		int x = 0;
		int y = 0;
		int dy = 0;
		in >> x >> y >> dy;
		steps.emplace_back([=] { Motion(windowID, x, y); });
		Wait(3);
		// Do not push an SDL_MOUSEWHEEL event: sdl2-compat changes its values.
		steps.emplace_back([=] { wheel(dy); });
	} else if (command == "key" || command == "hold") {
		std::string name;
		int frames = 2;
		in >> name >> frames;
		int mod = KMOD_NONE;
		if (name.rfind("ctrl+", 0) == 0) {
			mod = KMOD_LCTRL;
			name.erase(0, 5);
		} else if (name.rfind("shift+", 0) == 0) {
			mod = KMOD_LSHIFT;
			name.erase(0, 6);
		}
		SDL_Keycode code = SDL_GetKeyFromName(name.c_str());
		if (code == SDLK_UNKNOWN) {
			SDL_Log("ControlPipe: unknown key: %s", name.c_str());
			return;
		}
		steps.emplace_back([=] {
			SDL_SetModState(static_cast<SDL_Keymod>(mod));
			Key(windowID, code, true);
		});
		Wait(frames);
		steps.emplace_back([=] { Key(windowID, code, false); });
		// the engine reads the modifier state when it processes the event
		steps.emplace_back([] { SDL_SetModState(KMOD_NONE); });
	} else if (command == "shift") {
		// the Shift key stays down until "shift off"
		std::string state;
		in >> state;
		const bool down = state != "off";
		steps.emplace_back([=] {
			SDL_SetModState(down ? KMOD_LSHIFT : KMOD_NONE);
			Key(windowID, SDLK_LSHIFT, down);
		});
	} else if (command == "text") {
		std::string text;
		std::getline(in >> std::ws, text);
		// Do not push an SDL_TEXTINPUT event: it stops the game with sdl2-compat.
		steps.emplace_back([=] { type(text); });
	} else if (command == "wait") {
		int frames = 0;
		in >> frames;
		Wait(frames);
	} else if (command == "shot") {
		std::string name;
		in >> name;
		steps.emplace_back([=] { shot(name); });
	} else if (command == "py") {
		std::string id;
		std::string code;
		in >> id;
		std::getline(in >> std::ws, code);
		steps.emplace_back([=] { eval(id, code); });
	} else if (command == "quit") {
		steps.emplace_back([] {
			SDL_Event e {};
			e.type = SDL_QUIT;
			// the engine quits only after the second request
			Push(e);
			Push(e);
		});
	} else if (!command.empty()) {
		SDL_Log("ControlPipe: unknown command: %s", command.c_str());
	}
}

void ControlPipe::Poll(const std::string& path, Uint32 windowID, const ShotFn& shot, const EvalFn& eval, const TextFn& type, const WheelFn& wheel)
{
#ifndef _WIN32
	if (fd < 0) {
		fd = open(path.c_str(), O_RDONLY | O_NONBLOCK);
		if (fd < 0) return;
	}
	Read();
#endif

	size_t end;
	while ((end = buffer.find('\n')) != std::string::npos) {
		std::string line = buffer.substr(0, end);
		buffer.erase(0, end + 1);
		SDL_Log("ControlPipe: %s", line.c_str());
		Parse(line, windowID, shot, eval, type, wheel);
	}

	if (!steps.empty()) {
		// Remove the step before it runs: a step can poll the pipe again (a movie does).
		auto step = std::move(steps.front());
		steps.pop_front();
		step();
	}
}

}
