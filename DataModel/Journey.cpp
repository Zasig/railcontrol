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

#include <deque>
#include <map>

#include "DataModel/Journey.h"
#include "Utils/Integer.h"
#include "Utils/Utils.h"

using std::map;
using std::string;
using std::to_string;
using std::vector;

namespace DataModel
{
	std::string Journey::Serialize() const
	{
		return "objectType=Journey;" + Object::Serialize()
			+ ";fromtrack=" + to_string(fromTrack)
			+ ";totrack=" + to_string(toTrack)
			+ ";stages=" + StagesToString(stages)
			+ ";stops=" + StopsToString(stops);
	}

	void Journey::Deserialize(const std::string& serialized)
	{
		map<string,string> arguments;
		ParseArguments(serialized, arguments);
		Object::Deserialize(arguments);
		fromTrack = static_cast<TrackID>(Utils::Utils::GetIntegerMapEntry(arguments, "fromtrack", TrackNone));
		toTrack = static_cast<TrackID>(Utils::Utils::GetIntegerMapEntry(arguments, "totrack", TrackNone));
		stages = StagesFromString(Utils::Utils::GetStringMapEntry(arguments, "stages"));
		stops = StopsFromString(Utils::Utils::GetStringMapEntry(arguments, "stops"));
	}

	bool Journey::UsesRoute(const RouteID routeID) const
	{
		for (auto& stage : stages)
		{
			for (auto route : stage)
			{
				if (route == routeID)
				{
					return true;
				}
			}
		}
		return false;
	}

	bool Journey::UsesTrack(const TrackID trackID) const
	{
		return fromTrack == trackID || toTrack == trackID || stops.count(trackID) > 0;
	}

	std::string Journey::StagesToString(const vector<Stage>& stages)
	{
		string text;
		for (auto& stage : stages)
		{
			if (!text.empty())
			{
				text += "/";
			}
			string stageText;
			for (auto route : stage)
			{
				stageText += (stageText.empty() ? "" : ",") + to_string(route);
			}
			text += stageText;
		}
		return text;
	}

	vector<Journey::Stage> Journey::StagesFromString(const std::string& text)
	{
		vector<Stage> stages;
		std::deque<string> stageTexts;
		Utils::Utils::SplitString(text, "/", stageTexts);
		for (auto& stageText : stageTexts)
		{
			std::deque<string> routeTexts;
			Utils::Utils::SplitString(stageText, ",", routeTexts);
			Stage stage;
			for (auto& routeText : routeTexts)
			{
				const RouteID route = static_cast<RouteID>(Utils::Integer::StringToInteger(routeText, RouteNone));
				if (route != RouteNone)
				{
					stage.push_back(route);
				}
			}
			if (!stage.empty())
			{
				stages.push_back(stage);
			}
		}
		return stages;
	}

	std::string Journey::StopsToString(const map<TrackID,Pause>& stops)
	{
		string text;
		for (auto& stop : stops)
		{
			text += (text.empty() ? "" : ",") + to_string(stop.first) + ":" + to_string(stop.second);
		}
		return text;
	}

	map<TrackID,Pause> Journey::StopsFromString(const std::string& text)
	{
		map<TrackID,Pause> stops;
		std::deque<string> stopTexts;
		Utils::Utils::SplitString(text, ",", stopTexts);
		for (auto& stopText : stopTexts)
		{
			std::deque<string> parts;
			Utils::Utils::SplitString(stopText, ":", parts);
			if (parts.size() != 2)
			{
				continue;
			}
			const TrackID track = static_cast<TrackID>(Utils::Integer::StringToInteger(parts[0], TrackNone));
			if (track != TrackNone)
			{
				stops[track] = static_cast<Pause>(Utils::Integer::StringToInteger(parts[1], 0));
			}
		}
		return stops;
	}
} // namespace DataModel
