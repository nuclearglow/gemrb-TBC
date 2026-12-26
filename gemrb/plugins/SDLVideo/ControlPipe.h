// Remote control for tests: reads commands from a named pipe and makes SDL events.
#ifndef CONTROLPIPE_H
#define CONTROLPIPE_H

#include <SDL.h>
#include <deque>
#include <functional>
#include <string>

namespace GemRB {

class ControlPipe {
public:
	// shot is called with the name of a screenshot.
	using ShotFn = std::function<void(const std::string&)>;
	// eval is called with an id and Python code.
	using EvalFn = std::function<void(const std::string&, const std::string&)>;
	// type is called with UTF-8 text.
	using TextFn = std::function<void(const std::string&)>;
	// wheel is called with the turn of the mouse wheel, greater than 0: up.
	using WheelFn = std::function<void(int)>;

	~ControlPipe();
	// Call it one time in each frame. It does at most one step.
	void Poll(const std::string& path, Uint32 windowID, const ShotFn& shot, const EvalFn& eval, const TextFn& type, const WheelFn& wheel);

private:
	int fd = -1;
	int lockState = 0; // Num Lock
	std::string buffer;
	std::deque<std::function<void()>> steps;

	void Read();
	void Parse(const std::string& line, Uint32 windowID, const ShotFn& shot, const EvalFn& eval, const TextFn& type, const WheelFn& wheel);
	void Wait(int frames);
};

}

#endif
