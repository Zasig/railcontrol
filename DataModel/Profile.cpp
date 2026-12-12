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

#include <cctype>
#include <deque>
#include <map>

#include "DataModel/Profile.h"
#include "Utils/Integer.h"
#include "Utils/Utils.h"

using std::map;
using std::string;
using std::to_string;
using std::vector;

namespace DataModel
{
	std::string Profile::Serialize() const
	{
		return "objectType=Profile;" + Object::Serialize()
			+ ";route=" + to_string(route)
			+ ";scope=" + to_string(static_cast<int>(scope))
			+ ";loco=" + to_string(loco)
			+ ";traintypes=" + to_string(static_cast<unsigned int>(trainTypes))
			+ ";events=" + EventsToString(events);
	}

	void Profile::Deserialize(const std::string& serialized)
	{
		map<string,string> arguments;
		ParseArguments(serialized, arguments);
		Object::Deserialize(arguments);
		route = static_cast<RouteID>(Utils::Utils::GetIntegerMapEntry(arguments, "route", RouteNone));
		scope = static_cast<Scope>(Utils::Utils::GetIntegerMapEntry(arguments, "scope", ScopeAll));
		loco = static_cast<LocoID>(Utils::Utils::GetIntegerMapEntry(arguments, "loco", LocoNone));
		trainTypes = static_cast<TrainType>(Utils::Utils::GetIntegerMapEntry(arguments, "traintypes", TrainTypeUnknown));
		events = EventsFromString(Utils::Utils::GetStringMapEntry(arguments, "events"));
	}

	unsigned int Profile::Matches(const ObjectType locoType, const LocoID locoID, const TrainType locoTrainType) const
	{
		switch (scope)
		{
			case ScopeAll:
				return 1;

			case ScopeTrainType:
				return (trainTypes & locoTrainType) ? 2 : 0;

			case ScopeLoco:
				return (locoType == ObjectTypeLoco && locoID == loco) ? 3 : 0;

			default:
				return 0;
		}
	}

	std::string Profile::EventsToString(const vector<Event>& events)
	{
		string text;
		for (auto& event : events)
		{
			text += (text.empty() ? "" : ",")
				+ to_string(event.feedback)
				+ ":" + to_string(event.delay)
				+ ":" + to_string(static_cast<int>(event.action))
				+ ":" + to_string(event.value)
				+ ":" + to_string(event.value2)
				+ ":" + Escape(event.file);
		}
		return text;
	}

	vector<Profile::Event> Profile::EventsFromString(const std::string& text)
	{
		vector<Event> events;
		std::deque<string> eventTexts;
		Utils::Utils::SplitString(text, ",", eventTexts);
		for (auto& eventText : eventTexts)
		{
			std::deque<string> parts;
			Utils::Utils::SplitString(eventText, ":", parts);
			if (parts.size() < 5)
			{
				continue;
			}
			Event event;
			event.feedback = static_cast<FeedbackID>(Utils::Integer::StringToInteger(parts[0], FeedbackNone));
			event.delay = static_cast<Delay>(Utils::Integer::StringToInteger(parts[1], 0));
			event.action = static_cast<Action>(Utils::Integer::StringToInteger(parts[2], ActionSpeedLevel));
			event.value = static_cast<unsigned int>(Utils::Integer::StringToInteger(parts[3], 0));
			event.value2 = static_cast<unsigned int>(Utils::Integer::StringToInteger(parts[4], 0));
			if (parts.size() > 5)
			{
				event.file = Unescape(parts[5]);
			}
			events.push_back(event);
		}
		return events;
	}

	std::string Profile::Escape(const std::string& text)
	{
		static const char hex[] = "0123456789ABCDEF";
		string out;
		for (unsigned char c : text)
		{
			if (std::isalnum(c) || c == '.' || c == '_' || c == '-' || c == '/')
			{
				out += static_cast<char>(c);
				continue;
			}
			out += '%';
			out += hex[c >> 4];
			out += hex[c & 0x0F];
		}
		return out;
	}

	std::string Profile::Unescape(const std::string& text)
	{
		string out;
		for (size_t i = 0; i < text.size(); ++i)
		{
			if (text[i] == '%' && i + 2 < text.size() && std::isxdigit(static_cast<unsigned char>(text[i + 1])) && std::isxdigit(static_cast<unsigned char>(text[i + 2])))
			{
				out += static_cast<char>(std::stoi(text.substr(i + 1, 2), nullptr, 16));
				i += 2;
				continue;
			}
			out += text[i];
		}
		return out;
	}
} // namespace DataModel
