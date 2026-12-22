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

#pragma once

#include <string>
#include <vector>

#include "DataModel/Object.h"
#include "DataModel/ObjectIdentifier.h"
#include "DataTypes.h"

class Manager;

namespace DataModel
{
	// A timetable (Win-Digipet "Zugfahrten-Automatik") controls the trains in automode with a model clock.
	// Entries with a start time are used once for every occurrence of the time, the other routes and journeys are always allowed.
	// While a timetable is running, trains in automode only use the routes of the timetable.
	class Timetable : public Object
	{
		public:
			static const unsigned char DaysPerWeek = 7;
			static const unsigned short MinutesPerDay = 24 * 60;
			static const unsigned char EveryDay = 0x7F;
			static const unsigned char MaxFactor = 60;
			static const unsigned char DefaultFactor = 10;
			static const unsigned short DefaultStartMinute = 6 * 60;

			enum ConditionType : unsigned char
			{
				ConditionTrainOnTrack = 0,
				ConditionNoTrainOnTrack,
				ConditionTrainToTrack, // a train is driving to the track
				ConditionNoTrainToTrack,
				ConditionFeedbackOccupied,
				ConditionFeedbackFree,
				ConditionTypes // number of types
			};

			// Conditions connected with "or" belong together, all these groups have to be fulfilled:
			// "a or b and c or d" is "(a or b) and (c or d)"
			struct Condition
			{
				bool orPrevious = false; // connected with the previous condition by "or"
				ConditionType type = ConditionTrainOnTrack;
				ObjectIdentifier object; // track or feedback

				static ObjectType GetObjectTypeOf(const ConditionType type)
				{
					return type == ConditionFeedbackOccupied || type == ConditionFeedbackFree ? ObjectTypeFeedback : ObjectTypeTrack;
				}
			};

			struct Entry
			{
				unsigned short number = 0; // unique within the timetable, used by followUps
				ObjectIdentifier action; // route, journey or macro
				ObjectIdentifier loco; // loco or multiple unit, ObjectTypeNone for every loco
				bool timed = false;
				unsigned short minute = 0; // minute of the day
				unsigned char weekdays = EveryDay; // bit 0 is Monday
				unsigned short interval = 0; // minutes between two occurrences
				unsigned short count = 1; // number of occurrences
				Pause stop = 0; // stop in seconds at the destination of a route
				std::vector<unsigned short> followUps; // after this entry the loco only uses these entries, empty for all
				unsigned short delay = 0; // the loco has to stand at least these seconds before it starts
				Propulsion propulsions = PropulsionAll; // allowed propulsions
				TrainType trainTypes = TrainTypeAll; // allowed train types
				std::vector<Condition> conditions; // the entry is only used if the conditions are fulfilled

				// the occurrences may continue after midnight, the weekday is the day of the first occurrence
				bool IsDueAt(const unsigned char weekday, const unsigned short minuteOfDay) const;
				bool MatchesLoco(const ObjectIdentifier& locoIdentifier) const
				{
					return loco.GetObjectType() == ObjectTypeNone || loco == locoIdentifier;
				}
				bool MatchesTrain(const Propulsion propulsion, const TrainType trainType) const
				{
					return (propulsions & propulsion) == propulsion && (trainTypes == TrainTypeAll || (trainTypes & trainType) != 0);
				}
			};

			Timetable() = delete;
			Timetable(const Timetable&) = delete;
			Timetable& operator=(const Timetable&) = delete;

			inline Timetable(__attribute__((unused)) const Manager* manager, const TimetableID timetableID)
			:	Object(timetableID),
				startMinute(DefaultStartMinute),
				factor(DefaultFactor)
			{
			}

			inline Timetable(const std::string& serialized)
			:	Timetable(nullptr, TimetableNone)
			{
				Deserialize(serialized);
			}

			inline ObjectType GetObjectType() const override
			{
				return ObjectTypeTimeTable;
			}

			std::string Serialize() const override;
			void Deserialize(const std::string& serialized) override;

			// default time of day when the timetable is started
			inline unsigned short GetStartMinute() const
			{
				return startMinute;
			}

			inline void SetStartMinute(const unsigned short minute)
			{
				startMinute = minute % MinutesPerDay;
			}

			// model minutes per real minute
			inline unsigned char GetFactor() const
			{
				return factor;
			}

			void SetFactor(const unsigned int factor);

			inline const std::vector<Entry>& GetEntries() const
			{
				return entries;
			}

			inline void SetEntries(const std::vector<Entry>& entries)
			{
				this->entries = entries;
			}

			bool UsesObject(const ObjectIdentifier& identifier) const;

			// entries separated by '/', fields by ','
			static std::string EntriesToString(const std::vector<Entry>& entries);
			static std::vector<Entry> EntriesFromString(const std::string& text);

			// "0:track33|0:track39&5:feedback70", '|' is "or", '&' is "and"
			static std::string ConditionsToString(const std::vector<Condition>& conditions);
			static std::vector<Condition> ConditionsFromString(const std::string& text);

			// "05:30"
			static std::string TimeToString(const unsigned short minute);
			static bool TimeFromString(const std::string& text, unsigned short& minute);

			// "31 32" <-> { 31, 32 }
			static std::string FollowUpsToString(const std::vector<unsigned short>& followUps);
			static std::vector<unsigned short> FollowUpsFromString(const std::string& text);

		private:
			unsigned short startMinute;
			unsigned char factor;
			std::vector<Entry> entries;
	};
} // namespace DataModel
