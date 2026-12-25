/* GemRB - Infinity Engine Emulator
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef PERF_H
#define PERF_H

#include "exports.h"

#include <string>

namespace GemRB {

/**
 * Time measurement for tests. The environment variable GEMRB_PERF switches it on.
 * It is a sum of these numbers:
 * 1: record the time of each frame, the time in each zone and the counters.
 * 2: wait for the graphics card at the end of each frame.
 * 4: wait for the graphics card at the end of each zone.
 * Without the variable, each function returns at once.
 */
namespace Perf {

	enum Flags {
		Record = 1,
		SyncFrame = 2,
		SyncZone = 4
	};

	GEM_EXPORT extern int flags;

	/** The video driver gives the function that waits for the graphics card. */
	GEM_EXPORT void SetSync(void (*wait)());
	GEM_EXPORT void Sync();
	/** A zone is a part of a frame. Zones can contain zones. The name must be a string literal. */
	GEM_EXPORT void Enter(const char* zone);
	GEM_EXPORT void Leave();
	/** Add a number to a counter. The name must be a string literal. */
	GEM_EXPORT void Count(const char* counter, long amount = 1);
	GEM_EXPORT void EndFrame();
	/** All data since the last report, as JSON. Times are in microseconds. "slowest" has the zones of the slowest frame. */
	GEM_EXPORT std::string Report();

	struct Zone {
		bool active;
		explicit Zone(const char* name)
			: active(flags != 0)
		{
			if (active) Enter(name);
		}
		~Zone()
		{
			if (active) Leave();
		}
		Zone(const Zone&) = delete;
		Zone& operator=(const Zone&) = delete;
	};

	inline void Add(const char* counter, long amount = 1)
	{
		if (flags) Count(counter, amount);
	}

}

}

#endif
