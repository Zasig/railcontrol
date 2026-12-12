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
#include "DataTypes.h"

namespace DataModel
{
	class LocoBase;

	// A driving profile (Win-Digipet "Fahrprofil") belongs to a route. While a loco drives the route in automode,
	// the events of the profile are executed: when the loco reaches a feedback of the route (or when the route
	// starts) and the delay has elapsed, the speed is changed, a loco function is switched, the direction is changed,
	// a macro is executed or a sound is played.
	// A profile is valid for all locos, for one loco or for locos of given train types.
	// A loco specific profile has priority over a train type profile, which has priority over a profile for all locos.
	class Profile : public Object
	{
		public:
			enum Scope : unsigned char
			{
				ScopeAll = 0,
				ScopeLoco = 1,
				ScopeTrainType = 2
			};

			enum Action : unsigned char
			{
				// value: SpeedLevel
				ActionSpeedLevel = 0,
				// value: percent of the maximum speed of the loco
				ActionSpeedPercent = 1,
				// value: function number, value2: 0 off, 1 on, > 1 on for value2 * 100ms
				ActionFunction = 2,
				// value: Orientation (left, right, change)
				ActionOrientation = 3,
				// value: macro
				ActionMacro = 4,
				// file: sound file (relative to the sound directory)
				ActionSound = 5
			};

			enum SpeedLevel : unsigned char
			{
				SpeedLevelStop = 0,
				SpeedLevelCreeping = 1,
				SpeedLevelReduced = 2,
				SpeedLevelTravel = 3,
				SpeedLevelMax = 4
			};

			struct Event
			{
				// FeedbackNone: when the loco starts the route
				FeedbackID feedback;
				// in 100ms
				Delay delay;
				Action action;
				unsigned int value;
				unsigned int value2;
				std::string file;

				inline Event()
				:	feedback(FeedbackNone),
					delay(0),
					action(ActionSpeedLevel),
					value(0),
					value2(0)
				{
				}

				inline bool IsSpeed() const
				{
					return action == ActionSpeedLevel || action == ActionSpeedPercent;
				}
			};

			Profile() = delete;
			Profile(const Profile&) = delete;
			Profile& operator=(const Profile&) = delete;

			inline Profile(__attribute__((unused)) const void* manager, const ProfileID profileID)
			:	Object(profileID),
				route(RouteNone),
				scope(ScopeAll),
				loco(LocoNone),
				trainTypes(TrainTypeUnknown)
			{
			}

			inline Profile(const std::string& serialized)
			:	Profile(nullptr, ProfileNone)
			{
				Deserialize(serialized);
			}

			inline ObjectType GetObjectType() const override
			{
				return ObjectTypeProfile;
			}

			std::string Serialize() const override;
			void Deserialize(const std::string& serialized) override;

			inline RouteID GetRoute() const
			{
				return route;
			}

			inline void SetRoute(const RouteID route)
			{
				this->route = route;
			}

			inline Scope GetScope() const
			{
				return scope;
			}

			inline void SetScope(const Scope scope)
			{
				this->scope = scope;
			}

			inline LocoID GetLoco() const
			{
				return loco;
			}

			inline void SetLoco(const LocoID loco)
			{
				this->loco = loco;
			}

			inline TrainType GetTrainTypes() const
			{
				return trainTypes;
			}

			inline void SetTrainTypes(const TrainType trainTypes)
			{
				this->trainTypes = trainTypes;
			}

			inline const std::vector<Event>& GetEvents() const
			{
				return events;
			}

			inline void SetEvents(const std::vector<Event>& events)
			{
				this->events = events;
			}

			// 0: profile is not valid for the loco, else the higher the better
			unsigned int Matches(const ObjectType locoType, const LocoID locoID, const TrainType locoTrainType) const;

			// events: feedback:delay:action:value:value2:file separated by ',', the file is escaped
			static std::string EventsToString(const std::vector<Event>& events);
			static std::vector<Event> EventsFromString(const std::string& text);

			static std::string Escape(const std::string& text);
			static std::string Unescape(const std::string& text);

		private:
			RouteID route;
			Scope scope;
			LocoID loco;
			TrainType trainTypes;
			std::vector<Event> events;
	};
} // namespace DataModel
