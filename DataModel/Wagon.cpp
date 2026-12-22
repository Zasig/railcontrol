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
#include <string>

#include "DataModel/Wagon.h"
#include "Utils/Utils.h"

using std::map;
using std::string;
using std::to_string;

namespace DataModel
{
	std::string Wagon::Serialize() const
	{
		return "objectType=Wagon;" + Object::Serialize()
			+ ";length=" + to_string(length)
			+ ";traintype=" + to_string(static_cast<unsigned int>(trainType))
			+ ";image=" + SerializeBinaryData(image);
	}

	void Wagon::Deserialize(const std::string& serialized)
	{
		map<string,string> arguments;
		ParseArguments(serialized, arguments);
		if (Utils::Utils::GetStringMapEntry(arguments, "objectType").compare("Wagon") != 0)
		{
			return;
		}
		Object::Deserialize(arguments);
		length = static_cast<Length>(Utils::Utils::GetIntegerMapEntry(arguments, "length", 0));
		trainType = static_cast<TrainType>(Utils::Utils::GetIntegerMapEntry(arguments, "traintype", TrainTypeUnknown));
		image = DeserializeBinaryData(Utils::Utils::GetStringMapEntry(arguments, "image"));
	}
} // namespace DataModel
