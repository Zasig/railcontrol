/*
RailControl - Model Railway Control Software

Copyright (c) 2017-2026 by Teddy / Dominik Mahrer - www.railcontrol.org

RailControl is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

RailControl is distributed in the hope that it will be useful, but
WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with RailControl; see the file LICENCE. If not see
<http://www.gnu.org/licenses/>.
*/

#include <map>

#include "DataModel/Macro.h"
#include "Utils/Utils.h"

using std::map;
using std::string;
using std::vector;

namespace DataModel
{
	Macro::~Macro()
	{
		std::lock_guard<std::mutex> guard(stepsMutex);
		DeleteSteps(steps);
	}

	std::string Macro::Serialize() const
	{
		return "objectType=Macro;" + Object::Serialize();
	}

	void Macro::Deserialize(const std::string& serialized)
	{
		map<string,string> arguments;
		ParseArguments(serialized, arguments);
		Object::Deserialize(arguments);
	}

	void Macro::DeleteSteps(vector<Relation*>& steps)
	{
		while (!steps.empty())
		{
			delete steps.back();
			steps.pop_back();
		}
	}

	bool Macro::AssignSteps(const vector<Relation*>& newSteps)
	{
		std::lock_guard<std::mutex> guard(stepsMutex);
		if (running > 0)
		{
			return false;
		}
		DeleteSteps(steps);
		steps = newSteps;
		return true;
	}

	void Macro::Begin()
	{
		std::lock_guard<std::mutex> guard(stepsMutex);
		++running;
	}

	void Macro::ExecuteBegun(Logger::Logger* logger)
	{
		// steps can not be changed while running is set
		for (auto step : steps)
		{
			step->Execute(logger, ObjectIdentifier(), StepDelay);
		}
		--running;
	}

	bool Macro::UsesObject(const ObjectIdentifier& identifier) const
	{
		std::lock_guard<std::mutex> guard(stepsMutex);
		for (auto step : steps)
		{
			if (step->CompareObject2(identifier))
			{
				return true;
			}
		}
		return false;
	}
} // namespace DataModel
