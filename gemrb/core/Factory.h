// SPDX-FileCopyrightText: 2003 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef FACTORY_H
#define FACTORY_H

#include "exports.h"

#include "FactoryObject.h"

#include <algorithm>
#include <memory>

namespace GemRB {

class GEM_EXPORT Factory {
public:
	using object_t = std::shared_ptr<FactoryObject>;

	Factory() noexcept = default;
	Factory(const Factory&) = delete;
	Factory& operator=(const Factory&) = delete;

	void AddFactoryObject(object_t fobject);
	int IsLoaded(const ResRef& resRef, SClass_ID type) const;
	object_t GetFactoryObject(int pos) const;
	// bgturn: remove each object for which drop returns true. The next use loads it again.
	template<typename F>
	void DropObjects(F&& drop)
	{
		fobjects.erase(std::remove_if(fobjects.begin(), fobjects.end(), [&drop](const object_t& obj) { return drop(*obj); }), fobjects.end());
	}

private:
	std::vector<object_t> fobjects;
};

}

#endif
