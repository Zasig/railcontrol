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

#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "DataModel/ObjectIdentifier.h"
#include "DataModel/Timetable.h"
#include "DataTypes.h"
#include "Logger/Logger.h"

class Manager;

namespace DataModel
{
	class Route;

	// Runs one timetable: model clock, start of journeys and macros, choice of the routes of the trains in automode.
	// Lock order: the mutex is locked while a loco holds its state mutex, so no loco and no manager function
	// is called while the mutex is locked.
	class TimetableRunner
	{
		public:
			enum State : unsigned char
			{
				StateStopped = 0,
				StateRunning,
				StateStopping // the trains drive to their next destination
			};

			struct Status
			{
				State state = StateStopped;
				TimetableID timetableID = TimetableNone;
				std::string name;
				unsigned char weekday = 0; // 0 is Monday
				unsigned short minute = 0;
			};

			// train that looks for a route
			struct Train
			{
				ObjectIdentifier identifier;
				Propulsion propulsion;
				TrainType trainType;
				bool standing; // false if the train is still driving to the start of the route
				unsigned int standingSeconds;
			};

			TimetableRunner() = delete;
			TimetableRunner(const TimetableRunner&) = delete;
			TimetableRunner& operator=(const TimetableRunner&) = delete;

			inline TimetableRunner(Manager& manager, Logger::Logger* logger)
			:	manager(manager),
				logger(logger),
				stopRequested(false),
				starts(0),
				factor(Timetable::DefaultFactor)
			{
			}

			// stops the timetable and waits until all trains have stopped
			~TimetableRunner();

			// uses a copy of the timetable, false if another timetable is running
			bool Start(const Timetable& timetable, const unsigned char weekday, const unsigned short minute, const unsigned int factor);

			// returns immediately, the trains drive to their next destination
			bool Stop();

			Status GetStatus() const;

			// removes the routes that are not allowed now, routes with a reached start time are the first ones
			void FilterRoutes(const Train& train, std::vector<Route*>& routes);

			// the loco has reserved one of the routes of the last call of FilterRoutes, returns the stop at the destination in seconds
			Pause RouteReserved(const ObjectIdentifier& loco, const RouteID routeID);

		private:
			struct RunningEntry
			{
				Timetable::Entry entry;
				TrackID startTrack;
				bool due;
			};

			void Worker();
			void MarkDueEntries();
			void StartLocos();
			void ExecuteEntries();
			void Publish() const;
			// checks tracks and feedbacks, must not be called with locked mutex
			bool ConditionsFulfilled(const std::vector<Timetable::Condition>& conditions) const;
			bool ConditionFulfilled(const Timetable::Condition& condition) const;
			// the loco may use the entry: follow-ups of its last entry, start time
			bool IsAllowed(const RunningEntry& entry, const ObjectIdentifier& loco) const;
			void Consume(RunningEntry& entry, const ObjectIdentifier& loco);

			Manager& manager;
			Logger::Logger* logger;
			mutable std::mutex mutex;
			std::condition_variable condition;
			std::thread thread;
			bool stopRequested;
			unsigned int starts; // number of started timetables
			Status status;
			unsigned int factor; // model minutes per real minute
			// the vector is only changed while no thread is running, the flag due is protected by the mutex
			std::vector<RunningEntry> entries;
			std::map<std::string,std::vector<unsigned short>> followUps; // loco -> allowed entries
			std::map<std::string,std::map<RouteID,size_t>> offeredRoutes; // loco -> routes of the last search with the index of the entry
	};
} // namespace DataModel
