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

#include "DataModel/Turntable.h"
#include "Utils/Utils.h"

using std::map;
using std::string;
using std::to_string;

namespace DataModel
{
	std::string Turntable::Serialize() const
	{
		string str = "objectType=Turntable;";
		str += AccessoryBase::Serialize();
		str += ";";
		str += LayoutItem::Serialize();
		str += ";";
		str += LockableItem::Serialize();
		str += ";positions=" + to_string(positions);
		str += ";turnduration=" + to_string(turnDuration);
		return str;
	}

	void Turntable::Deserialize(const std::string& serialized)
	{
		map<string,string> arguments;
		ParseArguments(serialized, arguments);
		string objectType = Utils::Utils::GetStringMapEntry(arguments, "objectType");
		if (objectType.compare("Turntable") != 0)
		{
			return;
		}
		AccessoryBase::Deserialize(arguments);
		LayoutItem::Deserialize(arguments);
		LockableItem::Deserialize(arguments);
		SetVisible(VisibleYes);
		SetPositions(static_cast<unsigned char>(Utils::Utils::GetIntegerMapEntry(arguments, "positions", DefaultPositions)));
		turnDuration = static_cast<unsigned short>(Utils::Utils::GetIntegerMapEntry(arguments, "turnduration", DefaultTurnDuration));
	}

	bool Turntable::UsesAddress(const Address address) const
	{
		const Address first = GetAddress();
		return address >= first && address < first + ((positions + 1) >> 1);
	}
} // namespace DataModel
