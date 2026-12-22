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
#include <chrono>

#include "DataModel/Feedback.h"
#include "DataModel/Journey.h"
#include "DataModel/Route.h"
#include "DataModel/TimetableRunner.h"
#include "DataModel/Track.h"
#include "Languages.h"
#include "Manager.h"
#include "Utils/Utils.h"

using std::map;
using std::string;
using std::vector;

namespace DataModel
{
	TimetableRunner::~TimetableRunner()
	{
		Stop();
		if (thread.joinable())
		{
			thread.join();
		}
	}

	bool TimetableRunner::Start(const Timetable& timetable, const unsigned char weekday, const unsigned short minute, const unsigned int factor)
	{
		vector<RunningEntry> newEntries;
		for (auto& entry : timetable.GetEntries())
		{
			TrackID startTrack = TrackNone;
			if (entry.action.GetObjectType() == ObjectTypeRoute)
			{
				const Route* route = manager.GetRoute(entry.action.GetObjectID());
				startTrack = route ? route->GetFromTrack() : TrackNone;
			}
			else if (entry.action.GetObjectType() == ObjectTypeJourney)
			{
				const Journey* journey = manager.GetJourney(entry.action.GetObjectID());
				startTrack = journey ? journey->GetFromTrack() : TrackNone;
			}
			newEntries.push_back(RunningEntry { entry, startTrack, false });
		}

		std::lock_guard<std::mutex> guard(mutex);
		if (status.state != StateStopped)
		{
			return false;
		}
		if (thread.joinable())
		{
			// the thread does not lock the mutex any more after it has set the state to stopped
			thread.join();
		}
		entries = newEntries;
		followUps.clear();
		offeredRoutes.clear();
		++starts;
		stopRequested = false;
		this->factor = factor < 1 ? 1 : std::min(factor, static_cast<unsigned int>(Timetable::MaxFactor));
		status.state = StateRunning;
		status.timetableID = timetable.GetID();
		status.name = timetable.GetName();
		status.weekday = weekday % Timetable::DaysPerWeek;
		status.minute = minute % Timetable::MinutesPerDay;
		thread = std::thread(&TimetableRunner::Worker, this);
		return true;
	}

	bool TimetableRunner::Stop()
	{
		{
			std::lock_guard<std::mutex> guard(mutex);
			if (status.state != StateRunning)
			{
				return false;
			}
			stopRequested = true;
		}
		condition.notify_all();
		return true;
	}

	TimetableRunner::Status TimetableRunner::GetStatus() const
	{
		std::lock_guard<std::mutex> guard(mutex);
		return status;
	}

	bool TimetableRunner::IsAllowed(const RunningEntry& runningEntry, const ObjectIdentifier& loco) const
	{
		const Timetable::Entry& entry = runningEntry.entry;
		if (!entry.MatchesLoco(loco) || (entry.timed && !runningEntry.due))
		{
			return false;
		}
		auto allowed = followUps.find(loco);
		if (allowed == followUps.end())
		{
			return true;
		}
		const vector<unsigned short>& numbers = allowed->second;
		if (std::find(numbers.begin(), numbers.end(), entry.number) != numbers.end())
		{
			return true;
		}
		// the follow-ups are ignored if none of them starts on this track, e.g. after the train has been moved by hand
		for (auto& other : entries)
		{
			if (other.startTrack == runningEntry.startTrack
				&& std::find(numbers.begin(), numbers.end(), other.entry.number) != numbers.end())
			{
				return false;
			}
		}
		return true;
	}

	void TimetableRunner::Consume(RunningEntry& runningEntry, const ObjectIdentifier& loco)
	{
		runningEntry.due = false;
		if (runningEntry.entry.followUps.empty())
		{
			followUps.erase(loco);
			return;
		}
		followUps[string(loco)] = runningEntry.entry.followUps;
	}

	bool TimetableRunner::ConditionFulfilled(const Timetable::Condition& condition) const
	{
		const ObjectID objectID = condition.object.GetObjectID();
		switch (condition.type)
		{
			case Timetable::ConditionTrainOnTrack:
			case Timetable::ConditionNoTrainOnTrack:
			{
				// a track is already assigned to the train while the train is driving to it
				const Track* track = manager.GetTrack(objectID);
				const bool trainOnTrack = track && track->GetLocoBase().GetObjectID() != ObjectNone && !manager.TrackIsDestination(objectID);
				return trainOnTrack == (condition.type == Timetable::ConditionTrainOnTrack);
			}

			case Timetable::ConditionTrainToTrack:
			case Timetable::ConditionNoTrainToTrack:
				return manager.TrackIsDestination(objectID) == (condition.type == Timetable::ConditionTrainToTrack);

			case Timetable::ConditionFeedbackOccupied:
			case Timetable::ConditionFeedbackFree:
			{
				const Feedback* feedback = manager.GetFeedback(objectID);
				const bool occupied = feedback && feedback->GetState() == Feedback::FeedbackStateOccupied;
				return occupied == (condition.type == Timetable::ConditionFeedbackOccupied);
			}

			default:
				return false;
		}
	}

	bool TimetableRunner::ConditionsFulfilled(const vector<Timetable::Condition>& conditions) const
	{
		bool fulfilled = true;
		for (auto& condition : conditions)
		{
			if (!condition.orPrevious && !fulfilled)
			{
				// no condition of the previous group is fulfilled
				return false;
			}
			fulfilled = (condition.orPrevious && fulfilled) || ConditionFulfilled(condition);
		}
		return fulfilled;
	}

	void TimetableRunner::FilterRoutes(const Train& train, vector<Route*>& routes)
	{
		struct Candidate
		{
			size_t index;
			vector<Timetable::Condition> conditions;
			bool fulfilled;
		};
		vector<Candidate> candidates;
		unsigned int candidateStarts = 0;
		{
			std::lock_guard<std::mutex> guard(mutex);
			if (status.state == StateStopped)
			{
				return;
			}
			candidateStarts = starts;
			offeredRoutes.erase(train.identifier);
			for (size_t index = 0; index < entries.size(); ++index)
			{
				const Timetable::Entry& entry = entries[index].entry;
				if (entry.action.GetObjectType() == ObjectTypeRoute
					&& entry.MatchesTrain(train.propulsion, train.trainType)
					&& (entry.delay == 0 || (train.standing && train.standingSeconds >= entry.delay))
					&& IsAllowed(entries[index], train.identifier))
				{
					candidates.push_back({ index, entry.conditions, false });
				}
			}
		}

		for (auto& candidate : candidates)
		{
			candidate.fulfilled = ConditionsFulfilled(candidate.conditions);
		}

		std::lock_guard<std::mutex> guard(mutex);
		if (status.state == StateStopped || starts != candidateStarts)
		{
			// the timetable has been stopped or changed in the meantime, the train tries again
			routes.clear();
			return;
		}
		map<RouteID,size_t> offered;
		vector<Route*> dueRoutes;
		vector<Route*> allowedRoutes;
		for (auto route : routes)
		{
			const RouteID routeID = route->GetID();
			for (auto& candidate : candidates)
			{
				const RunningEntry& entry = entries[candidate.index];
				if (!candidate.fulfilled || entry.entry.action.GetObjectID() != routeID || (entry.entry.timed && !entry.due))
				{
					continue;
				}
				auto previous = offered.find(routeID);
				if (previous == offered.end() || (entry.due && !entries[previous->second].due))
				{
					offered[routeID] = candidate.index;
				}
			}
			auto entry = offered.find(routeID);
			if (entry != offered.end())
			{
				(entries[entry->second].due ? dueRoutes : allowedRoutes).push_back(route);
			}
		}
		routes = dueRoutes;
		routes.insert(routes.end(), allowedRoutes.begin(), allowedRoutes.end());
		offeredRoutes[train.identifier] = offered;
	}

	Pause TimetableRunner::RouteReserved(const ObjectIdentifier& loco, const RouteID routeID)
	{
		std::lock_guard<std::mutex> guard(mutex);
		// the conditions are not checked again, the reserved route may have changed them
		auto offered = offeredRoutes.find(loco);
		if (status.state == StateStopped || offered == offeredRoutes.end())
		{
			return 0;
		}
		auto offeredRoute = offered->second.find(routeID);
		if (offeredRoute == offered->second.end())
		{
			return 0;
		}
		RunningEntry& used = entries[offeredRoute->second];
		offeredRoutes.erase(offered);
		Consume(used, loco);
		return used.entry.stop;
	}

	void TimetableRunner::MarkDueEntries()
	{
		std::lock_guard<std::mutex> guard(mutex);
		for (auto& entry : entries)
		{
			entry.due |= entry.entry.IsDueAt(status.weekday, status.minute);
		}
	}

	void TimetableRunner::StartLocos()
	{
		for (auto& entry : entries)
		{
			const Track* track = manager.GetTrack(entry.startTrack);
			if (!track)
			{
				continue;
			}
			const ObjectIdentifier loco = track->GetLocoBase();
			if (loco.GetObjectID() == ObjectNone || !entry.entry.MatchesLoco(loco) || !manager.LocoBaseIsInManualMode(loco))
			{
				continue;
			}
			const LocoConfig config = manager.GetLocoBase(loco);
			if (entry.entry.MatchesTrain(config.GetPropulsion(), config.GetTrainType()))
			{
				manager.LocoBaseStart(loco);
			}
		}
	}

	void TimetableRunner::ExecuteEntries()
	{
		for (auto& entry : entries)
		{
			const ObjectIdentifier& action = entry.entry.action;
			if (action.GetObjectType() == ObjectTypeMacro)
			{
				{
					std::lock_guard<std::mutex> guard(mutex);
					if (!entry.due)
					{
						continue;
					}
				}
				if (!ConditionsFulfilled(entry.entry.conditions))
				{
					continue;
				}
				{
					std::lock_guard<std::mutex> guard(mutex);
					entry.due = false;
				}
				manager.MacroExecute(action.GetObjectID());
				continue;
			}
			if (action.GetObjectType() != ObjectTypeJourney)
			{
				// routes are chosen by the locos
				continue;
			}
			const Track* track = manager.GetTrack(entry.startTrack);
			if (!track)
			{
				continue;
			}
			const ObjectIdentifier loco = track->GetLocoBase();
			if (loco.GetObjectID() == ObjectNone)
			{
				continue;
			}
			{
				std::lock_guard<std::mutex> guard(mutex);
				if (!IsAllowed(entry, loco))
				{
					continue;
				}
			}
			const LocoConfig config = manager.GetLocoBase(loco);
			if (!entry.entry.MatchesTrain(config.GetPropulsion(), config.GetTrainType())
				|| !ConditionsFulfilled(entry.entry.conditions))
			{
				continue;
			}
			string result;
			if (!manager.LocoBaseIsWaiting(loco, entry.entry.delay)
				|| !manager.LocoBaseStartJourney(entry.startTrack, action.GetObjectID(), Journey::AfterAutomode, result))
			{
				continue;
			}
			std::lock_guard<std::mutex> guard(mutex);
			Consume(entry, loco);
		}
	}

	void TimetableRunner::Publish() const
	{
		manager.TimetablePublishStatus(GetStatus());
	}

	void TimetableRunner::Worker()
	{
		Utils::Utils::SetThreadName("Timetable");
		logger->Info(Languages::TextTimetableStarted, GetStatus().name);
		MarkDueEntries();
		Publish();
		StartLocos();
		unsigned int seconds = 0; // seconds of the current model minute
		while (true)
		{
			// the clock stands still while the booster is off
			const bool boosterOn = manager.Booster() == BoosterStateGo;
			if (boosterOn)
			{
				ExecuteEntries();
			}
			{
				std::unique_lock<std::mutex> lock(mutex);
				if (condition.wait_for(lock, std::chrono::seconds(1), [this] { return stopRequested; }))
				{
					status.state = StateStopping;
					break;
				}
				if (!boosterOn)
				{
					continue;
				}
				seconds += factor;
				if (seconds < 60)
				{
					continue;
				}
				// the factor is limited, there is never more than one minute per second
				seconds -= 60;
				++status.minute;
				if (status.minute >= Timetable::MinutesPerDay)
				{
					status.minute = 0;
					status.weekday = (status.weekday + 1) % Timetable::DaysPerWeek;
				}
			}
			MarkDueEntries();
			Publish();
		}

		const string name = GetStatus().name;
		logger->Info(Languages::TextTimetableStopping, name);
		Publish();
		manager.LocoBaseStopAll();
		logger->Info(Languages::TextTimetableStopped, name);
		Status stopped;
		manager.TimetablePublishStatus(stopped);
		std::lock_guard<std::mutex> guard(mutex);
		status = stopped;
	}
} // namespace DataModel
