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

#include <algorithm>
#include <cctype>
#include <deque>
#include <map>

#include "DataModel/Timetable.h"
#include "Utils/Integer.h"
#include "Utils/Utils.h"

using std::map;
using std::string;
using std::to_string;
using std::vector;

namespace DataModel
{
	bool Timetable::Entry::IsDueAt(const unsigned char weekday, const unsigned short minuteOfDay) const
	{
		if (!timed)
		{
			return false;
		}
		const int minutesPerWeek = DaysPerWeek * MinutesPerDay;
		const int now = weekday * MinutesPerDay + minuteOfDay;
		for (int day = 0; day < DaysPerWeek; ++day)
		{
			if ((weekdays & (1 << day)) == 0)
			{
				continue;
			}
			const int elapsed = (now - day * MinutesPerDay - minute + minutesPerWeek) % minutesPerWeek;
			if (elapsed == 0 || (interval > 0 && elapsed % interval == 0 && elapsed / interval < count))
			{
				return true;
			}
		}
		return false;
	}

	std::string Timetable::Serialize() const
	{
		return "objectType=Timetable;" + Object::Serialize()
			+ ";start=" + to_string(startMinute)
			+ ";factor=" + to_string(factor)
			+ ";entries=" + EntriesToString(entries);
	}

	void Timetable::Deserialize(const std::string& serialized)
	{
		map<string,string> arguments;
		ParseArguments(serialized, arguments);
		Object::Deserialize(arguments);
		SetStartMinute(static_cast<unsigned short>(Utils::Utils::GetIntegerMapEntry(arguments, "start", DefaultStartMinute)));
		SetFactor(Utils::Utils::GetIntegerMapEntry(arguments, "factor", DefaultFactor));
		entries = EntriesFromString(Utils::Utils::GetStringMapEntry(arguments, "entries"));
	}

	void Timetable::SetFactor(const unsigned int factor)
	{
		this->factor = static_cast<unsigned char>(factor < 1 ? 1 : (factor > MaxFactor ? MaxFactor : factor));
	}

	bool Timetable::UsesObject(const ObjectIdentifier& identifier) const
	{
		for (auto& entry : entries)
		{
			if (entry.action == identifier || entry.loco == identifier)
			{
				return true;
			}
			for (auto& condition : entry.conditions)
			{
				if (condition.object == identifier)
				{
					return true;
				}
			}
		}
		return false;
	}

	std::string Timetable::EntriesToString(const vector<Entry>& entries)
	{
		string text;
		for (auto& entry : entries)
		{
			text += (text.empty() ? "" : "/")
				+ to_string(entry.number)
				+ "," + string(entry.action)
				+ "," + (entry.loco.GetObjectType() == ObjectTypeNone ? string("-") : string(entry.loco))
				+ "," + (entry.timed ? to_string(entry.minute) : string("-"))
				+ "," + to_string(entry.weekdays)
				+ "," + to_string(entry.interval)
				+ "," + to_string(entry.count)
				+ "," + to_string(entry.stop)
				+ "," + (entry.followUps.empty() ? string("-") : FollowUpsToString(entry.followUps))
				+ "," + to_string(entry.delay)
				+ "," + to_string(entry.propulsions)
				+ "," + to_string(entry.trainTypes)
				+ "," + (entry.conditions.empty() ? string("-") : ConditionsToString(entry.conditions));
		}
		return text;
	}

	vector<Timetable::Entry> Timetable::EntriesFromString(const std::string& text)
	{
		vector<Entry> entries;
		std::deque<string> entryTexts;
		Utils::Utils::SplitString(text, "/", entryTexts);
		for (auto& entryText : entryTexts)
		{
			std::deque<string> fields;
			Utils::Utils::SplitString(entryText, ",", fields);
			if (fields.size() < 9)
			{
				continue;
			}
			Entry entry;
			entry.number = static_cast<unsigned short>(Utils::Integer::StringToInteger(fields[0], 0));
			entry.action = ObjectIdentifier(fields[1]);
			if (fields[2] != "-")
			{
				entry.loco = ObjectIdentifier(fields[2]);
			}
			entry.timed = fields[3] != "-";
			entry.minute = static_cast<unsigned short>(Utils::Integer::StringToInteger(fields[3], 0) % MinutesPerDay);
			entry.weekdays = static_cast<unsigned char>(Utils::Integer::StringToInteger(fields[4], EveryDay) & EveryDay);
			entry.interval = static_cast<unsigned short>(Utils::Integer::StringToInteger(fields[5], 0));
			entry.count = static_cast<unsigned short>(Utils::Integer::StringToInteger(fields[6], 1));
			entry.stop = static_cast<Pause>(Utils::Integer::StringToInteger(fields[7], 0));
			entry.followUps = FollowUpsFromString(fields[8]);
			if (fields.size() >= 13)
			{
				entry.delay = static_cast<unsigned short>(Utils::Integer::StringToInteger(fields[9], 0));
				entry.propulsions = static_cast<Propulsion>(Utils::Integer::StringToInteger(fields[10], PropulsionAll));
				entry.trainTypes = static_cast<TrainType>(Utils::Integer::StringToInteger(fields[11], TrainTypeAll));
				entry.conditions = ConditionsFromString(fields[12]);
			}
			entries.push_back(entry);
		}
		return entries;
	}

	std::string Timetable::ConditionsToString(const vector<Condition>& conditions)
	{
		string text;
		for (auto& condition : conditions)
		{
			text += (text.empty() ? "" : (condition.orPrevious ? "|" : "&"))
				+ to_string(condition.type) + ":" + string(condition.object);
		}
		return text;
	}

	vector<Timetable::Condition> Timetable::ConditionsFromString(const std::string& text)
	{
		vector<Condition> conditions;
		bool orPrevious = false;
		size_t start = 0;
		while (start < text.size())
		{
			const size_t end = std::min(text.find_first_of("&|", start), text.size());
			const string conditionText = text.substr(start, end - start);
			const size_t colon = conditionText.find(':');
			if (colon != string::npos)
			{
				Condition condition;
				condition.orPrevious = orPrevious && !conditions.empty();
				const int type = Utils::Integer::StringToInteger(conditionText.substr(0, colon), ConditionTypes);
				condition.object = ObjectIdentifier(conditionText.substr(colon + 1));
				if (type >= 0 && type < ConditionTypes)
				{
					condition.type = static_cast<ConditionType>(type);
					conditions.push_back(condition);
				}
			}
			orPrevious = end < text.size() && text[end] == '|';
			start = end + 1;
		}
		return conditions;
	}

	std::string Timetable::TimeToString(const unsigned short minute)
	{
		return Utils::Utils::ToStringWithLeadingZeros(minute / 60, 2) + ":" + Utils::Utils::ToStringWithLeadingZeros(minute % 60, 2);
	}

	bool Timetable::TimeFromString(const std::string& text, unsigned short& minute)
	{
		const size_t colon = text.find(':');
		if (colon == string::npos || colon == 0 || colon > 2 || text.size() != colon + 3)
		{
			return false;
		}
		for (size_t i = 0; i < text.size(); ++i)
		{
			if (i != colon && !std::isdigit(static_cast<unsigned char>(text[i])))
			{
				return false;
			}
		}
		const int hours = Utils::Integer::StringToInteger(text.substr(0, colon), 0);
		const int minutes = Utils::Integer::StringToInteger(text.substr(colon + 1), 0);
		if (hours > 23 || minutes > 59)
		{
			return false;
		}
		minute = static_cast<unsigned short>(hours * 60 + minutes);
		return true;
	}

	std::string Timetable::FollowUpsToString(const vector<unsigned short>& followUps)
	{
		string text;
		for (auto followUp : followUps)
		{
			text += (text.empty() ? "" : " ") + to_string(followUp);
		}
		return text;
	}

	vector<unsigned short> Timetable::FollowUpsFromString(const std::string& text)
	{
		vector<unsigned short> followUps;
		unsigned int number = 0;
		// every character that is not a digit is a separator
		for (size_t i = 0; i <= text.size(); ++i)
		{
			if (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])))
			{
				number = std::min(number * 10 + (text[i] - '0'), 0xFFFFu);
				continue;
			}
			if (number != 0 && std::find(followUps.begin(), followUps.end(), number) == followUps.end())
			{
				followUps.push_back(static_cast<unsigned short>(number));
			}
			number = 0;
		}
		return followUps;
	}
} // namespace DataModel
