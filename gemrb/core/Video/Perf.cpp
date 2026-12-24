/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "Perf.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace GemRB {

namespace Perf {

	using Clock = std::chrono::steady_clock;

	struct Node {
		const char* name;
		int parent;
		long long ns = 0;
		long calls = 0;
		long long frameNs = 0; // in the current frame
		long long slowestNs = 0; // in the slowest frame
	};

	struct Counter {
		const char* name;
		long value = 0;
	};

	static int ReadFlags()
	{
		const char* value = std::getenv("GEMRB_PERF");
		return value ? std::atoi(value) : 0;
	}

	int flags = ReadFlags();

	static void (*waitForCard)() = nullptr;
	static std::vector<Node> nodes;
	static std::vector<Counter> counters;
	static std::vector<int> stack; // the zones that are open
	static std::vector<Clock::time_point> starts;
	static std::vector<unsigned int> frames; // microseconds
	static unsigned int slowest = 0; // microseconds
	static Clock::time_point frameStart = Clock::now();

	static bool SameName(const char* a, const char* b)
	{
		return a == b || std::strcmp(a, b) == 0;
	}

	void SetSync(void (*wait)())
	{
		waitForCard = wait;
	}

	void Sync()
	{
		if (waitForCard) waitForCard();
	}

	void Enter(const char* zone)
	{
		if (!flags) return;
		const int parent = stack.empty() ? -1 : stack.back();
		int found = -1;
		for (size_t i = 0; i < nodes.size(); ++i) {
			if (nodes[i].parent == parent && SameName(nodes[i].name, zone)) {
				found = static_cast<int>(i);
				break;
			}
		}
		if (found < 0) {
			found = static_cast<int>(nodes.size());
			nodes.push_back({ zone, parent });
		}
		stack.push_back(found);
		starts.push_back(Clock::now());
	}

	void Leave()
	{
		if (!flags || stack.empty()) return;
		if (flags & SyncZone) Sync();
		Node& node = nodes[stack.back()];
		const long long ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - starts.back()).count();
		node.ns += ns;
		node.frameNs += ns;
		node.calls++;
		stack.pop_back();
		starts.pop_back();
	}

	void Count(const char* counter, long amount)
	{
		for (Counter& c : counters) {
			if (SameName(c.name, counter)) {
				c.value += amount;
				return;
			}
		}
		counters.push_back({ counter, amount });
	}

	void EndFrame()
	{
		if (!flags) return;
		if (flags & SyncFrame) Sync();
		const Clock::time_point now = Clock::now();
		const auto time = static_cast<unsigned int>(std::chrono::duration_cast<std::chrono::microseconds>(now - frameStart).count());
		// the first frame after a report contains the report
		const bool isSlowest = !frames.empty() && time > slowest;
		if (isSlowest) slowest = time;
		for (Node& node : nodes) {
			if (isSlowest) node.slowestNs = node.frameNs;
			node.frameNs = 0;
		}
		frames.push_back(time);
		frameStart = now;
	}

	static std::string Path(int index)
	{
		const Node& node = nodes[index];
		if (node.parent < 0) return node.name;
		return Path(node.parent) + "/" + node.name;
	}

	std::string Report()
	{
		std::string out = "{\"frames\":[";
		for (size_t i = 0; i < frames.size(); ++i) {
			if (i) out += ",";
			out += std::to_string(frames[i]);
		}
		out += "],\"zones\":{";
		bool first = true;
		for (size_t i = 0; i < nodes.size(); ++i) {
			if (!nodes[i].calls) continue;
			if (!first) out += ",";
			first = false;
			out += "\"" + Path(static_cast<int>(i)) + "\":[" + std::to_string(nodes[i].ns / 1000) + "," + std::to_string(nodes[i].calls) + "]";
			nodes[i].ns = 0;
			nodes[i].calls = 0;
		}
		out += "},\"slowest\":{\"frame\":" + std::to_string(slowest);
		for (size_t i = 0; i < nodes.size(); ++i) {
			if (nodes[i].slowestNs) out += ",\"" + Path(static_cast<int>(i)) + "\":" + std::to_string(nodes[i].slowestNs / 1000);
			nodes[i].slowestNs = 0;
			nodes[i].frameNs = 0;
		}
		slowest = 0;
		out += "},\"counters\":{";
		first = true;
		for (Counter& c : counters) {
			if (!first) out += ",";
			first = false;
			out += std::string("\"") + c.name + "\":" + std::to_string(c.value);
			c.value = 0;
		}
		out += "}}";
		frames.clear();
		frameStart = Clock::now();
		return out;
	}

}

}
