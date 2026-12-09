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

#include <map>
#include <string>
#include <vector>

#include "DataModel/Object.h"
#include "DataTypes.h"

class Manager;

namespace DataModel
{
	// A journey (Win-Digipet "Zugfahrt") leads a train from a start track to a destination track over stages.
	// Every stage has one or more alternative routes, the train takes the first free one.
	// On stop tracks the train halts for the given time.
	class Journey : public Object
	{
		public:
			typedef std::vector<RouteID> Stage;

			enum After : unsigned char
			{
				AfterStop = 0,
				AfterAutomode,
				AfterRepeat
			};

			Journey() = delete;
			Journey(const Journey&) = delete;
			Journey& operator=(const Journey&) = delete;

			inline Journey(__attribute__((unused)) const Manager* manager, const JourneyID journeyID)
			:	Object(journeyID),
				fromTrack(TrackNone),
				toTrack(TrackNone)
			{
			}

			inline Journey(const std::string& serialized)
			:	Journey(nullptr, JourneyNone)
			{
				Deserialize(serialized);
			}

			inline ObjectType GetObjectType() const override
			{
				return ObjectTypeJourney;
			}

			std::string Serialize() const override;
			void Deserialize(const std::string& serialized) override;

			inline TrackID GetFromTrack() const
			{
				return fromTrack;
			}

			inline void SetFromTrack(const TrackID track)
			{
				fromTrack = track;
			}

			inline TrackID GetToTrack() const
			{
				return toTrack;
			}

			inline void SetToTrack(const TrackID track)
			{
				toTrack = track;
			}

			inline const std::vector<Stage>& GetStages() const
			{
				return stages;
			}

			inline void SetStages(const std::vector<Stage>& stages)
			{
				this->stages = stages;
			}

			// stop time in seconds per track
			inline const std::map<TrackID,Pause>& GetStops() const
			{
				return stops;
			}

			inline void SetStops(const std::map<TrackID,Pause>& stops)
			{
				this->stops = stops;
			}

			bool UsesRoute(const RouteID routeID) const;
			bool UsesTrack(const TrackID trackID) const;

			// stages: alternatives separated by ',', stages separated by '/'
			static std::string StagesToString(const std::vector<Stage>& stages);
			static std::vector<Stage> StagesFromString(const std::string& text);
			// stops: track:seconds separated by ','
			static std::string StopsToString(const std::map<TrackID,Pause>& stops);
			static std::map<TrackID,Pause> StopsFromString(const std::string& text);

		private:
			TrackID fromTrack;
			TrackID toTrack;
			std::vector<Stage> stages;
			std::map<TrackID,Pause> stops;
	};
} // namespace DataModel
