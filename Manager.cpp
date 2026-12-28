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
#include <cstdlib>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <thread>
#include <unistd.h>

#include "DataModel/LayoutItem.h"
#include "Languages.h"
#include "Hardware/HardwareHandler.h"
#include "Hardware/HardwareParams.h"
#include "Hardware/Protocols/MaerklinCANCommon.h"
#include "Manager.h"
#include "RailControl.h"
#include "Storage/TransactionGuard.h"
#include "Utils/Integer.h"
#include "Utils/Sound.h"
#include "Utils/Utils.h"
#include "Hardware/Protocols/GleisboxUpdater.h"
#include "Hardware/Protocols/MaerklinCANBridge.h"
#include "Server/CS2/CS2Gateway.h"
#include "Server/CS2/CS2Server.h"
#include "Server/Web/WebServer.h"
#include "Server/Z21/Z21Server.h"

using namespace DataModel;
using LayoutPosition = DataModel::LayoutItem::LayoutPosition;
using LayoutItemSize = DataModel::LayoutItem::LayoutItemSize;
using LayoutRotation = DataModel::LayoutItem::LayoutRotation;
using Visible = DataModel::LayoutItem::Visible;
using Hardware::HardwareHandler;
using Hardware::HardwareParams;
using std::map;
using std::pair;
using std::to_string;
using std::string;
using std::vector;
using Storage::TransactionGuard;
using Storage::StorageHandler;
using Storage::StorageParams;

Manager::Manager(Config& config)
:	logger(Logger::Logger::GetLogger(Languages::GetText(Languages::TextManager))),
	boosterState(BoosterStateStop),
	lastMfxSid(0),
	storage(nullptr),
	defaultClientUrl(),
	startupInitLocos(StartupInitLocosAll),
	defaultAccessoryDuration(DataModel::DefaultAccessoryPulseDuration),
	executeAccessory(true),
	autoAddFeedback(false),
	stopOnFeedbackInFreeTrack(true),
	selectRouteApproach(DataModel::SelectRouteRandom),
	nrOfTracksToReserve(DataModel::Loco::ReserveOne),
	run(false),
	debounceRun(false),
	controlCheckerRun(false),
	initLocosDone(false),
	initLocosRun(true),
	initLocosRequested(false),
	serverEnabled(false),
	unknownControl(Languages::GetText(Languages::TextControlDoesNotExist)),
	unknownLoco(Languages::GetText(Languages::TextLocoDoesNotExist)),
	unknownMultipleUnit(Languages::GetText(Languages::TextMultipleUnitDoesNotExist)),
	unknownAccessory(Languages::GetText(Languages::TextAccessoryDoesNotExist)),
	unknownFeedback(Languages::GetText(Languages::TextFeedbackDoesNotExist)),
	unknownTrack(Languages::GetText(Languages::TextTrackDoesNotExist)),
	unknownSwitch(Languages::GetText(Languages::TextSwitchDoesNotExist)),
	unknownRoute(Languages::GetText(Languages::TextRouteDoesNotExist)),
	unknownSignal(Languages::GetText(Languages::TextSignalDoesNotExist))
{
	gleisboxUpdater = nullptr;
	timetableRunner = new TimetableRunner(*this, Logger::Logger::GetLogger("Timetable"));
	StorageParams storageParams;
	storageParams.module = "Sqlite";
	storageParams.filename = config.getStringValue("dbfilename", "railcontrol.sqlite");
	storageParams.keepBackups = config.getIntValue("dbkeepbackups", 10);
	storage = new StorageHandler(this, &storageParams);
	if (!storage)
	{
		logger->Info(Languages::TextUnableToCreateStorageHandler);
		return;
	}

	Languages::SetDefaultLanguage(static_cast<Languages::Language>(Utils::Integer::StringToInteger(storage->GetSetting("Language"), Languages::EN)));
	Logger::Logger::SetLogLevel(static_cast<Logger::Logger::Level>(Utils::Integer::StringToInteger(storage->GetSetting("LogLevel"), Logger::Logger::LevelInfo)));
	defaultClientUrl = storage->GetSetting("DefaultClientUrl");
	startupInitLocos = static_cast<StartupInitLocos>(Utils::Integer::StringToInteger(storage->GetSetting("StartupInitLocos"), StartupInitLocosAll));
	defaultAccessoryDuration = Utils::Integer::StringToInteger(storage->GetSetting("DefaultAccessoryDuration"), 250);
	executeAccessory = Utils::Utils::StringToBool(storage->GetSetting("ExecuteAccessory"), true);
	autoAddFeedback = Utils::Utils::StringToBool(storage->GetSetting("AutoAddFeedback"));
	stopOnFeedbackInFreeTrack = Utils::Utils::StringToBool(storage->GetSetting("StopOnFeedbackInFreeTrack"), true);
	selectRouteApproach = static_cast<DataModel::SelectRouteApproach>(Utils::Integer::StringToInteger(storage->GetSetting("SelectRouteApproach")));
	nrOfTracksToReserve = static_cast<DataModel::Loco::NrOfTracksToReserve>(Utils::Integer::StringToInteger(storage->GetSetting("NrOfTracksToReserve"), 2));
	lastMfxSid = static_cast<Address>(Utils::Integer::StringToInteger(storage->GetSetting("LastMfxSid"), 0));
	soundDevice = storage->GetSetting("SoundDevice");
	soundDirectory = storage->GetSetting("SoundDirectory");

	controls[ControlIdWebServer] = new Server::Web::WebServer(*this, config.getStringValue("webserveraddress", "any"), config.getIntValue("webserverport", 8082));

	if (config.getBoolValue("z21server", false))
	{
		controls[ControlIdZ21Server] = new Server::Z21::Z21Server(*this, Server::Z21::Z21Server::Z21Port);
		serverEnabled = true;
	}

	const bool cs2server = config.getBoolValue("cs2server", false);
	const bool cs2tcpserver = config.getBoolValue("cs2tcpserver", cs2server);
	const bool cs2udpserver = config.getBoolValue("cs2udpserver", cs2server);
	// The CS2 CAN gateway uses the same ports as the CS2 server and replaces it
	if (config.getBoolValue("cs2gateway", false))
	{
		controls[ControlIdCS2Server] = new Server::CS2::CS2Gateway(config.getStringValue("cs2gatewaybroadcast", ""));
		serverEnabled = true;
	}
	else if (cs2tcpserver || cs2udpserver)
	{
		controls[ControlIdCS2Server] = new Server::CS2::CS2Server(*this, cs2tcpserver, cs2udpserver);
	}

	// the firmware update mode must be active before the hardware starts,
	// otherwise RailControl would start a Gleisbox that waits in its bootloader after an interrupted update
	gleisboxUpdater = new Hardware::Protocols::GleisboxUpdater(
		[this](const std::string& text) { FirmwareStatus(text); },
		[this](const bool incomplete) { storage->SaveSetting("FirmwareGleisboxIncomplete", incomplete ? "1" : "0"); });
	if (Utils::Utils::StringToBool(storage->GetSetting("FirmwareUpdateMode")))
	{
		Hardware::Protocols::MaerklinCANBridge::SetUpdateMode(true);
		boosterState = BoosterStateStop;
		logger->Info(Languages::TextFirmwareUpdateModeOn);
	}

	storage->AllHardwareParams(hardwareParams);
	for (auto& hardwareParam : hardwareParams)
	{
		hardwareParam.second->SetManager(this);
		controls[hardwareParam.second->GetControlID()] = new HardwareHandler(hardwareParam.second);
		logger->Info(Languages::TextLoadedControl, hardwareParam.first, hardwareParam.second->GetName());
	}

	storage->AllLayers(layers);
	for (auto& layer : layers)
	{
		logger->Info(Languages::TextLoadedLayer, layer.second->GetID(), layer.second->GetName());
	}
	if (layers.count(LayerUndeletable) != 1)
	{
		string result;
		const bool initLayer1 = LayerSave(0, Languages::GetText(Languages::TextLayer1), result);
		if (!initLayer1)
		{
			logger->Error(Languages::TextUnableToAddLayer1);
		}
	}

	storage->AllTexts(texts);
	for (auto& text : texts)
	{
		logger->Info(Languages::TextLoadedText, text.second->GetID(), text.second->GetName());
	}

	storage->AllAccessories(accessories);
	for (auto& accessory : accessories)
	{
		logger->Info(Languages::TextLoadedAccessory, accessory.second->GetID(), accessory.second->GetName());
	}

	storage->AllFeedbacks(feedbacks);
	for (auto& feedback : feedbacks)
	{
		logger->Info(Languages::TextLoadedFeedback, feedback.second->GetID(), feedback.second->GetName());
	}

	storage->AllSignals(signals);
	for (auto& signal : signals)
	{
		logger->Info(Languages::TextLoadedSignal, signal.second->GetID(), signal.second->GetName());
	}

	storage->AllTracks(tracks);
	for (auto& t : tracks)
	{
		Track* track = t.second;
		track->UpdateMain();
		Track* main = track->GetMain();
		if (main)
		{
			main->AddExtension(track);
		}
		logger->Info(Languages::TextLoadedTrack, track->GetID(), track->GetName());
	}

	storage->AllSwitches(switches);
	for (auto& mySwitch : switches)
	{
		logger->Info(Languages::TextLoadedSwitch, mySwitch.second->GetID(), mySwitch.second->GetName());
	}

	storage->AllClusters(clusters);
	for (auto& cluster : clusters)
	{
		logger->Info(Languages::TextLoadedCluster, cluster.second->GetID(), cluster.second->GetName());
	}

	storage->AllRoutes(routes);
	for (auto& route : routes)
	{
		logger->Info(Languages::TextLoadedRoute, route.second->GetID(), route.second->GetName());
	}

	storage->AllCounters(counters);
	for (auto& counter : counters)
	{
		logger->Info(Languages::TextLoadedCounter, counter.second->GetID(), counter.second->GetName());
	}

	storage->AllTurntables(this, turntables);
	for (auto& turntable : turntables)
	{
		logger->Info(Languages::TextLoadedTurntable, turntable.second->GetID(), turntable.second->GetName());
	}

	storage->AllMacros(this, macros);
	for (auto& macro : macros)
	{
		logger->Info(Languages::TextLoadedMacro, macro.second->GetID(), macro.second->GetName());
	}

	storage->AllJourneys(journeys);
	for (auto& journey : journeys)
	{
		logger->Info(Languages::TextLoadedJourney, journey.second->GetID(), journey.second->GetName());
	}

	storage->AllWagons(wagons);
	for (auto& wagon : wagons)
	{
		logger->Info(Languages::TextLoadedWagon, wagon.second->GetID(), wagon.second->GetName());
	}

	storage->AllProfiles(profiles);
	for (auto& profile : profiles)
	{
		logger->Info(Languages::TextLoadedProfile, profile.second->GetID(), profile.second->GetName());
	}

	storage->AllTimetables(timetables);
	for (auto& timetable : timetables)
	{
		logger->Info(Languages::TextLoadedTimetable, timetable.second->GetID(), timetable.second->GetName());
	}

	storage->AllLocos(locos);
	for (auto& loco : locos)
	{
		logger->Info(Languages::TextLoadedLoco, loco.second->GetID(), loco.second->GetName());
	}

	storage->AllMultipleUnits(multipleUnits);
	for (auto& multipleUnit : multipleUnits)
	{
		logger->Info(Languages::TextLoadedMultipleUnit, multipleUnit.second->GetID(), multipleUnit.second->GetName());
	}

	debounceRun = true;
	debounceThread = std::thread(&Manager::DebounceWorker, this);

	{
		std::lock_guard<std::mutex> guard(controlMutex);
		for (auto& control : controls)
		{
			control.second->Start();
		}
	}

	controlCheckerRun = true;
	controlCheckerThread = std::thread(&Manager::ControlCheckerWorker, this);

	run = true;
	// InitLocos can take a long time (and may block on hardware),
	// so do not block the constructor
	initLocosThread = std::thread(InitLocosStatic, this);
}

Manager::~Manager()
{
	// stops a running firmware update, the update mode stays stored
	delete gleisboxUpdater;
	gleisboxUpdater = nullptr;

	timetableRunner->Stop();
	while (!LocoBaseStopAll())
	{
		Utils::Utils::SleepForSeconds(1);
	}
	// no loco uses the timetable any more
	delete timetableRunner;
	timetableRunner = nullptr;

	{
		std::lock_guard<std::mutex> lock(workerMutex);
		controlCheckerRun = false;
		debounceRun = false;
	}
	workerCondition.notify_all();
	controlCheckerThread.join();
	debounceThread.join();

	Booster(ControlTypeInternal, BoosterStateStop);

	run = false;
	{
		std::lock_guard<std::mutex> lock(initLocosMutex);
		initLocosRun = false;
	}
	initLocosCondition.notify_one();
	if (initLocosThread.joinable())
	{
		initLocosThread.join();
	}

	{
		// Stop all controls in parallel, each Stop() can take about one second (select/receive timeouts)
		std::lock_guard<std::mutex> guard(controlMutex);
		std::vector<std::thread> stopThreads;
		stopThreads.reserve(controls.size());
		for (std::pair<const ControlID,ControlInterface*>& control : controls)
		{
			ControlInterface* controlInterface = control.second;
			stopThreads.emplace_back([controlInterface] { controlInterface->Stop(); });
		}
		for (std::thread& stopThread : stopThreads)
		{
			stopThread.join();
		}
	}

	{
		std::lock_guard<std::mutex> guard(controlMutex);
		for (auto& control : controls)
		{
			ControlID controlID = control.first;
			if (controlID < ControlIdFirstHardware)
			{
				delete control.second;
				continue;
			}
			if (hardwareParams.count(controlID) != 1)
			{
				continue;
			}
			HardwareParams* params = hardwareParams.at(controlID);
			if (!params)
			{
				continue;
			}
			logger->Info(Languages::TextUnloadingControl, controlID, params->GetName());
			delete control.second;
			hardwareParams.erase(controlID);
			if (storage)
			{
				logger->Info(Languages::TextSaving, params->GetName());
				TransactionGuard guard(storage);
				storage->Save(*params);
			}
			delete params;
		}
	}

	{
		Storage::TransactionGuard guard(storage);
		DeleteAllMapEntries(multipleUnits, multipleUnitMutex);
		DeleteAllMapEntries(wagons, wagonMutex);
		DeleteAllMapEntries(locos, locoMutex);
		DeleteAllMapEntries(counters, counterMutex);
		DeleteAllMapEntries(profiles, profileMutex);
		DeleteAllMapEntries(timetables, timetableMutex);
		DeleteAllMapEntries(journeys, journeyMutex);
		DeleteAllMapEntries(macros, macroMutex);
		DeleteAllMapEntries(turntables, turntableMutex);
		DeleteAllMapEntries(routes, routeMutex);
		DeleteAllMapEntries(clusters, clusterMutex);
		DeleteAllMapEntries(switches, switchMutex);
		DeleteAllMapEntries(tracks, trackMutex);
		DeleteAllMapEntries(signals, signalMutex);
		DeleteAllMapEntries(feedbacks, feedbackMutex);
		DeleteAllMapEntries(accessories, accessoryMutex);
		DeleteAllMapEntries(texts, textMutex);
		DeleteAllMapEntries(layers, layerMutex);
	}

	if (!storage)
	{
		return;
	}

	delete storage;
	storage = nullptr;
}

bool Manager::FirmwareUpdateMode() const
{
	return Hardware::Protocols::MaerklinCANBridge::IsUpdateMode();
}

bool Manager::SetFirmwareUpdateMode(const bool on, string& result)
{
	if (on == FirmwareUpdateMode())
	{
		result = Languages::GetText(on ? Languages::TextFirmwareUpdateModeOn : Languages::TextFirmwareUpdateModeOff);
		return true;
	}
	if (on)
	{
		// stop everything while RailControl may still send
		LocoBaseStopAllImmediately(ControlTypeInternal);
		Booster(ControlTypeInternal, BoosterStateStop);
		Utils::Utils::SleepForMilliseconds(500);
		storage->SaveSetting("FirmwareUpdateMode", "1");
		Hardware::Protocols::MaerklinCANBridge::SetUpdateMode(true);
		logger->Info(Languages::TextFirmwareUpdateModeTurnedOn);
		FirmwareStatus(Languages::GetText(Languages::TextFirmwareUpdateModeTurnedOn));
		result = Languages::GetText(Languages::TextFirmwareUpdateModeOn);
		return true;
	}
	if (gleisboxUpdater && gleisboxUpdater->IsRunning())
	{
		result = Languages::GetText(Languages::TextFirmwareUpdateModeStillRunning);
		return false;
	}
	if (Utils::Utils::StringToBool(storage->GetSetting("FirmwareGleisboxIncomplete")))
	{
		// RailControl would start the application of the Gleisbox with incomplete firmware
		result = Languages::GetText(Languages::TextFirmwareUpdateModeIncomplete);
		return false;
	}
	Hardware::Protocols::MaerklinCANBridge::SetUpdateMode(false);
	storage->SaveSetting("FirmwareUpdateMode", "0");
	logger->Info(Languages::TextFirmwareUpdateModeTurnedOff);
	FirmwareStatus(Languages::GetText(Languages::TextFirmwareUpdateModeTurnedOff));
	result = Languages::GetText(Languages::TextFirmwareUpdateModeOff);
	return true;
}

bool Manager::FirmwareGleisboxCheck(const string& fileName, string& report)
{
	storage->SaveSetting("FirmwareGleisboxFile", fileName);
	return gleisboxUpdater && gleisboxUpdater->Check(fileName, report);
}

bool Manager::FirmwareGleisboxStart(const string& fileName, string& report)
{
	storage->SaveSetting("FirmwareGleisboxFile", fileName);
	return gleisboxUpdater && gleisboxUpdater->Start(fileName, report);
}

bool Manager::FirmwareUpdateRunning() const
{
	return gleisboxUpdater && gleisboxUpdater->IsRunning();
}

string Manager::FirmwareUpdateLastStatus() const
{
	return gleisboxUpdater ? gleisboxUpdater->LastStatus() : "";
}

string Manager::FirmwareGleisboxFile() const
{
	return storage ? storage->GetSetting("FirmwareGleisboxFile") : "";
}

void Manager::FirmwareStatus(const string& text)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->FirmwareStatus(text);
	}
}

void Manager::Info(const string& text)
{
	logger->Info(Languages::TextPlainMessage, text);
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->Info(text);
	}
}

void Manager::Warning(Languages::TextSelector textSelector)
{
	logger->Warning(textSelector);
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->Warning(textSelector);
	}
}

/***************************
* Booster                  *
***************************/

void Manager::Booster(const ControlType controlType, const BoosterState state)
{
	if (!run)
	{
		return;
	}
	if (state == BoosterStateGo && FirmwareUpdateMode())
	{
		// nothing is sent to the bus in update mode, the track stays off
		Warning(Languages::TextFirmwareUpdateModeOn);
		return;
	}
	boosterState = state;
	{
		std::lock_guard<std::mutex> guard(controlMutex);
		for (auto& control : controls)
		{
			control.second->Booster(controlType, state);
		}
	}

	if (boosterState != BoosterStateGo)
	{
		return;
	}

	// Init locos once again after the booster has been turned on for the first time
	{
		std::lock_guard<std::mutex> lock(initLocosMutex);
		if (initLocosDone)
		{
			return;
		}
		initLocosDone = true;
		initLocosRequested = true;
	}
	initLocosCondition.notify_one();
}

void Manager::RequestInitLocos()
{
	{
		std::lock_guard<std::mutex> lock(initLocosMutex);
		initLocosRequested = true;
	}
	initLocosCondition.notify_one();
}

void Manager::InitLocosWorker()
{
	while (true)
	{
		{
			std::unique_lock<std::mutex> lock(initLocosMutex);
			while ((!initLocosRequested) && (initLocosRun))
			{
				initLocosCondition.wait(lock);
			}
			if (!initLocosRun)
			{
				return;
			}
			initLocosRequested = false;
		}
		InitLocos();
	}
}

void Manager::InitLocos()
{
	if (GetStartupInitLocos() == StartupInitLocosNone)
	{
		return;
	}
	Utils::Utils::SleepForSeconds(1);
	map<string,LocoID> locoNames = LocoIdsByName();
	for (auto locoName : locoNames)
	{
		if (!run)
		{
			return;
		}

		ControlID controlID;
		LocoID locoID = locoName.second;
		LocoType locoType;
		Protocol protocol;
		Address address;
		Address serverAddress;
		std::string name;
		Speed speed;
		Orientation orientation;
		std::vector<DataModel::LocoFunctionEntry> functions;
		{
			const Loco* loco = GetLocoInternal(locoID);
			if (!loco)
			{
				continue;
			}
			controlID = loco->GetControlID();
			locoType = loco->GetLocoType();
			protocol = loco->GetProtocol();
			address = loco->GetAddress();
			serverAddress = loco->GetServerAddress();
			name = loco->GetName();
			speed = loco->GetSpeed();
			orientation = loco->GetOrientation();
			functions = loco->GetFunctionStates();
		}

		switch (GetStartupInitLocos())
		{
			case StartupInitLocosSpeed:
			{
				std::lock_guard<std::mutex> guard(controlMutex);
				for (auto& control : controls)
				{
					control.second->LocoBaseSpeed(ControlTypeInternal, controlID, locoID, locoType, protocol, address, serverAddress, name, speed);
					control.second->LocoBaseOrientation(ControlTypeInternal, controlID, locoID, locoType, protocol, address, serverAddress, name, orientation);
				}
				break;
			}

			case StartupInitLocosAll:
			{
				std::lock_guard<std::mutex> guard(controlMutex);
				for (auto& control : controls)
				{
					control.second->LocoBaseSpeedOrientationFunctionStates(controlID, locoID, locoType, protocol, address, serverAddress, name, speed, orientation, functions);
				}
				break;
			}

			case StartupInitLocosNone:
				break;
		}
		Utils::Utils::SleepForMilliseconds(10);
	}
}

/***************************
* Control                  *
***************************/

bool Manager::ControlSave(ControlID controlID,
	const HardwareType& hardwareType,
	const std::string& name,
	const std::string& arg1,
	const std::string& arg2,
	const std::string& arg3,
	const std::string& arg4,
	const std::string& arg5,
	string& result)
{
	if (controlID != ControlIdNone && controlID < ControlIdFirstHardware)
	{
		result = Languages::GetText(Languages::TextInvalidControlID);
		return false;
	}

	HardwareParams* params = GetHardware(controlID);
	bool newControl = false;
	if (!params)
	{
		params = CreateAndAddControl();
		newControl = true;
	}

	if (!params)
	{
		result = Languages::GetText(Languages::TextUnableToAddControl);
		return false;
	}

	// if we have a new object we have to update controlID
	controlID = params->GetControlID();

	params->SetName(CheckObjectName(hardwareParams, hardwareMutex, controlID, name.size() == 0 ? Languages::GetText(Languages::TextControl) : name));
	params->SetHardwareType(hardwareType);
	params->SetArg1(arg1);
	params->SetArg2(arg2);
	params->SetArg3(arg3);
	params->SetArg4(arg4);
	params->SetArg5(arg5);

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*params);
	}

	if (newControl)
	{
		std::lock_guard<std::mutex> Guard(controlMutex);
		ControlInterface* control = new HardwareHandler(params);
		if (!control)
		{
			return false;
		}
		controls[controlID] = control;
		return true;
	}

	ControlInterface* control = GetControl(controlID);
	if (!control)
	{
		return false;
	}

	control->ReInit(params);
	return true;
}

bool Manager::ControlDelete(ControlID controlID)
{
	{
		std::lock_guard<std::mutex> guard(hardwareMutex);
		if (controlID < ControlIdFirstHardware || hardwareParams.count(controlID) != 1)
		{
			return false;
		}

		HardwareParams* params = hardwareParams.at(controlID);
		if (!params)
		{
			return false;
		}
		hardwareParams.erase(controlID);
		delete params;
	}
	{
		std::lock_guard<std::mutex> guard(controlMutex);
		if (controls.count(controlID) != 1)
		{
			return false;
		}
		ControlInterface* control = controls.at(controlID);
		if (!control)
		{
			return false;
		}
		controls.erase(controlID);
		delete control;
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteHardwareParams(controlID);
	}
	return true;
}

HardwareParams* Manager::GetHardware(const ControlID controlID)
{
	std::lock_guard<std::mutex> guard(hardwareMutex);
	if (hardwareParams.count(controlID) != 1)
	{
		return nullptr;
	}
	return hardwareParams.at(controlID);
}

unsigned int Manager::ControlsOfHardwareType(const HardwareType hardwareType)
{
	std::lock_guard<std::mutex> guard(hardwareMutex);
	unsigned int counter = 0;
	for (auto& hardwareParam : hardwareParams)
	{
		if (hardwareParam.second->GetHardwareType() == hardwareType)
		{
			++counter;
		}
	}
	return counter;
}

bool Manager::ControlIsOfHardwareType(const ControlID controlID, const HardwareType hardwareType)
{
	std::lock_guard<std::mutex> guard(hardwareMutex);
	for (auto& hardwareParam : hardwareParams)
	{
		if (hardwareParam.second->GetControlID() != controlID)
		{
			continue;
		}
		return hardwareParam.second->GetHardwareType() == hardwareType;
	}
	return false;
}

ControlInterface* Manager::GetControl(const ControlID controlID) const
{
	std::lock_guard<std::mutex> guard(controlMutex);
	if (controls.count(controlID) != 1)
	{
		return nullptr;
	}
	return controls.at(controlID);
}

const std::string Manager::GetControlName(const ControlID controlID)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	if (controls.count(controlID) != 1)
	{
		return unknownControl;
	}
	ControlInterface* control = controls.at(controlID);
	return control->GetName();
}

const std::map<ControlID,std::string> Manager::ControlListNames(const Hardware::Capabilities capability) const
{
	std::map<ControlID,std::string> ret;
	std::lock_guard<std::mutex> guard(hardwareMutex);
	for (auto& hardware : hardwareParams)
	{
		std::lock_guard<std::mutex> guard2(controlMutex);
		if (controls.count(hardware.second->GetControlID()) != 1)
		{
			continue;
		}
		ControlInterface* c = controls.at(hardware.second->GetControlID());
		if (!c->CanHandle(capability))
		{
			continue;
		}
		ret[hardware.first] = hardware.second->GetName();
	}
	return ret;
}

const map<string,Hardware::HardwareParams*> Manager::ControlListByName() const
{
	map<string,Hardware::HardwareParams*> out;
	std::lock_guard<std::mutex> guard(hardwareMutex);
	for (auto& hardware : hardwareParams)
	{
		out[hardware.second->GetName()] = hardware.second;
	}
	return out;
}

const std::map<std::string, Protocol> Manager::ProtocolsOfControl(const AddressType type, const ControlID controlID) const
{
	std::map<std::string,Protocol> ret;
	{
		const ControlInterface* control = GetControl(controlID);
		if (!control || control->GetControlType() != ControlTypeHardware)
		{
			ret[ProtocolSymbols[ProtocolNone]] = ProtocolNone;
			return ret;
		}

		const HardwareHandler* hardware = static_cast<const HardwareHandler*>(control);
		if (hardware->GetControlID() != controlID)
		{
			ret[ProtocolSymbols[ProtocolNone]] = ProtocolNone;
			return ret;
		}

		std::vector<Protocol> protocols;
		if (type == AddressTypeLoco)
		{
			hardware->LocoProtocols(protocols);
		}
		else
		{
			hardware->AccessoryProtocols(protocols);
		}
		for (auto protocol : protocols)
		{
			ret[ProtocolSymbols[protocol]] = protocol;
		}
	}
	return ret;
}

/***************************
* Loco                     *
***************************/

string Manager::GetLocoList() const
{
	string out;
	std::lock_guard<std::mutex> guard(locoMutex);
	for (auto& l : locos)
	{
		Loco* loco = l.second;
		out += to_string(loco->GetID()) + ";";
		out += to_string(loco->GetSpeed()) + ";";
		out += to_string(loco->GetOrientation()) + ";";
		out += to_string(loco->GetTrackId()) + ";";
		out += loco->GetName() + "\n";
	}
	return out;
}

size_t Manager::NumberOfLocos() const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	return locos.size();
}

const LocoConfig Manager::GetLoco(const LocoID locoID) const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	const Loco* loco = GetLocoInternal(locoID);
	if (!loco)
	{
		return LocoConfig(LocoTypeNone);
	}
	return LocoConfig(*loco);
}

const LocoConfig Manager::GetLocoByName(const string& name) const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	for (const auto& l : locos)
	{
		const Loco* loco = l.second;
		if (loco->GetName() == name)
		{
			return LocoConfig(*loco);
		}
	}
	return LocoConfig(LocoTypeNone);
}

LocoConfig Manager::GetLocoByMfxUid(const uint32_t mfxUid) const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	for (const auto& entry : locos)
	{
		const Loco* loco = entry.second;
		if (loco->GetMfxUid() == mfxUid)
		{
			return LocoConfig(*loco);
		}
	}
	return LocoConfig(LocoTypeNone);
}

DataModel::ObjectIdentifier Manager::GetLocoByDccAddress(const Address address) const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	const Loco* locoWithoutProtocol = nullptr;
	for (const auto& entry : locos)
	{
		const Loco* loco = entry.second;
		if (loco->GetAddress() != address)
		{
			continue;
		}

		switch (loco->GetProtocol())
		{
			case ProtocolDCC:
			case ProtocolDCC14:
			case ProtocolDCC28:
			case ProtocolDCC128:
				return DataModel::ObjectIdentifier(ObjectTypeLoco, loco->GetID());

			case ProtocolNone:
				// e.g. Intellibox: the control decides the protocol, LISSY reports the loco address
				if (!locoWithoutProtocol)
				{
					locoWithoutProtocol = loco;
				}
				continue;

			default:
				continue;
		}
	}
	if (locoWithoutProtocol)
	{
		return DataModel::ObjectIdentifier(ObjectTypeLoco, locoWithoutProtocol->GetID());
	}
	return DataModel::ObjectIdentifier();
}

Address Manager::GetFreeMfxSid()
{
	++lastMfxSid;
	if (storage)
	{
		TransactionGuard storageGuard(storage);
		storage->SaveSetting("LastMfxSid", to_string(lastMfxSid));
	}
	return lastMfxSid;;
}

string Manager::GetLocoImage(const LocoID locoID) const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	const Loco* loco = GetLocoInternal(locoID);
	if (!loco)
	{
		return string();
	}
	return loco->GetImage();
}

string Manager::GetMultipleUnitImage(const MultipleUnitID multipleUnitID) const
{
	vector<LocoID> locoIDs;
	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		const MultipleUnit* multipleUnit = GetMultipleUnitInternal(multipleUnitID);
		if (!multipleUnit)
		{
			return string();
		}
		if (!multipleUnit->GetImage().empty())
		{
			return multipleUnit->GetImage();
		}
		locoIDs = multipleUnit->GetSlaveIDs();
	}
	for (auto locoID : locoIDs)
	{
		const string image = GetLocoImage(locoID);
		if (!image.empty())
		{
			return image;
		}
	}
	return string();
}

const string& Manager::GetLocoName(const LocoID locoID) const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	const Loco* loco = GetLocoInternal(locoID);
	if (!loco)
	{
		return unknownLoco;
	}
	return loco->GetName();
}

Loco* Manager::GetLocoInternal(const LocoID locoID) const
{
	if (locos.count(locoID) != 1)
	{
		return nullptr;
	}
	return locos.at(locoID);
}

const LocoConfig Manager::GetLocoOfConfigByMatchKey(const ControlID controlId, const string& matchKey) const
{
	ControlInterface* control = GetControl(controlId);
	if (!control)
	{
		return LocoConfig(LocoTypeNone);
	}
	return control->GetLocoByMatchKey(matchKey);
}

Loco* Manager::GetLocoByMatchKey(const ControlID controlId, const string& matchKey) const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	for (auto& l : locos)
	{
		Loco* loco = l.second;
		if (loco->GetControlID() == controlId && loco->GetMatchKey().compare(matchKey) == 0)
		{
			return loco;
		}
	}
	return nullptr;
}

std::string Manager::GetLocoNameUsingAddress(const ControlID controlID,
	const Protocol protocol,
	const Address address,
	const LocoID exclude) const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	for (const std::pair<const LocoID,Loco*>& l : locos)
	{
		if (l.first == exclude)
		{
			continue;
		}
		const Loco* loco = l.second;
		if ((loco->GetControlID() == controlID) && (loco->GetProtocol() == protocol) && (loco->GetAddress() == address))
		{
			return loco->GetName();
		}
	}
	return std::string();
}

void Manager::LocoRemoveMatchKey(const LocoID locoId)
{
	std::lock_guard<std::mutex> guard(locoMutex);
	Loco* loco = GetLocoInternal(locoId);
	if (!loco)
	{
		return;
	}
	loco->ClearMatchKey();
}

void Manager::LocoReplaceMatchKey(const LocoID locoId, const std::string& newMatchKey)
{
	std::lock_guard<std::mutex> guard(locoMutex);
	Loco* loco = GetLocoInternal(locoId);
	if (!loco)
	{
		return;
	}
	loco->SetMatchKey(newMatchKey);
}

const map<string,LocoConfig> Manager::GetUnmatchedLocosOfControl(const ControlID controlId,
	const std::string& matchKey) const
{
	ControlInterface* control = GetControl(controlId);
	map<string,LocoConfig> out;
	if (!control || !control->CanHandle(Hardware::CapabilityLocoDatabase))
	{
		return out;
	}
	out = control->GetUnmatchedLocos(matchKey);
	out.emplace("", LocoTypeNone);
	return out;
}

Loco* Manager::GetLocoInternal(const ControlID controlID, const Protocol protocol, const Address address) const
{
	for (auto& l : locos)
	{
		Loco* loco = l.second;
		if (loco->GetControlID() == controlID
			&& loco->GetProtocol() == protocol
			&& loco->GetAddress() == address)
		{
			return loco;
		}
	}
	return nullptr;
}

LocoBase* Manager::GetLocoBaseInternal(const DataModel::ObjectIdentifier& locoBaseIdentifier) const
{
	// FIXME: this method should be removed
	return locoBaseIdentifier.GetObjectType() == ObjectTypeLoco
		? static_cast<DataModel::LocoBase*>(GetLocoInternal(locoBaseIdentifier.GetObjectID()))
		: static_cast<DataModel::LocoBase*>(GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID()));
}

const map<string,LocoID> Manager::LocoBaseListFree() const
{
	map<string,LocoID> out;
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		for (auto& l : locos)
		{
			Loco* loco = l.second;
			if (!loco->IsInUse())
			{
				out[loco->GetName()] = loco->GetID();
			}
		}
	}
	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		for (auto& m : multipleUnits)
		{
			MultipleUnit* multipleUnit = m.second;
			if (!multipleUnit->IsInUse())
			{
				out[multipleUnit->GetName()] = multipleUnit->GetID() + MultipleUnitIdPrefix;
			}
		}
	}
	return out;
}

const map<string,DataModel::LocoConfig> Manager::LocoConfigsByName() const
{
	map<string,DataModel::LocoConfig> out;
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		for (auto& l : locos)
		{
			Loco* loco = l.second;
			out.emplace(loco->GetName(), *loco);
		}
	}
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->AddUnmatchedLocos(out);
	}

	return out;
}

const map<string,LocoID> Manager::LocoIdsByName() const
{
	map<string,LocoID> out;
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		for (auto& l : locos)
		{
			Loco* loco = l.second;
			out.emplace(loco->GetName(), loco->GetID());
		}
	}
	return out;
}

const vector<std::pair<MfxUid,Address>> Manager::LocoMfxUidsSids(const ControlID controlID) const
{
	vector<std::pair<MfxUid,Address>> out;
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		for (const std::pair<const LocoID,DataModel::Loco*>& l : locos)
		{
			Loco* loco = l.second;
			if ((loco->GetProtocol() == ProtocolMFX)
				&& (loco->GetAddress() != AddressNone)
				&& (loco->GetControlID() == controlID))
			{
				out.emplace_back(loco->GetMfxUid(), loco->GetAddress());
			}
		}
	}
	return out;
}

bool Manager::LocoSave(const DataModel::LocoConfig& locoConfig, string& result)
{
	if ((!CheckControlLocoProtocolAddress(locoConfig.GetControlID(), locoConfig.GetProtocol(), locoConfig.GetAddress(), result)))
	{
		return false;
	}

	LocoID locoID = locoConfig.GetLocoID();
	const string& name = locoConfig.GetName();
	const string newName = CheckObjectName(multipleUnits, multipleUnitMutex, MultipleUnitNone, CheckObjectName(locos, locoMutex, locoID, name.empty() ? Languages::GetText(Languages::TextLoco) : name));

	{
		std::lock_guard<std::mutex> guard(locoMutex);
		Loco* loco = GetLocoInternal(locoID);
		if (!loco)
		{
			loco = CreateAndAddObject(locos);
		}

		if (!loco)
		{
			result = Languages::GetText(Languages::TextUnableToAddLoco);
			return false;
		}

		// if we have a new object we have to update locoID
		locoID = loco->GetID();

		loco->SetName(newName);
		loco->SetControlID(locoConfig.GetControlID());
		loco->SetMatchKey(locoConfig.GetMatchKey());
		loco->SetProtocol(locoConfig.GetProtocol());
		loco->SetAddress(locoConfig.GetAddress());
		if ((locoConfig.GetMfxUid() != 0))
		{
			loco->SetMfxUid(locoConfig.GetMfxUid());
		}
		loco->SetServerAddress(locoConfig.GetServerAddress());
		loco->SetLength(locoConfig.GetLength());
		loco->SetPushpull(locoConfig.GetPushpull());
		loco->SetMaxSpeed(locoConfig.GetMaxSpeed());
		loco->SetTravelSpeed(locoConfig.GetTravelSpeed());
		loco->SetReducedSpeed(locoConfig.GetReducedSpeed());
		loco->SetCreepingSpeed(locoConfig.GetCreepingSpeed());
		loco->SetPropulsion(locoConfig.GetPropulsion());
		loco->SetTrainType(locoConfig.GetTrainType());
		if ((!locoConfig.GetImage().empty()))
		{
			loco->SetImage(locoConfig.GetImage());
		}
		if ((!locoConfig.GetCs2Image().empty()))
		{
			loco->SetCs2Image(locoConfig.GetCs2Image());
		}
		loco->ConfigureFunctions(locoConfig.GetFunctionStates());

		// save in db
		LocoSave(loco);
	}

	std::lock_guard<std::mutex> guard(controlMutex);
	for (const std::pair<const ControlID,ControlInterface*>& control : controls)
	{
		control.second->LocoSettings(locoID, name, locoConfig.GetMatchKey());
	}
	return true;
}

// true if both names contain the same number with at least two digits, e.g. "S. 81" and "81.232 SNCB"
static bool HaveCommonNumber(const string& name1, const string& name2)
{
	auto numbers = [](const string& name)
	{
		std::set<string> out;
		string number;
		for (const char c : name + " ")
		{
			if (c >= '0' && c <= '9')
			{
				number += c;
				continue;
			}
			if (number.size() >= 2)
			{
				out.insert(number);
			}
			number.clear();
		}
		return out;
	};
	const std::set<string> numbers1 = numbers(name1);
	for (const string& number : numbers(name2))
	{
		if (numbers1.count(number))
		{
			return true;
		}
	}
	return false;
}

void Manager::LocoSyncWithControl(const ControlID controlId,
	const std::vector<std::string>& listNames,
	const std::vector<Hardware::LocoCacheEntry>& received)
{
	if (listNames.empty())
	{
		// an empty list is more likely a failed read than an empty MS2
		return;
	}
	const std::set<std::string> inList(listNames.begin(), listNames.end());

	struct Orphan
	{
		LocoID locoId;
		std::string name;
		uint32_t mfxUid;
		Protocol protocol;
		Address address;
	};
	std::vector<Orphan> orphans; // locos whose hardware entry is gone
	std::map<std::string,LocoID> unkeyed; // locos of this control without match key, by name
	std::set<std::string> linked; // match keys that already have a loco
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		for (auto& entry : locos)
		{
			Loco* loco = entry.second;
			if (loco->GetControlID() != controlId)
			{
				continue;
			}
			const std::string& matchKey = loco->GetMatchKey();
			if (matchKey.empty())
			{
				unkeyed[loco->GetName()] = loco->GetID();
				continue;
			}
			if (inList.count(matchKey) == 0)
			{
				orphans.push_back(Orphan{loco->GetID(), loco->GetName(), loco->GetMfxUid(), loco->GetProtocol(), loco->GetAddress()});
				continue;
			}
			linked.insert(matchKey);
			// the loco cache has already copied the hardware data into the loco, keep it
			LocoSave(loco);
		}
	}

	// takes over the hardware data into an existing loco and keeps its other settings
	auto takeOver = [this](const LocoID locoId, const Hardware::LocoCacheEntry& entry) -> bool
	{
		LocoConfig config = GetLoco(locoId);
		if (config.GetLocoID() != locoId)
		{
			return false;
		}
		config.SetName(entry.GetName());
		config.SetMatchKey(entry.GetMatchKey());
		config.SetProtocol(entry.GetProtocol());
		config.SetAddress(entry.GetAddress());
		config.SetMfxUid(entry.GetMfxUid());
		config.SetFunctionStates(entry.GetFunctionStates());
		std::string result;
		if (!LocoSave(config, result))
		{
			logger->Warning(Languages::TextPlainMessage, result);
			return false;
		}
		return true;
	};

	unsigned int created = 0;
	unsigned int renamed = 0;
	std::vector<const Hardware::LocoCacheEntry*> unknown;
	for (const Hardware::LocoCacheEntry& entry : received)
	{
		const std::string& matchKey = entry.GetMatchKey();
		if (matchKey.empty()
			|| (entry.GetType() != LocoTypeLoco)
			|| (entry.GetProtocol() == ProtocolNone)
			|| (linked.count(matchKey) == 1)
			|| (inList.count(matchKey) == 0))
		{
			continue;
		}

		// same decoder: the mfx UID does not change with name or address
		if (entry.GetMfxUid() != 0)
		{
			auto orphan = std::find_if(orphans.begin(), orphans.end(),
				[&entry](const Orphan& o) { return o.mfxUid == entry.GetMfxUid(); });
			if (orphan != orphans.end())
			{
				if (takeOver(orphan->locoId, entry))
				{
					logger->Info(Languages::TextMs2LocoRenamed, orphan->name, entry.GetName(),
						Utils::Utils::ProtocolToString(entry.GetProtocol()), entry.GetAddress());
					++renamed;
					linked.insert(matchKey);
				}
				orphans.erase(orphan);
				continue;
			}
		}

		// a loco created in RailControl with the same name but without link to the hardware
		auto sameName = unkeyed.find(entry.GetName());
		if (sameName != unkeyed.end())
		{
			if (takeOver(sameName->second, entry))
			{
				linked.insert(matchKey);
			}
			unkeyed.erase(sameName);
			continue;
		}

		unknown.push_back(&entry);
	}

	// two different mfx UIDs are two different decoders, whatever name and address say
	auto differentDecoder = [](const Hardware::LocoCacheEntry& entry, const Orphan& orphan)
	{
		return (entry.GetMfxUid() != 0) && (orphan.mfxUid != 0) && (entry.GetMfxUid() != orphan.mfxUid);
	};

	// same protocol and address with another name: the loco was renamed
	for (auto iterator = unknown.begin(); iterator != unknown.end();)
	{
		const Hardware::LocoCacheEntry& entry = **iterator;
		auto sameAddress = [&entry, &differentDecoder](const Orphan& o)
		{
			return (o.protocol == entry.GetProtocol()) && (o.address == entry.GetAddress()) && !differentDecoder(entry, o);
		};
		auto orphan = std::find_if(orphans.begin(), orphans.end(), sameAddress);
		if ((orphan == orphans.end())
			|| (std::count_if(orphans.begin(), orphans.end(), sameAddress) != 1)
			|| !takeOver(orphan->locoId, entry))
		{
			++iterator;
			continue;
		}
		logger->Info(Languages::TextMs2LocoRenamed, orphan->name, entry.GetName(),
			Utils::Utils::ProtocolToString(entry.GetProtocol()), entry.GetAddress());
		++renamed;
		linked.insert(entry.GetMatchKey());
		orphans.erase(orphan);
		iterator = unknown.erase(iterator);
	}

	// Exactly one loco gone and exactly one new: the loco was registered again with another protocol or address,
	// but only if the names have a number in common. Otherwise it is another loco that must not get the settings.
	// Without the data of all locos in the list it is not sure that there is only one new loco.
	std::set<std::string> receivedKeys;
	for (const Hardware::LocoCacheEntry& entry : received)
	{
		receivedKeys.insert(entry.GetMatchKey());
	}
	const bool allReceived = std::all_of(inList.begin(), inList.end(),
		[&linked, &receivedKeys](const std::string& name) { return linked.count(name) || receivedKeys.count(name); });
	if (allReceived && (unknown.size() == 1) && (orphans.size() == 1))
	{
		const Hardware::LocoCacheEntry& entry = *unknown.front();
		const Orphan& orphan = orphans.front();
		if (!differentDecoder(entry, orphan)
			&& HaveCommonNumber(orphan.name, entry.GetName())
			&& takeOver(orphan.locoId, entry))
		{
			logger->Info(Languages::TextMs2LocoRenamed, orphan.name, entry.GetName(),
				Utils::Utils::ProtocolToString(entry.GetProtocol()), entry.GetAddress());
			++renamed;
			unknown.clear();
			orphans.clear();
		}
	}

	for (const Hardware::LocoCacheEntry* entry : unknown)
	{
		LocoConfig config(*entry);
		config.SetLocoID(LocoNone);
		config.SetMaxSpeed(MaxSpeed);
		config.SetTravelSpeed(DefaultTravelSpeed);
		config.SetReducedSpeed(DefaultReducedSpeed);
		config.SetCreepingSpeed(DefaultCreepingSpeed);
		config.SetPropulsion(PropulsionOther);
		config.SetTrainType(TrainTypeOther);
		std::string result;
		if (!LocoSave(config, result))
		{
			logger->Warning(Languages::TextPlainMessage, result);
			continue;
		}
		logger->Info(Languages::TextMs2LocoCreated, entry->GetName(),
			Utils::Utils::ProtocolToString(entry->GetProtocol()), entry->GetAddress());
		++created;
	}

	for (const Orphan& orphan : orphans)
	{
		logger->Warning(Languages::TextMs2LocoMissing, orphan.name);
	}
	Info(Logger::Logger::Format(Languages::GetText(Languages::TextMs2LocoSyncDone), listNames.size(), created, renamed));
}

unsigned int Manager::ReloadLocoDatabases()
{
	unsigned int started = 0;
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		if (control.second->ReloadLocoDatabase())
		{
			++started;
		}
	}
	return started;
}

bool Manager::LocoDelete(const LocoID locoID, string& result)
{
	if (IsUsedByTimetable(ObjectIdentifier(ObjectTypeLoco, locoID), result))
	{
		return false;
	}

	Loco* loco = nullptr;
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		if (locoID == LocoNone || locos.count(locoID) != 1)
		{
			result = Languages::GetText(Languages::TextLocoDoesNotExist);
			return false;
		}

		loco = locos.at(locoID);
		if (!loco)
		{
			result = Languages::GetText(Languages::TextLocoDoesNotExist);
			return false;
		}

		if (loco->IsInUse())
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextLocoIsInUse), loco->GetName());
			return false;
		}

		locos.erase(locoID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteLoco(locoID);
	}
	const string& name = loco->GetName();
	const string& matchKey = loco->GetMatchKey();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->LocoDelete(locoID, name, matchKey);
	}
	delete loco;
	return true;
}

bool Manager::LocoProtocolAddress(const LocoID locoID, ControlID& controlID, Protocol& protocol, Address& address) const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	if (locos.count(locoID) != 1)
	{
		controlID = 0;
		protocol = ProtocolNone;
		address = 0;
		return false;
	}
	Loco* loco = locos.at(locoID);
	if (!loco)
	{
		return false;
	}
	controlID = loco->GetControlID();
	protocol = loco->GetProtocol();
	address = loco->GetAddress();
	return true;
}

void Manager::LocoSpeed(const ControlType controlType,
	const ControlID controlID,
	const Protocol protocol,
	const Address address,
	const Speed speed)
{
	LocoID locoID;
	LocoType locoType;
	Address serverAddress;
	std::string name;
	Speed newSpeed;
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		DataModel::Loco* loco = GetLocoInternal(controlID, protocol, address);
		if (!loco)
		{
			return;
		}

		const bool change = LocoBaseSpeedInternal(loco, speed);
		if (!change)
		{
			return;
		}

		locoID = loco->GetID();
		locoType = loco->GetLocoType();
		serverAddress = loco->GetServerAddress();
		name = loco->GetName();
		newSpeed = loco->GetSpeed();
	}
	LocoBasePublishSpeed(controlType, controlID, locoID, locoType, protocol, address, serverAddress, name, newSpeed);
}

Speed Manager::LocoSpeed(const LocoID locoID) const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	const Loco* loco = GetLocoInternal(locoID);
	if (!loco)
	{
		return MinSpeed;
	}
	return loco->GetSpeed();
}

void Manager::LocoOrientation(const ControlType controlType,
	const ControlID controlID,
	const Protocol protocol,
	const Address address,
	const Orientation orientation)
{
	LocoID locoID;
	LocoType locoType;
	Address serverAddress;
	std::string name;
	Orientation newOrientation;
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		DataModel::Loco* loco = GetLocoInternal(controlID, protocol, address);
		if (!loco)
		{
			return;
		}
		const bool change = LocoBaseOrientation(loco, orientation);
		if (!change)
		{
			return;
		}
		locoID = loco->GetID();
		locoType = loco->GetLocoType();
		serverAddress = loco->GetServerAddress();
		name = loco->GetName();
		newOrientation = loco->GetOrientation();
	}
	LocoBasePublishOrientation(controlType, controlID, locoID, locoType, protocol, address, serverAddress, name, newOrientation);
	return;
}

void Manager::LocoFunctionState(const ControlType controlType,
	const ControlID controlID,
	const Protocol protocol,
	const Address address,
	const LocoFunctionNr function,
	const DataModel::LocoFunctionState state)
{
	LocoID locoID;
	LocoType locoType;
	Address serverAddress;
	std::string name;
	DataModel::LocoFunctionState newState;
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		DataModel::Loco* loco = GetLocoInternal(controlID, protocol, address);
		if (!loco)
		{
			return;
		}
		const bool change = LocoBaseFunctionState(loco, function, state);
		if (!change)
		{
			return;
		}
		locoID = loco->GetID();
		locoType = loco->GetLocoType();
		serverAddress = loco->GetServerAddress();
		name = loco->GetName();
		newState = loco->GetFunctionState(function);
	}
	LocoBasePublishFunctionState(controlType, controlID, locoID, locoType, protocol, address, serverAddress, name, function, newState);
	return;
}

/***************************
* MultipleUnit             *
***************************/

const LocoConfig Manager::GetMultipleUnit(const MultipleUnitID multipleUnitID) const
{
	std::lock_guard<std::mutex> guard(multipleUnitMutex);
	MultipleUnit* multipleUnit = GetMultipleUnitInternal(multipleUnitID);
	if (!multipleUnit)
	{
		return LocoConfig(LocoTypeMultipleUnit);
	}
	return LocoConfig(*multipleUnit);
}

const string& Manager::GetMultipleUnitName(const MultipleUnitID multipleUnitID) const
{
	std::lock_guard<std::mutex> guard(locoMutex);
	MultipleUnit* multipleUnit = GetMultipleUnitInternal(multipleUnitID);
	if (!multipleUnit)
	{
		return unknownMultipleUnit;
	}
	return multipleUnit->GetName();
}

MultipleUnit* Manager::GetMultipleUnitInternal(const MultipleUnitID multipleUnitID) const
{
	if (multipleUnits.count(multipleUnitID) != 1)
	{
		return nullptr;
	}
	return multipleUnits.at(multipleUnitID);
}

const LocoConfig Manager::GetMultipleUnitOfConfigByMatchKey(const ControlID controlId, const string& matchKey) const
{
	ControlInterface* control = GetControl(controlId);
	if (!control)
	{
		return LocoConfig(LocoTypeMultipleUnit);
	}
	return control->GetMultipleUnitByMatchKey(matchKey);
}

const map<string,DataModel::LocoConfig> Manager::MultipleUnitConfigByName() const
{
	map<string,DataModel::LocoConfig> out;
	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		for (auto& multipleUnit : multipleUnits)
		{
			out.emplace(multipleUnit.second->GetName(), *(multipleUnit.second));
		}
	}
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->AddUnmatchedMultipleUnits(out);
	}

	return out;
}

bool Manager::MultipleUnitSave(MultipleUnitID multipleUnitID,
	const string& name,
	const ControlID controlID,
	const std::string& matchKey,
	const Address address,
	const Address serverAddress,
	const Length length,
	const bool pushpull,
	const Speed maxSpeed,
	const Speed travelSpeed,
	const Speed reducedSpeed,
	const Speed creepingSpeed,
	const TrainType type,
	const std::vector<DataModel::LocoFunctionEntry>& locoFunctions,
	const std::vector<DataModel::Relation*>& slaves,
	const std::vector<DataModel::Relation*>& wagonRelations,
	string& result)
{
	if (!CheckControlMultipleUnitProtocolAddress(controlID, address, result))
	{
		return false;
	}

	// a train (with wagons) gets its length and train type from its vehicles
	Length trainLength = length;
	TrainType trainType = type;
	if (wagonRelations.size() > 0)
	{
		TrainOfVehicles(slaves, wagonRelations, trainLength, trainType);
	}

	const string newName = CheckObjectName(locos, locoMutex, LocoNone, CheckObjectName(multipleUnits, multipleUnitMutex, multipleUnitID, name.size() == 0 ? Languages::GetText(Languages::TextMultipleUnit) : name));

	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		MultipleUnit* multipleUnit = GetMultipleUnitInternal(multipleUnitID);
		if (!multipleUnit)
		{
			multipleUnit = CreateAndAddObject(multipleUnits);
		}

		if (!multipleUnit)
		{
			result = Languages::GetText(Languages::TextUnableToAddMultipleUnit);
			return false;
		}

		// if we have a new object we have to update multipleUnitID
		if (multipleUnitID == MultipleUnitNone)
		{
			multipleUnitID = multipleUnit->GetID();
			for (auto slave : slaves)
			{
				slave->ObjectID1(multipleUnitID);
			}
			for (auto wagon : wagonRelations)
			{
				wagon->ObjectID1(multipleUnitID);
			}
		}

		multipleUnit->SetName(newName);
		multipleUnit->SetControlID(controlID);
		multipleUnit->SetMatchKey(matchKey);
		multipleUnit->SetProtocol(ProtocolNone);
		multipleUnit->SetAddress(address);
		multipleUnit->SetServerAddress(serverAddress);
		multipleUnit->SetLength(trainLength);
		multipleUnit->SetPushpull(pushpull);
		multipleUnit->SetMaxSpeed(maxSpeed);
		multipleUnit->SetTravelSpeed(travelSpeed);
		multipleUnit->SetReducedSpeed(reducedSpeed);
		multipleUnit->SetCreepingSpeed(creepingSpeed);
		multipleUnit->SetTrainType(trainType);
		multipleUnit->ConfigureFunctions(locoFunctions);
		multipleUnit->AssignSlaves(slaves);
		multipleUnit->AssignWagons(wagonRelations);

		// save in db
		MultipleUnitSave(multipleUnit);
	}

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->MultipleUnitSettings(multipleUnitID, name, matchKey);
	}
	return true;
}

const vector<WagonID> Manager::MultipleUnitWagonIDs(const MultipleUnitID multipleUnitID) const
{
	std::lock_guard<std::mutex> guard(multipleUnitMutex);
	const MultipleUnit* multipleUnit = GetMultipleUnitInternal(multipleUnitID);
	if (!multipleUnit)
	{
		return vector<WagonID>();
	}
	return multipleUnit->GetWagonIDs();
}

void Manager::TrainOfVehicles(const vector<Relation*>& slaves,
	const vector<Relation*>& wagonRelations,
	Length& length,
	TrainType& trainType) const
{
	Length sum = 0;
	for (auto slave : slaves)
	{
		const LocoConfig loco = GetLoco(slave->ObjectID2());
		sum += loco.GetLength();
	}
	TrainType firstType = TrainTypeUnknown;
	bool passenger = false;
	bool cargo = false;
	{
		std::lock_guard<std::mutex> guard(wagonMutex);
		for (auto wagonRelation : wagonRelations)
		{
			const WagonID wagonID = wagonRelation->ObjectID2();
			if (wagons.count(wagonID) != 1)
			{
				continue;
			}
			const Wagon* wagon = wagons.at(wagonID);
			sum += wagon->GetLength();
			const TrainType wagonType = wagon->GetTrainType();
			if (wagonType == TrainTypeUnknown)
			{
				continue;
			}
			if (firstType == TrainTypeUnknown)
			{
				firstType = wagonType;
			}
			if (wagonType & TrainTypePassenger)
			{
				passenger = true;
			}
			else if (wagonType & TrainTypeCargo)
			{
				cargo = true;
			}
		}
	}
	if (sum > 0)
	{
		length = sum;
	}
	if (passenger && cargo)
	{
		trainType = TrainTypePassengerWithCargo;
	}
	else if (firstType != TrainTypeUnknown)
	{
		trainType = firstType;
	}
}

bool Manager::MultipleUnitDelete(const MultipleUnitID multipleUnitID, string& result)
{
	if (IsUsedByTimetable(ObjectIdentifier(ObjectTypeMultipleUnit, multipleUnitID), result))
	{
		return false;
	}

	MultipleUnit* multipleUnit = nullptr;
	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		if (multipleUnitID == MultipleUnitNone || multipleUnits.count(multipleUnitID) != 1)
		{
			result = Languages::GetText(Languages::TextMultipleUnitDoesNotExist);
			return false;
		}

		multipleUnit = multipleUnits.at(multipleUnitID);
		if (!multipleUnit)
		{
			result = Languages::GetText(Languages::TextMultipleUnitDoesNotExist);
			return false;
		}

		if (multipleUnit->IsInUse())
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextMultipleUnitIsInUse), multipleUnit->GetName());
			return false;
		}

		multipleUnits.erase(multipleUnitID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteMultipleUnit(multipleUnitID);
	}
	const string& name = multipleUnit->GetName();
	const string& matchKey = multipleUnit->GetMatchKey();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->MultipleUnitDelete(multipleUnitID, name, matchKey);
	}
	delete multipleUnit;
	return true;
}

/***************************
* Loco Base                *
***************************/

const LocoConfig Manager::GetLocoBase(const ObjectIdentifier& locoBaseIdentifier) const
{
	const ObjectType type = locoBaseIdentifier.GetObjectType();
	std::mutex& mutex = (type == ObjectTypeLoco ? locoMutex : multipleUnitMutex);
	{
		LocoBase* locoBase = nullptr;
		std::lock_guard<std::mutex> guard(mutex);
		if (type == ObjectTypeLoco)
		{
			locoBase = GetLocoInternal(locoBaseIdentifier.GetObjectID());
		}
		else
		{
			locoBase = GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID());
		}

		if (!locoBase)
		{
			return LocoConfig(LocoTypeNone);
		}

		return LocoConfig(*locoBase);
	}
}

bool Manager::LocoBaseSpeed(const ControlType controlType,
	const ObjectIdentifier& locoBaseIdentifier,
	const Speed speed)
{
	const ObjectType type = locoBaseIdentifier.GetObjectType();
	std::mutex& mutex = (type == ObjectTypeLoco ? locoMutex : multipleUnitMutex);

	ControlID controlID;
	LocoID locoID;
	LocoType locoType;
	Protocol protocol;
	Address address;
	Address serverAddress;
	std::string name;
	Speed newSpeed;
	{
		LocoBase* locoBase = nullptr;
		std::lock_guard<std::mutex> guard(mutex);
		if (type == ObjectTypeLoco)
		{
			locoBase = GetLocoInternal(locoBaseIdentifier.GetObjectID());
		}
		else
		{
			locoBase = GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID());
		}

		if (!locoBase)
		{
			return false;
		}

		const bool change = LocoBaseSpeedInternal(locoBase, speed);
		// A stop is always sent, the loco may still drive with a speed that RailControl does not know
		if (!change && (speed != MinSpeed))
		{
			return true;
		}

		controlID = locoBase->GetControlID();
		locoID = locoBase->GetID();
		locoType = locoBase->GetLocoType();
		protocol = locoBase->GetProtocol();
		address = locoBase->GetAddress();
		serverAddress = locoBase->GetServerAddress();
		name = locoBase->GetName();
		newSpeed = locoBase->GetSpeed();
	}
	LocoBasePublishSpeed(controlType, controlID, locoID, locoType, protocol, address, serverAddress, name, newSpeed);
	return true;
}

bool Manager::LocoBaseSpeedInternal(LocoBase* locoBase,
	const Speed speed)
{
	const Speed newSpeed = std::min(MaxSpeed, speed);
	const string& locoName = locoBase->GetName();
	const Speed oldSpeed = locoBase->GetSpeed();
	if (oldSpeed == newSpeed)
	{
		// This is needed because WebClient can overflow with identical updates
		return false;
	}
	logger->Info(Languages::TextLocoSpeedIs, locoName, newSpeed);
	locoBase->SetSpeed(newSpeed);
	return true;
}

void Manager::LocoBasePublishSpeed(const ControlType controlType,
	const ControlID controlID,
	const LocoID locoID,
	const LocoType locoType,
	const Protocol protocol,
	const Address address,
	const Address serverAddress,
	const string& name,
	const Speed speed)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->LocoBaseSpeed(controlType, controlID, locoID, locoType, protocol, address, serverAddress, name, speed);
	}
}

bool Manager::LocoBaseOrientation(const ControlType controlType,
	const DataModel::ObjectIdentifier& locoBaseIdentifier,
	const Orientation orientation)
{
	const ObjectType type = locoBaseIdentifier.GetObjectType();
	std::mutex& mutex = (type == ObjectTypeLoco ? locoMutex : multipleUnitMutex);
	ControlID controlID;
	LocoID locoID;
	LocoType locoType;
	Protocol protocol;
	Address address;
	Address serverAddress;
	std::string name;
	Orientation newOrientation;
	{
		LocoBase* locoBase = nullptr;
		std::lock_guard<std::mutex> guard(mutex);
		if (type == ObjectTypeLoco)
		{
			locoBase = GetLocoInternal(locoBaseIdentifier.GetObjectID());
		}
		else
		{
			locoBase = GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID());
		}

		if (!locoBase)
		{
			return false;
		}

		const bool change = LocoBaseOrientation(locoBase, orientation);
		if (!change)
		{
			return true;
		}

		controlID = locoBase->GetControlID();
		locoID = locoBase->GetID();
		locoType = locoBase->GetLocoType();
		protocol = locoBase->GetProtocol();
		address = locoBase->GetAddress();
		serverAddress = locoBase->GetServerAddress();
		name = locoBase->GetName();
		newOrientation = locoBase->GetOrientation();
	}
	LocoBasePublishOrientation(controlType, controlID, locoID, locoType, protocol, address, serverAddress, name, newOrientation);
	return true;
}

bool Manager::LocoBaseOrientation(LocoBase* locoBase,
	const Orientation orientation)
{
	Orientation newOrientation = orientation;
	const Orientation oldOrientation = locoBase->GetOrientation();
	if (newOrientation == OrientationChange)
	{
		newOrientation = (oldOrientation == OrientationLeft ? OrientationRight : OrientationLeft);
	}

	if (oldOrientation == newOrientation)
	{
		// This is needed because WebClient can overflow with identical updates
		return false;
	}
	logger->Info(newOrientation ? Languages::TextLocoDirectionOfTravelIsRight : Languages::TextLocoDirectionOfTravelIsLeft, locoBase->GetName());
	locoBase->SetOrientation(newOrientation);
	return true;
}

void Manager::LocoBasePublishOrientation(const ControlType controlType,
	const ControlID controlID,
	const LocoID locoID,
	const LocoType locoType,
	const Protocol protocol,
	const Address address,
	const Address serverAddress,
	const string& name,
	const Orientation orientation)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->LocoBaseOrientation(controlType, controlID, locoID, locoType, protocol, address, serverAddress, name, orientation);
	}
}

bool Manager::LocoBaseFunctionState(const ControlType controlType,
	const DataModel::ObjectIdentifier& locoBaseIdentifier,
	const LocoFunctionIcon icon,
	const DataModel::LocoFunctionState state)
{
	const ObjectType type = locoBaseIdentifier.GetObjectType();
	std::mutex& mutex = (type == ObjectTypeLoco ? locoMutex : multipleUnitMutex);
	ControlID controlID;
	LocoID locoID;
	LocoType locoType;
	Protocol protocol;
	Address address;
	Address serverAddress;
	std::string name;
	LocoFunctionNr function;
	{
		LocoBase* locoBase = nullptr;
		std::lock_guard<std::mutex> guard(mutex);
		if (type == ObjectTypeLoco)
		{
			locoBase = GetLocoInternal(locoBaseIdentifier.GetObjectID());
		}
		else
		{
			locoBase = GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID());
		}

		if (!locoBase)
		{
			return false;
		}

		function = locoBase->GetFunctionNrFromFunctionIcon(icon);
		const bool change = LocoBaseFunctionState(locoBase, function, state);
		if (!change)
		{
			return true;
		}

		controlID = locoBase->GetControlID();
		locoID = locoBase->GetID();
		locoType = locoBase->GetLocoType();
		protocol = locoBase->GetProtocol();
		address = locoBase->GetAddress();
		serverAddress = locoBase->GetServerAddress();
		name = locoBase->GetName();
	}
	LocoBasePublishFunctionState(controlType, controlID, locoID, locoType, protocol, address, serverAddress, name, function, state);
	return true;
}

void Manager::LocoBaseProfileEvent(const ObjectIdentifier& locoBaseIdentifier,
	const DataModel::Profile::Event& event,
	const RouteID routeID)
{
	// speed and direction only while the loco drives the route, functions, macros and sounds always
	const bool needsRoute = event.IsSpeed() || (event.action == DataModel::Profile::ActionOrientation);
	Speed speed = MinSpeed;
	Orientation orientation = OrientationRight;
	{
		const ObjectType type = locoBaseIdentifier.GetObjectType();
		std::mutex& mutex = (type == ObjectTypeLoco ? locoMutex : multipleUnitMutex);
		std::lock_guard<std::mutex> guard(mutex);
		const LocoBase* const locoBase = GetLocoBaseInternal(locoBaseIdentifier);
		if (!locoBase)
		{
			return;
		}
		if (needsRoute && !locoBase->IsProfileRouteActive(routeID))
		{
			return;
		}
		if (event.IsSpeed())
		{
			speed = locoBase->ProfileSpeed(event, routeID);
		}
		orientation = static_cast<Orientation>(event.value);
		if (orientation == OrientationChange)
		{
			orientation = (locoBase->GetOrientation() == OrientationLeft ? OrientationRight : OrientationLeft);
		}
	}

	switch (event.action)
	{
		case DataModel::Profile::ActionSpeedLevel:
		case DataModel::Profile::ActionSpeedPercent:
			LocoBaseSpeed(ControlTypeInternal, locoBaseIdentifier, speed);
			break;

		case DataModel::Profile::ActionFunction:
			LocoBaseFunctionNrState(ControlTypeInternal, locoBaseIdentifier, static_cast<LocoFunctionNr>(event.value), event.value2);
			break;

		case DataModel::Profile::ActionOrientation:
			LocoBaseOrientation(ControlTypeInternal, locoBaseIdentifier, orientation);
			break;

		case DataModel::Profile::ActionMacro:
			MacroExecute(static_cast<MacroID>(event.value));
			break;

		case DataModel::Profile::ActionSound:
			PlaySound(event.file);
			break;

		default:
			break;
	}
}

bool Manager::LocoBaseFunctionNrState(const ControlType controlType,
	const DataModel::ObjectIdentifier& locoBaseIdentifier,
	const LocoFunctionNr function,
	const unsigned int state)
{
	const ObjectType type = locoBaseIdentifier.GetObjectType();
	std::mutex& mutex = (type == ObjectTypeLoco ? locoMutex : multipleUnitMutex);
	const DataModel::LocoFunctionState newState = state ? DataModel::LocoFunctionStateOn : DataModel::LocoFunctionStateOff;
	ControlID controlID;
	LocoID locoID;
	LocoType locoType;
	Protocol protocol;
	Address address;
	Address serverAddress;
	std::string name;
	bool change;
	{
		LocoBase* locoBase = nullptr;
		std::lock_guard<std::mutex> guard(mutex);
		if (type == ObjectTypeLoco)
		{
			locoBase = GetLocoInternal(locoBaseIdentifier.GetObjectID());
		}
		else
		{
			locoBase = GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID());
		}

		if (!locoBase)
		{
			return false;
		}

		change = LocoBaseFunctionState(locoBase, function, newState);
		controlID = locoBase->GetControlID();
		locoID = locoBase->GetID();
		locoType = locoBase->GetLocoType();
		protocol = locoBase->GetProtocol();
		address = locoBase->GetAddress();
		serverAddress = locoBase->GetServerAddress();
		name = locoBase->GetName();
	}
	if (change)
	{
		LocoBasePublishFunctionState(controlType, controlID, locoID, locoType, protocol, address, serverAddress, name, function, newState);
	}
	if (state > DataModel::LocoFunctionStateOn)
	{
		std::thread([this, controlType, locoBaseIdentifier, function, state]()
			{
				Utils::Utils::SetThreadName("FunctionPulse");
				Utils::Utils::SleepForMilliseconds(state * 100);
				LocoBaseFunctionNrState(controlType, locoBaseIdentifier, function, DataModel::LocoFunctionStateOff);
			}).detach();
	}
	return true;
}

bool Manager::LocoBaseFunctionState(LocoBase* locoBase,
	const LocoFunctionNr function,
	const DataModel::LocoFunctionState newState)
{
	const DataModel::LocoFunctionState oldState = locoBase->GetFunctionState(function);
	if (oldState == newState)
	{
		// This is needed because WebClient can overflow with identical updates
		return false;
	}
	logger->Info(newState ? Languages::TextLocoFunctionIsOn : Languages::TextLocoFunctionIsOff, locoBase->GetName(), function);
	locoBase->SetFunctionState(function, newState);
	return true;
}

void Manager::LocoBasePublishFunctionState(const ControlType controlType,
	const ControlID controlID,
	const LocoID locoID,
	const LocoType locoType,
	const Protocol protocol,
	const Address address,
	const Address serverAddress,
	const string& name,
	const LocoFunctionNr function,
	const DataModel::LocoFunctionState state)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->LocoBaseFunctionState(controlType, controlID, locoID, locoType, protocol, address, serverAddress, name, function, state);
	}
}

const map<string,LocoID> Manager::LocoBaseIdsByName() const
{
	map<string,LocoID> out = LocoIdsByName();
	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		for (auto& multipleUnit : multipleUnits)
		{
			MultipleUnit* multipleUnitEntry = multipleUnit.second;
			out[multipleUnitEntry->GetName()] = multipleUnitEntry->GetID() + MultipleUnitIdPrefix;
		}
	}
	return out;
}

Logger::Logger* Manager::CheckFreeingTrack(const DataModel::ObjectIdentifier& locoBaseIdentifier,
	const TrackID trackID) const
{
	const ObjectType type = locoBaseIdentifier.GetObjectType();
	std::mutex& mutex = (type == ObjectTypeLoco ? locoMutex : multipleUnitMutex);
	LocoBase* locoBase = nullptr;
	{
		std::lock_guard<std::mutex> guard(mutex);
		if (type == ObjectTypeLoco)
		{
			locoBase = GetLocoInternal(locoBaseIdentifier.GetObjectID());
		}
		else
		{
			locoBase = GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID());
		}

		if (!locoBase)
		{
			return nullptr;
		}
	}

	// Use locoBase outside the map mutex to avoid nesting it with LocoBase::stateMutex.
	const bool freeOK = locoBase->CheckFreeingTrack(trackID);
	if (!freeOK)
	{
		return nullptr;
	}

	return locoBase->GetLogger();
}


const std::string& Manager::GetLocoBaseName(const ObjectIdentifier& locoBaseIdentifier) const
{
	const ObjectID objectID = locoBaseIdentifier.GetObjectID();
	const ObjectType objectType = locoBaseIdentifier.GetObjectType();
	switch (objectType)
	{
		case ObjectTypeLoco:
			return GetLocoName(objectID);

		case ObjectTypeMultipleUnit:
			return GetMultipleUnitName(objectID);

		default:
			return unknownLoco;
	}
}

bool Manager::LocationReached(const DataModel::ObjectIdentifier& locoBaseIdentifier,
	const FeedbackID feedbackID)
{
	const ObjectType type = locoBaseIdentifier.GetObjectType();
	std::mutex& mutex = (type == ObjectTypeLoco ? locoMutex : multipleUnitMutex);

	ControlID controlID;
	LocoID locoID;
	LocoType locoType;
	Protocol protocol;
	Address address;
	Address serverAddress;
	std::string name;
	Speed newSpeed;
	{
		LocoBase* locoBase = nullptr;
		std::lock_guard<std::mutex> guard(mutex);
		if (type == ObjectTypeLoco)
		{
			locoBase = GetLocoInternal(locoBaseIdentifier.GetObjectID());
		}
		else
		{
			locoBase = GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID());
		}

		if (!locoBase)
		{
			return false;
		}

		newSpeed = locoBase->LocationReached(feedbackID);
		const bool change = LocoBaseSpeedInternal(locoBase, newSpeed);
		if (!change)
		{
			return true;
		}

		controlID = locoBase->GetControlID();
		locoID = locoBase->GetID();
		locoType = locoBase->GetLocoType();
		protocol = locoBase->GetProtocol();
		address = locoBase->GetAddress();
		serverAddress = locoBase->GetServerAddress();
		name = locoBase->GetName();
		newSpeed = locoBase->GetSpeed();
	}
	LocoBasePublishSpeed(ControlTypeInternal, controlID, locoID, locoType, protocol, address, serverAddress, name, newSpeed);
	return true;
}

/***************************
* Accessory Base           *
***************************/

void Manager::AccessoryBaseState(const ControlType controlType,
	const ControlID controlID,
	const Protocol protocol,
	const Address address,
	const DataModel::AccessoryState state)
{
	Accessory* accessory = GetAccessory(controlID, protocol, address, static_cast<AddressPort>(state));
	if (accessory)
	{
		AccessoryState(controlType, accessory, accessory->CalculateInvertedAccessoryState(state), true);
		return;
	}

	Switch* mySwitch = GetSwitch(controlID, protocol, address);
	if (mySwitch)
	{
		SwitchState(controlType, mySwitch, mySwitch->CalculateInvertedSwitchState(address, state), true);
		return;
	}

	Signal* signal = GetSignal(controlID, protocol, address);
	if (signal)
	{
		SignalState(controlType, signal, signal->CalculateMappedSignalState(address, state), true);
		return;
	}

	logger->Warning(Languages::TextAccessoryControlProtocolAddressDoesNotExist, controlID, Utils::Utils::ProtocolToString(protocol), address);
}

void Manager::AccessoryBaseState(const ControlType controlType,
	const ObjectIdentifier& identifier,
	const DataModel::AccessoryState state)
{
	switch (identifier.GetObjectType())
	{
		case ObjectTypeAccessory:
			AccessoryState(controlType, identifier.GetObjectID(), state);
			return;

		case ObjectTypeSwitch:
			SwitchState(controlType, identifier.GetObjectID(), state);
			return;

		case ObjectTypeSignal:
			SignalState(controlType, identifier.GetObjectID(), state);
			return;

		default:
			return;
	}
}

/***************************
* Accessory                *
***************************/

bool Manager::AccessoryState(const ControlType controlType, const AccessoryID accessoryID, const DataModel::AccessoryState state, const bool force)
{
	if (boosterState == BoosterStateStop)
	{
		Warning(Languages::TextBoosterIsTurnedOff);
		return false;
	}
	Accessory* accessory = GetAccessory(accessoryID);
	AccessoryState(controlType, accessory, state, force);
	return true;
}

void Manager::AccessoryState(const ControlType controlType, Accessory* accessory, const DataModel::AccessoryState state, const bool force)
{
	if (!accessory)
	{
		return;
	}

	if (!force && accessory->IsInUse())
	{
		logger->Warning(Languages::TextAccessoryIsLocked, accessory->GetName());
		return;
	}

	if (!GetExecuteAccessory())
	{
		const DataModel::AccessoryState oldState = accessory->GetAccessoryState();
		if (oldState == state)
		{
			return;
		}
	}
	accessory->SetAccessoryState(state);

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->AccessoryState(controlType, accessory);
	}
}

const map<string,AccessoryConfig> Manager::GetUnmatchedAccessoriesOfControl(const ControlID controlId,
	const std::string& matchKey) const
{
	ControlInterface* control = GetControl(controlId);
	map<string,AccessoryConfig> out;
	if (!control || !control->CanHandle(Hardware::CapabilityAccessoryDatabase))
	{
		return out;
	}
	out = control->GetUnmatchedAccessories(matchKey);
	out[""] = AccessoryConfig();
	return out;
}

Accessory* Manager::GetAccessory(const AccessoryID accessoryID) const
{
	std::lock_guard<std::mutex> guard(accessoryMutex);
	if (accessories.count(accessoryID) != 1)
	{
		return nullptr;
	}
	return accessories.at(accessoryID);
}

Accessory* Manager::GetAccessory(const ControlID controlID,
	const Protocol protocol,
	const Address address,
	const AddressPort port) const
{
	std::lock_guard<std::mutex> guard(accessoryMutex);
	for (auto& a : accessories)
	{
		Accessory* accessory = a.second;
		if (accessory->GetControlID() == controlID
			&& accessory->GetProtocol() == protocol
			&& accessory->GetAddress() == address)
		{
			switch (accessory->GetAccessoryType() & DataModel::AccessoryTypeConnectionMask)
			{
				case AccessoryTypeOnOn:
					return accessory;

				case AccessoryTypeOnPush:
				case AccessoryTypeOnOff:
					if (accessory->GetPort() == port)
					{
						return accessory;
					}
					break;

				default:
					break;
			}
		}
	}
	return nullptr;
}

std::string Manager::GetAccessoryBaseNameUsingAddresses(const ControlID controlID,
	const Protocol protocol,
	const std::vector<Address>& addresses,
	const DataModel::ObjectIdentifier& exclude) const
{
	{
		std::lock_guard<std::mutex> guard(accessoryMutex);
		for (const std::pair<const AccessoryID,Accessory*>& a : accessories)
		{
			const Accessory* accessory = a.second;
			if ((exclude.GetObjectType() == ObjectTypeAccessory) && (exclude.GetObjectID() == a.first))
			{
				continue;
			}
			if ((accessory->GetControlID() != controlID) || (accessory->GetProtocol() != protocol))
			{
				continue;
			}
			for (const Address address : addresses)
			{
				if (accessory->GetAddress() == address)
				{
					return accessory->GetName();
				}
			}
		}
	}
	{
		std::lock_guard<std::mutex> guard(switchMutex);
		for (const std::pair<const SwitchID,Switch*>& s : switches)
		{
			const Switch* mySwitch = s.second;
			if ((exclude.GetObjectType() == ObjectTypeSwitch) && (exclude.GetObjectID() == s.first))
			{
				continue;
			}
			if ((mySwitch->GetControlID() != controlID) || (mySwitch->GetProtocol() != protocol))
			{
				continue;
			}
			for (const Address address : addresses)
			{
				if (mySwitch->UsesAddress(address))
				{
					return mySwitch->GetName();
				}
			}
		}
	}
	{
		std::lock_guard<std::mutex> guard(signalMutex);
		for (const std::pair<const SignalID,Signal*>& s : signals)
		{
			const Signal* signal = s.second;
			if ((exclude.GetObjectType() == ObjectTypeSignal) && (exclude.GetObjectID() == s.first))
			{
				continue;
			}
			if ((signal->GetControlID() != controlID) || (signal->GetProtocol() != protocol))
			{
				continue;
			}
			for (const Address address : addresses)
			{
				if (signal->UsesAddress(address))
				{
					return signal->GetName();
				}
			}
		}
	}
	return std::string();
}

const std::string& Manager::GetAccessoryName(const AccessoryID accessoryID) const
{
	std::lock_guard<std::mutex> guard(accessoryMutex);
	if (accessories.count(accessoryID) != 1)
	{
		return unknownAccessory;
	}
	return accessories.at(accessoryID)->GetName();
}

bool Manager::AccessorySave(AccessoryID accessoryID,
	const string& name,
	const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const LayoutRotation rotation,
	const ControlID controlID,
	const std::string& matchKey,
	const Protocol protocol,
	const Address address,
	const AddressPort port,
	const Address serverAddress,
	const DataModel::AccessoryType type,
	const DataModel::AccessoryPulseDuration duration,
	const bool inverted,
	string& result)
{
	if (!CheckControlAccessoryProtocolAddress(controlID, protocol, address, result))
	{
		return false;
	}

	Accessory* accessory = GetAccessory(accessoryID);
	if (!CheckLayoutItemPosition(accessory, posX, posY, posZ, result))
	{
		return false;
	}

	if (!accessory)
	{
		accessory = CreateAndAddObject(accessories, accessoryMutex);
	}

	if (!accessory)
	{
		result = Languages::GetText(Languages::TextUnableToAddAccessory);
		return false;
	}

	// if we have a new object we have to update accessoryID
	accessoryID = accessory->GetID();

	// update existing accessory
	accessory->SetName(CheckObjectName(accessories, accessoryMutex, accessoryID, name.size() == 0 ? Languages::GetText(Languages::TextAccessory) : name));
	accessory->SetPosX(posX);
	accessory->SetPosY(posY);
	accessory->SetPosZ(posZ);
	accessory->SetRotation(rotation);
	accessory->SetControlID(controlID);
	accessory->SetMatchKey(matchKey);
	accessory->SetProtocol(protocol);
	accessory->SetAddress(address);
	accessory->SetPort(port);
	accessory->SetServerAddress(serverAddress);
	accessory->SetAccessoryType(type);
	accessory->SetAccessoryPulseDuration(duration);
	accessory->SetInverted(inverted);

	AccessorySaveAndPublishSettings(accessory);
	return true;
}

bool Manager::AccessoryPosition(const AccessoryID accessoryID,
	const LayoutPosition posX,
	const LayoutPosition posY,
	string& result)
{
	Accessory* accessory = GetAccessory(accessoryID);
	if (!accessory)
	{
		result = Languages::GetText(Languages::TextAccessoryDoesNotExist);
		return false;
	}

	if (!CheckLayoutItemPosition(accessory, posX, posY, accessory->GetPosZ(), result))
	{
		return false;
	}

	accessory->SetPosX(posX);
	accessory->SetPosY(posY);

	AccessorySaveAndPublishSettings(accessory);
	return true;
}

bool Manager::AccessoryRotate(const AccessoryID accessoryID,
	string& result)
{
	Accessory* accessory = GetAccessory(accessoryID);
	if (!accessory)
	{
		result = Languages::GetText(Languages::TextAccessoryDoesNotExist);
		return false;
	}

	LayoutRotation newRotation = accessory->GetRotation();
	++newRotation;
	if (!CheckLayoutItemPosition(accessory, accessory->GetPosX(), accessory->GetPosY(), accessory->GetPosZ(), LayoutItem::Width1, LayoutItem::Height1, newRotation, result))
	{
		return false;
	}

	accessory->SetRotation(newRotation);

	AccessorySaveAndPublishSettings(accessory);
	return true;
}

void Manager::AccessorySaveAndPublishSettings(const Accessory* const accessory)
{
	// save in db
	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*accessory);
	}

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->AccessorySettings(accessory->GetID(), accessory->GetName(), accessory->GetPosZ(), accessory->GetMatchKey());
	}
}

const map<string,DataModel::AccessoryConfig> Manager::AccessoryConfigByName() const
{
	map<string,DataModel::AccessoryConfig> out;
	{
		std::lock_guard<std::mutex> guard(accessoryMutex);
		for (auto& accessory : accessories)
		{
			out[accessory.second->GetName()] = *(accessory.second);
		}
	}

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->AddUnmatchedAccessories(out);
	}
	return out;
}

bool Manager::AccessoryDelete(const AccessoryID accessoryID,
	string& result)
{
	Accessory* accessory = nullptr;
	{
		std::lock_guard<std::mutex> guard(accessoryMutex);
		if (accessoryID == AccessoryNone || accessories.count(accessoryID) != 1)
		{
			result = Languages::GetText(Languages::TextAccessoryDoesNotExist);
			return false;
		}

		accessory = accessories.at(accessoryID);
		if (!accessory)
		{
			result = Languages::GetText(Languages::TextAccessoryDoesNotExist);
			return false;
		}

		ObjectIdentifier accessoryIdentifier(ObjectTypeAccessory, accessoryID);
		if (ObjectIsPartOfRoute(accessoryIdentifier, accessory, result))
		{
			return false;
		}

		accessories.erase(accessoryID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteAccessory(accessoryID);
	}
	const string& name = accessory->GetName();
	const string& matchKey = accessory->GetMatchKey();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->AccessoryDelete(accessoryID, name, matchKey);
	}
	delete accessory;
	return true;
}

bool Manager::AccessoryRelease(const AccessoryID accessoryID)
{
	Accessory* accessory = GetAccessory(accessoryID);
	if (!accessory)
	{
		return false;
	}
	return accessory->Release(logger, accessory->GetLocoBase());
}

AccessoryConfig Manager::GetAccessoryOfConfigByMatchKey(const ControlID controlId, const string& matchKey) const
{
	ControlInterface* control = GetControl(controlId);
	if (!control)
	{
		return AccessoryConfig();
	}
	return control->GetAccessoryByMatchKey(matchKey);
}

Accessory* Manager::GetAccessoryByMatchKey(const ControlID controlId, const string& matchKey) const
{
	std::lock_guard<std::mutex> guard(accessoryMutex);
	for (auto& accessory : accessories)
	{
		Accessory* accessoryConfig = accessory.second;
		if (accessoryConfig->GetControlID() == controlId && accessoryConfig->GetMatchKey().compare(matchKey) == 0)
		{
			return accessoryConfig;
		}
	}
	return nullptr;
}

void Manager::AccessoryRemoveMatchKey(const AccessoryID accessoryId)
{
	Accessory* accessory = GetAccessory(accessoryId);
	if (!accessory)
	{
		return;
	}
	accessory->ClearMatchKey();
}

/***************************
* Feedback                 *
***************************/

void Manager::FeedbackState(const ControlID controlID,
	const FeedbackPin pin,
	const FeedbackDevice device,
	const FeedbackBus bus,
	const DataModel::Feedback::FeedbackState state,
	const Address locoAddress)
{
	Feedback* feedback = GetFeedback(controlID, pin, device, bus);
	if (feedback)
	{
		feedback->SetState(logger, state, locoAddress);
		return;
	}

	if (!GetAutoAddFeedback())
	{
		return;
	}

	// add feedback if it does not exist
	string name(Languages::GetText(Languages::TextFeedback));
	name += " " + std::to_string(controlID) + "/" + std::to_string(pin) + "/" + std::to_string(device) + "/" + std::to_string(bus);
	logger->Info(Languages::TextAddingFeedback, name);
	string result;

	FeedbackSave(FeedbackNone, name, DataModel::LayoutItem::VisibleNo, 0, 0, 0, DataModel::LayoutItem::Rotation0, controlID, "", pin, device, bus, false, FeedbackTypeDefault, RouteNone, result);
}

void Manager::FeedbackState(const FeedbackID feedbackID, const DataModel::Feedback::FeedbackState state)
{
	Feedback* feedback = GetFeedback(feedbackID);
	if (!feedback)
	{
		return;
	}
	feedback->SetState(logger, state);
}

void Manager::FeedbackPublishState(const Feedback* feedback)
{
	if (!feedback)
	{
		return;
	}
	DataModel::Feedback::FeedbackState state = feedback->GetState();
	const string& feedbackName = feedback->GetName();
	logger->Info(state ? Languages::TextFeedbackStateIsOn : Languages::TextFeedbackStateIsOff, feedbackName);
	const FeedbackID feedbackID = feedback->GetID();
	std::vector<ControlInterface*> controlSnapshot;
	{
		std::lock_guard<std::mutex> guard(controlMutex);
		for (auto& control : controls)
		{
			controlSnapshot.push_back(control.second);
		}
	}
	// Invoke controls outside controlMutex; callbacks may call back into Manager.
	for (ControlInterface* control : controlSnapshot)
	{
		control->FeedbackState(feedbackName, feedbackID, state);
	}
}

Feedback* Manager::GetFeedback(const FeedbackID feedbackID) const
{
	std::lock_guard<std::mutex> guard(feedbackMutex);
	return GetFeedbackUnlocked(feedbackID);
}

Feedback* Manager::GetFeedbackUnlocked(const FeedbackID feedbackID) const
{
	if (feedbacks.count(feedbackID) != 1)
	{
		return nullptr;
	}
	return feedbacks.at(feedbackID);
}

Feedback* Manager::GetFeedback(const ControlID controlID,
	const FeedbackPin pin,
	const FeedbackDevice device,
	const FeedbackBus bus) const
{
	std::lock_guard<std::mutex> guard(feedbackMutex);
	for (auto& f : feedbacks)
	{
		Feedback* feedback = f.second;
		if (feedback->CheckControl(controlID, device, bus) && (feedback->GetPin() == pin))
		{
			return feedback;
		}
	}
	return nullptr;
}

const std::string& Manager::GetFeedbackName(const FeedbackID feedbackID) const
{
	std::lock_guard<std::mutex> guard(feedbackMutex);
	if (feedbacks.count(feedbackID) != 1)
	{
		return unknownFeedback;
	}
	return feedbacks.at(feedbackID)->GetName();
}

const map<string,DataModel::FeedbackConfig> Manager::FeedbackConfigByName() const
{
	map<string,DataModel::FeedbackConfig> out;
	{
		std::lock_guard<std::mutex> guard(feedbackMutex);
		for (auto& feedback : feedbacks)
		{
			out[feedback.second->GetName()] = *(feedback.second);
		}
	}
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->AddUnmatchedFeedbacks(out);
	}

	return out;
}

bool Manager::FeedbackSave(FeedbackID feedbackID,
	const std::string& name,
	const Visible visible,
	const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const LayoutRotation rotation,
	const ControlID controlID,
	const string& matchKey,
	const FeedbackPin pin,
	const FeedbackDevice device,
	const FeedbackBus bus,
	const bool inverted,
	const FeedbackType feedbackType,
	const RouteID routeId,
	string& result)
{
	Feedback* feedback = GetFeedback(feedbackID);
	if (visible && !CheckLayoutItemPosition(feedback, posX, posY, posZ, result))
	{
		return false;
	}

	if (!feedback)
	{
		feedback = CreateAndAddObject(feedbacks, feedbackMutex);
	}

	if (!feedback)
	{
		result = Languages::GetText(Languages::TextUnableToAddFeedback);
		return false;
	}

	// if we have a new object we have to update feedbackID
	feedbackID = feedback->GetID();

	feedback->SetName(CheckObjectName(feedbacks, feedbackMutex, feedbackID, name.size() == 0 ? Languages::GetText(Languages::TextFeedback) : name));
	feedback->SetVisible(visible);
	feedback->SetPosX(posX);
	feedback->SetPosY(posY);
	feedback->SetPosZ(posZ);
	feedback->SetRotation(rotation);
	feedback->SetControlID(controlID);
	feedback->SetMatchKey(matchKey);
	feedback->SetPin(pin);
	feedback->SetDevice(device);
	feedback->SetBus(bus);
	feedback->SetInverted(inverted);
	feedback->SetFeedbackType(feedbackType);
	feedback->SetRouteId(routeId);

	FeedbackSaveAndPublishSettings(feedback);
	return true;
}

bool Manager::FeedbackPosition(const FeedbackID feedbackID,
	const LayoutPosition posX,
	const LayoutPosition posY,
	string& result)
{
	Feedback* feedback = GetFeedback(feedbackID);
	if (!feedback)
	{
		result = Languages::GetText(Languages::TextFeedbackDoesNotExist);
		return false;
	}

	if (!feedback->GetVisible())
	{
		return false;
	}

	if (!CheckLayoutItemPosition(feedback, posX, posY, feedback->GetPosZ(), result))
	{
		return false;
	}

	feedback->SetPosX(posX);
	feedback->SetPosY(posY);

	FeedbackSaveAndPublishSettings(feedback);
	return true;
}

bool Manager::FeedbackRotate(const FeedbackID feedbackID,
	string& result)
{
	Feedback* feedback = GetFeedback(feedbackID);
	if (!feedback)
	{
		result = Languages::GetText(Languages::TextFeedbackDoesNotExist);
		return false;
	}

	LayoutRotation newRotation = feedback->GetRotation();
	++newRotation;
	if (!CheckLayoutItemPosition(feedback, feedback->GetPosX(), feedback->GetPosY(), feedback->GetPosZ(), LayoutItem::Width1, LayoutItem::Height1, newRotation, result))
	{
		return false;
	}

	feedback->SetRotation(newRotation);

	FeedbackSaveAndPublishSettings(feedback);
	return true;
}

void Manager::FeedbackSaveAndPublishSettings(const Feedback* const feedback)
{
	// save in db
	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*feedback);
	}
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->FeedbackSettings(feedback->GetID(), feedback->GetName(), feedback->GetPosZ());
	}
}

const map<string,DataModel::Feedback*> Manager::FeedbackListByName() const
{
	map<string,DataModel::Feedback*> out;
	std::lock_guard<std::mutex> guard(feedbackMutex);
	for (auto& feedback : feedbacks)
	{
		out[feedback.second->GetName()] = feedback.second;
	}
	return out;
}

bool Manager::IsObjectLockedByOtherRoute(const ObjectIdentifier& object,
	const ObjectIdentifier& locoBaseIdentifier,
	const RouteID excludeRoute) const
{
	std::lock_guard<std::mutex> guard(routeMutex);
	for (auto& routeEntry : routes)
	{
		const Route* route = routeEntry.second;
		if (route->GetID() == excludeRoute
			|| route->GetLockState() == LockableItem::LockStateFree
			|| route->GetLocoBase() != locoBaseIdentifier)
		{
			continue;
		}
		if (route->LocksObject(object))
		{
			return true;
		}
	}
	return false;
}

const map<RouteID,string> Manager::RoutesOfTrack(const TrackID trackID) const
{
	map<RouteID,string> out;
	const Track* track = GetTrack(trackID);
	if (!track)
	{
		return out;
	}
	const vector<const Route*> routesOfTrack = track->GetRoutes();
	for (auto route : routesOfTrack)
	{
		out[route->GetID()] = route->GetName();
	}
	return out;
}

const map<string,FeedbackID> Manager::FeedbacksOfTrack(const TrackID trackID) const
{
	map<string,FeedbackID> out;
	const Track* track = GetTrack(trackID);
	if (!track)
	{
		return out;
	}
	const vector<Relation*> feedbacksOfTrack = track->GetFeedbacks();
	for (auto feedbackRelation: feedbacksOfTrack)
	{
		const FeedbackID feedbackID = feedbackRelation->ObjectID2();
		Feedback* feedback = GetFeedback(feedbackID);
		if (!feedback)
		{
			continue;
		}
		out[feedback->GetName()] = feedbackID;
	}
	return out;
}

bool Manager::FeedbackDelete(const FeedbackID feedbackID,
	string& result)
{
	if (IsUsedByTimetable(ObjectIdentifier(ObjectTypeFeedback, feedbackID), result))
	{
		return false;
	}

	// Wait until a running debounce pass has finished, the feedback could be in its snapshot.
	// Has to be locked before feedbackMutex (same lock order as in DebounceWorker).
	std::lock_guard<std::mutex> debounceGuard(feedbackDebounceMutex);
	Feedback* feedback = nullptr;
	{
		std::lock_guard<std::mutex> guard(feedbackMutex);
		if (feedbackID == FeedbackNone || feedbacks.count(feedbackID) != 1)
		{
			result = Languages::GetText(Languages::TextFeedbackDoesNotExist);
			return false;
		}

		feedback = feedbacks.at(feedbackID);
		Track* track = feedback->GetTrack();
		if (track)
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextFeedbackIsUsedByTrack), feedback->GetName(), track->GetName());
			return false;
		}

		feedbacks.erase(feedbackID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteFeedback(feedbackID);
	}
	const string& name = feedback->GetName();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->FeedbackDelete(feedbackID, name);
	}
	delete feedback;
	return true;
}

FeedbackConfig Manager::GetFeedbackOfConfigByMatchKey(const ControlID controlId, const string& matchKey) const
{
	ControlInterface* control = GetControl(controlId);
	if (!control)
	{
		return FeedbackConfig();
	}
	return control->GetFeedbackByMatchKey(matchKey);
}

Feedback* Manager::GetFeedbackByMatchKey(const ControlID controlId, const string& matchKey) const
{
	std::lock_guard<std::mutex> guard(feedbackMutex);
	for (auto& feedback : feedbacks)
	{
		Feedback* feedbackConfig = feedback.second;
		if (feedbackConfig->GetControlID() == controlId && feedbackConfig->GetMatchKey().compare(matchKey) == 0)
		{
			return feedback.second;
		}
	}
	return nullptr;
}

void Manager::FeedbackRemoveMatchKey(const FeedbackID feedbackId)
{
	Feedback* feedback = GetFeedback(feedbackId);
	if (!feedback)
	{
		return;
	}
	feedback->ClearMatchKey();
}

void Manager::FeedbackReplaceMatchKey(const FeedbackID feedbackId, const std::string& newMatchKey)
{
	Feedback* feedback = GetFeedback(feedbackId);
	if (!feedback)
	{
		return;
	}
	feedback->SetMatchKey(newMatchKey);
}

const map<string,FeedbackConfig> Manager::GetUnmatchedFeedbacksOfControl(const ControlID controlId,
	const std::string& matchKey) const
{
	ControlInterface* control = GetControl(controlId);
	map<string,FeedbackConfig> out;
	if (!control || !control->CanHandle(Hardware::CapabilityFeedbackDatabase))
	{
		return out;
	}
	out = control->GetUnmatchedFeedbacks(matchKey);
	out[""].SetName("");
	return out;
}

/***************************
* Track                    *
***************************/

Track* Manager::GetTrack(const TrackID trackID) const
{
	std::lock_guard<std::mutex> guard(trackMutex);
	if (tracks.count(trackID) != 1)
	{
		return nullptr;
	}
	return tracks.at(trackID);
}

const std::string& Manager::GetTrackName(const TrackID trackID) const
{
	if (tracks.count(trackID) != 1)
	{
		return unknownTrack;
	}
	return tracks.at(trackID)->GetName();
}

const map<string,DataModel::Track*> Manager::TrackListByName() const
{
	map<string,DataModel::Track*> out;
	std::lock_guard<std::mutex> guard(trackMutex);
	for (auto& track : tracks)
	{
		out[track.second->GetName()] = track.second;
	}
	return out;
}

const map<string,DataModel::Track*> Manager::TrackListMasterByName() const
{
	map<string,DataModel::Track*> out;
	std::lock_guard<std::mutex> guard(trackMutex);
	for (auto& t : tracks)
	{
		Track* track = t.second;
		if (track && !track->GetMain())
		{
			out[track->GetName()] = track;
		}
	}
	return out;
}

const map<string,TrackID> Manager::TrackListIdByName(const TrackID excludeTrackID) const
{
	map<string,TrackID> out;
	std::lock_guard<std::mutex> guard(trackMutex);
	for (auto& t : tracks)
	{
		Track* track = t.second;
		const TrackID trackID = track->GetID();
		if (trackID == excludeTrackID)
		{
			continue;
		}

		// exclude extension tracks
		if (track->GetMain())
		{
			continue;
		}
		out[track->GetName()] = trackID;
	}
	return out;
}

bool Manager::TrackSave(TrackID trackID,
	const std::string& name,
	const bool showName,
	const std::string& displayName,
	const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const LayoutItemSize height,
	const LayoutRotation rotation,
	const DataModel::TrackType trackType,
	const TrackID main,
	const vector<Relation*>& newFeedbacks,
	const vector<Relation*>& newSignals,
	const DataModel::SelectRouteApproach selectRouteApproach,
	const bool allowLocoTurn,
	const bool releaseWhenFree,
	string& result)
{
	Track* track = GetTrack(trackID);
	if (!CheckLayoutItemPosition(track, posX, posY, posZ, LayoutItem::Width1, height, rotation, result))
	{
		return false;
	}

	if (!track)
	{
		track = CreateAndAddObject(tracks, trackMutex);
	}

	if (!track)
	{
		result = Languages::GetText(Languages::TextUnableToAddTrack);
		return false;
	}

	// if we have a new object we have to update trackID
	if (trackID == TrackNone)
	{
		trackID = track->GetID();
		for (auto feedback : newFeedbacks)
		{
			feedback->ObjectID1(trackID);
		}
		for (auto signal : newSignals)
		{
			signal->ObjectID1(trackID);
		}
	}

	// update existing track
	track->SetName(CheckObjectName(tracks, trackMutex, trackID, name.size() == 0 ? Languages::GetText(Languages::TextTrack) : name));
	track->SetShowName(showName);
	track->SetDisplayName(displayName);
	track->SetHeight(height);
	track->SetRotation(rotation);
	track->SetPosX(posX);
	track->SetPosY(posY);
	track->SetPosZ(posZ);
	track->SetTrackType(trackType);
	Track* oldMain = track->GetMain();
	if (oldMain)
	{
		oldMain->DeleteExtension(track);
	}
	Track* newMain = GetTrack(main);
	track->SetMain(newMain);
	if (newMain && !newMain->GetMain() && newMain->AddExtension(track))
	{
		track->SetName(newMain->GetName() + "_ext_" + to_string(trackID));
	}
	track->AssignFeedbacks(newFeedbacks);

	// collect old and new signals, their track highlighting has to be updated
	std::set<SignalID> changedSignals;
	for (const Relation* const signalRelation : track->GetSignals())
	{
		changedSignals.insert(signalRelation->ObjectID2());
	}
	for (const Relation* const signalRelation : newSignals)
	{
		changedSignals.insert(signalRelation->ObjectID2());
	}

	track->AssignSignals(newSignals);
	track->SetSelectRouteApproach(selectRouteApproach);
	track->SetAllowLocoTurn(allowLocoTurn);
	track->SetReleaseWhenFree(releaseWhenFree);

	TrackSaveAndPublishSettings(track);

	for (const SignalID signalID : changedSignals)
	{
		const Signal* const signal = GetSignal(signalID);
		if (signal)
		{
			// the track assignment is stored with the track, so the signal itself must not be saved
			SignalPublishSettings(signal);
		}
	}
	return true;
}

bool Manager::TrackPosition(const TrackID trackID,
	const LayoutPosition posX,
	const LayoutPosition posY,
	string& result)
{
	Track* track = GetTrack(trackID);
	if (!track)
	{
		result = Languages::GetText(Languages::TextTrackDoesNotExist);
		return false;
	}

	if (!CheckLayoutItemPosition(track, posX, posY, track->GetPosZ(), LayoutItem::Width1, track->GetHeight(), track->GetRotation(), result))
	{
		return false;
	}

	track->SetPosX(posX);
	track->SetPosY(posY);

	TrackSaveAndPublishSettings(track);
	return true;
}

bool Manager::TrackRotate(const TrackID trackID,
	string& result)
{
	Track* track = GetTrack(trackID);
	if (!track)
	{
		result = Languages::GetText(Languages::TextTrackDoesNotExist);
		return false;
	}

	LayoutRotation newRotation = track->GetRotation();
	++newRotation;
	if (!CheckLayoutItemPosition(track, track->GetPosX(), track->GetPosY(), track->GetPosZ(), LayoutItem::Width1, track->GetHeight(), newRotation, result))
	{
		return false;
	}

	track->SetRotation(newRotation);

	TrackSaveAndPublishSettings(track);
	return true;
}

bool Manager::TrackChangeType(const TrackID trackID,
	const bool forward,
	string& result)
{
	Track* track = GetTrack(trackID);
	if (!track)
	{
		result = Languages::GetText(Languages::TextTrackDoesNotExist);
		return false;
	}

	const unsigned int typeCount = static_cast<unsigned int>(TrackTypeCrossingSymetric) + 1;
	unsigned int type = static_cast<unsigned int>(track->GetTrackType());
	for (unsigned int i = 1; i < typeCount; ++i)
	{
		type = forward ? ((type + 1) % typeCount) : ((type + typeCount - 1) % typeCount);
		const TrackType newType = static_cast<TrackType>(type);
		LayoutItemSize newHeight;
		switch (newType)
		{
			case TrackTypeTurn:
			case TrackTypeTunnelEnd:
				newHeight = LayoutItem::Height1;
				break;

			case TrackTypeCrossingLeft:
			case TrackTypeCrossingRight:
			case TrackTypeCrossingSymetric:
				newHeight = LayoutItem::Height2;
				break;

			default:
				newHeight = track->GetHeight();
				break;
		}

		if (!CheckLayoutItemPosition(track, track->GetPosX(), track->GetPosY(), track->GetPosZ(), LayoutItem::Width1, newHeight, track->GetRotation(), result))
		{
			continue;
		}

		track->SetTrackType(newType);
		track->SetHeight(newHeight);

		TrackSaveAndPublishSettings(track);
		return true;
	}
	return false;
}

void Manager::TrackSaveAndPublishSettings(const Track* const track)
{
	TrackSave(track);

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->TrackSettings(track->GetID(), track->GetName(), track->GetPosZ());
	}
}

bool Manager::TrackDelete(const TrackID trackID,
	string& result)
{
	if (IsUsedByTimetable(ObjectIdentifier(ObjectTypeTrack, trackID), result))
	{
		return false;
	}

	Track* track = nullptr;
	{
		std::lock_guard<std::mutex> guard(trackMutex);
		if (trackID == TrackNone || tracks.count(trackID) != 1)
		{
			result = Languages::GetText(Languages::TextTrackDoesNotExist);
			return false;
		}

		track = tracks.at(trackID);
		if (!track)
		{
			result = Languages::GetText(Languages::TextTrackDoesNotExist);
			return false;
		}

		if (track->IsInUse())
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextTrackIsUsedByLoco), track->GetName(), GetLocoBaseName(track->GetLocoBase()));
			return false;
		}

		Route* route = GetFirstRouteFromOrToTrack(trackID);
		if (route)
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextTrackIsUsedByRoute), track->GetName(), route->GetName());
			return false;
		}

		ObjectIdentifier trackIdentifier(ObjectTypeTrack, trackID);
		if (ObjectIsPartOfRoute(trackIdentifier, track, result))
		{
			return false;
		}

		tracks.erase(trackID);
	}

	if (storage)
	{
		Storage::TransactionGuard guard(storage);
		storage->DeleteTrack(trackID);
	}
	const string& name = track->GetName();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->TrackDelete(trackID, name);
	}

	Cluster* cluster = track->GetCluster();
	if (cluster)
	{
		cluster->DeleteTrack(track);
	}

	delete track;
	return true;
}

/***************************
* Switch                   *
***************************/

bool Manager::SwitchState(const ControlType controlType, const SwitchID switchID, const DataModel::AccessoryState state, const bool force)
{
	if (boosterState == BoosterStateStop)
	{
		Warning(Languages::TextBoosterIsTurnedOff);
		return false;
	}

	Switch* mySwitch = GetSwitch(switchID);
	SwitchState(controlType, mySwitch, state, force);
	return true;
}

void Manager::SwitchState(const ControlType controlType, Switch* mySwitch, const DataModel::AccessoryState state, const bool force)
{
	if (!mySwitch)
	{
		return;
	}

	if (!force && mySwitch->IsInUse())
	{
		logger->Warning(Languages::TextSwitchIsLocked, mySwitch->GetName());
		return;
	}

	if (!GetExecuteAccessory())
	{
		const DataModel::AccessoryState oldState = mySwitch->GetAccessoryState();
		if (oldState == state)
		{
			return;
		}
	}
	mySwitch->SetAccessoryState(state);

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->SwitchState(controlType, mySwitch);
	}
}

Switch* Manager::GetSwitch(const SwitchID switchID) const
{
	std::lock_guard<std::mutex> guard(switchMutex);
	if (switches.count(switchID) != 1)
	{
		return nullptr;
	}
	return switches.at(switchID);
}

Switch* Manager::GetSwitch(const ControlID controlID, const Protocol protocol, const Address address) const
{
	std::lock_guard<std::mutex> guard(switchMutex);
	for (auto& mySwitch : switches)
	{
		Switch* s = mySwitch.second;
		if ((s->GetControlID() == controlID)
			&& (s->GetProtocol() == protocol)
			&& (s->UsesAddress(address)))
		{
			return s;
		}
	}
	return nullptr;
}

const std::string& Manager::GetSwitchName(const SwitchID switchID) const
{
	if (switches.count(switchID) != 1)
	{
		return unknownSwitch;
	}
	return switches.at(switchID)->GetName();
}

bool Manager::SwitchSave(SwitchID switchID,
	const string& name,
	const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const LayoutRotation rotation,
	const ControlID controlID,
	const string& matchKey,
	const Protocol protocol,
	const Address address,
	const Address serverAddress,
	const DataModel::AccessoryType type,
	const DataModel::AccessoryPulseDuration duration,
	const bool inverted,
	string& result)
{
	if (!CheckControlAccessoryProtocolAddress(controlID, protocol, address, result))
	{
		return false;
	}

	Switch* mySwitch = GetSwitch(switchID);
	if (!CheckLayoutItemPosition(mySwitch, posX, posY, posZ, LayoutItem::Width1, Switch::CalculateHeightFromType(type), rotation, result))
	{
		return false;
	}

	if (!mySwitch)
	{
		mySwitch = CreateAndAddObject(switches, switchMutex);
	}

	if (!mySwitch)
	{
		result = Languages::GetText(Languages::TextUnableToAddSwitch);
		return false;
	}

	// if we have a new object we have to update switchID
	switchID = mySwitch->GetID();

	// update existing switch
	mySwitch->SetName(CheckObjectName(switches, switchMutex, switchID, name.size() == 0 ? Languages::GetText(Languages::TextSwitch) : name));
	mySwitch->SetPosX(posX);
	mySwitch->SetPosY(posY);
	mySwitch->SetPosZ(posZ);
	mySwitch->SetRotation(rotation);
	mySwitch->SetControlID(controlID);
	mySwitch->SetMatchKey(matchKey);
	mySwitch->SetProtocol(protocol);
	mySwitch->SetAddress(address);
	mySwitch->SetServerAddress(serverAddress);
	mySwitch->SetAccessoryType(type);
	mySwitch->SetAccessoryPulseDuration(duration);
	mySwitch->SetInverted(inverted);

	SwitchSaveAndPublishSettings(mySwitch);
	return true;
}

bool Manager::SwitchPosition(const SwitchID switchID,
	const LayoutPosition posX,
	const LayoutPosition posY,
	string& result)
{
	Switch* mySwitch = GetSwitch(switchID);
	if (!mySwitch)
	{
		result = Languages::GetText(Languages::TextSwitchDoesNotExist);
		return false;
	}

	if (!CheckLayoutItemPosition(mySwitch, posX, posY, mySwitch->GetPosZ(), LayoutItem::Width1, mySwitch->GetHeight(), mySwitch->GetRotation(), result))
	{
		return false;
	}

	mySwitch->SetPosX(posX);
	mySwitch->SetPosY(posY);

	SwitchSaveAndPublishSettings(mySwitch);
	return true;
}

bool Manager::SwitchRotate(const SwitchID switchID,
	string& result)
{
	Switch* mySwitch = GetSwitch(switchID);
	if (!mySwitch)
	{
		result = Languages::GetText(Languages::TextSwitchDoesNotExist);
		return false;
	}

	LayoutRotation newRotation = mySwitch->GetRotation();
	++newRotation;
	if (!CheckLayoutItemPosition(mySwitch, mySwitch->GetPosX(), mySwitch->GetPosY(), mySwitch->GetPosZ(), LayoutItem::Width1, mySwitch->GetHeight(), newRotation, result))
	{
		return false;
	}

	mySwitch->Rotate();

	SwitchSaveAndPublishSettings(mySwitch);
	return true;
}

void Manager::SwitchSaveAndPublishSettings(const Switch* const mySwitch)
{
	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*mySwitch);
	}

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->SwitchSettings(mySwitch->GetID(), mySwitch->GetName(), mySwitch->GetPosZ(),  mySwitch->GetMatchKey());
	}
}

bool Manager::SwitchDelete(const SwitchID switchID,
	string& result)
{
	Switch* mySwitch = nullptr;
	{
		std::lock_guard<std::mutex> guard(switchMutex);
		if (switchID == SwitchNone || switches.count(switchID) != 1)
		{
			result = Languages::GetText(Languages::TextSwitchDoesNotExist);
			return false;
		}

		mySwitch = switches.at(switchID);
		if (!mySwitch)
		{
			result = Languages::GetText(Languages::TextSwitchDoesNotExist);
			return false;
		}

		ObjectIdentifier switchIdentifier(ObjectTypeSwitch, switchID);
		if (ObjectIsPartOfRoute(switchIdentifier, mySwitch, result))
		{
			return false;
		}
		switches.erase(switchID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteSwitch(switchID);
	}

	const string& name = mySwitch->GetName();
	const string& matchKey = mySwitch->GetMatchKey();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->SwitchDelete(switchID, name, matchKey);
	}
	delete mySwitch;
	return true;
}

const map<string,DataModel::AccessoryConfig> Manager::SwitchConfigByName() const
{
	map<string,DataModel::AccessoryConfig> out;
	{
		std::lock_guard<std::mutex> guard(switchMutex);
		for (auto& mySwitch : switches)
		{
			out[mySwitch.second->GetName()] = *(mySwitch.second);
		}
	}

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->AddUnmatchedAccessories(out);
	}
	return out;
}

bool Manager::SwitchRelease(const RouteID switchID)
{
	Switch* mySwitch = GetSwitch(switchID);
	if (!mySwitch)
	{
		return false;
	}
	return mySwitch->Release(logger, mySwitch->GetLocoBase());
}

Switch* Manager::GetSwitchByMatchKey(const ControlID controlId, const string& matchKey) const
{
	std::lock_guard<std::mutex> guard(switchMutex);
	for (auto& mySwitch : switches)
	{
		Switch* switchConfig = mySwitch.second;
		if (switchConfig->GetControlID() == controlId && switchConfig->GetMatchKey().compare(matchKey) == 0)
		{
			return switchConfig;
		}
	}
	return nullptr;
}

void Manager::SwitchRemoveMatchKey(const SwitchID switchId)
{
	Switch* mySwitch = GetSwitch(switchId);
	if (!mySwitch)
	{
		return;
	}
	mySwitch->ClearMatchKey();
}

/***************************
* Route                   *
***************************/

bool Manager::RouteExecute(Logger::Logger* logger, const ObjectIdentifier& locoBaseIdentifier, const RouteID routeID)
{
	Route* route = GetRoute(routeID);
	if (!route)
	{
		return false;
	}
	return route->Execute(logger, locoBaseIdentifier);
}

void Manager::RouteExecuteAsync(Logger::Logger* logger, const RouteID routeID)
{
	Route* route = GetRoute(routeID);
	if (!route)
	{
		return;
	}
	std::thread t(Route::ExecuteStatic, logger, route);
	t.detach();
}

string Manager::GetRouteList() const
{
	string out;
	std::lock_guard<std::mutex> guard(routeMutex);
	for (auto& route : routes)
	{
		Route* r = route.second;
		out += to_string(r->GetID()) + ";";
		out += to_string(r->GetFromTrack()) + ";";
		out += to_string(r->GetFromOrientation()) + ";";
		out += to_string(r->GetToTrack()) + ";";
		out += to_string(r->GetToOrientation()) + ";";
		out += r->GetName() + "\n";
	}
	return out;
}

Route* Manager::GetRoute(const RouteID routeID) const
{
	std::lock_guard<std::mutex> guard(routeMutex);
	if (routes.count(routeID) != 1)
	{
		return nullptr;
	}
	return routes.at(routeID);
}

const string& Manager::GetRouteName(const RouteID routeID) const
{
	std::lock_guard<std::mutex> guard(routeMutex);
	if (routes.count(routeID) != 1)
	{
		return unknownRoute;
	}
	return routes.at(routeID)->GetName();
}

bool Manager::RouteSave(RouteID routeID,
	const std::string& name,
	const Delay delay,
	const Route::PushpullType pushpull,
	const Propulsion propulsion,
	const TrainType trainType,
	const Length minTrainLength,
	const Length maxTrainLength,
	const std::vector<DataModel::Relation*>& relationsAtLock,
	const std::vector<DataModel::Relation*>& relationsAtUnlock,
	const std::vector<DataModel::Relation*>& conditions,
	const Visible visible,
	const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const Automode automode,
	const TrackID fromTrack,
	const Orientation fromOrientation,
	const TrackID toTrack,
	const Orientation toOrientation,
	const Route::Speed speed,
	const FeedbackID feedbackIdReduced,
	const Delay reducedDelay,
	const FeedbackID feedbackIdCreep,
	const Delay creepDelay,
	const FeedbackID feedbackIdStop,
	const Delay stopDelay,
	const FeedbackID feedbackIdOver,
	const Pause waitAfterRelease,
	const RouteID followUpRoute,
	string& result)
{

	Route* route = GetRoute(routeID);
	if (visible && !CheckLayoutItemPosition(route, posX, posY, posZ, result))
	{
		return false;
	}

	if (!route)
	{
		route = CreateAndAddObject(routes, routeMutex);
	}
	if (!route)
	{
		result = Languages::GetText(Languages::TextUnableToAddRoute);
		return false;
	}

	// remove route from old track
	Track* oldTrack = GetTrack(route->GetFromTrack());
	if (oldTrack)
	{
		oldTrack->DeleteRoute(route);
		TrackSave(oldTrack);
	}

	// if we have a new object we have to update routeID
	if (routeID == RouteNone)
	{
		routeID = route->GetID();
		for (auto atLock : relationsAtLock)
		{
			atLock->ObjectID1(routeID);
		}
		for (auto atUnlock : relationsAtUnlock)
		{
			atUnlock->ObjectID1(routeID);
		}
		for (DataModel::Relation* condition : conditions)
		{
			condition->ObjectID1(routeID);
		}
	}

	// update existing route
	route->SetName(CheckObjectName(routes, routeMutex, routeID, name.size() == 0 ? Languages::GetText(Languages::TextRoute) : name));
	route->SetDelay(delay);
	route->AssignRelationsAtLock(relationsAtLock);
	route->AssignRelationsAtUnlock(relationsAtUnlock);
	route->AssignRelationsConditions(conditions);
	route->SetVisible(visible);
	route->SetPosX(posX);
	route->SetPosY(posY);
	route->SetPosZ(posZ);
	route->SetRotation(DataModel::LayoutItem::Rotation0);
	route->SetAutomode(automode);
	if (automode == AutomodeYes)
	{
		route->SetFromTrack(fromTrack);
		route->SetFromOrientation(fromOrientation);
		route->SetToTrack(toTrack);
		route->SetToOrientation(toOrientation);
		route->SetSpeed(speed);
		route->SetFeedbackIdReduced(feedbackIdReduced);
		route->SetReducedDelay(reducedDelay);
		route->SetFeedbackIdCreep(feedbackIdCreep);
		route->SetCreepDelay(creepDelay);
		route->SetFeedbackIdStop(feedbackIdStop);
		route->SetStopDelay(stopDelay);
		route->SetFeedbackIdOver(feedbackIdOver);
		route->SetPushpull(pushpull);
		route->SetPropulsion(propulsion);
		route->SetTrainType(trainType);
		route->SetMinTrainLength(minTrainLength);
		route->SetMaxTrainLength(maxTrainLength);
		route->SetWaitAfterRelease(waitAfterRelease);
		route->SetFollowUpRoute(followUpRoute);
	}
	else
	{
		route->SetFromTrack(TrackNone);
		route->SetFromOrientation(OrientationRight);
		route->SetToTrack(TrackNone);
		route->SetToOrientation(OrientationLeft);
		route->SetSpeed(Route::SpeedTravel);
		route->SetFeedbackIdReduced(FeedbackNone);
		route->SetReducedDelay(0);
		route->SetFeedbackIdCreep(FeedbackNone);
		route->SetCreepDelay(0);
		route->SetFeedbackIdStop(FeedbackNone);
		route->SetStopDelay(0);
		route->SetFeedbackIdOver(FeedbackNone);
		route->SetPushpull(Route::PushpullTypeBoth);
		route->SetPropulsion(PropulsionAll);
		route->SetTrainType(TrainTypeAll);
		route->SetMinTrainLength(0);
		route->SetMaxTrainLength(0);
		route->SetWaitAfterRelease(0);
		route->SetFollowUpRoute(RouteNone);
	}

	// Add new route
	Track* newTrack = GetTrack(route->GetFromTrack());
	if (newTrack)
	{
		newTrack->AddRoute(route);
		TrackSave(newTrack);
	}

	RouteSaveAndPublishSettings(route);
	return true;
}

bool Manager::RoutePosition(const RouteID routeID,
	const LayoutPosition posX,
	const LayoutPosition posY,
	string& result)
{
	Route* route = GetRoute(routeID);
	if (!route)
	{
		result = Languages::GetText(Languages::TextRouteDoesNotExist);
		return false;
	}

	if (!route->GetVisible())
	{
		return false;
	}

	if (!CheckLayoutItemPosition(route, posX, posY, route->GetPosZ(), result))
	{
		return false;
	}

	route->SetPosX(posX);
	route->SetPosY(posY);

	RouteSaveAndPublishSettings(route);
	return true;
}

void Manager::RouteSaveAndPublishSettings(const Route* const route)
{
	RouteSave(route);

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->RouteSettings(route->GetID(), route->GetName(), route->GetPosZ());
	}
}

const map<string,DataModel::Route*> Manager::RouteListByName() const
{
	map<string,DataModel::Route*> out;
	std::lock_guard<std::mutex> guard(routeMutex);
	for (auto& route : routes)
	{
		out[route.second->GetName()] = route.second;
	}
	return out;
}

bool Manager::RouteDelete(const RouteID routeID,
	string& result)
{
	if (IsUsedByTimetable(ObjectIdentifier(ObjectTypeRoute, routeID), result))
	{
		return false;
	}

	Route* route = nullptr;
	{
		{
			std::lock_guard<std::mutex> guard(routeMutex);
			if (routeID == RouteNone || routes.count(routeID) != 1)
			{
				result = Languages::GetText(Languages::TextRouteDoesNotExist);
				return false;
			}

			route = routes.at(routeID);
			if (!route)
			{
				result = Languages::GetText(Languages::TextRouteDoesNotExist);
				return false;
			}

			if (route->IsInUse())
			{
				result = Logger::Logger::Format(Languages::GetText(Languages::TextRouteIsInUse), route->GetName());
				return false;
			}
		}

		// this must not be in the lock_guard, it would be a deadlock.
		ObjectIdentifier routeIdentifier(ObjectTypeRoute, routeID);
		if (ObjectIsPartOfRoute(routeIdentifier, route, result))
		{
			return false;
		}

		{
			std::lock_guard<std::mutex> guard(routeMutex);
			routes.erase(routeID);
		}
	}

	// the driving profiles of the route are deleted with the route
	vector<Profile*> routeProfiles;
	{
		std::lock_guard<std::mutex> guard(profileMutex);
		for (auto it = profiles.begin(); it != profiles.end(); )
		{
			if (it->second->GetRoute() == routeID)
			{
				routeProfiles.push_back(it->second);
				it = profiles.erase(it);
				continue;
			}
			++it;
		}
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteRoute(routeID);
		for (auto profile : routeProfiles)
		{
			storage->DeleteProfile(profile->GetID());
		}
	}
	for (auto profile : routeProfiles)
	{
		delete profile;
	}

	const string& routeName = route->GetName();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->RouteDelete(routeID, routeName);
	}
	delete route;
	return true;
}

Route* Manager::GetFirstRouteFromOrToTrack(const TrackID trackID) const
{
	std::lock_guard<std::mutex> guard(routeMutex);
	for (auto& route : routes)
	{
		if (route.second->GetToTrack() == trackID || route.second->GetFromTrack() == trackID)
		{
			return route.second;
		}
	}
	return nullptr;
}

bool Manager::TrackIsDestination(const TrackID trackID) const
{
	std::lock_guard<std::mutex> guard(routeMutex);
	for (auto& route : routes)
	{
		if (route.second->GetToTrack() == trackID && route.second->GetLockState() != LockableItem::LockStateFree)
		{
			return true;
		}
	}
	return false;
}

Layer* Manager::GetLayer(const LayerID layerID) const
{
	std::lock_guard<std::mutex> guard(layerMutex);
	if (layers.count(layerID) != 1)
	{
		return nullptr;
	}
	return layers.at(layerID);
}

const map<string,LayerID> Manager::LayerListByName() const
{
	map<string,LayerID> list;
	std::lock_guard<std::mutex> guard(layerMutex);
	for (auto& layer : layers)
	{
		list[layer.second->GetName()] = layer.first;
	}
	return list;
}

const map<string,LayerID> Manager::LayerListByNameWithFeedback() const
{
	std::set<ObjectID> controlDeviceBusIDs;
	{
		std::lock_guard<std::mutex> guard(controlMutex);
		for (auto& feedback : feedbacks)
		{
			Feedback* f = feedback.second;
			controlDeviceBusIDs.insert((((f->GetControlID() << 8) + f->GetDevice()) << 2) + f->GetBus());
		}
	}
	map<string,LayerID> list = LayerListByName();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& c : controls)
	{
		const ControlInterface* control = c.second;
		if (!control->CanHandle(Hardware::CapabilityFeedback))
		{
			continue;
		}
		const ControlID controlID = c.first;
		if (control->CanHandle(Hardware::CapabilityFeedbackDeviceBus))
		{
			for (const ObjectID controlDeviceBusID : controlDeviceBusIDs)
			{
				if ((controlDeviceBusID >> 10) == controlID)
				{
					const FeedbackDevice device = (controlDeviceBusID >> 2) & 0x000000FF;
					const FeedbackBus bus = (controlDeviceBusID) & 0x00000003;
					const string name = Logger::Logger::Format(Languages::GetText(Languages::TextFeedbacksOfControlDeviceBus), control->GetShortName(), device, bus);
					list[name] = -controlDeviceBusID;
				}
			}
		}
		else
		{
			const string name = Logger::Logger::Format(Languages::GetText(Languages::TextFeedbacksOfControl), control->GetShortName());
			list[name] = -(controlID << 10);
		}
	}
	return list;
}

bool Manager::LayerSave(LayerID layerID, const std::string&name, std::string& result)
{
	Layer* layer = GetLayer(layerID);
	if (!layer)
	{
		layer = CreateAndAddObject(layers, layerMutex);
	}

	if (!layer)
	{
		result = Languages::GetText(Languages::TextUnableToAddLayer);
		return false;
	}

	// if we have a new object we have to update layerID
	layerID = layer->GetID();

	// update existing layer
	layer->SetName(CheckObjectName(layers, layerMutex, layerID, name.size() == 0 ? Languages::GetText(Languages::TextLayer) : name));

	// save in db
	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*layer);
	}
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->LayerSettings(layerID, name);
	}
	return true;
}

bool Manager::LayerHasElements(const Layer* layer,
	string& result)
{
	LayerID layerId = layer->GetID();
	for (auto& track : tracks)
	{
		if (track.second->IsVisibleOnLayer(layerId))
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextLayerIsUsedByTrack), layer->GetName(), track.second->GetName());
			return true;
		}
	}
	for (auto& mySwitch : switches)
	{
		if (mySwitch.second->IsVisibleOnLayer(layerId))
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextLayerIsUsedBySwitch), layer->GetName(), mySwitch.second->GetName());
			return true;
		}
	}
	for (auto& signal : signals)
	{
		if (signal.second->IsVisibleOnLayer(layerId))
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextLayerIsUsedBySignal), layer->GetName(), signal.second->GetName());
			return true;
		}
	}
	for (auto& accessory : accessories)
	{
		if (accessory.second->IsVisibleOnLayer(layerId))
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextLayerIsUsedByAccessory), layer->GetName(), accessory.second->GetName());
			return true;
		}
	}
	for (auto& route : routes)
	{
		if (route.second->IsVisibleOnLayer(layerId))
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextLayerIsUsedByRoute), layer->GetName(), route.second->GetName());
			return true;
		}
	}
	for (auto& feedback : feedbacks)
	{
		if (feedback.second->IsVisibleOnLayer(layerId))
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextLayerIsUsedByFeedback), layer->GetName(), feedback.second->GetName());
			return true;
		}
	}
	for (auto& text : texts)
	{
		if (text.second->IsVisibleOnLayer(layerId))
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextLayerIsUsedByText), layer->GetName(), text.second->GetName());
			return true;
		}
	}
	for (auto& counter : counters)
	{
		if (counter.second->IsVisibleOnLayer(layerId))
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextLayerIsUsedByCounter), layer->GetName(), counter.second->GetName());
			return true;
		}
	}
	for (auto& turntable : turntables)
	{
		if (turntable.second->IsVisibleOnLayer(layerId))
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextLayerIsUsedByTurntable), layer->GetName(), turntable.second->GetName());
			return true;
		}
	}
	return false;
}

bool Manager::LayerDelete(const LayerID layerID,
	string& result)
{
	if (layerID == LayerUndeletable)
	{
		result = Languages::GetText(Languages::TextLayer1IsUndeletable);
		return false;
	}

	if (layerID == LayerNone)
	{
		result = Languages::GetText(Languages::TextLayerDoesNotExist);
		return false;
	}

	Layer* layer = nullptr;
	{
		std::lock_guard<std::mutex> guard(layerMutex);
		if (layers.count(layerID) != 1)
		{
			result = Languages::GetText(Languages::TextLayerDoesNotExist);
			return false;
		}

		layer = layers.at(layerID);
		if (!layer)
		{
			result = Languages::GetText(Languages::TextLayerDoesNotExist);
			return false;
		}

		if (LayerHasElements(layer, result))
		{
			return false;
		}

		layers.erase(layerID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteLayer(layerID);
	}

	const string& layerName = layer->GetName();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->LayerDelete(layerID, layerName);
	}
	delete layer;
	return true;
}

/***************************
* Signal                   *
***************************/

bool Manager::SignalState(const ControlType controlType, const SignalID signalID, const DataModel::AccessoryState state, const bool force)
{
	if (boosterState == BoosterStateStop)
	{
		Warning(Languages::TextBoosterIsTurnedOff);
		return false;
	}
	Signal* signal = GetSignal(signalID);
	if (!signal)
	{
		return false;
	}
	return SignalState(controlType, signal, state, force);
}

bool Manager::SignalState(const ControlType controlType, Signal* signal, const DataModel::AccessoryState state, const bool force)
{
	if (!signal)
	{
		return false;
	}

	if (!force && signal->IsInUse())
	{
		logger->Warning(Languages::TextSignalIsLocked, signal->GetName());
		return false;
	}

	const DataModel::AccessoryState oldState = signal->GetAccessoryState();
	if (oldState == state)
	{
		return true;
	}
	signal->SetAccessoryState(state);

	SignalPublishState(controlType, signal);
	return true;
}

void Manager::SignalPublishState(const ControlType controlType, const DataModel::Signal* signal)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->SignalState(controlType, signal);
	}
}

Signal* Manager::GetSignal(const SignalID signalID) const
{
	std::lock_guard<std::mutex> guard(signalMutex);
	if (signals.count(signalID) != 1)
	{
		return nullptr;
	}
	return signals.at(signalID);
}

Signal* Manager::GetSignal(const ControlID controlID, const Protocol protocol, const Address address) const
{
	std::lock_guard<std::mutex> guard(signalMutex);
	for (auto& signal : signals)
	{
		Signal* s = signal.second;
		if ((s->GetControlID() == controlID)
			&& (s->GetProtocol() == protocol)
			&& (s->UsesAddress(address)))
		{
			return s;
		}
	}
	return nullptr;
}

const std::string& Manager::GetSignalName(const SignalID signalID) const
{
	if (signals.count(signalID) != 1)
	{
		return unknownSignal;
	}
	return signals.at(signalID)->GetName();
}

bool Manager::SignalSave(SignalID signalID,
	const string& name,
	const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const LayoutItemSize height,
	const LayoutRotation rotation,
	const ControlID controlID,
	const string& matchKey,
	const Protocol protocol,
	const Address address,
	const Address serverAddress,
	const DataModel::AccessoryType type,
	const std::map<DataModel::AccessoryState,DataModel::AddressOffset>& offsets,
	const DataModel::AccessoryPulseDuration duration,
	const bool inverted,
	string& result)
{
	if (!CheckControlAccessoryProtocolAddress(controlID, protocol, address, result))
	{
		return false;
	}

	Signal* signal = GetSignal(signalID);
	if (!CheckLayoutItemPosition(signal, posX, posY, posZ, result))
	{
		return false;
	}

	if (!signal)
	{
		signal = CreateAndAddObject(signals, signalMutex);
	}

	if (!signal)
	{
		result = Languages::GetText(Languages::TextUnableToAddSignal);
		return false;
	}

	// if we have a new object we have to update locoID
	signalID = signal->GetID();

	signal->SetName(CheckObjectName(signals, signalMutex, signalID, name.size() == 0 ? Languages::GetText(Languages::TextSignal) : name));
	signal->SetPosX(posX);
	signal->SetPosY(posY);
	signal->SetPosZ(posZ);
	signal->SetHeight(height);
	signal->SetRotation(rotation);
	signal->SetControlID(controlID);
	signal->SetMatchKey(matchKey);
	signal->SetProtocol(protocol);
	signal->SetAddress(address);
	signal->SetServerAddress(serverAddress);
	signal->SetAccessoryType(type);
	signal->SetStateAddressOffsets(offsets);
	signal->SetAccessoryPulseDuration(duration);
	signal->SetInverted(inverted);

	SignalSaveAndPublishSettings(signal);
	return true;
}

bool Manager::SignalPosition(const SignalID signalID,
	const LayoutPosition posX,
	const LayoutPosition posY,
	string& result)
{
	Signal* signal = GetSignal(signalID);
	if (!signal)
	{
		result = Languages::GetText(Languages::TextSignalDoesNotExist);
		return false;
	}

	if (!CheckLayoutItemPosition(signal, posX, posY, signal->GetPosZ(), result))
	{
		return false;
	}

	signal->SetPosX(posX);
	signal->SetPosY(posY);

	SignalSaveAndPublishSettings(signal);
	return true;
}

bool Manager::SignalRotate(const SignalID signalID,
	string& result)
{
	Signal* signal = GetSignal(signalID);
	if (!signal)
	{
		result = Languages::GetText(Languages::TextSignalDoesNotExist);
		return false;
	}

	signal->Rotate();

	SignalSaveAndPublishSettings(signal);
	return true;
}

void Manager::SignalSaveAndPublishSettings(const Signal* const signal)
{
	// save in db
	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*signal);
	}

	SignalPublishSettings(signal);
}

void Manager::SignalPublishSettings(const Signal* const signal)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->SignalSettings(signal->GetID(), signal->GetName(), signal->GetPosZ(), signal->GetMatchKey());
	}
}

bool Manager::SignalDelete(const SignalID signalID,
	string& result)
{
	Signal* signal = nullptr;
	{
		std::lock_guard<std::mutex> guard(signalMutex);
		if (signalID == SignalNone || signals.count(signalID) != 1)
		{
			result = Languages::GetText(Languages::TextSignalDoesNotExist);
			return false;
		}

		signal = signals.at(signalID);
		if (!signal)
		{
			result = Languages::GetText(Languages::TextSignalDoesNotExist);
			return false;
		}

		if (signal->IsInUse())
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextSignalIsUsedByLoco), signal->GetName(), GetLocoBaseName(signal->GetLocoBase()));
			return false;
		}

		Track* track = signal->GetTrack();
		if (track)
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextSignalIsUsedByTrack), signal->GetName(), track->GetName());
			return false;
		}

		ObjectIdentifier signalIdentifier(ObjectTypeSignal, signalID);
		if (ObjectIsPartOfRoute(signalIdentifier, signal, result))
		{
			return false;
		}

		signals.erase(signalID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteSignal(signalID);
	}

	const string& name = signal->GetName();
	const string& matchKey = signal->GetMatchKey();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->SignalDelete(signalID, name, matchKey);
	}

	delete signal;
	return true;
}

const map<string,DataModel::Signal*> Manager::SignalListByName() const
{
	map<string,DataModel::Signal*> out;
	std::lock_guard<std::mutex> guard(signalMutex);
	for (auto& signal : signals)
	{
		out[signal.second->GetName()] = signal.second;
	}
	return out;
}

const map<string,DataModel::AccessoryConfig> Manager::SignalConfigByName() const
{
	map<string,DataModel::AccessoryConfig> out;
	{
		std::lock_guard<std::mutex> guard(signalMutex);
		for (auto& signal : signals)
		{
			out[signal.second->GetName()] = *(signal.second);
		}
	}

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->AddUnmatchedAccessories(out);
	}
	return out;
}

Signal* Manager::GetSignalByMatchKey(const ControlID controlId, const string& matchKey) const
{
	std::lock_guard<std::mutex> guard(signalMutex);
	for (auto& signal : signals)
	{
		Signal* signalConfig = signal.second;
		if (signalConfig->GetControlID() == controlId && signalConfig->GetMatchKey().compare(matchKey) == 0)
		{
			return signalConfig;
		}
	}
	return nullptr;
}

void Manager::SignalRemoveMatchKey(const SignalID signalId)
{
	Signal* signal = GetSignal(signalId);
	if (!signal)
	{
		return;
	}
	signal->ClearMatchKey();
}

bool Manager::SignalRelease(const SignalID signalID)
{
	Signal* signal = GetSignal(signalID);
	if (!signal)
	{
		return false;
	}
	return signal->Release(logger, ObjectIdentifier());
}

/***************************
* Cluster                  *
***************************/

Cluster* Manager::GetCluster(const ClusterID clusterID) const
{
	std::lock_guard<std::mutex> guard(clusterMutex);
	if (clusters.count(clusterID) != 1)
	{
		return nullptr;
	}
	return clusters.at(clusterID);
}

const map<string,DataModel::Cluster*> Manager::ClusterListByName() const
{
	map<string,DataModel::Cluster*> out;
	std::lock_guard<std::mutex> guard(clusterMutex);
	for (auto& cluster : clusters)
	{
		out[cluster.second->GetName()] = cluster.second;
	}
	return out;
}

bool Manager::ClusterSave(ClusterID clusterID,
	const string& name,
	const vector<Relation*>& newTracks,
	string& result)
{
	Cluster* cluster = GetCluster(clusterID);
	if (!cluster)
	{
		cluster = CreateAndAddObject(clusters, clusterMutex);
	}

	if (!cluster)
	{
		result = Languages::GetText(Languages::TextUnableToAddCluster);
		return false;
	}

	// if we have a new object we have to update clusterID
	if (clusterID == 0)
	{
		clusterID = cluster->GetID();
		for (auto track : newTracks)
		{
			track->ObjectID1(clusterID);
		}
	}

	// update existing cluster
	cluster->SetName(CheckObjectName(clusters, clusterMutex, clusterID, name.size() == 0 ? Languages::GetText(Languages::TextCluster) : name));
	cluster->AssignTracks(newTracks);

	// save in db
	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*cluster);
	}
	return true;
}

bool Manager::ClusterDelete(const ClusterID clusterID)
{
	if (clusterID == ClusterNone)
	{
		return false;
	}
	Cluster* cluster = nullptr;
	{
		std::lock_guard<std::mutex> guard(clusterMutex);
		if (clusters.count(clusterID) != 1)
		{
			return false;
		}

		cluster = clusters.at(clusterID);
		clusters.erase(clusterID);
	}

	cluster->DeleteTracks();

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteCluster(clusterID);
	}

	const string& clusterName = cluster->GetName();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->ClusterDelete(clusterID, clusterName);
	}
	delete cluster;
	return true;
}

/***************************
* Text                  *
***************************/

Text* Manager::GetText(const TextID textID) const
{
	std::lock_guard<std::mutex> guard(textMutex);
	if (texts.count(textID) != 1)
	{
		return nullptr;
	}
	return texts.at(textID);
}

const map<string,DataModel::Text*> Manager::TextListByName() const
{
	map<string,DataModel::Text*> out;
	std::lock_guard<std::mutex> guard(textMutex);
	for (auto& text : texts)
	{
		out[text.second->GetName()] = text.second;
	}
	return out;
}

bool Manager::TextSave(TextID textID,
	const string& name,
	const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const LayoutItemSize width,
	const LayoutRotation rotation,
	string& result)
{
	Text* text = GetText(textID);
	if (!CheckLayoutItemPosition(text, posX, posY, posZ, width, LayoutItem::Height1, rotation, result))
	{
		return false;
	}

	if (!text)
	{
		text = CreateAndAddObject(texts, textMutex);
	}

	if (!text)
	{
		result = Languages::GetText(Languages::TextUnableToAddText);
		return false;
	}

	// if we have a new object we have to update textID
	textID = text->GetID();

	// update existing text
	text->SetName(CheckObjectName(texts, textMutex, textID, name.size() == 0 ? Languages::GetText(Languages::TextText) : name));
	text->SetPosX(posX);
	text->SetPosY(posY);
	text->SetPosZ(posZ);
	text->SetWidth(width);
	text->SetHeight(LayoutItem::Height1);
	text->SetRotation(rotation);

	TextSaveAndPublishSettings(text);
	return true;
}

bool Manager::TextPosition(TextID textID,
	const LayoutPosition posX,
	const LayoutPosition posY,
	string& result)
{
	Text* text = GetText(textID);
	if (!text)
	{
		result = Languages::GetText(Languages::TextTextDoesNotExist);
		return false;
	}

	if (!CheckLayoutItemPosition(text, posX, posY, text->GetPosZ(), text->GetWidth(), LayoutItem::Height1, text->GetRotation(), result))
	{
		return false;
	}

	text->SetPosX(posX);
	text->SetPosY(posY);

	TextSaveAndPublishSettings(text);
	return true;
}

bool Manager::TextRotate(TextID textID,
	string& result)
{
	Text* text = GetText(textID);
	if (!text)
	{
		result = Languages::GetText(Languages::TextTextDoesNotExist);
		return false;
	}

	LayoutRotation newRotation = text->GetRotation();
	++newRotation;
	if (!CheckLayoutItemPosition(text, text->GetPosX(), text->GetPosY(), text->GetPosZ(), text->GetWidth(), LayoutItem::Height1, newRotation, result))
	{
		return false;
	}

	text->SetRotation(newRotation);

	TextSaveAndPublishSettings(text);
	return true;
}

void Manager::TextSaveAndPublishSettings(const Text* const text)
{
	// save in db
	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*text);
	}

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->TextSettings(text->GetID(), text->GetName(), text->GetPosZ());
	}
}

bool Manager::TextDelete(const TextID textID, string& result)
{
	if (textID == TextNone)
	{
		result = Languages::GetText(Languages::TextTextDoesNotExist);
		return false;
	}
	Text* text = nullptr;
	{
		std::lock_guard<std::mutex> guard(textMutex);
		if (texts.count(textID) != 1)
		{
			result = Languages::GetText(Languages::TextTextDoesNotExist);
			return false;
		}

		text = texts.at(textID);
		texts.erase(textID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteText(textID);
	}

	const string& textName = text->GetName();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->TextDelete(textID, textName);
	}
	delete text;
	return true;
}

/***************************
* Counter                  *
***************************/

DataModel::Counter* Manager::GetCounter(const CounterID counterID) const
{
	std::lock_guard<std::mutex> guard(counterMutex);
	if (counters.count(counterID) != 1)
	{
		return nullptr;
	}
	return counters.at(counterID);
}

const map<string,DataModel::Counter*> Manager::CounterListByName() const
{
	map<string,DataModel::Counter*> out;
	std::lock_guard<std::mutex> guard(counterMutex);
	for (auto& counter : counters)
	{
		out[counter.second->GetName()] = counter.second;
	}
	return out;
}

bool Manager::CounterSave(CounterID counterID,
	const string& name,
	const int max,
	const int min,
	const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const LayoutRotation rotation,
	string& result)
{
	Counter* counter = GetCounter(counterID);
	if (!CheckLayoutItemPosition(counter, posX, posY, posZ, LayoutItem::Width1, LayoutItem::Height1, rotation, result))
	{
		return false;
	}

	if (!counter)
	{
		counter = CreateAndAddObject(counters, counterMutex);
	}

	if (!counter)
	{
		result = Languages::GetText(Languages::TextUnableToAddCounter);
		return false;
	}

	// if we have a new object we have to update counterID
	counterID = counter->GetID();

	// update existing counter
	counter->SetName(CheckObjectName(counters, counterMutex, counterID, name.size() == 0 ? Languages::GetText(Languages::TextCounter) : name));
	counter->SetMax(max);
	counter->SetMin(min);
	counter->SetPosX(posX);
	counter->SetPosY(posY);
	counter->SetPosZ(posZ);
	counter->SetWidth(LayoutItem::Width1);
	counter->SetHeight(LayoutItem::Height1);
	counter->SetRotation(rotation);

	CounterSaveAndPublishSettings(counter);
	return true;
}

bool Manager::CounterPosition(CounterID counterID,
	const LayoutPosition posX,
	const LayoutPosition posY,
	string& result)
{
	Counter* counter = GetCounter(counterID);
	if (!counter)
	{
		result = Languages::GetText(Languages::TextCounterDoesNotExist);
		return false;
	}

	if (!CheckLayoutItemPosition(counter, posX, posY, counter->GetPosZ(), LayoutItem::Width1, LayoutItem::Height1, counter->GetRotation(), result))
	{
		return false;
	}

	counter->SetPosX(posX);
	counter->SetPosY(posY);

	CounterSaveAndPublishSettings(counter);
	return true;
}

bool Manager::CounterRotate(CounterID counterID,
	string& result)
{
	Counter* counter = GetCounter(counterID);
	if (!counter)
	{
		result = Languages::GetText(Languages::TextCounterDoesNotExist);
		return false;
	}

	LayoutRotation newRotation = counter->GetRotation();
	++newRotation;
	if (!CheckLayoutItemPosition(counter, counter->GetPosX(), counter->GetPosY(), counter->GetPosZ(), LayoutItem::Width1, LayoutItem::Height1, newRotation, result))
	{
		return false;
	}

	counter->SetRotation(newRotation);

	CounterSaveAndPublishSettings(counter);
	return true;
}

void Manager::CounterSaveAndPublishSettings(const Counter* const counter)
{
	// save in db
	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*counter);
	}

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->CounterSettings(counter->GetID(), counter->GetName(), counter->GetPosZ());
	}
}

void Manager::CounterPublishState(const DataModel::Counter* const counter)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->CounterState(counter);
	}
}

bool Manager::CounterDelete(const CounterID counterID, string& result)
{
	if (counterID == CounterNone)
	{
		result = Languages::GetText(Languages::TextCounterDoesNotExist);
		return false;
	}
	Counter* counter = nullptr;
	{
		std::lock_guard<std::mutex> guard(counterMutex);
		if (counters.count(counterID) != 1)
		{
			result = Languages::GetText(Languages::TextCounterDoesNotExist);
			return false;
		}

		counter = counters.at(counterID);
		counters.erase(counterID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteCounter(counterID);
	}

	const string& counterName = counter->GetName();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->CounterDelete(counterID, counterName);
	}
	delete counter;
	return true;
}

/***************************
* Turntable                *
***************************/

Turntable* Manager::GetTurntable(const TurntableID turntableID) const
{
	std::lock_guard<std::mutex> guard(turntableMutex);
	if (turntables.count(turntableID) != 1)
	{
		return nullptr;
	}
	return turntables.at(turntableID);
}

const map<string,DataModel::Turntable*> Manager::TurntableListByName() const
{
	map<string,DataModel::Turntable*> out;
	std::lock_guard<std::mutex> guard(turntableMutex);
	for (auto& turntable : turntables)
	{
		out[turntable.second->GetName()] = turntable.second;
	}
	return out;
}

bool Manager::TurntableSave(TurntableID turntableID,
	const string& name,
	const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const LayoutItemSize size,
	const ControlID controlID,
	const Protocol protocol,
	const Address address,
	const unsigned char positions,
	const unsigned short turnDuration,
	const DataModel::AccessoryPulseDuration duration,
	string& result)
{
	if (!CheckControlAccessoryProtocolAddress(controlID, protocol, address, result))
	{
		return false;
	}

	const LayoutItemSize checkedSize = (size == 0) ? LayoutItem::Width1 : size;
	Turntable* turntable = GetTurntable(turntableID);
	if (!CheckLayoutItemPosition(turntable, posX, posY, posZ, checkedSize, checkedSize, LayoutItem::Rotation0, result))
	{
		return false;
	}

	if (!turntable)
	{
		turntable = CreateAndAddObject(turntables, turntableMutex);
	}

	if (!turntable)
	{
		result = Languages::GetText(Languages::TextUnableToAddTurntable);
		return false;
	}

	// if we have a new object we have to update turntableID
	turntableID = turntable->GetID();

	turntable->SetName(CheckObjectName(turntables, turntableMutex, turntableID, name.size() == 0 ? Languages::GetText(Languages::TextTurntable) : name));
	turntable->SetPosX(posX);
	turntable->SetPosY(posY);
	turntable->SetPosZ(posZ);
	turntable->SetWidth(checkedSize);
	turntable->SetHeight(checkedSize);
	turntable->SetRotation(LayoutItem::Rotation0);
	turntable->SetControlID(controlID);
	turntable->SetProtocol(protocol);
	turntable->SetAddress(address);
	turntable->SetPositions(positions);
	turntable->SetTurnDuration(turnDuration);
	turntable->SetAccessoryPulseDuration(duration);

	TurntableSaveAndPublishSettings(turntable);
	return true;
}

bool Manager::TurntablePosition(const TurntableID turntableID,
	const LayoutPosition posX,
	const LayoutPosition posY,
	string& result)
{
	Turntable* turntable = GetTurntable(turntableID);
	if (!turntable)
	{
		result = Languages::GetText(Languages::TextTurntableDoesNotExist);
		return false;
	}

	if (!CheckLayoutItemPosition(turntable, posX, posY, turntable->GetPosZ(), turntable->GetWidth(), turntable->GetHeight(), LayoutItem::Rotation0, result))
	{
		return false;
	}

	turntable->SetPosX(posX);
	turntable->SetPosY(posY);

	TurntableSaveAndPublishSettings(turntable);
	return true;
}

void Manager::TurntableSaveAndPublishSettings(const Turntable* const turntable)
{
	// save in db
	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*turntable);
	}

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->TurntableSettings(turntable->GetID(), turntable->GetName(), turntable->GetPosZ());
	}
}

void Manager::TurntablePublishState(const ControlType controlType, const DataModel::Turntable* const turntable)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->TurntableState(controlType, turntable);
	}
}

bool Manager::TurntableState(const ControlType controlType,
	const TurntableID turntableID,
	const DataModel::AccessoryState position,
	const bool force,
	const bool wait)
{
	if (boosterState == BoosterStateStop)
	{
		Warning(Languages::TextBoosterIsTurnedOff);
		return false;
	}

	Turntable* turntable = GetTurntable(turntableID);
	if (!turntable)
	{
		return false;
	}

	if (!turntable->IsValidPosition(position))
	{
		logger->Warning(Languages::TextTurntablePositionInvalid, turntable->GetName(), static_cast<unsigned int>(position));
		return false;
	}

	if (!force && turntable->IsInUse())
	{
		logger->Warning(Languages::TextTurntableIsLocked, turntable->GetName());
		return false;
	}

	if (turntable->GetAccessoryState() == position)
	{
		return true;
	}

	turntable->SetAccessoryState(position);
	logger->Info(Languages::TextTurntableTurns, turntable->GetName(), static_cast<unsigned int>(position));
	TurntablePublishState(controlType, turntable);

	if (wait)
	{
		Utils::Utils::SleepForSeconds(turntable->GetTurnDuration());
	}
	return true;
}

bool Manager::TurntableRelease(const TurntableID turntableID)
{
	Turntable* turntable = GetTurntable(turntableID);
	if (!turntable)
	{
		return false;
	}
	return turntable->Release(logger, ObjectIdentifier());
}

bool Manager::TurntableDelete(const TurntableID turntableID,
	string& result)
{
	Turntable* turntable = nullptr;
	{
		std::lock_guard<std::mutex> guard(turntableMutex);
		if (turntableID == TurntableNone || turntables.count(turntableID) != 1)
		{
			result = Languages::GetText(Languages::TextTurntableDoesNotExist);
			return false;
		}

		turntable = turntables.at(turntableID);
		if (!turntable)
		{
			result = Languages::GetText(Languages::TextTurntableDoesNotExist);
			return false;
		}

		if (turntable->IsInUse())
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextTurntableIsUsedByLoco), turntable->GetName(), GetLocoBaseName(turntable->GetLocoBase()));
			return false;
		}

		ObjectIdentifier turntableIdentifier(ObjectTypeTurntable, turntableID);
		if (ObjectIsPartOfRoute(turntableIdentifier, turntable, result))
		{
			return false;
		}

		turntables.erase(turntableID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteTurntable(turntableID);
	}

	const string& name = turntable->GetName();
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->TurntableDelete(turntableID, name);
	}

	delete turntable;
	return true;
}

/***************************
* Macro                    *
***************************/

Macro* Manager::GetMacro(const MacroID macroID) const
{
	std::lock_guard<std::mutex> guard(macroMutex);
	if (macros.count(macroID) != 1)
	{
		return nullptr;
	}
	return macros.at(macroID);
}

const map<string,DataModel::Macro*> Manager::MacroListByName() const
{
	map<string,DataModel::Macro*> out;
	std::lock_guard<std::mutex> guard(macroMutex);
	for (auto& macro : macros)
	{
		out[macro.second->GetName()] = macro.second;
	}
	return out;
}

bool Manager::MacroSave(MacroID macroID,
	const string& name,
	const vector<Relation*>& steps,
	string& result)
{
	Macro* macro = GetMacro(macroID);
	if (!macro)
	{
		macro = CreateAndAddObject(macros, macroMutex);
	}

	if (!macro)
	{
		result = Languages::GetText(Languages::TextUnableToAddMacro);
		for (auto step : steps)
		{
			delete step;
		}
		return false;
	}

	// if we have a new object we have to update macroID
	macroID = macro->GetID();
	for (auto step : steps)
	{
		step->ObjectID1(macroID);
	}

	if (!macro->AssignSteps(steps))
	{
		result = Logger::Logger::Format(Languages::GetText(Languages::TextMacroIsRunning), macro->GetName());
		for (auto step : steps)
		{
			delete step;
		}
		return false;
	}

	macro->SetName(CheckObjectName(macros, macroMutex, macroID, name.size() == 0 ? Languages::GetText(Languages::TextMacro) : name));

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*macro);
	}
	return true;
}

bool Manager::MacroDelete(const MacroID macroID,
	string& result)
{
	if (IsUsedByTimetable(ObjectIdentifier(ObjectTypeMacro, macroID), result))
	{
		return false;
	}

	Macro* macro = nullptr;
	{
		std::lock_guard<std::mutex> guard(macroMutex);
		if (macroID == MacroNone || macros.count(macroID) != 1)
		{
			result = Languages::GetText(Languages::TextMacroDoesNotExist);
			return false;
		}

		macro = macros.at(macroID);
		if (macro->IsRunning())
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextMacroIsRunning), macro->GetName());
			return false;
		}

		const ObjectIdentifier macroIdentifier(ObjectTypeMacro, macroID);
		for (auto& other : macros)
		{
			if (other.first != macroID && other.second->UsesObject(macroIdentifier))
			{
				result = Logger::Logger::Format(Languages::GetText(Languages::TextObjectIsUsedByMacro), macro->GetName(), other.second->GetName());
				return false;
			}
		}

		if (ObjectIsPartOfRoute(macroIdentifier, macro, result))
		{
			return false;
		}

		macros.erase(macroID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteMacro(macroID);
	}

	delete macro;
	return true;
}

bool Manager::MacroExecute(const MacroID macroID)
{
	Macro* macro = nullptr;
	{
		std::lock_guard<std::mutex> guard(macroMutex);
		if (macros.count(macroID) != 1)
		{
			logger->Warning(Languages::TextMacroDoesNotExist);
			return false;
		}
		macro = macros.at(macroID);
		// mark as running before the thread starts, a running macro is not deleted
		macro->Begin();
	}
	logger->Info(Languages::TextMacroExecuted, macro->GetName());
	std::thread([this, macro]()
		{
			Utils::Utils::SetThreadName("Macro");
			macro->ExecuteBegun(logger);
		}).detach();
	return true;
}

/***************************
* Journey                  *
***************************/

Journey* Manager::GetJourney(const JourneyID journeyID) const
{
	std::lock_guard<std::mutex> guard(journeyMutex);
	if (journeys.count(journeyID) != 1)
	{
		return nullptr;
	}
	return journeys.at(journeyID);
}

const map<string,DataModel::Journey*> Manager::JourneyListByName() const
{
	map<string,DataModel::Journey*> out;
	std::lock_guard<std::mutex> guard(journeyMutex);
	for (auto& journey : journeys)
	{
		out[journey.second->GetName()] = journey.second;
	}
	return out;
}

const map<string,JourneyID> Manager::JourneysOfTrack(const TrackID trackID) const
{
	map<string,JourneyID> out;
	std::lock_guard<std::mutex> guard(journeyMutex);
	for (auto& journey : journeys)
	{
		if (journey.second->GetFromTrack() == trackID)
		{
			out[journey.second->GetName()] = journey.first;
		}
	}
	return out;
}

bool Manager::JourneySave(JourneyID journeyID,
	const string& name,
	const TrackID fromTrack,
	const TrackID toTrack,
	const vector<Journey::Stage>& stages,
	const map<TrackID,Pause>& stops,
	string& result)
{
	Journey* journey = GetJourney(journeyID);
	if (!journey)
	{
		journey = CreateAndAddObject(journeys, journeyMutex);
	}

	if (!journey)
	{
		result = Languages::GetText(Languages::TextUnableToAddJourney);
		return false;
	}

	journeyID = journey->GetID();
	{
		const string checkedName = CheckObjectName(journeys, journeyMutex, journeyID, name.size() == 0 ? Languages::GetText(Languages::TextJourney) : name);
		std::lock_guard<std::mutex> guard(journeyMutex);
		journey->SetName(checkedName);
		journey->SetFromTrack(fromTrack);
		journey->SetToTrack(toTrack);
		journey->SetStages(stages);
		journey->SetStops(stops);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*journey);
	}
	return true;
}

bool Manager::JourneyDelete(const JourneyID journeyID,
	string& result)
{
	if (IsUsedByTimetable(ObjectIdentifier(ObjectTypeJourney, journeyID), result))
	{
		return false;
	}

	Journey* journey = nullptr;
	{
		std::lock_guard<std::mutex> guard(journeyMutex);
		if (journeyID == JourneyNone || journeys.count(journeyID) != 1)
		{
			result = Languages::GetText(Languages::TextJourneyDoesNotExist);
			return false;
		}
		journey = journeys.at(journeyID);
		journeys.erase(journeyID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteJourney(journeyID);
	}

	// locos driving the journey have a copy of it
	delete journey;
	return true;
}

/***************************
* Timetable                *
***************************/

Timetable* Manager::GetTimetable(const TimetableID timetableID) const
{
	std::lock_guard<std::mutex> guard(timetableMutex);
	if (timetables.count(timetableID) != 1)
	{
		return nullptr;
	}
	return timetables.at(timetableID);
}

const map<string,DataModel::Timetable*> Manager::TimetableListByName() const
{
	map<string,DataModel::Timetable*> out;
	std::lock_guard<std::mutex> guard(timetableMutex);
	for (auto& timetable : timetables)
	{
		out[timetable.second->GetName()] = timetable.second;
	}
	return out;
}

bool Manager::TimetableSave(TimetableID timetableID,
	const string& name,
	const unsigned short startMinute,
	const unsigned int factor,
	const vector<Timetable::Entry>& entries,
	string& result)
{
	for (auto& entry : entries)
	{
		if (entry.action.GetObjectType() == ObjectTypeMacro && !entry.timed)
		{
			result = Languages::GetText(Languages::TextTimetableMacroNeedsTime);
			return false;
		}
	}

	Timetable* timetable = GetTimetable(timetableID);
	if (!timetable)
	{
		timetable = CreateAndAddObject(timetables, timetableMutex);
	}

	if (!timetable)
	{
		result = Languages::GetText(Languages::TextUnableToAddTimetable);
		return false;
	}

	timetableID = timetable->GetID();
	{
		const string checkedName = CheckObjectName(timetables, timetableMutex, timetableID, name.size() == 0 ? Languages::GetText(Languages::TextTimetable) : name);
		std::lock_guard<std::mutex> guard(timetableMutex);
		timetable->SetName(checkedName);
		timetable->SetStartMinute(startMinute);
		timetable->SetFactor(factor);
		timetable->SetEntries(entries);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*timetable);
	}
	return true;
}

bool Manager::TimetableDelete(const TimetableID timetableID,
	string& result)
{
	Timetable* timetable = nullptr;
	{
		std::lock_guard<std::mutex> guard(timetableMutex);
		if (timetableID == TimetableNone || timetables.count(timetableID) != 1)
		{
			result = Languages::GetText(Languages::TextTimetableDoesNotExist);
			return false;
		}
		timetable = timetables.at(timetableID);
		if (timetableRunner->GetStatus().timetableID == timetableID)
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextTimetableIsRunning), timetable->GetName());
			return false;
		}
		timetables.erase(timetableID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteTimetable(timetableID);
	}

	delete timetable;
	return true;
}

bool Manager::TimetableStart(const TimetableID timetableID,
	const unsigned char weekday,
	const unsigned short minute,
	const unsigned int factor,
	string& result)
{
	std::lock_guard<std::mutex> guard(timetableMutex);
	if (timetables.count(timetableID) != 1)
	{
		result = Languages::GetText(Languages::TextTimetableDoesNotExist);
		return false;
	}
	if (!timetableRunner->Start(*(timetables.at(timetableID)), weekday, minute, factor))
	{
		result = Logger::Logger::Format(Languages::GetText(Languages::TextTimetableIsRunning), timetableRunner->GetStatus().name);
		return false;
	}
	return true;
}

bool Manager::TimetableStop()
{
	return timetableRunner->Stop();
}

TimetableRunner::Status Manager::TimetableStatus() const
{
	return timetableRunner->GetStatus();
}

void Manager::TimetablePublishStatus(const TimetableRunner::Status& status)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->TimetableState(status);
	}
}

void Manager::TimetableFilterRoutes(const TimetableRunner::Train& train, vector<Route*>& routes)
{
	timetableRunner->FilterRoutes(train, routes);
}

Pause Manager::TimetableRouteReserved(const ObjectIdentifier& locoBaseIdentifier, const RouteID routeID)
{
	return timetableRunner->RouteReserved(locoBaseIdentifier, routeID);
}

bool Manager::IsUsedByTimetable(const ObjectIdentifier& identifier, string& result) const
{
	string timetableName;
	{
		std::lock_guard<std::mutex> guard(timetableMutex);
		for (auto& timetable : timetables)
		{
			if (timetable.second->UsesObject(identifier))
			{
				timetableName = timetable.second->GetName();
				break;
			}
		}
	}
	if (timetableName.empty())
	{
		return false;
	}

	string name;
	const ObjectID id = identifier.GetObjectID();
	switch (identifier.GetObjectType())
	{
		case ObjectTypeRoute:
			name = GetRouteName(id);
			break;

		case ObjectTypeJourney:
		{
			const Journey* journey = GetJourney(id);
			name = journey ? journey->GetName() : "";
			break;
		}

		case ObjectTypeMacro:
		{
			const Macro* macro = GetMacro(id);
			name = macro ? macro->GetName() : "";
			break;
		}

		case ObjectTypeTrack:
			name = GetTrackName(id);
			break;

		case ObjectTypeFeedback:
			name = GetFeedbackName(id);
			break;

		default:
			name = GetLocoBaseName(identifier);
			break;
	}
	result = Logger::Logger::Format(Languages::GetText(Languages::TextObjectIsUsedByTimetable), name, timetableName);
	return true;
}

/***************************
* Wagon                    *
***************************/

Wagon* Manager::GetWagon(const WagonID wagonID) const
{
	std::lock_guard<std::mutex> guard(wagonMutex);
	if (wagons.count(wagonID) != 1)
	{
		return nullptr;
	}
	return wagons.at(wagonID);
}

const map<string,DataModel::Wagon*> Manager::WagonListByName() const
{
	map<string,DataModel::Wagon*> out;
	std::lock_guard<std::mutex> guard(wagonMutex);
	for (auto& wagon : wagons)
	{
		out[wagon.second->GetName()] = wagon.second;
	}
	return out;
}

string Manager::GetWagonImage(const WagonID wagonID) const
{
	std::lock_guard<std::mutex> guard(wagonMutex);
	const auto wagon = wagons.find(wagonID);
	return wagon == wagons.end() ? string() : wagon->second->GetImage();
}

bool Manager::WagonSave(WagonID& wagonID,
	const string& name,
	const Length length,
	const TrainType trainType,
	const string& image,
	string& result)
{
	Wagon* wagon = GetWagon(wagonID);
	if (!wagon)
	{
		wagon = CreateAndAddObject(wagons, wagonMutex);
	}

	if (!wagon)
	{
		result = Languages::GetText(Languages::TextUnableToAddWagon);
		return false;
	}

	wagonID = wagon->GetID();
	{
		const string checkedName = CheckObjectName(wagons, wagonMutex, wagonID, name.size() == 0 ? Languages::GetText(Languages::TextWagon) : name);
		std::lock_guard<std::mutex> guard(wagonMutex);
		wagon->SetName(checkedName);
		wagon->SetLength(length);
		wagon->SetTrainType(trainType);
		if (!image.empty())
		{
			wagon->SetImage(image);
		}
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*wagon);
	}

	// the trains with this wagon get the new length and train type
	std::lock_guard<std::mutex> guard(multipleUnitMutex);
	for (auto& entry : multipleUnits)
	{
		MultipleUnit* multipleUnit = entry.second;
		const vector<WagonID> wagonIDs = multipleUnit->GetWagonIDs();
		if (std::find(wagonIDs.begin(), wagonIDs.end(), wagonID) == wagonIDs.end())
		{
			continue;
		}
		Length trainLength = multipleUnit->GetLength();
		TrainType trainTrainType = multipleUnit->GetTrainType();
		TrainOfVehicles(multipleUnit->GetSlaves(), multipleUnit->GetWagons(), trainLength, trainTrainType);
		multipleUnit->SetLength(trainLength);
		multipleUnit->SetTrainType(trainTrainType);
		MultipleUnitSave(multipleUnit);
	}
	return true;
}

bool Manager::WagonDelete(const WagonID wagonID,
	string& result)
{
	Wagon* wagon = GetWagon(wagonID);
	if (!wagon)
	{
		result = Languages::GetText(Languages::TextWagonDoesNotExist);
		return false;
	}

	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		for (auto& entry : multipleUnits)
		{
			const vector<WagonID> wagonIDs = entry.second->GetWagonIDs();
			if (std::find(wagonIDs.begin(), wagonIDs.end(), wagonID) != wagonIDs.end())
			{
				result = Logger::Logger::Format(Languages::GetText(Languages::TextWagonIsUsedByTrain), wagon->GetName(), entry.second->GetName());
				return false;
			}
		}
	}

	{
		std::lock_guard<std::mutex> guard(wagonMutex);
		wagons.erase(wagonID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteWagon(wagonID);
	}
	delete wagon;
	return true;
}

/***************************
* Driving profile          *
***************************/

Profile* Manager::GetProfile(const ProfileID profileID) const
{
	std::lock_guard<std::mutex> guard(profileMutex);
	if (profiles.count(profileID) != 1)
	{
		return nullptr;
	}
	return profiles.at(profileID);
}

const map<string,DataModel::Profile*> Manager::ProfileListByName() const
{
	map<string,DataModel::Profile*> out;
	std::lock_guard<std::mutex> guard(profileMutex);
	for (auto& profile : profiles)
	{
		out[profile.second->GetName()] = profile.second;
	}
	return out;
}

bool Manager::ProfileSave(ProfileID profileID,
	const string& name,
	const RouteID routeID,
	const Profile::Scope scope,
	const LocoID locoID,
	const TrainType trainTypes,
	const vector<Profile::Event>& events,
	string& result)
{
	if (!GetRoute(routeID))
	{
		result = Languages::GetText(Languages::TextRouteDoesNotExist);
		return false;
	}

	Profile* profile = GetProfile(profileID);
	if (!profile)
	{
		profile = CreateAndAddObject(profiles, profileMutex);
	}

	if (!profile)
	{
		result = Languages::GetText(Languages::TextUnableToAddProfile);
		return false;
	}

	profileID = profile->GetID();
	{
		const string checkedName = CheckObjectName(profiles, profileMutex, profileID, name.size() == 0 ? Languages::GetText(Languages::TextProfile) : name);
		std::lock_guard<std::mutex> guard(profileMutex);
		profile->SetName(checkedName);
		profile->SetRoute(routeID);
		profile->SetScope(scope);
		profile->SetLoco(locoID);
		profile->SetTrainTypes(trainTypes);
		profile->SetEvents(events);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->Save(*profile);
	}
	return true;
}

bool Manager::ProfileDelete(const ProfileID profileID,
	string& result)
{
	Profile* profile = nullptr;
	{
		std::lock_guard<std::mutex> guard(profileMutex);
		if (profileID == ProfileNone || profiles.count(profileID) != 1)
		{
			result = Languages::GetText(Languages::TextProfileDoesNotExist);
			return false;
		}
		profile = profiles.at(profileID);
		profiles.erase(profileID);
	}

	if (storage)
	{
		TransactionGuard guard(storage);
		storage->DeleteProfile(profileID);
	}

	// locos driving a route have a copy of the events
	delete profile;
	return true;
}

vector<Profile::Event> Manager::ProfileEvents(const RouteID routeID,
	const ObjectType locoType,
	const LocoID locoID,
	const TrainType trainType,
	string& profileName) const
{
	std::lock_guard<std::mutex> guard(profileMutex);
	const Profile* best = nullptr;
	unsigned int bestMatch = 0;
	for (auto& profile : profiles)
	{
		if (profile.second->GetRoute() != routeID)
		{
			continue;
		}
		const unsigned int match = profile.second->Matches(locoType, locoID, trainType);
		if (match > bestMatch)
		{
			best = profile.second;
			bestMatch = match;
		}
	}
	if (!best)
	{
		profileName.clear();
		return vector<Profile::Event>();
	}
	profileName = best->GetName();
	return best->GetEvents();
}

bool Manager::LocoBaseStartJourney(const TrackID trackID,
	const JourneyID journeyID,
	const Journey::After after,
	string& result)
{
	const ObjectIdentifier locoBaseIdentifier = GetLocoBaseIdentifierOfTrack(trackID);
	const unsigned int MaxTries = 50;
	LocoBase::StartJourneyResult started = LocoBase::JourneyBusy;
	for (unsigned int i = 0; i < MaxTries && started == LocoBase::JourneyBusy; ++i)
	{
		if (i > 0)
		{
			// the automode of the loco is working and may need the mutexes of the manager
			Utils::Utils::SleepForMilliseconds(10);
		}
		std::lock_guard<std::mutex> journeyGuard(journeyMutex);
		if (journeys.count(journeyID) != 1)
		{
			result = Languages::GetText(Languages::TextJourneyDoesNotExist);
			return false;
		}
		const Journey* journey = journeys.at(journeyID);
		if (journey->GetFromTrack() != trackID)
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextJourneyDoesNotStartHere), journey->GetName());
			return false;
		}

		switch (locoBaseIdentifier.GetObjectType())
		{
			case ObjectTypeLoco:
			{
				std::lock_guard<std::mutex> guard(locoMutex);
				Loco* loco = GetLocoInternal(locoBaseIdentifier.GetObjectID());
				started = loco ? loco->StartJourney(*journey, after) : LocoBase::JourneyRefused;
				break;
			}

			case ObjectTypeMultipleUnit:
			{
				std::lock_guard<std::mutex> guard(multipleUnitMutex);
				MultipleUnit* multipleUnit = GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID());
				started = multipleUnit ? multipleUnit->StartJourney(*journey, after) : LocoBase::JourneyRefused;
				break;
			}

			default:
				started = LocoBase::JourneyRefused;
				break;
		}

		if (started == LocoBase::JourneyRefused || (started == LocoBase::JourneyBusy && i + 1 == MaxTries))
		{
			result = Logger::Logger::Format(Languages::GetText(Languages::TextJourneyNotStarted), journey->GetName());
			return false;
		}
	}
	TrackStartLocoBase(trackID);
	return true;
}

bool Manager::Count(const CounterID counterID, const CounterType type)
{
	Counter* counter = GetCounter(counterID);
	if (!counter)
	{
		return false;
	}
	const bool result = counter->Count(type);
	if (!result)
	{
		return false;
	}
	CounterPublishState(counter);
	return true;
}

/***************************
* Automode                 *
***************************/

void Manager::LocoBaseDetectedOnTrack(const ObjectIdentifier& locoBaseIdentifier, const TrackID trackID)
{
	const LocoBase* locoBase = GetLocoBaseInternal(locoBaseIdentifier);
	if (!locoBase)
	{
		return;
	}
	if (locoBase->GetTrackId() != TrackNone)
	{
		// the loco is already on a track, it is not moved automatically
		return;
	}
	const Track* track = GetTrack(trackID);
	if (!track || track->GetLocoBase().IsSet())
	{
		return;
	}
	LocoBaseIntoTrack(logger, locoBaseIdentifier, trackID);
}

bool Manager::LocoBaseIntoTrack(Logger::Logger* logger, const ObjectIdentifier& locoBaseIdentifier, const TrackID trackID)
{
	Track* track = GetTrack(trackID);
	if (!track)
	{
		return false;
	}

	// FIXME: mutex is missing!
	LocoBase* locoBase = GetLocoBaseInternal(locoBaseIdentifier);
	if (!locoBase)
	{
		return false;
	}

	bool reserved = track->ReserveForce(logger, locoBaseIdentifier);
	if (!reserved)
	{
		return false;
	}

	reserved = locoBase->SetTrack(trackID);
	if (!reserved)
	{
		track->Release(logger, locoBaseIdentifier);
		return false;
	}

	reserved = track->Lock(logger, locoBaseIdentifier);
	if (!reserved)
	{
		locoBase->Release();
		track->Release(logger, locoBaseIdentifier);
		return false;
	}

	const string& locoName = locoBase->GetName();
	const string& trackName = track->GetName();
	logger->Info(Languages::TextLocoIsOnTrack, locoName, trackName);

	TrackPublishState(track);
	return true;
}

bool Manager::LocoRelease(const LocoID locoID)
{
	const ObjectIdentifier locoIdentifier(ObjectTypeLoco, locoID);
	LocoBaseSpeed(ControlTypeInternal, locoIdentifier, MinSpeed);
	string locoName;
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		Loco* loco = GetLocoInternal(locoID);
		if (!loco)
		{
			return false;
		}

		const bool released = loco->Release();
		if (!released)
		{
			return false;
		}
		locoName = loco->GetName();
	}
	LocoBasePublishRelease(locoIdentifier, locoName);
	return true;
}

bool Manager::MultipleUnitRelease(const MultipleUnitID multipleUnitID)
{
	const ObjectIdentifier multipleUnitIdentifier(ObjectTypeMultipleUnit, multipleUnitID);
	LocoBaseSpeed(ControlTypeInternal, multipleUnitIdentifier, MinSpeed);
	string multipleUnitName;
	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		MultipleUnit* multipleUnit = GetMultipleUnitInternal(multipleUnitID);
		if (!multipleUnit)
		{
			return false;
		}
		const bool released = multipleUnit->Release();
		if (!released)
		{
			return false;
		}
		multipleUnitName = multipleUnit->GetName();
	}
	LocoBasePublishRelease(multipleUnitIdentifier, multipleUnitName);
	return true;
}

void Manager::LocoBasePublishRelease(const ObjectIdentifier& locoIdentifier,
	const string& locoName)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->LocoBaseRelease(locoIdentifier, locoName);
	}
}

bool Manager::TrackRelease(const TrackID trackID)
{
	Track* track = GetTrack(trackID);
	if (!track)
	{
		return false;
	}
	return track->ReleaseForce(logger, ObjectIdentifier());
}

bool Manager::LocoBaseReleaseOnTrack(const TrackID trackID)
{
	Track* track = GetTrack(trackID);
	if (!track)
	{
		return false;
	}
	const ObjectIdentifier locoBaseIdentifier = track->GetLocoBase();
	track->ReleaseForce(logger, locoBaseIdentifier);

	const ObjectType type = locoBaseIdentifier.GetObjectType();
	const ObjectID id = locoBaseIdentifier.GetObjectID();
	switch (type)
	{
		case ObjectTypeLoco:
			return LocoRelease(id);

		case ObjectTypeMultipleUnit:
			return MultipleUnitRelease(id);

		default:
			return false;
	}
}

bool Manager::TrackStartLocoBase(const TrackID trackID)
{
	Track* track = GetTrack(trackID);
	if (!track)
	{
		return false;
	}
	return LocoBaseStart(track->GetLocoBase());
}

bool Manager::TrackStopLocoBase(const TrackID trackID)
{
	Track* track = GetTrack(trackID);
	if (!track)
	{
		return false;
	}
	return LocoBaseStop(track->GetLocoBase());
}

void Manager::TrackBlock(const TrackID trackID, const bool blocked)
{
	Track* track = GetTrack(trackID);
	if (!track)
	{
		return;
	}
	track->SetBlocked(blocked);
	TrackPublishState(track);
}

void Manager::TrackSetLocoOrientation(const TrackID trackID, const Orientation orientation)
{
	Track* track = GetTrack(trackID);
	if (!track)
	{
		return;
	}
	track->SetLocoBaseOrientation(orientation);
	TrackPublishState(track);
}

void Manager::TrackPublishState(const DataModel::Track* track)
{
	std::vector<ControlInterface*> controlSnapshot;
	{
		std::lock_guard<std::mutex> guard(controlMutex);
		for (auto& control : controls)
		{
			controlSnapshot.push_back(control.second);
		}
	}
	// Invoke controls outside controlMutex; callbacks may call back into Manager.
	for (ControlInterface* control : controlSnapshot)
	{
		control->TrackState(track);
	}
	vector<Track*> extensions = track->GetExtensions();
	for (Track* extension : extensions)
	{
		TrackPublishState(extension);
	}
}

bool Manager::RouteRelease(const RouteID routeID)
{
	Route* route = GetRoute(routeID);
	if (!route)
	{
		return false;
	}
	return route->Release(logger, route->GetLocoBase());
}

bool Manager::LocoDestinationReached(const ObjectIdentifier& locoIdentifier,
	const string& locoName,
	const RouteID routeID,
	const string& routeName,
	const TrackID trackID,
	const string& trackName)
{
	std::vector<ControlInterface*> controlSnapshot;
	{
		std::lock_guard<std::mutex> guard(controlMutex);
		for (auto& control : controls)
		{
			controlSnapshot.push_back(control.second);
		}
	}
	// Invoke controls outside controlMutex; callbacks may call back into Manager.
	for (ControlInterface* control : controlSnapshot)
	{
		control->LocoBaseDestinationReached(locoIdentifier, locoName, routeID, routeName, trackID, trackName);
	}
	return true;
}

bool Manager::LocoBaseStart(const ObjectIdentifier& locoBaseIdentifier)
{
	const ObjectType type = locoBaseIdentifier.GetObjectType();
	string locoName;
	std::mutex& mutex = (type == ObjectTypeLoco ? locoMutex : multipleUnitMutex);
	{
		LocoBase* locoBase = nullptr;
		std::lock_guard<std::mutex> guard(mutex);
		if (type == ObjectTypeLoco)
		{
			locoBase = GetLocoInternal(locoBaseIdentifier.GetObjectID());
		}
		else
		{
			locoBase = GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID());
		}
		if (!locoBase)
		{
			return false;
		}
		bool ret = locoBase->GoToAutoMode();
		if (!ret)
		{
			return false;
		}
		locoName = locoBase->GetName();
	}
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->LocoBaseStart(locoBaseIdentifier, locoName);
	}
	return true;
}

bool Manager::LocoBaseIsInManualMode(const ObjectIdentifier& locoBaseIdentifier) const
{
	const bool isLoco = locoBaseIdentifier.GetObjectType() == ObjectTypeLoco;
	std::lock_guard<std::mutex> guard(isLoco ? locoMutex : multipleUnitMutex);
	const LocoBase* locoBase = isLoco
		? static_cast<const LocoBase*>(GetLocoInternal(locoBaseIdentifier.GetObjectID()))
		: static_cast<const LocoBase*>(GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID()));
	return locoBase && locoBase->IsInManualMode();
}

bool Manager::LocoBaseIsWaiting(const ObjectIdentifier& locoBaseIdentifier, const unsigned int standingSeconds) const
{
	const bool isLoco = locoBaseIdentifier.GetObjectType() == ObjectTypeLoco;
	std::lock_guard<std::mutex> guard(isLoco ? locoMutex : multipleUnitMutex);
	LocoBase* locoBase = isLoco
		? static_cast<LocoBase*>(GetLocoInternal(locoBaseIdentifier.GetObjectID()))
		: static_cast<LocoBase*>(GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID()));
	return locoBase && locoBase->IsWaitingForRoute(standingSeconds);
}

bool Manager::LocoBaseStartAll()
{
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		for (auto& loco : locos)
		{
			const bool started = loco.second->GoToAutoMode();
			if (!started)
			{
				continue;
			}
			Utils::Utils::SleepForMilliseconds(50);
		}
	}
	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		for (auto& multipleUnit : multipleUnits)
		{
			const bool started = multipleUnit.second->GoToAutoMode();
			if (!started)
			{
				continue;
			}
			Utils::Utils::SleepForMilliseconds(50);
		}
	}
	return true;
}

bool Manager::LocoBaseStop(const ObjectIdentifier& locoBaseIdentifier)
{
	const ObjectType type = locoBaseIdentifier.GetObjectType();
	string locoName;
	bool stopRequested = false;
	std::mutex& mutex = (type == ObjectTypeLoco ? locoMutex : multipleUnitMutex);
	while (true)
	{
		LocoBase* locoBase = nullptr;
		{
			std::lock_guard<std::mutex> guard(mutex);
			if (type == ObjectTypeLoco)
			{
				locoBase = GetLocoInternal(locoBaseIdentifier.GetObjectID());
			}
			else
			{
				locoBase = GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID());
			}
			if (!locoBase)
			{
				return false;
			}
			if (locoBase->IsInManualMode())
			{
				return true;
			}
			if (!stopRequested)
			{
				locoBase->RequestManualMode();
				locoName = locoBase->GetName();
			}
			if (locoBase->GoToManualMode())
			{
				break;
			}
		}

		Utils::Utils::SleepForSeconds(1);
	}

	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->LocoBaseStop(locoBaseIdentifier, locoName);
	}
	return true;
}

bool Manager::LocoBaseStopAll()
{
	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		for (auto& m : multipleUnits)
		{
			MultipleUnit* multipleUnit = m.second;
			if (multipleUnit->IsInManualMode())
			{
				continue;
			}
			multipleUnit->RequestManualMode();
		}
	}
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		for (auto& l : locos)
		{
			Loco* loco = l.second;
			if (loco->IsInManualMode())
			{
				continue;
			}
			loco->RequestManualMode();
		}
	}
	while (!isKillRunning())
	{
		bool anyLocosInAutoMode = false;
		{
			std::lock_guard<std::mutex> guard(multipleUnitMutex);
			for (auto& m : multipleUnits)
			{
				MultipleUnit* multipleUnit = m.second;
				if (multipleUnit->IsInManualMode())
				{
					continue;
				}
				const bool multipleUnitInManualMode = multipleUnit->GoToManualMode();
				if (!multipleUnitInManualMode)
				{
					multipleUnit->RequestManualMode();
				}
				anyLocosInAutoMode |= !multipleUnitInManualMode;
			}
		}
		{
			std::lock_guard<std::mutex> guard(locoMutex);
			for (auto& l : locos)
			{
				Loco* loco = l.second;
				if (loco->IsInManualMode())
				{
					continue;
				}
				const bool locoInManualMode = loco->GoToManualMode();
				if (!locoInManualMode)
				{
					loco->RequestManualMode();
				}
				anyLocosInAutoMode |= !locoInManualMode;
			}
		}
		if (!anyLocosInAutoMode)
		{
			break;
		}
		Utils::Utils::SleepForSeconds(1);
	}

	// FIXME: why no mutex?
	for (auto& m : multipleUnits)
	{
		MultipleUnit* multipleUnit = m.second;
		if (multipleUnit->IsInManualMode())
		{
			continue;
		}
		multipleUnit->GetLogger()->Info(Languages::Languages::TextReleasingMultipleUnit);
		multipleUnit->Release();
	}

	// FIXME: why no mutex?
	for (auto& l : locos)
	{
		Loco* loco = l.second;
		if (loco->IsInManualMode())
		{
			continue;
		}
		loco->GetLogger()->Info(Languages::Languages::TextReleasingLoco);
		loco->Release();
	}
	logger->Info(Languages::Languages::TextAllLocosInManualMode);
	return true;
}

void Manager::LocoBaseStopAllImmediately(const ControlType controlType)
{
	// The speed 0 is sent to the controls for every loco, even if RailControl already knows the speed 0.
	// After a booster stop the command station may still hold the old speed of a loco.
	struct StopData
	{
		ControlID controlID;
		LocoID locoID;
		LocoType locoType;
		Protocol protocol;
		Address address;
		Address serverAddress;
		std::string name;
	};
	std::vector<StopData> stopData;
	auto collect = [&stopData, this](LocoBase* locoBase)
	{
		LocoBaseSpeedInternal(locoBase, MinSpeed);
		stopData.push_back({ locoBase->GetControlID(), locoBase->GetID(), locoBase->GetLocoType(),
			locoBase->GetProtocol(), locoBase->GetAddress(), locoBase->GetServerAddress(), locoBase->GetName() });
	};
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		for (auto& loco : locos)
		{
			collect(loco.second);
		}
	}
	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		for (auto& multipleUnit : multipleUnits)
		{
			collect(multipleUnit.second);
		}
	}
	for (auto& data : stopData)
	{
		LocoBasePublishSpeed(controlType, data.controlID, data.locoID, data.locoType, data.protocol,
			data.address, data.serverAddress, data.name, MinSpeed);
	}
}

bool Manager::IsAnyLocoBaseInAutoMode(string& locoBaseName) const
{
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		for (const std::pair<const LocoID,Loco*>& loco : locos)
		{
			if (!loco.second->IsInManualMode())
			{
				locoBaseName = loco.second->GetName();
				return true;
			}
		}
	}
	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		for (const std::pair<const LocoID,MultipleUnit*>& multipleUnit : multipleUnits)
		{
			if (!multipleUnit.second->IsInManualMode())
			{
				locoBaseName = multipleUnit.second->GetName();
				return true;
			}
		}
	}
	return false;
}

bool Manager::ExportDatabase(string& dump, string& result)
{
	if (!storage)
	{
		result = Languages::GetText(Languages::TextUnableToExportDatabase);
		return false;
	}

	string locoBaseName;
	if (IsAnyLocoBaseInAutoMode(locoBaseName))
	{
		result = Logger::Logger::Format(Languages::GetText(Languages::TextCanNotExportLocoInAutomode), locoBaseName);
		logger->Warning(Languages::TextCanNotExportLocoInAutomode, locoBaseName);
		return false;
	}

	logger->Info(Languages::TextExportingDatabase);

	// save the actual state of all objects so that the export is up to date
	{
		std::lock_guard<std::mutex> guard(hardwareMutex);
		Storage::TransactionGuard transactionGuard(storage);
		for (const std::pair<const ControlID,HardwareParams*>& hardwareParam : hardwareParams)
		{
			storage->Save(*(hardwareParam.second));
		}
	}
	SaveAllMapEntries(layers, layerMutex);
	SaveAllMapEntries(texts, textMutex);
	SaveAllMapEntries(accessories, accessoryMutex);
	SaveAllMapEntries(feedbacks, feedbackMutex);
	SaveAllMapEntries(signals, signalMutex);
	SaveAllMapEntries(tracks, trackMutex);
	SaveAllMapEntries(switches, switchMutex);
	SaveAllMapEntries(clusters, clusterMutex);
	SaveAllMapEntries(routes, routeMutex);
	SaveAllMapEntries(counters, counterMutex);
	SaveAllMapEntries(turntables, turntableMutex);
	SaveAllMapEntries(macros, macroMutex);
	SaveAllMapEntries(journeys, journeyMutex);
	SaveAllMapEntries(timetables, timetableMutex);
	SaveAllMapEntries(profiles, profileMutex);
	SaveAllMapEntries(wagons, wagonMutex);
	SaveAllMapEntries(locos, locoMutex);
	SaveAllMapEntries(multipleUnits, multipleUnitMutex);

	const bool exported = storage->Export(dump);
	if (!exported)
	{
		result = Languages::GetText(Languages::TextUnableToExportDatabase);
		logger->Error(Languages::TextUnableToExportDatabase);
		return false;
	}

	// a loco may have been started while saving: then the export is not consistent
	if (IsAnyLocoBaseInAutoMode(locoBaseName))
	{
		dump.clear();
		result = Logger::Logger::Format(Languages::GetText(Languages::TextCanNotExportLocoInAutomode), locoBaseName);
		logger->Warning(Languages::TextCanNotExportLocoInAutomode, locoBaseName);
		return false;
	}

	logger->Info(Languages::TextDatabaseExported);
	return true;
}

bool Manager::LocoBaseAddTimeTable(const ObjectIdentifier& locoBaseIdentifier,
	const RouteID routeID,
	const bool automode)
{
	const RouteID followUpRoute = automode ? RouteAuto : RouteStop;
	Route* route = GetRoute(routeID);
	if (!route)
	{
		return false;
	}

	const ObjectType type = locoBaseIdentifier.GetObjectType();
	switch (type)
	{
		case ObjectTypeLoco:
		{
			std::lock_guard<std::mutex> guard(locoMutex);
			Loco* loco = GetLocoInternal(locoBaseIdentifier.GetObjectID());
			if (!loco)
			{
				return false;
			}
			loco->AddTimeTable(route, followUpRoute);
			return true;
		}

		case ObjectTypeMultipleUnit:
		{
			std::lock_guard<std::mutex> guard(multipleUnitMutex);
			MultipleUnit* multipleUnit = GetMultipleUnitInternal(locoBaseIdentifier.GetObjectID());
			if (!multipleUnit)
			{
				return false;
			}
			multipleUnit->AddTimeTable(route, followUpRoute);
			return true;
		}
		default:
			return false;
	}
}

string Manager::GetCs2Lokomotive() const
{
	string out("[lokomotive]\nversion\n .major=0\n .minor=3\nsession\n .id=");
	out += "1"; // FIXME: replace with mfx-neuanmeldezähler
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		for (auto& loco : locos)
		{
			out += "\nlokomotive";
			out += "\n .name=" + loco.second->GetName();
			out += "\n .typ=";
			const Address address = loco.second->GetAddress();
			uint32_t uid;
			switch(loco.second->GetProtocol())
			{
				case ProtocolMM:
					out += "mm2_prg";
					uid = address;
					break;

				case ProtocolDCC:
					out += "dcc";
					uid = address + 0xC000;
					break;

				case ProtocolMFX:
					out += "mfx";
					uid = address + 0x4000;
					break;

				default:
					out += "mm2_prg";
					uid = address;
					break;
			}
			out += "\n .uid=0x" + Utils::Integer::IntegerToHex(uid);
			out += "\n .adresse=0x" + Utils::Integer::IntegerToHex(address);
			out += "\n .icon=";
			out += "\n .av=15";
			out += "\n .bv=15";
			out += "\n .volume=255";
			out += "\n .velocity=" + to_string(loco.second->GetSpeed());
			out += "\n .richtung=" + to_string(loco.second->GetOrientation());
			out += "\n .tachomax=120";
			out += "\n .vmax=255";
			out += "\n .vmin=1";
			for (LocoFunctionNr nr = 0; nr < 32; ++nr)
			{
				const DataModel::LocoFunctionType functionType = loco.second->GetFunctionType(nr);
				if (nr >= 16)
				{
					if (functionType == DataModel::LocoFunctionTypeNone)
					{
						continue;
					}
					out += "\n .funktionen_2";
				}
				else
				{
					out += "\n .funktionen";
				}
				out += "\n ..nr=" + to_string(nr);
				uint8_t icon = Hardware::Protocols::MaerklinCANCommon::MapLocofunctionRailControlToCs2(nr, loco.second->GetFunctionIcon(nr));
				if (functionType == DataModel::LocoFunctionTypeMoment)
				{
					icon |= 0x80; // CS2: bit 7 marks a momentary function
				}
				if (icon)
				{
					out += "\n ..typ=" + to_string(icon);
				}
				out += "\n ..wert=" + to_string(loco.second->GetFunctionState(nr));
			}
		}
	}
	return out + "\n";
}

string Manager::GetCs2Magnetartikel(const AccessoryBase* accessoryBase, const string& type)
{
	string out = "\nartikel";
	out += "\n .id=" + to_string(accessoryBase->GetAddress());
	out += "\n .name=";
	const Object* object = dynamic_cast<const Object*>(accessoryBase);
	if (object)
	{
		out += object->GetName();
	}
	else
	{
		out += to_string(accessoryBase->GetAddress());
	}

	out += "\n .typ=" + type;
	// the state on the bus, CS2 clients do not know inverted accessories
	out += "\n .stellung=" + to_string(accessoryBase->GetInvertedAccessoryState());
	out += "\n .schaltzeit=" + to_string(accessoryBase->GetAccessoryPulseDuration());
	out += "\n .decoder=ein_neu";
	out += "\n .dectyp=";
	out += (accessoryBase->GetProtocol() == ProtocolDCC ? "dcc" : "mm2");
	return out;
}

string Manager::GetCs2Magnetartikel() const
{
	string out("[magnetartikel]\nversion\n .major=0\n .minor=1");
	{
		std::lock_guard<std::mutex> guard(accessoryMutex);
		for (auto& accessory : accessories)
		{
			out += GetCs2Magnetartikel(accessory.second, "std_rot_gruen");
		}
	}
	{
		std::lock_guard<std::mutex> guard(switchMutex);
		for (auto& mySwitch : switches)
		{
			string type;
			switch (mySwitch.second->GetAccessoryType())
			{
				case SwitchTypeLeft:
					type = "linksweiche";
					break;

				case SwitchTypeRight:
					type = "rechtsweiche";
					break;

				case SwitchTypeThreeWay:
					type = "dreiwegweiche";
					break;

				case SwitchTypeMaerklinLeft:
				case SwitchTypeMaerklinRight:
					type = "dkw_1antrieb";
					break;

				default:
					type = "y_weiche";
					break;
			}
			out += GetCs2Magnetartikel(mySwitch.second, type);
		}
	}
	{
		std::lock_guard<std::mutex> guard(signalMutex);
		for (auto& signal : signals)
		{
			string type;
			switch (signal.second->GetAccessoryType())
			{
				case SignalTypeChDwarf:
				case SignalTypeDeBlock:
					type = "lichtsignal_SH01";
					break;

				case SignalTypeChLMain:
				case SignalTypeChLCombined:
				case SignalTypeChNMain:
				case SignalTypeDeCombined:
				case SignalTypeDeHVMain:
					type = "urc_lichtsignal_HP012_SH01";
					break;

				case SignalTypeChLDistant:
				case SignalTypeChNDistant:
				case SignalTypeDeHVDistant:
					type = "lichtvorsignal_VR012";
					break;

				case SignalTypeSimpleLeft:
				case SignalTypeSimpleRight:
				default:
					type = "lichtsignal_HP01";
					break;
			}
			out += GetCs2Magnetartikel(signal.second, type);
		}
	}
	return out + "\n";
}

string Manager::GetCs2GBS() const
{
	string out("[gleisbild]\nversion\n .major=1");
	{
		std::lock_guard<std::mutex> guard(layerMutex);
		for (auto& layer : layers)
		{
			out += "\nseite";
			if (layer.first != LayerUndeletable)
			{
				out += "\n .id=" + to_string(layer.first);
			}
			out += "\n .name=" + layer.second->GetName();
		}
	}
	return out + "\n";
}

namespace
{
	// One cell of a CS2 layout page. CS2 elements always have the size of one cell.
	struct Cs2LayoutElement
	{
		Cs2LayoutElement()
		:	rotation(0),
			article(-1),
			device(0),
			hasState(false),
			state(0),
			track(TrackNone)
		{
		}

		string type;
		unsigned int rotation; // counterclockwise
		int article;
		unsigned int device;
		bool hasState;
		unsigned int state;
		string text;
		TrackID track; // main track, only to find the cell of a feedback
	};

	struct Cs2LayoutFeedback
	{
		int posX;
		int posY;
		int posZ;
		bool visible;
		int article;
		unsigned int device;
	};

	// The layout numbers the outputs, each address has two of them: 2 * address is the pair of both outputs,
	// 2 * address + 1 is only the second one. The list of accessories uses the address itself.
	int Cs2LayoutArticle(const AccessoryBase* accessoryBase)
	{
		return 2 * static_cast<int>(accessoryBase->GetAddress());
	}

	// row -> column
	typedef std::pair<int,int> Cs2LayoutCell;
	typedef std::map<Cs2LayoutCell,Cs2LayoutElement> Cs2LayoutPage;

	// RailControl rotates clockwise, CS2 counterclockwise.
	// offset is the CS2 rotation of the symbol at rotation 0 of RailControl
	unsigned int Cs2LayoutRotation(const LayoutItem* item, const unsigned int offset)
	{
		return (offset + 4 - static_cast<unsigned int>(item->GetRotation())) & 0x03;
	}

	// cell nr of an item that is one cell wide, counted from the upper end at rotation 0
	Cs2LayoutCell Cs2LayoutCellOfItem(const LayoutItem* item, const int nr)
	{
		const int x = item->GetPosX();
		const int y = item->GetPosY();
		const int last = item->GetHeight() - 1;
		switch (item->GetRotation())
		{
			case LayoutItem::Rotation90:
				return Cs2LayoutCell(y, x + last - nr);

			case LayoutItem::Rotation180:
				return Cs2LayoutCell(y + last - nr, x);

			case LayoutItem::Rotation270:
				return Cs2LayoutCell(y, x + nr);

			default:
				return Cs2LayoutCell(y + nr, x);
		}
	}

	Cs2LayoutElement& Cs2LayoutAdd(Cs2LayoutPage& page,
		const LayoutItem* item,
		const int nr,
		const string& type,
		const unsigned int rotation)
	{
		Cs2LayoutElement& element = page[Cs2LayoutCellOfItem(item, nr)];
		element = Cs2LayoutElement();
		element.type = type;
		element.rotation = rotation;
		return element;
	}

	// Crossings and double slips cover two cells in RailControl. CS2 has no such symbol,
	// so each cell becomes a switch symbol, the lower one is turned by 180 degrees.
	void Cs2LayoutAddDouble(Cs2LayoutPage& page,
		const LayoutItem* item,
		const string& type,
		const int article,
		const unsigned int state)
	{
		for (int nr = 0; nr < 2; ++nr)
		{
			Cs2LayoutElement& element = Cs2LayoutAdd(page, item, nr, type, Cs2LayoutRotation(item, nr * 2));
			element.article = article;
			element.hasState = (article >= 0);
			element.state = state;
		}
	}

	void Cs2LayoutAddTrack(Cs2LayoutPage& page, const Track* track)
	{
		const int height = track->GetHeight();
		const TrackType type = track->GetTrackType();
		switch (type)
		{
			case TrackTypeCrossingLeft:
				Cs2LayoutAddDouble(page, track, "linksweiche", -1, 0);
				return;

			case TrackTypeCrossingRight:
				Cs2LayoutAddDouble(page, track, "rechtsweiche", -1, 0);
				return;

			case TrackTypeCrossingSymetric:
				Cs2LayoutAddDouble(page, track, "yweiche", -1, 0);
				return;

			case TrackTypeTurn:
				Cs2LayoutAdd(page, track, 0, "bogen", Cs2LayoutRotation(track, 3)).track = track->GetMainID();
				return;

			default:
				break;
		}

		const bool isEnd = (type == TrackTypeEnd || type == TrackTypeLink || type == TrackTypeTunnelEnd);
		const unsigned int straightRotation = Cs2LayoutRotation(track, 1) & 0x01;
		for (int nr = 0; nr < height; ++nr)
		{
			if (isEnd && nr == 0)
			{
				Cs2LayoutAdd(page, track, nr, "prellbock", Cs2LayoutRotation(track, 2));
				continue;
			}
			Cs2LayoutAdd(page, track, nr, "gerade", straightRotation).track = track->GetMainID();
		}
	}

	// Feedbacks are placed beside the track in RailControl, in CS2 they are part of it.
	// A feedback without track goes to the nearest track without feedback, if there is one within two cells.
	void Cs2LayoutAddFeedback(Cs2LayoutPage& page,
		const Cs2LayoutFeedback& feedback,
		const TrackID track,
		const std::set<TrackID>& tracksWithFeedback)
	{
		const int maxDistance = 5;
		Cs2LayoutElement* best = nullptr;
		int bestDistance = std::numeric_limits<int>::max();
		for (auto& cell : page)
		{
			Cs2LayoutElement& element = cell.second;
			if (element.track == TrackNone || element.article >= 0)
			{
				continue;
			}
			if (track == TrackNone ? tracksWithFeedback.count(element.track) > 0 : element.track != track)
			{
				continue;
			}
			// prefer straights
			const int distance = 2 * (std::abs(cell.first.first - feedback.posY) + std::abs(cell.first.second - feedback.posX))
				+ (element.type == "gerade" ? 0 : 1);
			if (distance < bestDistance && (track != TrackNone || distance <= maxDistance))
			{
				best = &element;
				bestDistance = distance;
			}
		}
		if (!best)
		{
			const Cs2LayoutCell position(feedback.posY, feedback.posX);
			if (!feedback.visible || page.count(position))
			{
				return;
			}
			best = &page[position];
		}
		best->type = (best->type == "bogen" ? "s88bogen" : "s88kontakt");
		best->article = feedback.article;
		best->device = feedback.device;
	}
}

string Manager::GetCs2GBS(const signed char page) const
{
	// CS2 clients request the first page as page 0, in RailControl it is layer 1
	const signed char gbs = (page == LayerNone ? static_cast<signed char>(LayerUndeletable) : page);
	string out("[gleisbildseite]\nversion\n .major=1");
	unsigned int z = gbs;
	if (gbs == LayerUndeletable)
	{
		// default layer Z in CS2 is 0, in RailControl 1. So we map this.
		--z;
	}
	else
	{
		out += "\npage=" + to_string(gbs);
	}
	z <<= 16;

	std::map<FeedbackID,Cs2LayoutFeedback> layoutFeedbacks;
	{
		std::lock_guard<std::mutex> guard(feedbackMutex);
		for (auto& feedback : feedbacks)
		{
			Cs2LayoutFeedback& layoutFeedback = layoutFeedbacks[feedback.first];
			layoutFeedback.posX = feedback.second->GetPosX();
			layoutFeedback.posY = feedback.second->GetPosY();
			layoutFeedback.posZ = feedback.second->GetPosZ();
			layoutFeedback.visible = feedback.second->GetVisible();
			layoutFeedback.article = feedback.second->GetPin() + 1000 * feedback.second->GetBus();
			layoutFeedback.device = feedback.second->GetDevice();
		}
	}

	Cs2LayoutPage cells;
	std::set<TrackID> tracksWithFeedback;
	{
		std::lock_guard<std::mutex> guard(trackMutex);
		for (auto& track : tracks)
		{
			if (gbs == track.second->GetPosZ() && track.second->GetVisible())
			{
				Cs2LayoutAddTrack(cells, track.second);
			}
		}
		for (auto& track : tracks)
		{
			if (gbs != track.second->GetPosZ() || !track.second->GetVisible())
			{
				continue;
			}
			for (auto& relation : track.second->GetFeedbacks())
			{
				auto feedback = layoutFeedbacks.find(relation->ObjectID2());
				if (feedback == layoutFeedbacks.end())
				{
					continue;
				}
				Cs2LayoutAddFeedback(cells, feedback->second, track.second->GetMainID(), tracksWithFeedback);
				tracksWithFeedback.insert(track.second->GetMainID());
				layoutFeedbacks.erase(feedback);
			}
		}
		for (auto& track : tracks)
		{
			if (gbs != track.second->GetPosZ() || !track.second->GetVisible() || !track.second->GetShowName())
			{
				continue;
			}
			const int height = track.second->GetHeight();
			for (int nr = 0; nr < height; ++nr)
			{
				// from left to right or from top to bottom
				const LayoutRotation rotation = track.second->GetRotation();
				const bool reverse = (rotation == LayoutItem::Rotation90 || rotation == LayoutItem::Rotation180);
				auto cell = cells.find(Cs2LayoutCellOfItem(track.second, reverse ? height - 1 - nr : nr));
				if (cell != cells.end() && cell->second.type == "gerade")
				{
					const string& displayName = track.second->GetDisplayName();
					cell->second.text = (displayName.empty() ? track.second->GetName() : displayName);
					break;
				}
			}
		}
	}
	for (auto& feedback : layoutFeedbacks)
	{
		if (gbs == feedback.second.posZ)
		{
			Cs2LayoutAddFeedback(cells, feedback.second, TrackNone, tracksWithFeedback);
		}
	}
	{
		std::lock_guard<std::mutex> guard(accessoryMutex);
		for (auto& accessory : accessories)
		{
			if (gbs == accessory.second->GetPosZ() && accessory.second->GetVisible())
			{
				Cs2LayoutAdd(cells, accessory.second, 0, "k84_einfach", 0).article = Cs2LayoutArticle(accessory.second);
			}
		}
	}
	{
		std::lock_guard<std::mutex> guard(switchMutex);
		for (auto& mySwitch : switches)
		{
			if (gbs != mySwitch.second->GetPosZ() || !mySwitch.second->GetVisible())
			{
				continue;
			}
			const int article = Cs2LayoutArticle(mySwitch.second);
			// the state on the bus, CS2 clients do not know inverted accessories
			const unsigned int state = mySwitch.second->GetInvertedAccessoryState();
			string type;
			switch (mySwitch.second->GetAccessoryType())
			{
				case SwitchTypeMaerklinLeft:
					Cs2LayoutAddDouble(cells, mySwitch.second, "linksweiche", article, state);
					continue;

				case SwitchTypeMaerklinRight:
					Cs2LayoutAddDouble(cells, mySwitch.second, "rechtsweiche", article, state);
					continue;

				case SwitchTypeRight:
					type = "rechtsweiche";
					break;

				case SwitchTypeThreeWay:
					type = "dreiwegweiche";
					break;

				case SwitchTypeLeft:
				default:
					type = "linksweiche";
					break;
			}
			Cs2LayoutElement& element = Cs2LayoutAdd(cells, mySwitch.second, 0, type, Cs2LayoutRotation(mySwitch.second, 0));
			element.article = article;
			element.hasState = true;
			element.state = state;
		}
	}
	{
		std::lock_guard<std::mutex> guard(textMutex);
		for (auto& text : texts)
		{
			const Cs2LayoutCell position(text.second->GetPosY(), text.second->GetPosX());
			if (gbs == text.second->GetPosZ() && text.second->GetVisible() && !cells.count(position))
			{
				cells[position].text = text.second->GetName();
			}
		}
	}

	for (auto& cell : cells)
	{
		const int row = cell.first.first;
		const int column = cell.first.second;
		if (row < 0 || row > 0xFF || column < 0 || column > 0xFF)
		{
			continue;
		}
		const Cs2LayoutElement& element = cell.second;
		out += "\nelement\n .id=0x" + Utils::Integer::IntegerToHex(z + (row << 8) + column);
		if (!element.type.empty())
		{
			out += "\n .typ=" + element.type;
		}
		if (element.rotation)
		{
			out += "\n .drehung=" + to_string(element.rotation);
		}
		out += "\n .artikel=" + to_string(element.article);
		if (element.device)
		{
			out += "\n .deviceId=0x" + Utils::Integer::IntegerToHex(element.device);
		}
		if (element.hasState)
		{
			out += "\n .zustand=" + to_string(element.state);
		}
		if (!element.text.empty())
		{
			out += "\n .text=" + element.text;
		}
	}
	return out + "\n";
}

bool Manager::GetFeedbackBusState(const ControlID controlID,
	const FeedbackPin pin,
	const FeedbackDevice device,
	const FeedbackBus bus,
	bool& occupied) const
{
	std::lock_guard<std::mutex> guard(feedbackMutex);
	for (auto& f : feedbacks)
	{
		const Feedback* feedback = f.second;
		if (feedback->CheckControl(controlID, device, bus) && (feedback->GetPin() == pin))
		{
			occupied = ((feedback->GetState() == Feedback::FeedbackStateOccupied) != feedback->GetInverted());
			return true;
		}
	}
	return false;
}

/***************************
* Layout                   *
***************************/

bool Manager::CheckPositionFree(const LayoutPosition posX, const LayoutPosition posY, const LayoutPosition posZ, string& result) const
{
	return CheckLayoutPositionFree(posX, posY, posZ, result, accessories, accessoryMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, result, tracks, trackMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, result, feedbacks, feedbackMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, result, switches, switchMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, result, routes, routeMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, result, signals, signalMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, result, texts, textMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, result, counters, counterMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, result, turntables, turntableMutex);
}

bool Manager::CheckPositionFreeIgnoring(const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const vector<const LayoutItem*>& ignoredItems,
	string& result) const
{
	return CheckLayoutPositionFree(posX, posY, posZ, ignoredItems, result, accessories, accessoryMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, ignoredItems, result, tracks, trackMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, ignoredItems, result, feedbacks, feedbackMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, ignoredItems, result, switches, switchMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, ignoredItems, result, routes, routeMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, ignoredItems, result, signals, signalMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, ignoredItems, result, texts, textMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, ignoredItems, result, counters, counterMutex)
		&& CheckLayoutPositionFree(posX, posY, posZ, ignoredItems, result, turntables, turntableMutex);
}

bool Manager::CheckPositionFree(const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const LayoutItemSize width,
	const LayoutItemSize height,
	const LayoutRotation rotation,
	string& result) const
{
	if (width == 0)
	{
		result.assign(Languages::GetText(Languages::TextWidthIs0));
		return false;
	}
	if (height == 0)
	{
		result.assign(Languages::GetText(Languages::TextHeightIs0));
		return false;
	}
	LayoutPosition x;
	LayoutPosition y;
	LayoutPosition z = posZ;
	LayoutItemSize w;
	LayoutItemSize h;
	bool ret = DataModel::LayoutItem::MapPosition(posX, posY, width, height, rotation, x, y, w, h);
	if (!ret)
	{
		return false;
	}
	for (LayoutPosition ix = x; ix < x + w; ix++)
	{
		for (LayoutPosition iy = y; iy < y + h; iy++)
		{
			bool ret = CheckPositionFree(ix, iy, z, result);
			if (!ret)
			{
				return false;
			}
		}
	}
	return true;
}

bool Manager::CheckLayoutItemPosition(const LayoutItem* item,
	const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	string& result) const
{
	if (item)
	{
		if (item->IsVisibleOnLayer(posZ) == DataModel::LayoutItem::VisibleNo ||
		    item->HasPosition(posX, posY, posZ))
		{
			return true;
		}
	}
	return CheckPositionFree(posX, posY, posZ, DataModel::LayoutItem::Width1, DataModel::LayoutItem::Height1, DataModel::LayoutItem::Rotation0, result);
}

bool Manager::CheckLayoutItemPosition(const LayoutItem* item,
	const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const LayoutItemSize width,
	const LayoutItemSize height,
	const LayoutRotation rotation,
	string& result) const
{
	LayoutPosition x1;
	LayoutPosition y1;
	LayoutPosition z1 = posZ;
	LayoutItemSize w1;
	LayoutItemSize h1;
	bool ret = DataModel::LayoutItem::MapPosition(posX, posY, width, height, rotation, x1, y1, w1, h1);
	if (!ret)
	{
		result = Languages::GetText(Languages::TextUnableToCalculatePosition);
		return false;
	}

	LayoutPosition x2 = 0;
	LayoutPosition y2 = 0;
	LayoutPosition z2 = 0;
	LayoutItemSize w2 = 0;
	LayoutItemSize h2 = 0;

	if (item)
	{
		z2 = item->GetPosZ();
		ret = DataModel::LayoutItem::MapPosition(item->GetPosX(), item->GetPosY(), width, item->GetHeight(), item->GetRotation(), x2, y2, w2, h2);
		if (!ret)
		{
			result = Languages::GetText(Languages::TextUnableToCalculatePosition);
			return false;
		}
	}

	for (LayoutPosition ix = x1; ix < x1 + w1; ++ix)
	{
		for (LayoutPosition iy = y1; iy < y1 + h1; ++iy)
		{
			ret = (ix >= x2 && ix < x2 + w2 && iy >= y2 && iy < y2 + h2 && z1 == z2);
			if (ret)
			{
				continue;
			}

			ret = CheckPositionFree(ix, iy, z1, result);
			if (!ret)
			{
				return false;
			}
		}
	}
	return true;
}

template<class Type>
bool Manager::CheckLayoutPositionFree(const LayoutPosition posX, const LayoutPosition posY, const LayoutPosition posZ, string& result, const map<ObjectID, Type*>& layoutVector, std::mutex& mutex) const
{
	std::lock_guard<std::mutex> guard(mutex);
	for (auto& layout : layoutVector)
	{
		if (layout.second->CheckPositionFree(posX, posY, posZ))
		{
			continue;
		}
		result.assign(Logger::Logger::Format(Languages::GetText(Languages::TextPositionAlreadyInUse), static_cast<int>(posX), static_cast<int>(posY), static_cast<int>(posZ), layout.second->GetLayoutType(), layout.second->GetName()));
		return false;
	}
	return true;
}

template<class Type>
bool Manager::CheckLayoutPositionFree(const LayoutPosition posX,
	const LayoutPosition posY,
	const LayoutPosition posZ,
	const vector<const LayoutItem*>& ignoredItems,
	string& result,
	const map<ObjectID, Type*>& layoutVector,
	std::mutex& mutex) const
{
	std::lock_guard<std::mutex> guard(mutex);
	for (const pair<const ObjectID, Type*>& layout : layoutVector)
	{
		const LayoutItem* const item = layout.second;
		if (std::find(ignoredItems.begin(), ignoredItems.end(), item) != ignoredItems.end())
		{
			continue;
		}
		if (layout.second->CheckPositionFree(posX, posY, posZ))
		{
			continue;
		}
		result.assign(Logger::Logger::Format(Languages::GetText(Languages::TextPositionAlreadyInUse), static_cast<int>(posX), static_cast<int>(posY), static_cast<int>(posZ), layout.second->GetLayoutType(), layout.second->GetName()));
		return false;
	}
	return true;
}

bool Manager::CheckAddressLoco(const Protocol protocol, const Address address, string& result)
{
	switch (protocol)
	{
		case ProtocolDCC:
		case ProtocolDCC14:
		case ProtocolDCC28:
		case ProtocolDCC128:
			if (address > 10239)
			{
				result.assign(Languages::GetText(Languages::TextLocoAddressDccTooHigh));
				return false;
			}
			return true;

		case ProtocolMM1:
		case ProtocolMM15:
			if (address > 80)
			{
				result.assign(Languages::GetText(Languages::TextLocoAddressMm1TooHigh));
				return false;
			}
			return true;

		case ProtocolMM:
		case ProtocolMM2:
			if (address > 255)
			{
				result.assign(Languages::GetText(Languages::TextLocoAddressMm2TooHigh));
				return false;
			}
			return true;

		default:
			return true;
	}
}

bool Manager::CheckAddressAccessory(const Protocol protocol, const Address address, string& result)
{
	switch (protocol)
	{
		case ProtocolDCC:
			if (address > 2044)
			{
				result.assign(Languages::GetText(Languages::TextAccessoryAddressDccTooHigh));
				return false;
			}
			return true;

		case ProtocolMM1:
		case ProtocolMM2:
			if (address > 320) {
				result.assign(Languages::GetText(Languages::TextAccessoryAddressMmTooHigh));
				return false;
			}
			return true;

		default:
			return true;
	}
}

bool Manager::CheckControlProtocolAddress(const AddressType type, const ControlID controlID, const Protocol protocol, const Address address, string& result)
{
	if (address == AddressNone)
	{
		result.assign(Logger::Logger::Format(Languages::GetText(Languages::TextAddressMustBeHigherThen0)));
		return false;
	}

	if ((type == AddressTypeMultipleUnit) && (controlID == ControlNone))
	{
		// multiple units do not need physical control
		return true;
	}

	{
		std::lock_guard<std::mutex> guard(controlMutex);
		if (controlID < ControlIdFirstHardware || controls.count(controlID) != 1)
		{
			result.assign(Languages::GetText(Languages::TextControlDoesNotExist));
			return false;
		}
		ControlInterface* control = controls.at(controlID);
		if (!control)
		{
			result.assign(Languages::GetText(Languages::TextControlDoesNotExist));
			return false;
		}
		bool protocolSupported;
		switch (type)
		{
			case AddressTypeLoco:
				protocolSupported = control->LocoProtocolSupported(protocol);
				break;

			case AddressTypeMultipleUnit:
				protocolSupported = true;
				break;

			case AddressTypeAccessory:
				protocolSupported = control->AccessoryProtocolSupported(protocol);
				break;

			default:
				protocolSupported = false;
				break;
		}

		if (!protocolSupported)
		{
			string protocolText;
			if (protocol <= ProtocolEnd)
			{
				protocolText = ProtocolSymbols[protocol] + " ";
			}
			std::vector<Protocol> protocols;
			switch (type)
			{
				case AddressTypeLoco:
					control->LocoProtocols(protocols);
					break;

				case AddressTypeAccessory:
					control->AccessoryProtocols(protocols);
					break;

				case AddressTypeMultipleUnit:
				default:
					break;
			}

			string protocolsText;
			for (auto p : protocols)
			{
				if (protocolsText.size() > 0)
				{
					protocolsText.append(", ");
				}
				protocolsText.append(ProtocolSymbols[p]);
			}
			result.assign(Logger::Logger::Format(Languages::GetText(Languages::TextProtocolNotSupported), protocolText, protocolsText));
			return false;
		}
	} // unlock controlMutex

	switch (type)
	{
		case AddressTypeLoco:
			return CheckAddressLoco(protocol, address, result);

		case AddressTypeMultipleUnit:
			return true;

		case AddressTypeAccessory:
			return CheckAddressAccessory(protocol, address, result);

		default:
			return false;
	}
}

string Manager::GetSoundDevice() const
{
	std::lock_guard<std::mutex> guard(soundMutex);
	return soundDevice;
}

string Manager::GetSoundDirectory() const
{
	std::lock_guard<std::mutex> guard(soundMutex);
	return soundDirectory;
}

bool Manager::PlaySound(const string& file) const
{
	string device;
	string directory;
	{
		std::lock_guard<std::mutex> guard(soundMutex);
		device = soundDevice;
		directory = soundDirectory;
	}
	if (device.empty())
	{
		logger->Info(Languages::TextNoSoundDevice, file);
		return false;
	}
	string path = file;
	std::replace(path.begin(), path.end(), '\\', '/');
	if (!path.empty() && path[0] != '/' && !directory.empty())
	{
		path = directory + (directory.back() == '/' ? "" : "/") + path;
	}
	return Utils::Sound::Play(logger, device, path);
}

bool Manager::SoundSettingsSave(const string& device, const string& directory)
{
	{
		std::lock_guard<std::mutex> guard(soundMutex);
		soundDevice = device;
		soundDirectory = directory;
	}
	if (!storage)
	{
		return false;
	}
	Storage::TransactionGuard guard(storage);
	storage->SaveSetting("SoundDevice", device);
	storage->SaveSetting("SoundDirectory", directory);
	return true;
}

bool Manager::SettingsSave(const Languages::Language language,
	const Logger::Logger::Level logLevel,
	const std::string& defaultClientUrl,
	const StartupInitLocos startupInitLocos,
	const DataModel::AccessoryPulseDuration duration,
	const bool executeAccessoryAlways,
	const bool autoAddFeedback,
	const bool stopOnFeedbackInFreeTrack,
	const DataModel::SelectRouteApproach selectRouteApproach,
	const DataModel::Loco::NrOfTracksToReserve nrOfTracksToReserve
	)
{
	Languages::SetDefaultLanguage(language);
	Logger::Logger::SetLogLevel(logLevel);
	this->defaultClientUrl = defaultClientUrl;
	this->startupInitLocos = startupInitLocos;
	this->defaultAccessoryDuration = duration;
	this->executeAccessory = executeAccessoryAlways;
	this->autoAddFeedback = autoAddFeedback;
	this->stopOnFeedbackInFreeTrack = stopOnFeedbackInFreeTrack;
	this->selectRouteApproach = selectRouteApproach;
	this->nrOfTracksToReserve = nrOfTracksToReserve;

	if (!storage)
	{
		return false;
	}
	Storage::TransactionGuard guard(storage);
	storage->SaveSetting("Language", std::to_string(static_cast<int>(language)));
	storage->SaveSetting("LogLevel", std::to_string(static_cast<int>(logLevel)));
	storage->SaveSetting("DefaultClientUrl", defaultClientUrl);
	storage->SaveSetting("StartupInitLocos", std::to_string(static_cast<int>(startupInitLocos)));
	storage->SaveSetting("DefaultAccessoryDuration", std::to_string(duration));
	storage->SaveSetting("ExecuteAccessory", std::to_string(executeAccessory));
	storage->SaveSetting("AutoAddFeedback", std::to_string(autoAddFeedback));
	storage->SaveSetting("StopOnFeedbackInFreeTrack", std::to_string(stopOnFeedbackInFreeTrack));
	storage->SaveSetting("SelectRouteApproach", std::to_string(static_cast<int>(selectRouteApproach)));
	storage->SaveSetting("NrOfTracksToReserve", std::to_string(static_cast<int>(nrOfTracksToReserve)));
	return true;
}

void Manager::DebounceWorker()
{
	Utils::Utils::SetThreadName(Languages::GetText(Languages::TextDebouncer));
	logger->Info(Languages::TextDebounceThreadStarted);
	std::unique_lock<std::mutex> lock(workerMutex);
	while (debounceRun)
	{
		lock.unlock();
		{
			// Prevents FeedbackDelete from deleting a feedback of the snapshot during this pass
			std::lock_guard<std::mutex> debounceGuard(feedbackDebounceMutex);
			std::vector<Feedback*> feedbackSnapshot;
			{
				std::lock_guard<std::mutex> guard(feedbackMutex);
				feedbackSnapshot.reserve(feedbacks.size());
				for (std::pair<const FeedbackID,Feedback*>& feedback : feedbacks)
				{
					feedbackSnapshot.push_back(feedback.second);
				}
			}
			// Debounce feedback outside feedbackMutex; debounce can publish and update tracks.
			for (Feedback* feedback : feedbackSnapshot)
			{
				feedback->Debounce();
			}
		}
		lock.lock();
		workerCondition.wait_for(lock, std::chrono::milliseconds(250), [this] { return !debounceRun; });
	}
	logger->Info(Languages::TextDebounceThreadTerminated);
}

void Manager::ControlCheckerWorker()
{
	Utils::Utils::SetThreadName(Languages::GetText(Languages::TextControlChecker));
	logger->Info(Languages::TextControlCheckerThreadStarted);
	std::unique_lock<std::mutex> lock(workerMutex);
	while (controlCheckerRun)
	{
		lock.unlock();
		{
			std::lock_guard<std::mutex> guard(controlMutex);
			for (auto& control : controls)
			{
				control.second->CheckHealth();
			}
		}
		lock.lock();
		workerCondition.wait_for(lock, std::chrono::seconds(2), [this] { return !controlCheckerRun; });
	}
	logger->Info(Languages::TextControlCheckerThreadTerminated);
}

template<class ID, class T>
T* Manager::CreateAndAddObject(std::map<ID,T*>& objects)
{
	ID newObjectID = 0;
	for (auto& object : objects)
	{
		if (object.first > newObjectID)
		{
			newObjectID = object.first;
		}
	}
	if (newObjectID == std::numeric_limits<ID>::max())
	{
		return nullptr;
	}
	++newObjectID;
	T* newObject = new T(this, newObjectID);
	if (!newObject)
	{
		return nullptr;
	}
	objects[newObjectID] = newObject;
	return newObject;
}

ControlID Manager::GetPossibleControlForLoco() const
{
	for (auto& control : controls)
	{
		if (control.second->CanHandle(Hardware::CapabilityLoco))
		{
			return control.first;
		}
	}
	return ControlIdNone;
}

ControlID Manager::GetPossibleControlForAccessory() const
{
	for (auto& control : controls)
	{
		if (control.second->CanHandle(Hardware::CapabilityAccessory))
		{
			return control.first;
		}
	}
	return ControlIdNone;
}

ControlID Manager::GetPossibleControlForFeedback() const
{
	for (auto& control : controls)
	{
		if (control.second->CanHandle(Hardware::CapabilityFeedback))
		{
			return control.first;
		}
	}
	return ControlIdNone;
}

void Manager::ProgramCheckBooster(const ProgramMode mode)
{
	switch (mode)
	{
		case ProgramModeDccPomLoco:
		case ProgramModeDccPomAccessory:
			if (boosterState == BoosterStateGo)
			{
				return;
			}
			Booster(ControlTypeInternal, BoosterStateGo);
			Utils::Utils::SleepForMilliseconds(100);
			return;

		default:
			return;
	}
}

void Manager::ProgramReadMfx(const ControlID controlID, const Address address)
{
	ControlInterface* control = GetControl(controlID);
	if ((!control))
	{
		return;
	}
	ProgramCheckBooster(ProgramModeMfx);
	control->ProgramReadMfx(address);
}

void Manager::ProgramRead(const ControlID controlID, const ProgramMode mode, const Address address, const CvNumber cv)
{
	ControlInterface* control = GetControl(controlID);
	if (!control)
	{
		return;
	}
	ProgramCheckBooster(mode);
	control->ProgramRead(mode, address, cv);
}

void Manager::ProgramWrite(const ControlID controlID, const ProgramMode mode, const Address address, const CvNumber cv, const CvValue value)
{
	ControlInterface* control = GetControl(controlID);
	if (!control)
	{
		return;
	}
	ProgramCheckBooster(mode);
	control->ProgramWrite(mode, address, cv, value);
}

void Manager::ProgramValue(const CvNumber cv, const CvValue value)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		control.second->ProgramValue(cv, value);;
	}
}

void Manager::DecoderDataMfx(const Hardware::Protocols::DecoderDataMfx& decoderDataMfx)
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (const std::pair<const ControlID,ControlInterface*>& control : controls)
	{
		control.second->DecoderDataMfx(decoderDataMfx);
	}
}

bool Manager::CanHandle(const Hardware::Capabilities capability) const
{
	std::lock_guard<std::mutex> guard(controlMutex);
	for (auto& control : controls)
	{
		bool ret = control.second->CanHandle(capability);
		if (ret)
		{
			return true;
		}
	}
	return false;
}

bool Manager::CanHandle(const ControlID controlId, const Hardware::Capabilities capability) const
{
	ControlInterface* control = GetControl(controlId);
	if (!control)
	{
		return false;
	}
	return control->CanHandle(capability);
}

Hardware::Capabilities Manager::GetCapabilities(const ControlID controlID) const
{
	ControlInterface* control = GetControl(controlID);
	if (!control)
	{
		return Hardware::CapabilityNone;
	}
	return control->GetCapabilities();
}

bool Manager::LayoutItemRotate(const DataModel::ObjectIdentifier& identifier,
	string& result)
{
	ObjectType type = identifier.GetObjectType();
	ObjectID id = identifier.GetObjectID();
	switch (type)
	{
		case ObjectTypeAccessory:
			return AccessoryRotate(id, result);

		case ObjectTypeFeedback:
			return FeedbackRotate(id, result);

		case ObjectTypeSignal:
			return SignalRotate(id, result);

		case ObjectTypeSwitch:
			return SwitchRotate(id, result);

		case ObjectTypeText:
			return TextRotate(id, result);

		case ObjectTypeTrack:
			return TrackRotate(id, result);

		case ObjectTypeCounter:
			return CounterRotate(id, result);

		case ObjectTypeRoute:
		default:
			return false;
	}
}

bool Manager::LayoutItemNewPosition(const DataModel::ObjectIdentifier& identifier,
	const DataModel::LayoutItem::LayoutItemSize posX,
	const DataModel::LayoutItem::LayoutItemSize posY,
	string& result)
{
	ObjectType type = identifier.GetObjectType();
	ObjectID id = identifier.GetObjectID();
	switch (type)
	{
		case ObjectTypeAccessory:
			return AccessoryPosition(id, posX, posY, result);

		case ObjectTypeFeedback:
			return FeedbackPosition(id, posX, posY, result);

		case ObjectTypeRoute:
			return RoutePosition(id, posX, posY, result);

		case ObjectTypeSignal:
			return SignalPosition(id, posX, posY, result);

		case ObjectTypeSwitch:
			return SwitchPosition(id, posX, posY, result);

		case ObjectTypeText:
			return TextPosition(id, posX, posY, result);

		case ObjectTypeTrack:
			return TrackPosition(id, posX, posY, result);

		case ObjectTypeCounter:
			return CounterPosition(id, posX, posY, result);

		case ObjectTypeTurntable:
			return TurntablePosition(id, posX, posY, result);

		default:
			return false;
	}
}

bool Manager::LayoutItemsMove(const vector<ObjectIdentifier>& identifiers,
	const LayoutPosition deltaX,
	const LayoutPosition deltaY,
	string& result)
{
	if ((deltaX == 0) && (deltaY == 0))
	{
		return true;
	}

	// collect all items, ignore duplicates
	vector<pair<ObjectType,LayoutItem*>> items;
	vector<const LayoutItem*> groupItems;
	for (const ObjectIdentifier& identifier : identifiers)
	{
		const ObjectType type = identifier.GetObjectType();
		const ObjectID id = identifier.GetObjectID();
		LayoutItem* item = nullptr;
		switch (type)
		{
			case ObjectTypeAccessory:
				item = GetAccessory(id);
				if (item == nullptr)
				{
					result = Languages::GetText(Languages::TextAccessoryDoesNotExist);
					return false;
				}
				break;

			case ObjectTypeFeedback:
				item = GetFeedback(id);
				if (item == nullptr)
				{
					result = Languages::GetText(Languages::TextFeedbackDoesNotExist);
					return false;
				}
				break;

			case ObjectTypeRoute:
				item = GetRoute(id);
				if (item == nullptr)
				{
					result = Languages::GetText(Languages::TextRouteDoesNotExist);
					return false;
				}
				break;

			case ObjectTypeSignal:
				item = GetSignal(id);
				if (item == nullptr)
				{
					result = Languages::GetText(Languages::TextSignalDoesNotExist);
					return false;
				}
				break;

			case ObjectTypeSwitch:
				item = GetSwitch(id);
				if (item == nullptr)
				{
					result = Languages::GetText(Languages::TextSwitchDoesNotExist);
					return false;
				}
				break;

			case ObjectTypeText:
				item = GetText(id);
				if (item == nullptr)
				{
					result = Languages::GetText(Languages::TextTextDoesNotExist);
					return false;
				}
				break;

			case ObjectTypeTrack:
				item = GetTrack(id);
				if (item == nullptr)
				{
					result = Languages::GetText(Languages::TextTrackDoesNotExist);
					return false;
				}
				break;

			case ObjectTypeCounter:
				item = GetCounter(id);
				if (item == nullptr)
				{
					result = Languages::GetText(Languages::TextCounterDoesNotExist);
					return false;
				}
				break;

			case ObjectTypeTurntable:
				item = GetTurntable(id);
				if (item == nullptr)
				{
					result = Languages::GetText(Languages::TextTurntableDoesNotExist);
					return false;
				}
				break;

			default:
				result = Languages::GetText(Languages::TextUnableToCalculatePosition);
				return false;
		}

		if (std::find(groupItems.begin(), groupItems.end(), item) != groupItems.end())
		{
			continue;
		}
		items.push_back(pair<ObjectType,LayoutItem*>(type, item));
		groupItems.push_back(item);
	}

	if (items.empty())
	{
		return true;
	}

	// phase 1: check all new positions, items of the group are treated as free
	const int maxPosition = static_cast<int>(std::numeric_limits<LayoutPosition>::max());
	for (const pair<ObjectType,LayoutItem*>& entry : items)
	{
		const LayoutItem* const item = entry.second;
		if (item->GetVisible() != LayoutItem::VisibleYes)
		{
			result = Languages::GetText(Languages::TextUnableToCalculatePosition);
			return false;
		}

		const int newPosX = static_cast<int>(item->GetPosX()) + static_cast<int>(deltaX);
		const int newPosY = static_cast<int>(item->GetPosY()) + static_cast<int>(deltaY);
		if ((newPosX < 0) || (newPosY < 0) || (newPosX > maxPosition) || (newPosY > maxPosition))
		{
			result = Languages::GetText(Languages::TextUnableToCalculatePosition);
			return false;
		}

		LayoutPosition x;
		LayoutPosition y;
		LayoutItemSize w;
		LayoutItemSize h;
		const bool mapped = LayoutItem::MapPosition(static_cast<LayoutPosition>(newPosX),
			static_cast<LayoutPosition>(newPosY),
			item->GetWidth(),
			item->GetHeight(),
			item->GetRotation(),
			x, y, w, h);
		if ((!mapped) || (w == 0) || (h == 0))
		{
			result = Languages::GetText(Languages::TextUnableToCalculatePosition);
			return false;
		}

		const int endX = static_cast<int>(x) + static_cast<int>(w);
		const int endY = static_cast<int>(y) + static_cast<int>(h);
		if ((endX - 1 > maxPosition) || (endY - 1 > maxPosition))
		{
			result = Languages::GetText(Languages::TextUnableToCalculatePosition);
			return false;
		}

		for (int ix = x; ix < endX; ++ix)
		{
			for (int iy = y; iy < endY; ++iy)
			{
				if (!CheckPositionFreeIgnoring(static_cast<LayoutPosition>(ix), static_cast<LayoutPosition>(iy), item->GetPosZ(), groupItems, result))
				{
					return false;
				}
			}
		}
	}

	// phase 2: move all items, save and publish
	for (const pair<ObjectType,LayoutItem*>& entry : items)
	{
		LayoutItem* const item = entry.second;
		item->SetPosX(static_cast<LayoutPosition>(item->GetPosX() + deltaX));
		item->SetPosY(static_cast<LayoutPosition>(item->GetPosY() + deltaY));

		switch (entry.first)
		{
			case ObjectTypeAccessory:
				AccessorySaveAndPublishSettings(static_cast<Accessory*>(item));
				break;

			case ObjectTypeFeedback:
				FeedbackSaveAndPublishSettings(static_cast<Feedback*>(item));
				break;

			case ObjectTypeRoute:
				RouteSaveAndPublishSettings(static_cast<Route*>(item));
				break;

			case ObjectTypeSignal:
				SignalSaveAndPublishSettings(static_cast<Signal*>(item));
				break;

			case ObjectTypeSwitch:
				SwitchSaveAndPublishSettings(static_cast<Switch*>(item));
				break;

			case ObjectTypeText:
				TextSaveAndPublishSettings(static_cast<Text*>(item));
				break;

			case ObjectTypeTrack:
				TrackSaveAndPublishSettings(static_cast<Track*>(item));
				break;

			case ObjectTypeCounter:
				CounterSaveAndPublishSettings(static_cast<Counter*>(item));
				break;

			case ObjectTypeTurntable:
				TurntableSaveAndPublishSettings(static_cast<Turntable*>(item));
				break;

			default:
				break;
		}
	}
	return true;
}

LocoConfig Manager::GetLocoOfServerAddress(const Address serverAddress) const
{
	{
		std::lock_guard<std::mutex> guard(locoMutex);
		for (auto& loco : locos)
		{
			if (loco.second->GetServerAddress() == serverAddress)
			{
				return LocoConfig(*(loco.second));
			}
		}
	}

	{
		std::lock_guard<std::mutex> guard(multipleUnitMutex);
		for (auto& multipleUnit : multipleUnits)
		{
			if (multipleUnit.second->GetServerAddress() == serverAddress)
			{
				return LocoConfig(*(multipleUnit.second));
			}
		}
	}

	return LocoConfig(LocoTypeNone);
}

// FIXME: replace with DataModel::AccessoryConfig GetAccessoryOfServerAddress(const Address serverAddress) const;
ObjectIdentifier Manager::GetIdentifierOfServerAccessoryAddress(const Address serverAddress) const
{
	{
		std::lock_guard<std::mutex> guard(accessoryMutex);
		for (auto& accessory : accessories)
		{
			if (accessory.second->GetServerAddress() == serverAddress)
			{
				return ObjectIdentifier(ObjectTypeAccessory, accessory.second->GetID());
			}
		}
	}

	{
		std::lock_guard<std::mutex> guard(switchMutex);
		for (auto& mySwitch : switches)
		{
			if (mySwitch.second->GetServerAddress() == serverAddress)
			{
				return ObjectIdentifier(ObjectTypeSwitch, mySwitch.second->GetID());
			}
		}
	}

	{
		std::lock_guard<std::mutex> guard(signalMutex);
		for (auto& signal : signals)
		{
			if (signal.second->GetServerAddress() == serverAddress)
			{
				return ObjectIdentifier(ObjectTypeSignal, signal.second->GetID());
			}
		}
	}

	return ObjectIdentifier(ObjectTypeNone, ObjectNone);
}

Hardware::HardwareParams* Manager::CreateAndAddControl()
{
	std::lock_guard<std::mutex> Guard(hardwareMutex);
	ControlID newObjectID = ControlIdFirstHardware - 1;
	for (auto& hardwareParam : hardwareParams)
	{
		if (hardwareParam.first > newObjectID)
		{
			newObjectID = hardwareParam.first;
		}
	}
	++newObjectID;
	Hardware::HardwareParams* newParams = new Hardware::HardwareParams(this, newObjectID);
	if (!newParams)
	{
		return nullptr;
	}
	hardwareParams[newObjectID] = newParams;
	return newParams;
}

bool Manager::ObjectIsPartOfRoute(const ObjectIdentifier& identifier,
	const Object* object,
	string& result)
{
	std::lock_guard<std::mutex> Guard(routeMutex);
	for (auto& route : routes)
	{
		if (!route.second->ObjectIsPartOfRoute(identifier))
		{
			continue;
		}

		Languages::TextSelector selector;
		switch (identifier.GetObjectType())
		{
			case ObjectTypeTrack:
				selector = Languages::TextTrackIsUsedByRoute;
				break;

			case ObjectTypeAccessory:
				selector = Languages::TextAccessoryIsUsedByRoute;
				break;

			case ObjectTypeSwitch:
				selector = Languages::TextSwitchIsUsedByRoute;
				break;

			case ObjectTypeRoute:
				selector = Languages::TextRouteIsUsedByRoute;
				break;

			case ObjectTypeSignal:
				selector = Languages::TextSignalIsUsedByRoute;
				break;

			default:
				selector = Languages::TextObjectIsUsedByRoute;
				break;
		}
		result = Logger::Logger::Format(Languages::GetText(selector), object->GetName(), route.second->GetName());
		return true;
	}
	return false;
}
