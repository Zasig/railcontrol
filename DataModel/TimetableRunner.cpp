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

#include "DataModel/Journey.h"
#include "DataModel/Route.h"
#include "DataModel/TimetableRunner.h"
#include "DataModel/Track.h"
#include "Languages.h"
#include "Manager.h"
#include "Utils/Utils.h"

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

	void TimetableRunner::FilterRoutes(const ObjectIdentifier& loco, vector<Route*>& routes) const
	{
		std::lock_guard<std::mutex> guard(mutex);
		if (status.state == StateStopped)
		{
			return;
		}
		vector<Route*> dueRoutes;
		vector<Route*> allowedRoutes;
		for (auto route : routes)
		{
			const ObjectIdentifier routeIdentifier(ObjectTypeRoute, route->GetID());
			bool due = false;
			bool allowed = false;
			for (auto& entry : entries)
			{
				if (entry.entry.action == routeIdentifier && IsAllowed(entry, loco))
				{
					allowed = true;
					due |= entry.due;
				}
			}
			if (allowed)
			{
				(due ? dueRoutes : allowedRoutes).push_back(route);
			}
		}
		routes = dueRoutes;
		routes.insert(routes.end(), allowedRoutes.begin(), allowedRoutes.end());
	}

	Pause TimetableRunner::RouteReserved(const ObjectIdentifier& loco, const RouteID routeID)
	{
		std::lock_guard<std::mutex> guard(mutex);
		if (status.state == StateStopped)
		{
			return 0;
		}
		const ObjectIdentifier routeIdentifier(ObjectTypeRoute, routeID);
		RunningEntry* used = nullptr;
		for (auto& entry : entries)
		{
			if (entry.entry.action == routeIdentifier && IsAllowed(entry, loco) && (!used || (entry.due && !used->due)))
			{
				used = &entry;
			}
		}
		if (!used)
		{
			return 0;
		}
		Consume(*used, loco);
		return used->entry.stop;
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
			if (loco.GetObjectID() != ObjectNone && entry.entry.MatchesLoco(loco) && manager.LocoBaseIsInManualMode(loco))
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
			string result;
			if (!manager.LocoBaseIsWaiting(loco)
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
