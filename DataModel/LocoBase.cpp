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
#include <map>
#include <string>
#include <thread>

#include "DataModel/LocoBase.h"
#include "DataModel/Track.h"
#include "Hardware/LocoCache.h"
#include "Manager.h"
#include "Utils/Utils.h"

using std::map;
using std::string;
using std::to_string;
using std::vector;

namespace DataModel
{
	LocoBase::~LocoBase()
	{
		while (true)
		{
			{
				std::lock_guard<std::mutex> Guard(stateMutex);
				if (state == LocoStateManual)
				{
					break;
				}
			}
			logger->Info(Languages::TextWaitingUntilHasStopped, GetName());
			Utils::Utils::SleepForSeconds(1);
		}
	}

	std::string LocoBase::Serialize() const
	{
		string str;
		str += Object::Serialize();
		str += ";" + HardwareHandle::Serialize();
		str += ";functions=" + functions.Serialize();
		str += ";orientation=" + to_string(orientation);
		str += ";track=" + to_string(trackFrom ? trackFrom->GetID() : TrackNone);
		str += ";length=" + to_string(length);
		str += ";pushpull=" + to_string(pushpull);
		str += ";maxspeed=" + to_string(maxSpeed);
		str += ";travelspeed=" + to_string(travelSpeed);
		str += ";reducedspeed=" + to_string(reducedSpeed);
		str += ";creepingspeed=" + to_string(creepingSpeed);
		str += ";propulsion=" + to_string(propulsion);
		str += ";type=" + to_string(trainType);
		str += ";matchkey=" + matchKey;
		str += ";image=" + SerializeBinaryData(image);
		str += ";cs2image=" + SerializeBinaryData(cs2image);
		return str;
	}

	void LocoBase::Deserialize(const std::string& serialized)
	{
		map<string, string> arguments;
		ParseArguments(serialized, arguments);
		LocoBase::Deserialize(arguments);
	}

	void LocoBase::Deserialize(const std::map<std::string,std::string>& arguments)
	{
		Object::Deserialize(arguments);
		HardwareHandle::Deserialize(arguments);
		trackFrom = manager->GetTrack(static_cast<Length>(Utils::Utils::GetIntegerMapEntry(arguments, "track", TrackNone)));
		functions.Deserialize(Utils::Utils::GetStringMapEntry(arguments, "functions", "0"));
		orientation = static_cast<Orientation>(Utils::Utils::GetBoolMapEntry(arguments, "orientation", OrientationRight));
		length = static_cast<Length>(Utils::Utils::GetIntegerMapEntry(arguments, "length", 0));
		pushpull = Utils::Utils::GetBoolMapEntry(arguments, "pushpull", false);
		maxSpeed = Utils::Utils::GetIntegerMapEntry(arguments, "maxspeed", MaxSpeed);
		travelSpeed = Utils::Utils::GetIntegerMapEntry(arguments, "travelspeed", DefaultTravelSpeed);
		reducedSpeed = Utils::Utils::GetIntegerMapEntry(arguments, "reducedspeed", DefaultReducedSpeed);
		creepingSpeed = Utils::Utils::GetIntegerMapEntry(arguments, "creepspeed", DefaultCreepingSpeed);
		creepingSpeed = Utils::Utils::GetIntegerMapEntry(arguments, "creepingspeed", creepingSpeed);
		propulsion = static_cast<Propulsion>(Utils::Utils::GetIntegerMapEntry(arguments, "propulsion", PropulsionUnknown));
		trainType = static_cast<TrainType>(Utils::Utils::GetIntegerMapEntry(arguments, "type", TrainTypeUnknown));
		matchKey = Utils::Utils::GetStringMapEntry(arguments, "matchkey");
		image = DeserializeBinaryData(Utils::Utils::GetStringMapEntry(arguments, "image"));
		cs2image = DeserializeBinaryData(Utils::Utils::GetStringMapEntry(arguments, "cs2image"));
	}

	bool LocoBase::SetTrack(const TrackID trackID)
	{
		std::lock_guard<std::mutex> Guard(stateMutex);
		// there must not be set a track
		if (trackFrom)
		{
			return false;
		}
		trackFrom = manager->GetTrack(trackID);
		return true;
	}

	TrackID LocoBase::GetTrackId() const
	{
		std::lock_guard<std::mutex> Guard(stateMutex);
		return (trackFrom ? trackFrom->GetID() : TrackNone);
	}

	bool LocoBase::Release()
	{
		ForceManualMode();
		{
			std::lock_guard<std::mutex> Guard(stateMutex);

			if (routeFirst)
			{
				Route* removeRoute = routeFirst;
				routeFirst = nullptr;
				releaseRouteQueue.EnqueueBack(removeRoute);
			}
			if (routeSecond)
			{
				Route* removeRoute = routeSecond;
				routeSecond = nullptr;
				releaseRouteQueue.EnqueueBack(removeRoute);
			}
			{
				std::lock_guard<std::mutex> profileGuard(profileMutex);
				profileEventsFirst.clear();
				profileEventsSecond.clear();
				profileRouteFirst = RouteNone;
				profileRouteSecond = RouteNone;
				profileNextSpeed = MinSpeed;
			}
			if (trackFrom)
			{
				Track* removeTrack = trackFrom;
				trackFrom = nullptr;
				releaseTrackQueue.EnqueueBack(removeTrack);
			}
			if (trackFirst)
			{
				Track* removeTrack = trackFirst;
				trackFirst = nullptr;
				releaseTrackQueue.EnqueueBack(removeTrack);
			}
			if (trackSecond)
			{
				Track* removeTrack = trackSecond;
				trackSecond = nullptr;
				releaseTrackQueue.EnqueueBack(removeTrack);
			}
			feedbackIdOver = FeedbackNone;
			feedbackIdStop = FeedbackNone;
			feedbackIdCreep = FeedbackNone;
			feedbackIdReduced = FeedbackNone;
			feedbackIdFirst = FeedbackNone;
		}
		std::thread t(ReleaseRouteAndTrackStatic, this);
		t.detach();
		return true;
	}

	void LocoBase::ReleaseRouteAndTrack()
	{
		const ObjectIdentifier identifier = GetObjectIdentifier();
		while(!releaseTrackQueue.IsEmpty())
		{
			Track* track = releaseTrackQueue.Dequeue();
			track->Release(logger, identifier);
		}
		while(!releaseRouteQueue.IsEmpty())
		{
			Route* route = releaseRouteQueue.Dequeue();
			route->Release(logger, identifier);
		}
	}

	bool LocoBase::CheckFreeingTrack(const TrackID trackID) const
	{
		std::lock_guard<std::mutex> Guard(stateMutex);
		if (trackFrom && (trackFrom->GetID() == trackID) && !trackFirst)
		{
			return false;
		}
		if (trackFirst && (trackFirst->GetID() == trackID))
		{
			return false;
		}
		if (trackSecond && (trackSecond->GetID() == trackID))
		{
			return false;
		}
		// A track that is locked by one of the reserved routes (e.g. a section in a switch area)
		// must not be released when its feedback gets free, the route still needs it.
		const ObjectIdentifier trackIdentifier(ObjectTypeTrack, trackID);
		if (routeFirst && routeFirst->LocksObject(trackIdentifier))
		{
			return false;
		}
		if (routeSecond && routeSecond->LocksObject(trackIdentifier))
		{
			return false;
		}
		return true;
	}

	bool LocoBase::GoToAutoMode()
	{
		// The caller holds a mutex of the manager. The running automode locks these mutexes while it holds the stateMutex,
		// so the stateMutex must not be locked here if the automode is running.
		if (state != LocoStateManual && state != LocoStateTerminated && state != LocoStateError)
		{
			logger->Info(Languages::TextCanNotStartAlreadyRunning);
			return false;
		}
		std::lock_guard<std::mutex> Guard(stateMutex);
		if (!trackFrom)
		{
			logger->Warning(Languages::TextCanNotStartNotOnTrack);
			return false;
		}
		if (state == LocoStateError)
		{
			logger->Warning(Languages::TextCanNotStartInErrorState);
			return false;
		}
		if (state == LocoStateTerminated)
		{
			locoThread.join();
			state = LocoStateManual;
		}
		if (state != LocoStateManual)
		{
			logger->Info(Languages::TextCanNotStartAlreadyRunning);
			return false;
		}

		followUpRoute = RouteAuto;
		state = LocoStateAutomodeGetFirst;
		standingSince = std::chrono::steady_clock::now();
		locoThread = std::thread(&DataModel::LocoBase::AutoMode, this);

		return true;
	}

	void LocoBase::RequestManualMode()
	{
		if (state == LocoStateManual || state == LocoStateTerminated)
		{
			return;
		}
		requestManualMode = true;
	}

	bool LocoBase::GoToManualMode()
	{
		if (state == LocoStateManual)
		{
			return true;
		}
		if (state != LocoStateTerminated)
		{
			return false;
		}
		locoThread.join();
		state = LocoStateManual;
		return true;
	}

	void LocoBase::ForceManualMode()
	{
		{
			std::lock_guard<std::mutex> Guard(stateMutex);
			switch (state)
			{
				case LocoStateManual:
					return;

				case LocoStateTerminated:
					break;

				default:
					state = LocoStateOff;
					break;
			}
		}
		locoThread.join();
		state = LocoStateManual;
	}

	void LocoBase::AutoMode()
	{
		Utils::Utils::SetMinThreadPriority();
		const string& name = GetName();
		Utils::Utils::SetThreadName(name);
		logger->Info(Languages::TextIsNowInAutoMode);

		while (true)
		{
			unsigned char pause = 0;
			{ // sleep must be outside of locked block
				std::lock_guard<std::mutex> Guard(stateMutex);

				if (!feedbackIdsReached.IsEmpty())
				{
					FeedbackID feedbackId = feedbackIdsReached.Dequeue();
					if (feedbackId == feedbackIdFirst)
					{
						FeedbackIdFirstReached();
					}
					else if (feedbackId == feedbackIdStop)
					{
						FeedbackIdStopReached();
					}
				}
				else
				{
					switch (state)
					{
						case LocoStateOff:
							// automode is turned off, terminate thread
							EndJourney();
							journeyStopTrack = TrackNone;
							logger->Info(Languages::TextIsNowInManualMode);
							state = LocoStateTerminated;
							requestManualMode = false;
							wait = 0;
							return;

						case LocoStateAutomodeGetFirst:
							if (requestManualMode || (followUpRoute == RouteStop))
							{
								state = LocoStateOff;
								break;
							}
							if (wait > 0)
							{
								--wait;
								break;
							}
							GetTimetableDestinationFirst();
							break;

						case LocoStateAutomodeGetSecond:
							if (requestManualMode)
							{
								logger->Info(Languages::TextIsRunningWaitingUntilDestination);
								state = LocoStateStopping;
								break;
							}
							if (manager->GetNrOfTracksToReserve() <= 1)
							{
								break;
							}
							if (wait > 0)
							{
								break;
							}
							GetTimetableDestinationSecond();
							break;

						case LocoStateAutomodeRunning:
							// loco is already running, waiting until destination reached
							if (requestManualMode)
							{
								logger->Info(Languages::TextIsRunningWaitingUntilDestination);
								state = LocoStateStopping;
							}
							break;

						case LocoStateStopping:
							if (requestManualMode)
							{
								logger->Info(Languages::TextHasNotReachedDestination);
								break;
							}

							if (trackSecond)
							{
								state = LocoStateAutomodeRunning;
							}
							else if (trackFirst)
							{
								state = LocoStateAutomodeGetSecond;
							}
							else
							{
								state = LocoStateAutomodeGetFirst;
							}
							break;

						case LocoStateTerminated:
							logger->Error(Languages::TextIsInTerminatedState);
							state = LocoStateError;
							break;

						case LocoStateManual:
							logger->Error(Languages::TextIsInManualState);
							state = LocoStateError;
							#include "Fallthrough.h"

						case LocoStateError:
							logger->Error(Languages::TextIsInErrorState);
							if (requestManualMode)
							{
								state = LocoStateOff;
							}
							break;
					}
					pause = 1;
				}
			}

			if (state == LocoStateError)
			{
				manager->LocoBaseSpeed(ControlTypeInternal, GetObjectIdentifier(), MinSpeed);
			}

			ReleaseRouteAndTrack();

			// FIXME: make configurable
			Utils::Utils::SleepForSeconds(pause);
		}
	}

	Route* LocoBase::GetNextDestination(const Track* const track, const bool allowLocoTurn)
	{
		if (timeTableQueue.IsEmpty() && journeyID != JourneyNone)
		{
			const Route* route = SearchJourneyDestination(track, allowLocoTurn);
			if (!route)
			{
				return nullptr;
			}
			// after the last stage the loco stops or continues in automode
			const bool stopAfterRoute = (journeyID == JourneyNone) && (journeyAfter == Journey::AfterStop);
			AddTimeTable(route, stopAfterRoute ? RouteStop : RouteAuto);
			return GetDestinationFromTimeTable(track, allowLocoTurn);
		}

		if (timeTableQueue.IsEmpty())
		{
			if (followUpRoute == RouteStop)
			{
				RequestManualMode();
				return nullptr;
			}

			const Route* route = nullptr;

			if (followUpRoute != RouteAuto)
			{
				route = manager->GetRoute(followUpRoute);
			}
			else
			{
				route = SearchDestination(track, allowLocoTurn);
			}

			if (route)
			{
				AddTimeTable(route, route->GetFollowUpRoute());
			}
		}

		return GetDestinationFromTimeTable(track, allowLocoTurn);
	}

	void LocoBase::GetTimetableDestinationFirst()
	{
		if (routeFirst)
		{
			state = LocoStateError;
			logger->Error(Languages::TextHasAlreadyReservedRoute);
			return;
		}

		if (journeyStopTrack != TrackNone && trackFrom && trackFrom->GetID() == journeyStopTrack)
		{
			// stop of the journey: wait (counted down once per second in automode)
			journeyStopTrack = TrackNone;
			wait = journeyStopTime;
			logger->Info(Languages::TextJourneyStops, trackFrom->GetName(), static_cast<unsigned int>(journeyStopTime));
			if (wait > 0)
			{
				return;
			}
		}

		Route* route = GetNextDestination(trackFrom, true);
		if (!route)
		{
			return;
		}
		PrepareDestinationFirst(route);
	}

	void LocoBase::GetTimetableDestinationSecond()
	{
		if (journeyStopTrack != TrackNone && trackFirst && trackFirst->GetID() == journeyStopTrack)
		{
			// the train has to stop on the next track, do not reserve a route behind it
			return;
		}
		Route* route = GetNextDestination(trackFirst, false);
		if (!route)
		{
			return;
		}
		PrepareDestinationSecond(route);
	}

	void LocoBase::PrepareDestinationFirst(Route* const route)
	{
		if (!route)
		{
			return;
		}

		Track* newTrack = manager->GetTrack(route->GetToTrack());
		if (!newTrack)
		{
			return;
		}

		bool isOrientationSet = newTrack->SetLocoBaseOrientation(route->GetToOrientation());
		if (!isOrientationSet)
		{
			return;
		}

		bool turnLoco = (trackFrom->GetLocoBaseOrientation() != route->GetFromOrientation());
		Orientation newLocoOrientation = static_cast<Orientation>(orientation != turnLoco);
		if (turnLoco)
		{
			bool canTurnOrientation = trackFrom->SetLocoBaseOrientation(route->GetFromOrientation());
			if (!canTurnOrientation)
			{
				return;
			}
			manager->TrackPublishState(trackFrom);
		}
		manager->LocoBaseOrientation(ControlTypeInternal, GetObjectIdentifier(), newLocoOrientation);
		logger->Info(Languages::TextHeadingToVia, newTrack->GetName(), route->GetName());

		trackFirst = newTrack;
		routeFirst = route;
		feedbackIdFirst = FeedbackNone;
		feedbackIdFirstCreep = FeedbackNone;
		feedbackIdFirstReduced = FeedbackNone;
		feedbackIdOver = routeFirst->GetFeedbackIdOver();
		feedbackIdStop = routeFirst->GetFeedbackIdStop();
		stopDelay = routeFirst->GetStopDelay();
		feedbackIdCreep = routeFirst->GetFeedbackIdCreep();
		creepDelay = routeFirst->GetCreepDelay();
		feedbackIdReduced = routeFirst->GetFeedbackIdReduced();
		reducedDelay = routeFirst->GetReducedDelay();

		wait = routeFirst->GetWaitAfterRelease();

		// start loco
		manager->TrackPublishState(newTrack);
		Speed newSpeed;
		switch (routeFirst->GetSpeed())
		{
			case Route::SpeedTravel:
				newSpeed = travelSpeed;
				break;

			case Route::SpeedReduced:
				newSpeed = reducedSpeed;
				break;

			case Route::SpeedCreeping:
			default:
				newSpeed = creepingSpeed;
				break;

			// FIXME: default = MinSpeed
		}

		// driving profile: a speed event at the start replaces the speed of the route,
		// a delayed one delays the departure
		const std::vector<Profile::Event> events = GetProfileEvents(routeFirst);
		{
			std::lock_guard<std::mutex> profileGuard(profileMutex);
			profileEventsFirst = events;
			profileEventsSecond.clear();
			profileRouteFirst = routeFirst->GetID();
			profileRouteSecond = RouteNone;
			profileNextSpeed = MinSpeed;
		}
		Speed profileSpeed = newSpeed;
		const bool startSpeedNow = ExecuteProfileEvents(events, routeFirst->GetID(), FeedbackNone, profileSpeed);
		if (startSpeedNow)
		{
			manager->LocoBaseSpeed(ControlTypeInternal, GetObjectIdentifier(), profileSpeed);
		}
		else if (!HasProfileStartSpeed(events))
		{
			manager->LocoBaseSpeed(ControlTypeInternal, GetObjectIdentifier(), newSpeed);
		}
		state = LocoStateAutomodeGetSecond;
	}

	Route* LocoBase::GetDestinationFromTimeTable(const Track* const track, const bool allowLocoTurn)
	{
		if (timeTableQueue.IsEmpty())
		{
			return nullptr;
		}

		const TimeTableEntry entry = timeTableQueue.Dequeue();
		Route* const route = manager->GetRoute(entry.first);
		if (route->GetFromTrack() != track->GetID())
		{
			return nullptr;
		}
		logger->Debug(Languages::TextUsingRouteFromTimetable, route->GetName());
		bool ret = ExecuteRoute(track, allowLocoTurn, route);
		if (!ret)
		{
			timeTableQueue.EnqueueFront(entry);
			return nullptr;
		}
		followUpRoute = entry.second;
		return route;
	}

	void LocoBase::AddTimeTable(const Route* route, const RouteID followUpRoute)
	{
		logger->Debug(Languages::TextAddingRouteToTimetable, route->GetName());
		requestManualMode = false;
		const TimeTableEntry entry(route->GetID(), followUpRoute);
		timeTableQueue.EnqueueBack(entry);
	}

	void LocoBase::PrepareDestinationSecond(Route* const route)
	{
		if (!route)
		{
			return;
		}

		Track* newTrack = manager->GetTrack(route->GetToTrack());
		if (!newTrack)
		{
			return;
		}

		const bool isOrientationSet = newTrack->SetLocoBaseOrientation(route->GetToOrientation());
		if (!isOrientationSet)
		{
			return;
		}
		logger->Info(Languages::TextHeadingToViaVia, newTrack->GetName(), routeFirst->GetName(), route->GetName());

		trackSecond = newTrack;
		routeSecond = route;
		feedbackIdFirst = feedbackIdStop;
		feedbackIdFirstCreep = feedbackIdCreep;
		feedbackIdFirstReduced = feedbackIdReduced;
		feedbackIdOver = routeSecond->GetFeedbackIdOver();
		feedbackIdStop = routeSecond->GetFeedbackIdStop();
		stopDelay = routeSecond->GetStopDelay();
		feedbackIdCreep = routeSecond->GetFeedbackIdCreep();
		creepDelay = routeSecond->GetCreepDelay();
		feedbackIdReduced = routeSecond->GetFeedbackIdReduced();
		reducedDelay = routeSecond->GetReducedDelay();

		wait = routeSecond->GetWaitAfterRelease();

		const std::vector<Profile::Event> events = GetProfileEvents(routeSecond);
		Speed nextSpeed = GetRouteSpeed(routeSecond->GetSpeed());
		for (auto& event : events)
		{
			if (event.feedback == FeedbackNone && event.delay == 0 && event.IsSpeed())
			{
				nextSpeed = ProfileSpeed(event, RouteNone);
			}
		}
		{
			std::lock_guard<std::mutex> profileGuard(profileMutex);
			profileEventsSecond = events;
			profileRouteSecond = routeSecond->GetID();
			profileNextSpeed = nextSpeed;
		}

		manager->TrackPublishState(newTrack);
		state = LocoStateAutomodeRunning;
	}

	Route* LocoBase::SearchDestination(const Track* const track, const bool allowLocoTurn)
	{
		if (manager->Booster() == BoosterStateStop)
		{
			return nullptr;
		}
		logger->Debug(Languages::TextLookingForDestination, track->GetName());
		if (routeSecond)
		{
			state = LocoStateError;
			logger->Error(Languages::TextHasAlreadyReservedRoute);
			return nullptr;
		}

		if (!track)
		{
			state = LocoStateOff;
			logger->Info(Languages::TextIsNotOnTrack);
			return nullptr;
		}

		const ObjectIdentifier& locoBaseOfTrack = track->GetLocoBase();
		if (locoBaseOfTrack != GetObjectIdentifier())
		{
			state = LocoStateError;
			logger->Error(Languages::TextIsOnOcupiedTrack, track->GetName(), manager->GetLocoBaseName(locoBaseOfTrack));
			return nullptr;
		}

		vector<Route*> validRoutes;
		track->GetValidRoutes(logger, this, allowLocoTurn, validRoutes);
		// a running timetable removes all routes that are not allowed now
		const bool standing = !routeFirst;
		manager->TimetableFilterRoutes({ GetObjectIdentifier(), propulsion, trainType, standing, GetStandingSeconds() }, validRoutes);
		for (auto route : validRoutes)
		{
			bool ret = ReserveRoute(track, allowLocoTurn, route);
			if (ret)
			{
				const Pause stop = manager->TimetableRouteReserved(GetObjectIdentifier(), route->GetID());
				if (stop > 0)
				{
					journeyStopTrack = route->GetToTrack();
					journeyStopTime = stop;
				}
				return route;
			}
		}
		logger->Debug(Languages::TextNoValidRouteFound, GetName());
		return nullptr;
	}

	unsigned int LocoBase::GetStandingSeconds() const
	{
		return static_cast<unsigned int>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - standingSince).count());
	}

	bool LocoBase::IsWaitingForRoute(const unsigned int standingSeconds)
	{
		std::unique_lock<std::mutex> guard(stateMutex, std::try_to_lock);
		return guard.owns_lock()
			&& state == LocoStateAutomodeGetFirst
			&& trackFrom
			&& !routeFirst
			&& journeyID == JourneyNone
			&& journeyStopTrack == TrackNone
			&& wait == 0
			&& timeTableQueue.IsEmpty()
			&& !requestManualMode
			&& GetStandingSeconds() >= standingSeconds;
	}

	LocoBase::StartJourneyResult LocoBase::StartJourney(const Journey& journey, const Journey::After after)
	{
		std::unique_lock<std::mutex> guard(stateMutex, std::try_to_lock);
		if (!guard.owns_lock())
		{
			return JourneyBusy;
		}
		if (!trackFrom || trackFrom->GetID() != journey.GetFromTrack() || routeFirst || !timeTableQueue.IsEmpty())
		{
			return JourneyRefused;
		}
		if (journey.GetStages().empty())
		{
			return JourneyRefused;
		}
		journeyID = journey.GetID();
		journeyName = journey.GetName();
		journeyStages = journey.GetStages();
		journeyStops = journey.GetStops();
		journeyStage = 0;
		journeyAfter = after;
		journeyFromTrack = journey.GetFromTrack();
		journeyStopTrack = TrackNone;
		journeyStopTime = 0;
		requestManualMode = false;
		logger->Info(Languages::TextJourneyStarted, journeyName);
		return JourneyStarted;
	}

	void LocoBase::EndJourney()
	{
		journeyID = JourneyNone;
		journeyStages.clear();
		journeyStops.clear();
		journeyStage = 0;
	}

	Route* LocoBase::SearchJourneyDestination(const Track* const track, const bool allowLocoTurn)
	{
		if (manager->Booster() == BoosterStateStop || !track)
		{
			return nullptr;
		}
		if (journeyStage >= journeyStages.size())
		{
			EndJourney();
			return nullptr;
		}

		const Journey::Stage& stage = journeyStages[journeyStage];
		bool stageStartsHere = false;
		for (auto routeID : stage)
		{
			const Route* route = manager->GetRoute(routeID);
			if (route && route->GetFromTrack() == track->GetID())
			{
				stageStartsHere = true;
				break;
			}
		}
		if (!stageStartsHere)
		{
			logger->Warning(Languages::TextJourneyNoRouteFromTrack, journeyName, track->GetName());
			EndJourney();
			RequestManualMode();
			return nullptr;
		}

		// the valid routes are sorted by the route selection of the automode, only routes of the stage are used
		vector<Route*> validRoutes;
		track->GetValidRoutes(logger, this, allowLocoTurn, validRoutes);
		for (auto route : validRoutes)
		{
			if (std::find(stage.begin(), stage.end(), route->GetID()) == stage.end())
			{
				continue;
			}
			if (!ReserveRoute(track, allowLocoTurn, route))
			{
				continue;
			}

			const TrackID toTrack = route->GetToTrack();
			if (journeyStops.count(toTrack))
			{
				journeyStopTrack = toTrack;
				journeyStopTime = journeyStops.at(toTrack);
			}
			++journeyStage;
			if (journeyStage >= journeyStages.size())
			{
				if (journeyAfter == Journey::AfterRepeat && toTrack == journeyFromTrack)
				{
					journeyStage = 0;
				}
				else
				{
					logger->Info(Languages::TextJourneyLastStage, journeyName);
					EndJourney();
				}
			}
			return route;
		}
		return nullptr;
	}

	bool LocoBase::ReserveRoute(const Track* const track, const bool allowLocoTurn, Route* const route)
	{
		const string& routeName = route->GetName();
		logger->Debug(Languages::TextTryingToReserveRoute, routeName);
		const ObjectIdentifier locoBaseIdentifier = GetObjectIdentifier();
		if (!route->Reserve(logger, locoBaseIdentifier))
		{
			logger->Debug(Languages::TextUnableToReserveRoute, routeName);
			return false;
		}

		Track* toTrack = manager->GetTrack(route->GetToTrack());
		if (!toTrack)
		{
			logger->Debug(Languages::TextUnableToFindDestinationTrack);
			route->Release(logger, locoBaseIdentifier);
			return false;
		}

		bool canSetOrientation = toTrack->CanSetLocoBaseOrientation(route->GetToOrientation(), locoBaseIdentifier);
		if (!canSetOrientation)
		{
			logger->Debug(Languages::TextUnableToSetDestinationOrientation, toTrack->GetName());
			route->Release(logger, locoBaseIdentifier);
			toTrack->Release(logger, locoBaseIdentifier);
			return false;
		}

		if (!allowLocoTurn && track->GetLocoBaseOrientation() != route->GetFromOrientation())
		{
			logger->Debug(Languages::TextDifferentOrientations, routeName);
			route->Release(logger, locoBaseIdentifier);
			toTrack->Release(logger, locoBaseIdentifier);
			return false;
		}

		logger->Debug(Languages::TextRouteReserved, routeName);
		return true;
	}

	bool LocoBase::ExecuteRoute(const Track* const track, const bool allowLocoTurn, Route* const route)
	{
		const LockableItem::LockState lockState = route->GetLockState();
		if (lockState == LockableItem::LockStateFree)
		{
			if (!ReserveRoute(track, allowLocoTurn, route))
			{
				return false;
			}
		}

		if (lockState == LockableItem::LockStateReserved)
		{
			if (!route->Lock(logger, GetObjectIdentifier()))
			{
				return false;
			}
		}

		logger->Debug(Languages::TextExecutingRoute, route->GetName());

		const ObjectIdentifier& locoBaseIdentifier = GetObjectIdentifier();
		if (!route->Execute(logger, locoBaseIdentifier))
		{
			route->Release(logger, locoBaseIdentifier);

			Track* newTrack = manager->GetTrack(route->GetToTrack());
			if (newTrack)
			{
				newTrack->Release(logger, locoBaseIdentifier);
			}
			return false;
		}

		return true;
	}

	Speed LocoBase::GetRouteSpeed(const Route::Speed routeSpeed) const
	{
		switch (routeSpeed)
		{
			case Route::SpeedTravel:
				return travelSpeed;

			case Route::SpeedReduced:
				return reducedSpeed;

			case Route::SpeedCreeping:
				return creepingSpeed;

			default:
				return MinSpeed;
		}
	}

	Speed LocoBase::LocationStopReached(const FeedbackID feedbackID,
		const Delay stopDelay)
	{
		Utils::Utils::SleepForMilliseconds(stopDelay * 100);
		if (feedbackID != feedbackIdStop)
		{
			return speed;
		}
		return LocationStopReached();
	}

	Speed LocoBase::LocationStopReached()
	{
		feedbackIdsReached.EnqueueBack(feedbackIdStop);
		return MinSpeed;
	}

	void LocoBase::LocationStopReachedStatic(Manager* manager,
		LocoBase* locoBase,
		const FeedbackID feedbackID,
		const Delay stopDelay)
	{
		Utils::Utils::SetThreadName("LocationStopReachedStatic");
		const Speed newSpeed = locoBase->LocationStopReached(feedbackID, stopDelay);
		manager->LocoBaseSpeed(ControlTypeInternal, locoBase->GetObjectIdentifier(), newSpeed);
	}

	Speed LocoBase::LocationCreepReached(const FeedbackID feedbackID,
		const Delay creepDelay)
	{
		Utils::Utils::SleepForMilliseconds(creepDelay * 100);
		if (feedbackID != feedbackIdCreep)
		{
			return speed;
		}
		return LocationCreepReached();
	}

	Speed LocoBase::LocationCreepReached()
	{
		if (feedbackIdFirst != FeedbackNone)
		{
			feedbackIdsReached.EnqueueBack(feedbackIdFirst);
		}
		return std::min(speed, creepingSpeed);
	}

	void LocoBase::LocationCreepReachedStatic(Manager* manager,
		LocoBase* locoBase,
		const FeedbackID feedbackID,
		const Delay creepDelay)
	{
		Utils::Utils::SetThreadName("LocationCreepReachedStatic");
		const Speed newSpeed = locoBase->LocationCreepReached(feedbackID, creepDelay);
		manager->LocoBaseSpeed(ControlTypeInternal, locoBase->GetObjectIdentifier(), newSpeed);
	}

	Speed LocoBase::LocationReducedReached(const FeedbackID feedbackID,
		const Delay reducedDelay)
	{
		Utils::Utils::SleepForMilliseconds(reducedDelay * 100);
		if (feedbackID != feedbackIdReduced)
		{
			return speed;
		}
		return LocationReducedReached();
	}

	Speed LocoBase::LocationReducedReached()
	{
		if (feedbackIdFirst != 0)
		{
			feedbackIdsReached.EnqueueBack(feedbackIdFirst);
		}
		return std::min(speed, reducedSpeed);
	}

	void LocoBase::LocationReducedReachedStatic(Manager* manager,
		LocoBase* locoBase,
		const FeedbackID feedbackID,
		const Delay reducedDelay)
	{
		Utils::Utils::SetThreadName("LocationReducedReachedStatic");
		const Speed newSpeed = locoBase->LocationReducedReached(feedbackID, reducedDelay);
		manager->LocoBaseSpeed(ControlTypeInternal, locoBase->GetObjectIdentifier(), newSpeed);
	}

	Speed LocoBase::LocationReached(const FeedbackID feedbackID)
	{
		Speed newSpeed = speed;
		if (feedbackID == feedbackIdFirstReduced)
		{
			const Route::Speed routeSpeed = routeSecond->GetSpeed();
			switch (routeSpeed)
			{
				case Route::SpeedReduced:
				case Route::SpeedCreeping:
					newSpeed = std::min(speed, reducedSpeed);
					break;

				default:
					break;
			}
		}

		if (feedbackID == feedbackIdFirstCreep)
		{
			const Route::Speed routeSpeed = routeSecond->GetSpeed();
			switch (routeSpeed)
			{
				case Route::SpeedCreeping:
					newSpeed = std::min(speed, creepingSpeed);
					break;

				default:
					break;
			}
		}

		if (feedbackID == feedbackIdFirst)
		{
			const Speed nextSpeed = GetRouteSpeed(routeSecond->GetSpeed());
			newSpeed = std::min(speed, nextSpeed);
			feedbackIdsReached.EnqueueBack(feedbackIdFirst);
		}

		if (feedbackID == feedbackIdReduced)
		{
			if (reducedDelay)
			{
				std::thread t(LocationReducedReachedStatic, manager, this, feedbackID, reducedDelay);
				t.detach();
			}
			else
			{
				newSpeed = LocationReducedReached();
			}
		}

		if (feedbackID == feedbackIdCreep)
		{
			if (creepDelay)
			{
				std::thread t(LocationCreepReachedStatic, manager, this, feedbackID, creepDelay);
				t.detach();
			}
			else
			{
				newSpeed = LocationCreepReached();
			}
		}

		if (feedbackID == feedbackIdStop)
		{
			if (stopDelay)
			{
				std::thread t(LocationStopReachedStatic, manager, this, feedbackID, stopDelay);
				t.detach();
			}
			else
			{
				newSpeed = LocationStopReached();
			}
		}

		// driving profile of the route the loco is driving, an immediate stop of the route and an overrun have priority
		std::vector<Profile::Event> events;
		RouteID profileRouteID;
		{
			std::lock_guard<std::mutex> profileGuard(profileMutex);
			events = profileEventsFirst;
			profileRouteID = profileRouteFirst;
		}
		if (profileRouteID != RouteNone && feedbackID != FeedbackNone)
		{
			Speed profileSpeed = newSpeed;
			const bool found = ExecuteProfileEvents(events, profileRouteID, feedbackID, profileSpeed);
			if (found && (feedbackID != feedbackIdOver) && !((feedbackID == feedbackIdStop) && (stopDelay == 0)))
			{
				newSpeed = profileSpeed;
			}
		}

		if (feedbackID == feedbackIdOver)
		{
			manager->Booster(ControlTypeInternal, BoosterStateStop);
			logger->Error(Languages::TextHitOverrun, manager->GetFeedbackName(feedbackID));
			newSpeed = MinSpeed;
		}

		return newSpeed;
	}

	void LocoBase::SetSpeed(const Speed speed)
	{
		this->speed = speed;
	}

	void LocoBase::SetFunctionState(const DataModel::LocoFunctionNr nr,
		const DataModel::LocoFunctionState state)
	{
		functions.SetFunctionState(nr, state);
	}

	void LocoBase::SetOrientation(const Orientation orientation)
	{
		this->orientation = orientation;
	}

	void LocoBase::FeedbackIdFirstReached()
	{
		if (!routeFirst || !trackFrom)
		{
			manager->LocoBaseSpeed(ControlTypeInternal, GetObjectIdentifier(), MinSpeed);
			state = LocoStateError;
			logger->Error(Languages::TextIsInAutomodeWithoutRouteTrack);
			return;
		}

		Speed newSpeed = GetRouteSpeed(routeSecond->GetSpeed());
		const RouteID nextRouteID = routeSecond->GetID();

		ShiftRoute();

		// driving profile: start events of the next route
		std::vector<Profile::Event> events;
		{
			std::lock_guard<std::mutex> profileGuard(profileMutex);
			events = profileEventsFirst;
		}
		Speed profileSpeed = newSpeed;
		if (ExecuteProfileEvents(events, nextRouteID, FeedbackNone, profileSpeed))
		{
			newSpeed = profileSpeed;
		}
		if (speed != newSpeed)
		{
			manager->LocoBaseSpeed(ControlTypeInternal, GetObjectIdentifier(), newSpeed);
		}

		// set state
		switch (state)
		{
			case LocoStateAutomodeRunning:
				state = LocoStateAutomodeGetSecond;
				break;

			case LocoStateStopping:
				// do nothing
				break;

			default:
				logger->Error(Languages::TextIsInInvalidAutomodeState, state, manager->GetFeedbackName(feedbackIdFirst));
				state = LocoStateError;
				break;
		}

		feedbackIdFirstCreep = FeedbackNone;
		feedbackIdFirstReduced = FeedbackNone;
		feedbackIdFirst = FeedbackNone;
	}

	void LocoBase::FeedbackIdStopReached()
	{
		if (!routeFirst || !trackFrom)
		{
			manager->LocoBaseSpeed(ControlTypeInternal, GetObjectIdentifier(), MinSpeed);
			state = LocoStateError;
			logger->Error(Languages::TextIsInAutomodeWithoutRouteTrack);
			return;
		}

		if (routeSecond)
		{
			// this happens when FeedbackIdFirst has been missed
			manager->LocoDestinationReached(GetObjectIdentifier(), GetName(), routeSecond->GetID(), routeSecond->GetName(), trackSecond->GetID(), trackSecond->GetName());
		}
		else
		{
			manager->LocoDestinationReached(GetObjectIdentifier(), GetName(), routeFirst->GetID(), routeFirst->GetName(), trackFirst->GetID(), trackFirst->GetName());
		}
		logger->Info(Languages::TextReachedItsDestination);

		while (routeFirst)
		{
			ShiftRoute();
		}

		// set state
		switch (state)
		{
			case LocoStateAutomodeRunning:
			case LocoStateAutomodeGetSecond:
				state = LocoStateAutomodeGetFirst;
				standingSince = std::chrono::steady_clock::now();
				break;

			case LocoStateStopping:
				state = LocoStateOff;
				break;

			default:
				logger->Error(Languages::TextIsInInvalidAutomodeState, state, manager->GetFeedbackName(feedbackIdStop));
				state = LocoStateError;
				break;
		}

		feedbackIdStop = FeedbackNone;
		feedbackIdCreep = FeedbackNone;
		feedbackIdReduced = FeedbackNone;
	}

	void LocoBase::ShiftRoute()
	{
		Route* removeRoute = routeFirst;
		routeFirst = routeSecond;
		routeSecond = nullptr;
		{
			std::lock_guard<std::mutex> profileGuard(profileMutex);
			profileEventsFirst = profileEventsSecond;
			profileEventsSecond.clear();
			profileRouteFirst = profileRouteSecond;
			profileRouteSecond = RouteNone;
			profileNextSpeed = MinSpeed;
		}

		Track* removeTrack = trackFrom;
		trackFrom = trackFirst;
		trackFirst = trackSecond;
		trackSecond = nullptr;

		releaseRouteQueue.EnqueueBack(removeRoute);
		// Only release the old track if the loco does not need it any more:
		// - circular routes where start and destination are the same track (removeTrack == trackFrom)
		// - reverse loops where the next route leads back to the old track (removeTrack == trackFirst),
		//   e.g. TA -> TS (loop) and TS -> TA. The next route has already reserved the track again.
		if ((removeTrack != trackFrom) && (removeTrack != trackFirst))
		{
			releaseTrackQueue.EnqueueBack(removeTrack);
		}
	}

	std::vector<Profile::Event> LocoBase::GetProfileEvents(const Route* const route) const
	{
		if (!route)
		{
			return std::vector<Profile::Event>();
		}
		std::string profileName;
		std::vector<Profile::Event> events = manager->ProfileEvents(route->GetID(), GetObjectType(), GetID(), trainType, profileName);
		if (!profileName.empty())
		{
			logger->Info(Languages::TextUsesProfile, profileName, route->GetName());
		}
		return events;
	}

	Speed LocoBase::ProfileSpeed(const Profile::Event& event, const RouteID routeID) const
	{
		Speed newSpeed = MinSpeed;
		if (event.action == Profile::ActionSpeedPercent)
		{
			newSpeed = static_cast<Speed>(std::min(event.value, 100U) * maxSpeed / 100);
		}
		else
		{
			switch (event.value)
			{
				case Profile::SpeedLevelCreeping:
					newSpeed = creepingSpeed;
					break;

				case Profile::SpeedLevelReduced:
					newSpeed = reducedSpeed;
					break;

				case Profile::SpeedLevelTravel:
					newSpeed = travelSpeed;
					break;

				case Profile::SpeedLevelMax:
					newSpeed = maxSpeed;
					break;

				case Profile::SpeedLevelStop:
				default:
					newSpeed = MinSpeed;
					break;
			}
		}

		if (routeID != RouteNone)
		{
			// the next route is already reserved: the loco does not stop or slow down below its speed
			std::lock_guard<std::mutex> profileGuard(profileMutex);
			if ((routeID == profileRouteFirst) && (profileRouteSecond != RouteNone) && (newSpeed < profileNextSpeed))
			{
				newSpeed = profileNextSpeed;
			}
		}
		return newSpeed;
	}

	bool LocoBase::ExecuteProfileEvents(const std::vector<Profile::Event>& events,
		const RouteID routeID,
		const FeedbackID feedbackID,
		Speed& newSpeed)
	{
		bool found = false;
		for (auto& event : events)
		{
			if (event.feedback != feedbackID)
			{
				continue;
			}
			if (event.IsSpeed() && (event.delay == 0))
			{
				newSpeed = ProfileSpeed(event, routeID);
				found = true;
				continue;
			}
			ExecuteProfileEventDelayed(event, routeID);
		}
		return found;
	}

	void LocoBase::ExecuteProfileEventDelayed(const Profile::Event& event, const RouteID routeID)
	{
		// the thread must not use this, the loco can be deleted while the thread sleeps,
		// the manager looks the loco up again by its identifier
		Manager* const m = manager;
		const ObjectIdentifier locoBaseIdentifier = GetObjectIdentifier();
		std::thread([m, locoBaseIdentifier, event, routeID]()
			{
				Utils::Utils::SetThreadName("ProfileEvent");
				if (event.delay)
				{
					Utils::Utils::SleepForMilliseconds(event.delay * 100);
				}
				m->LocoBaseProfileEvent(locoBaseIdentifier, event, routeID);
			}).detach();
	}

	bool LocoBase::IsProfileRouteActive(const RouteID routeID) const
	{
		switch (state)
		{
			case LocoStateAutomodeGetFirst:
			case LocoStateAutomodeGetSecond:
			case LocoStateAutomodeRunning:
			case LocoStateStopping:
				break;

			default:
				return false;
		}
		std::lock_guard<std::mutex> profileGuard(profileMutex);
		return (routeID != RouteNone) && ((routeID == profileRouteFirst) || (routeID == profileRouteSecond));
	}

	bool LocoBase::HasProfileStartSpeed(const std::vector<Profile::Event>& events)
	{
		for (auto& event : events)
		{
			if (event.feedback == FeedbackNone && event.IsSpeed())
			{
				return true;
			}
		}
		return false;
	}

	LocoBase& LocoBase::operator=(const Hardware::LocoCacheEntry& loco)
	{
		SetControlID(loco.GetControlID());
		SetAddress(loco.GetAddress());
		SetProtocol(loco.GetProtocol());
		SetName(loco.GetName());
		SetMatchKey(loco.GetMatchKey());
		ConfigureFunctions(loco.GetFunctionStates());
		return *this;
	}
} // namespace DataModel
