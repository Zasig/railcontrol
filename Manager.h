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
#include <sstream>
#include <string>
#include <iomanip>
#include <utility>
#include <vector>

#include "Config.h"
#include "ControlInterface.h"
#include "DataModel/AccessoryConfig.h"
#include "DataModel/DataModel.h"
#include "DataModel/FeedbackConfig.h"
#include "DataModel/LocoConfig.h"
#include "DataModel/ObjectIdentifier.h"
#include "Hardware/HardwareParams.h"
#include "Hardware/LocoCache.h"
#include "Hardware/Protocols/DecoderDataMfx.h"
#include "Logger/Logger.h"
#include "Storage/StorageHandler.h"

namespace Hardware { namespace Protocols
{
	class GleisboxUpdater;
}}

class Manager
{
	public:
		Manager() = delete;
		Manager(const Manager&) = delete;
		Manager& operator=(const Manager&) = delete;

		Manager(Config& config);
		~Manager();

		void Warning(Languages::TextSelector textSelector);

		// logs the text and shows it to the user
		void Info(const std::string& text);

		// firmware update of Maerklin CAN devices (Gleisbox)
		// In update mode all locos are stopped, the booster is off and RailControl as well as
		// network clients send nothing to the Maerklin CAN bus. The mode survives a restart.
		bool FirmwareUpdateMode() const;
		bool SetFirmwareUpdateMode(const bool on, std::string& result);
		bool FirmwareGleisboxCheck(const std::string& fileName, std::string& report);
		bool FirmwareGleisboxStart(const std::string& fileName, std::string& report);
		bool FirmwareUpdateRunning() const;
		std::string FirmwareUpdateLastStatus() const;
		std::string FirmwareGleisboxFile() const;

		// booster
		inline BoosterState Booster() const
		{
			return boosterState;
		}

		void Booster(const ControlType controlType, const BoosterState status);

		// database sync
		inline void SyncDatabase()
		{
			storage->Sync();
		}

		// hardware (virt, CS2, ...)
		bool ControlSave(ControlID controlID,
			const HardwareType& hardwareType,
			const std::string& name,
			const std::string& arg1,
			const std::string& arg2,
			const std::string& arg3,
			const std::string& arg4,
			const std::string& arg5,
			std::string& result);

		bool ControlDelete(ControlID controlID);
		Hardware::HardwareParams* GetHardware(const ControlID controlID);
		unsigned int ControlsOfHardwareType(const HardwareType hardwareType);

		// control (console, web, ...)
		const std::string GetControlName(const ControlID controlID);

		const std::map<std::string,Hardware::HardwareParams*> ControlListByName() const;

		const std::map<ControlID,std::string> ControlListNames(const Hardware::Capabilities capability) const;

		inline const std::map<std::string,Protocol> LocoProtocolsOfControl(const ControlID controlID) const
		{
			return ProtocolsOfControl(AddressTypeLoco, controlID);
		}

		inline const std::map<std::string,Protocol> AccessoryProtocolsOfControl(const ControlID controlID) const
		{
			return ProtocolsOfControl(AddressTypeAccessory, controlID);
		}

		// loco
		std::string GetLocoList() const;
		size_t NumberOfLocos() const;

		const DataModel::LocoConfig GetLoco(const LocoID locoID) const;

		const DataModel::LocoConfig GetLocoByName(const std::string& name) const;

		DataModel::LocoConfig GetLocoByMfxUid(const uint32_t mfxUid) const;

		DataModel::ObjectIdentifier GetLocoByDccAddress(const Address address) const;

		Address GetFreeMfxSid();

		std::string GetLocoImage(const LocoID locoID) const;

		// a multiple unit without own picture has the picture of its first loco that has one
		std::string GetMultipleUnitImage(const MultipleUnitID multipleUnitID) const;

		const DataModel::LocoConfig GetLocoOfConfigByMatchKey(const ControlID controlId, const std::string& matchKey) const;

		DataModel::Loco* GetLocoByMatchKey(const ControlID controlId, const std::string& matchKey) const;

		// Returns the name of the first loco of the given control and protocol that uses the given address.
		// The loco exclude (e.g. the edited loco) is ignored.
		// Returns an empty string if no loco uses the address.
		std::string GetLocoNameUsingAddress(const ControlID controlID,
			const Protocol protocol,
			const Address address,
			const LocoID exclude) const;

		void LocoRemoveMatchKey(const LocoID locoId);

		void LocoReplaceMatchKey(const LocoID locoId, const std::string& newMatchKey);

		const std::map<std::string,DataModel::LocoConfig> GetUnmatchedLocosOfControl(const ControlID controlId,
			const std::string& matchKey) const;

		const std::map<std::string,LocoID> LocoIdsByName() const;

		const std::vector<std::pair<MfxUid,Address>> LocoMfxUidsSids(const ControlID controlID) const;

		inline void LocoSave(const DataModel::Loco* loco) const
		{
			if (!storage)
			{
				return;
			}
			Storage::TransactionGuard guard(storage);
			storage->Save(*loco);
		}

		bool LocoSave(const DataModel::LocoConfig& locoConfig, std::string& result);

		// Brings the locos of a control in line with the loco list of its hardware (MS2):
		// listNames are all names in the hardware list, received the locos whose data arrived.
		// Unknown locos are created, a renamed loco keeps its settings (same mfx UID, same protocol and
		// address, or exactly one loco missing and one new with a common number in the name),
		// locos missing in the hardware stay unchanged.
		void LocoSyncWithControl(const ControlID controlId,
			const std::vector<std::string>& listNames,
			const std::vector<Hardware::LocoCacheEntry>& received);

		// Asks all controls with a loco database to read it again, returns how many started.
		unsigned int ReloadLocoDatabases();

		bool LocoDelete(const LocoID locoID,
			std::string& result);

		inline bool LocoDelete(const LocoID locoId)
		{
			std::string result;
			return LocoDelete(locoId, result);
		}

		bool LocoProtocolAddress(const LocoID locoID, ControlID& controlID, Protocol& protocol, Address& address) const;

		void LocoSpeed(const ControlType controlType,
			const ControlID controlID,
			const Protocol protocol,
			const Address address,
			const Speed speed);

		bool LocoBaseSpeed(const ControlType controlType,
			const DataModel::ObjectIdentifier& locoBaseIdentifier,
			const Speed speed);

		Speed LocoSpeed(const LocoID locoID) const;

		void LocoOrientation(const ControlType controlType,
			const ControlID controlID,
			const Protocol protocol,
			const Address address,
			const Orientation orientation);

		bool LocoBaseOrientation(const ControlType controlType,
			const DataModel::ObjectIdentifier& locoBaseIdentifier,
			const Orientation orientation);

		void LocoFunctionState(const ControlType controlType,
			const ControlID controlID,
			const Protocol protocol,
			const Address address,
			const DataModel::LocoFunctionNr function,
			const DataModel::LocoFunctionState state);

		bool LocoBaseFunctionState(const ControlType controlType,
			const DataModel::ObjectIdentifier& locoBaseIdentifier,
			const DataModel::LocoFunctionIcon icon,
			const DataModel::LocoFunctionState state);

		// multiple unit
		const DataModel::LocoConfig GetMultipleUnit(const MultipleUnitID multipleUnitId) const;

		const DataModel::LocoConfig GetMultipleUnitOfConfigByMatchKey(const ControlID controlId,
			const std::string& matchKey) const;

		const std::map<std::string,DataModel::LocoConfig> MultipleUnitConfigByName() const;

		inline void MultipleUnitSave(const DataModel::MultipleUnit* multipleUnit) const
		{
			if (!storage)
			{
				return;
			}
			Storage::TransactionGuard guard(storage);
			storage->Save(*multipleUnit);
		}

		bool MultipleUnitSave(MultipleUnitID multipleUnitID,
			const std::string& name,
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
			const std::vector<DataModel::Relation*>& wagons,
			std::string& result);

		// the wagons of a multiple unit (a train), empty if it has none
		const std::vector<WagonID> MultipleUnitWagonIDs(const MultipleUnitID multipleUnitID) const;

		bool MultipleUnitDelete(const MultipleUnitID multipleUnitID,
			std::string& result);

		inline bool MultipleUnitDelete(const MultipleUnitID multipleUnitId)
		{
			std::string result;
			return MultipleUnitDelete(multipleUnitId, result);
		}

		bool MultipleUnitRelease(const MultipleUnitID multipleUnitID);

		// locobase
		const std::map<std::string,LocoID> LocoBaseListFree() const;

		const std::map<std::string,DataModel::LocoConfig> LocoConfigsByName() const;

		const DataModel::LocoConfig GetLocoBase(const DataModel::ObjectIdentifier& locoBaseIdentifier) const;

		const std::map<std::string,LocoID> LocoBaseIdsByName() const;

		Logger::Logger* CheckFreeingTrack(const DataModel::ObjectIdentifier& locoBaseIdentifier,
			const TrackID trackID) const;

		const std::string& GetLocoBaseName(const DataModel::ObjectIdentifier& locoBaseIdentifier) const;

		bool LocationReached(const DataModel::ObjectIdentifier& locoBaseIdentifier,
			const FeedbackID feedbackID);

		// accessory base
		inline DataModel::AccessoryBase* GetAccessoryBase(const DataModel::ObjectIdentifier& accessoryBaseIdentifier) const
		{
			switch (accessoryBaseIdentifier.GetObjectType())
			{
				case ObjectTypeAccessory:
					return static_cast<DataModel::AccessoryBase*>(GetAccessory(accessoryBaseIdentifier.GetObjectID()));

				case ObjectTypeSwitch:
					return static_cast<DataModel::AccessoryBase*>(GetSwitch(accessoryBaseIdentifier.GetObjectID()));

				case ObjectTypeSignal:
					return static_cast<DataModel::AccessoryBase*>(GetSignal(accessoryBaseIdentifier.GetObjectID()));

				case ObjectTypeTurntable:
					return static_cast<DataModel::AccessoryBase*>(GetTurntable(accessoryBaseIdentifier.GetObjectID()));

				default:
					return nullptr;
			}
		}

		// Returns the name of the first accessory, switch or signal of the given control and protocol
		// that uses at least one of the given addresses (including the additional addresses of
		// three way switches and signals). The object exclude (e.g. the edited object) is ignored.
		// Returns an empty string if no object uses one of the addresses.
		std::string GetAccessoryBaseNameUsingAddresses(const ControlID controlID,
			const Protocol protocol,
			const std::vector<Address>& addresses,
			const DataModel::ObjectIdentifier& exclude) const;

		void AccessoryBaseState(const ControlType controlType,
			const ControlID controlID,
			const Protocol protocol,
			const Address address,
			const DataModel::AccessoryState state);

		void AccessoryBaseState(const ControlType controlType,
			const DataModel::ObjectIdentifier& identifier,
			const DataModel::AccessoryState state);

		// accessory
		bool AccessoryState(const ControlType controlType, const AccessoryID accessoryID, const DataModel::AccessoryState state, const bool force = false);
		void AccessoryState(const ControlType controlType, const AccessoryID accessoryID, const DataModel::AccessoryState state, const bool inverted, const bool on);
		DataModel::Accessory* GetAccessory(const AccessoryID accessoryID) const;

		const std::map<std::string,DataModel::AccessoryConfig> GetUnmatchedAccessoriesOfControl(const ControlID controlId,
			const std::string& matchKey) const;

		const std::string& GetAccessoryName(const AccessoryID accessoryID) const;

		inline const std::map<AccessoryID,DataModel::Accessory*>& AccessoryList() const
		{
			return accessories;
		}

		const std::map<std::string,DataModel::AccessoryConfig> AccessoryConfigByName() const;

		bool AccessorySave(AccessoryID accessoryID,
			const std::string& name,
			const DataModel::LayoutItem::LayoutPosition x,
			const DataModel::LayoutItem::LayoutPosition y,
			const DataModel::LayoutItem::LayoutPosition z,
			const DataModel::LayoutItem::LayoutRotation rotation,
			const ControlID controlID,
			const std::string& matchKey,
			const Protocol protocol,
			const Address address,
			const AddressPort port,
			const Address serverAddress,
			const DataModel::AccessoryType type,
			const DataModel::AccessoryPulseDuration duration,
			const bool inverted,
			std::string& result);

		bool AccessoryDelete(const AccessoryID accessoryID,
			std::string& result);

		bool AccessoryRelease(const AccessoryID accessoryID);

		DataModel::AccessoryConfig GetAccessoryOfConfigByMatchKey(const ControlID controlId, const std::string& matchKey) const;

		DataModel::Accessory* GetAccessoryByMatchKey(const ControlID controlId, const std::string& matchKey) const;

		void AccessoryRemoveMatchKey(const AccessoryID accessoryId);

		// feedback
		// locoAddress: address of a loco detected on the feedback (e.g. by RailCom), AddressNone if unknown.
		inline void FeedbackState(const ControlID controlID,
			const FeedbackPin pin,
			const DataModel::Feedback::FeedbackState state,
			const Address locoAddress = AddressNone)
		{
			FeedbackState(controlID, pin, 0, 0, state, locoAddress);
		}

		void FeedbackState(const ControlID controlID,
			const FeedbackPin pin,
			const FeedbackDevice device,
			const FeedbackBus bus,
			const DataModel::Feedback::FeedbackState state,
			const Address locoAddress = AddressNone);

		void FeedbackState(const FeedbackID feedbackID, const DataModel::Feedback::FeedbackState state);

		// state as reported on the bus, inverted feedbacks are taken into account; false if there is no such feedback
		bool GetFeedbackBusState(const ControlID controlID,
			const FeedbackPin pin,
			const FeedbackDevice device,
			const FeedbackBus bus,
			bool& occupied) const;
		void FeedbackPublishState(const DataModel::Feedback* feedback);
		DataModel::Feedback* GetFeedback(const FeedbackID feedbackID) const;
		const std::string& GetFeedbackName(const FeedbackID feedbackID) const;

		inline const std::map<FeedbackID,DataModel::Feedback*>& FeedbackList() const
		{
			return feedbacks;
		}

		const std::map<std::string,DataModel::Feedback*> FeedbackListByName() const;
		const std::map<RouteID,std::string> RoutesOfTrack(const TrackID trackID) const;

		// true if a route other than excludeRoute, reserved or locked by locoBaseIdentifier, locks the object
		bool IsObjectLockedByOtherRoute(const DataModel::ObjectIdentifier& object,
			const DataModel::ObjectIdentifier& locoBaseIdentifier,
			const RouteID excludeRoute) const;
		const std::map<std::string,FeedbackID> FeedbacksOfTrack(const TrackID trackID) const;

		const std::map<std::string,DataModel::FeedbackConfig> FeedbackConfigByName() const;

		bool FeedbackSave(FeedbackID feedbackID,
			const std::string& name,
			const DataModel::LayoutItem::Visible visible,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			const DataModel::LayoutItem::LayoutPosition posZ,
			const DataModel::LayoutItem::LayoutRotation rotation,
			const ControlID controlID,
			const std::string& matchKey,
			const FeedbackPin pin,
			const FeedbackDevice device,
			const FeedbackBus bus,
			const bool inverted,
			const DataModel::FeedbackType feedbackType,
			const RouteID routeId,
			std::string& result);

		bool FeedbackDelete(const FeedbackID feedbackID,
			std::string& result);

		inline bool FeedbackExists(const FeedbackID feedbackID) const
		{
			return feedbacks.count(feedbackID) == 1;
		}

		DataModel::FeedbackConfig GetFeedbackOfConfigByMatchKey(const ControlID controlId, const std::string& matchKey) const;

		DataModel::Feedback* GetFeedbackByMatchKey(const ControlID controlId, const std::string& matchKey) const;

		void FeedbackRemoveMatchKey(const FeedbackID feedbackId);

		void FeedbackReplaceMatchKey(const FeedbackID feedbackId, const std::string& newMatchKey);

		const std::map<std::string,DataModel::FeedbackConfig> GetUnmatchedFeedbacksOfControl(const ControlID controlId,
			const std::string& matchKey) const;

		// track
		DataModel::Track* GetTrack(const TrackID trackID) const;
		const std::string& GetTrackName(const TrackID trackID) const;

		inline const std::map<TrackID,DataModel::Track*>& TrackList() const
		{
			return tracks;
		}

		const std::map<std::string,DataModel::Track*> TrackListByName() const;

		const std::map<std::string,DataModel::Track*> TrackListMasterByName() const;

		const std::map<std::string,TrackID> TrackListIdByName(const TrackID excludeTrackID = TrackNone) const;

		inline void TrackSave(const DataModel::Track* track) const
		{
			if (!storage)
			{
				return;
			}
			Storage::TransactionGuard guard(storage);
			storage->Save(*track);
		}

		bool TrackSave(const TrackID trackID,
			const std::string& name,
			const bool showName,
			const std::string& displayName,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			const DataModel::LayoutItem::LayoutPosition posZ,
			const DataModel::LayoutItem::LayoutItemSize width,
			const DataModel::LayoutItem::LayoutRotation rotation,
			const DataModel::TrackType trackType,
			const TrackID main,
			const std::vector<DataModel::Relation*>& newFeedbacks,
			const std::vector<DataModel::Relation*>& newSignals,
			const DataModel::SelectRouteApproach selectRouteApproach,
			const bool allowLocoTurn,
			const bool releaseWhenFree,
			std::string& result);

		bool TrackDelete(const TrackID trackID,
			std::string& result);

		// switch
		bool SwitchState(const ControlType controlType, const SwitchID switchID, const DataModel::AccessoryState state, const bool force = false);
		DataModel::Switch* GetSwitch(const SwitchID switchID) const;
		const std::string& GetSwitchName(const SwitchID switchID) const;

		inline const std::map<SwitchID,DataModel::Switch*>& SwitchList() const
		{
			return switches;
		}

		const std::map<std::string,DataModel::AccessoryConfig> SwitchConfigByName() const;

		bool SwitchSave(SwitchID switchID,
			const std::string& name,
			const DataModel::LayoutItem::LayoutPosition x,
			const DataModel::LayoutItem::LayoutPosition y,
			const DataModel::LayoutItem::LayoutPosition z,
			const DataModel::LayoutItem::LayoutRotation rotation,
			const ControlID controlID,
			const std::string& matchKey,
			const Protocol protocol,
			const Address address,
			const Address serverAddress,
			const DataModel::AccessoryType type,
			const DataModel::AccessoryPulseDuration duration,
			const bool inverted,
			std::string& result);

		bool SwitchDelete(const SwitchID switchID,
			std::string& result);

		bool SwitchRelease(const SwitchID switchID);

		DataModel::Switch* GetSwitchByMatchKey(const ControlID controlId, const std::string& matchKey) const;
		void SwitchRemoveMatchKey(const SwitchID switchId);

		// route
		bool RouteExecute(Logger::Logger* logger, const DataModel::ObjectIdentifier& locoBaseIdentifier, const RouteID routeID);

		void RouteExecuteAsync(Logger::Logger* logger, const RouteID routeID);

		std::string GetRouteList() const;

		DataModel::Route* GetRoute(const RouteID routeID) const;

		const std::string& GetRouteName(const RouteID routeID) const;

		inline const std::map<RouteID,DataModel::Route*>& RouteList() const
		{
			return routes;
		}

		const std::map<std::string,DataModel::Route*> RouteListByName() const;

		inline void RouteSave(const DataModel::Route* route) const
		{
			if (!storage)
			{
				return;
			}
			Storage::TransactionGuard guard(storage);
			storage->Save(*route);
		}

		bool RouteSave(RouteID routeID,
			const std::string& name,
			const Delay delay,
			const DataModel::Route::PushpullType pushpull,
			const Propulsion propulsion,
			const TrainType trainType,
			const Length minTrainLength,
			const Length maxTrainLength,
			const std::vector<DataModel::Relation*>& relationsAtLock,
			const std::vector<DataModel::Relation*>& relationsAtUnlock,
			const std::vector<DataModel::Relation*>& condition,
			const DataModel::LayoutItem::Visible visible,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			const DataModel::LayoutItem::LayoutPosition posZ,
			const Automode automode,
			const TrackID fromTrack,
			const Orientation fromOrientation,
			const TrackID toTrack,
			const Orientation toOrientation,
			const DataModel::Route::Speed speed,
			const FeedbackID feedbackIdReduced,
			const Delay reducedDelay,
			const FeedbackID feedbackIdCreep,
			const Delay creepDelay,
			const FeedbackID feedbackIdStop,
			const Delay stopDelay,
			const FeedbackID feedbackIdOver,
			const Pause waitAfterRelease,
			const RouteID followUpRoute,
			std::string& result);

		bool RouteDelete(const RouteID routeID,
			std::string& result);

		DataModel::Route* GetFirstRouteFromOrToTrack(const TrackID trackID) const;

		// a train is driving to the track: a route to the track is reserved or locked
		bool TrackIsDestination(const TrackID trackID) const;

		inline bool HasRouteFromOrToTrack(const  TrackID trackID) const
		{
			return (GetFirstRouteFromOrToTrack(trackID) != nullptr);
		}

		// layer
		DataModel::Layer* GetLayer(const LayerID layerID) const;
		const std::map<std::string,LayerID> LayerListByName() const;
		const std::map<std::string,LayerID> LayerListByNameWithFeedback() const;
		bool LayerSave(const LayerID layerID, const std::string&name, std::string& result);

		bool LayerDelete(const LayerID layerID,
			std::string& result);

		// signal
		bool SignalState(const ControlType controlType, const SignalID signalID, const DataModel::AccessoryState state, const bool force = false);
		bool SignalState(const ControlType controlType, DataModel::Signal* signal, const DataModel::AccessoryState state, const bool force = false);
		DataModel::Signal* GetSignal(const SignalID signalID) const;
		const std::string& GetSignalName(const SignalID signalID) const;

		inline const std::map<SignalID,DataModel::Signal*>& SignalList() const
		{
			return signals;
		}

		const std::map<std::string,DataModel::Signal*> SignalListByName() const;
		const std::map<std::string,DataModel::AccessoryConfig> SignalConfigByName() const;

		bool SignalSave(SignalID signalID,
			const std::string& name,
			const DataModel::LayoutItem::LayoutPosition x,
			const DataModel::LayoutItem::LayoutPosition y,
			const DataModel::LayoutItem::LayoutPosition z,
			const DataModel::LayoutItem::LayoutItemSize height,
			const DataModel::LayoutItem::LayoutRotation rotation,
			const ControlID controlID,
			const std::string& matchKey,
			const Protocol protocol,
			const Address address,
			const Address serverAddress,
			const DataModel::AccessoryType type,
			const std::map<DataModel::AccessoryState,DataModel::AddressOffset>& offsets,
			const DataModel::AccessoryPulseDuration duration,
			const bool inverted,
			std::string& result);

		bool SignalDelete(const SignalID signalID,
			std::string& result);

		void SignalPublishState(const ControlType controlType, const DataModel::Signal* signal);

		DataModel::Signal* GetSignalByMatchKey(const ControlID controlId, const std::string& matchKey) const;
		void SignalRemoveMatchKey(const SignalID signalId);

		bool SignalRelease(const SignalID signalID);

		// cluster
		DataModel::Cluster* GetCluster(const ClusterID clusterID) const;
		const std::map<std::string,DataModel::Cluster*> ClusterListByName() const;

		bool ClusterSave(ClusterID clusterID,
			const std::string& name,
			const std::vector<DataModel::Relation*>& newTracks,
			std::string& result);

		bool ClusterDelete(const ClusterID clusterID);

		// text
		DataModel::Text* GetText(const TextID textID) const;

		inline const std::map<TextID,DataModel::Text*>& TextList() const
		{
			return texts;
		}

		const std::map<std::string,DataModel::Text*> TextListByName() const;

		bool TextSave(TextID textID,
			const std::string& name,
			const DataModel::LayoutItem::LayoutPosition x,
			const DataModel::LayoutItem::LayoutPosition y,
			const DataModel::LayoutItem::LayoutPosition z,
			const DataModel::LayoutItem::LayoutItemSize width,
			const DataModel::LayoutItem::LayoutRotation rotation,
			std::string& result);

		bool TextDelete(const TextID textID,
			std::string& result);

		// counter
		DataModel::Counter* GetCounter(const CounterID counterID) const;

		bool Count(const CounterID counterID, const DataModel::CounterType type);

		inline const std::map<TextID,DataModel::Counter*>& CounterList() const
		{
			return counters;
		}

		const std::map<std::string,DataModel::Counter*> CounterListByName() const;

		bool CounterSave(CounterID counterID,
			const std::string& name,
			const int max,
			const int min,
			const DataModel::LayoutItem::LayoutPosition x,
			const DataModel::LayoutItem::LayoutPosition y,
			const DataModel::LayoutItem::LayoutPosition z,
			const DataModel::LayoutItem::LayoutRotation rotation,
			std::string& result);

		bool CounterDelete(const CounterID counterID,
			std::string& result);

		// turntable
		DataModel::Turntable* GetTurntable(const TurntableID turntableID) const;

		inline const std::map<TurntableID,DataModel::Turntable*>& TurntableList() const
		{
			return turntables;
		}

		const std::map<std::string,DataModel::Turntable*> TurntableListByName() const;

		bool TurntableSave(TurntableID turntableID,
			const std::string& name,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			const DataModel::LayoutItem::LayoutPosition posZ,
			const DataModel::LayoutItem::LayoutItemSize size,
			const ControlID controlID,
			const Protocol protocol,
			const Address address,
			const unsigned char positions,
			const unsigned short turnDuration,
			const DataModel::AccessoryPulseDuration duration,
			std::string& result);

		bool TurntableDelete(const TurntableID turntableID,
			std::string& result);

		// turns the turntable to the position, waits the turn duration if wait is set and the position changed
		bool TurntableState(const ControlType controlType,
			const TurntableID turntableID,
			const DataModel::AccessoryState position,
			const bool force = false,
			const bool wait = false);

		bool TurntableRelease(const TurntableID turntableID);

		// macro
		DataModel::Macro* GetMacro(const MacroID macroID) const;

		const std::map<std::string,DataModel::Macro*> MacroListByName() const;

		// takes ownership of the steps
		bool MacroSave(MacroID macroID,
			const std::string& name,
			const std::vector<DataModel::Relation*>& steps,
			std::string& result);

		bool MacroDelete(const MacroID macroID,
			std::string& result);

		// starts the macro in its own thread
		bool MacroExecute(const MacroID macroID);

		// journey
		DataModel::Journey* GetJourney(const JourneyID journeyID) const;

		const std::map<std::string,DataModel::Journey*> JourneyListByName() const;

		// journeys that start on the track
		const std::map<std::string,JourneyID> JourneysOfTrack(const TrackID trackID) const;

		bool JourneySave(JourneyID journeyID,
			const std::string& name,
			const TrackID fromTrack,
			const TrackID toTrack,
			const std::vector<DataModel::Journey::Stage>& stages,
			const std::map<TrackID,Pause>& stops,
			std::string& result);

		bool JourneyDelete(const JourneyID journeyID,
			std::string& result);

		// the loco on the track drives the journey, automode is started if the loco is in manual mode
		bool LocoBaseStartJourney(const TrackID trackID,
			const JourneyID journeyID,
			const DataModel::Journey::After after,
			std::string& result);

		// timetable
		DataModel::Timetable* GetTimetable(const TimetableID timetableID) const;

		const std::map<std::string,DataModel::Timetable*> TimetableListByName() const;

		// changes are used at the next start of the timetable
		bool TimetableSave(TimetableID timetableID,
			const std::string& name,
			const unsigned short startMinute,
			const unsigned int factor,
			const std::vector<DataModel::Timetable::Entry>& entries,
			std::string& result);

		bool TimetableDelete(const TimetableID timetableID,
			std::string& result);

		// weekday 0 is Monday, factor is the number of model minutes per real minute
		bool TimetableStart(const TimetableID timetableID,
			const unsigned char weekday,
			const unsigned short minute,
			const unsigned int factor,
			std::string& result);

		// returns immediately, the trains drive to their next destination
		bool TimetableStop();

		DataModel::TimetableRunner::Status TimetableStatus() const;

		// called by the running timetable
		void TimetablePublishStatus(const DataModel::TimetableRunner::Status& status);

		// called by the locos in automode
		void TimetableFilterRoutes(const DataModel::TimetableRunner::Train& train, std::vector<DataModel::Route*>& routes);
		Pause TimetableRouteReserved(const DataModel::ObjectIdentifier& locoBaseIdentifier, const RouteID routeID);

		// wagon
		DataModel::Wagon* GetWagon(const WagonID wagonID) const;

		std::string GetWagonImage(const WagonID wagonID) const;

		const std::map<std::string,DataModel::Wagon*> WagonListByName() const;

		// saves the wagon and updates length and train type of the trains with this wagon
		// wagonID: WagonNone for a new wagon, returns the ID of the saved wagon
		// image: the picture stays as it is if empty
		bool WagonSave(WagonID& wagonID,
			const std::string& name,
			const Length length,
			const TrainType trainType,
			const std::string& image,
			std::string& result);

		// a wagon of a train can not be deleted
		bool WagonDelete(const WagonID wagonID,
			std::string& result);

		// driving profile
		DataModel::Profile* GetProfile(const ProfileID profileID) const;

		const std::map<std::string,DataModel::Profile*> ProfileListByName() const;

		bool ProfileSave(ProfileID profileID,
			const std::string& name,
			const RouteID routeID,
			const DataModel::Profile::Scope scope,
			const LocoID locoID,
			const TrainType trainTypes,
			const std::vector<DataModel::Profile::Event>& events,
			std::string& result);

		bool ProfileDelete(const ProfileID profileID,
			std::string& result);

		// the events of the best matching profile of the route for the loco, empty if there is none
		std::vector<DataModel::Profile::Event> ProfileEvents(const RouteID routeID,
			const ObjectType locoType,
			const LocoID locoID,
			const TrainType trainType,
			std::string& profileName) const;

		// executes a driving profile event after its delay, speed and orientation only while the loco drives the route
		void LocoBaseProfileEvent(const DataModel::ObjectIdentifier& locoBaseIdentifier,
			const DataModel::Profile::Event& event,
			const RouteID routeID);

		// switches a function by its number, state > LocoFunctionStateOn: on for state * 100ms
		bool LocoBaseFunctionNrState(const ControlType controlType,
			const DataModel::ObjectIdentifier& locoBaseIdentifier,
			const DataModel::LocoFunctionNr function,
			const unsigned int state);

		// automode
		bool LocoBaseIntoTrack(Logger::Logger* logger, const DataModel::ObjectIdentifier& locoBaseIdentifier, const TrackID trackID);
		// a feedback of the track reported the loco (RailCom, LISSY): put it into the track if it is not on any other track
		void LocoBaseDetectedOnTrack(const DataModel::ObjectIdentifier& locoBaseIdentifier, const TrackID trackID);
		bool LocoRelease(const LocoID locoID);
		bool TrackRelease(const TrackID trackID);
		bool LocoBaseReleaseOnTrack(const TrackID trackID);

		bool TrackStartLocoBase(const TrackID trackID);

		bool TrackStopLocoBase(const TrackID trackID);
		void TrackBlock(const TrackID trackID, const bool blocked);
		void TrackSetLocoOrientation(const TrackID trackID, const Orientation orientation);
		void TrackPublishState(const DataModel::Track* track);
		bool RouteRelease(const RouteID routeID);

		bool LocoDestinationReached(const DataModel::ObjectIdentifier& locoIdentifier,
			const std::string& locoName,
			const RouteID routeID,
			const std::string& routeName,
			const TrackID trackID,
			const std::string& trackName);

		bool LocoBaseStart(const DataModel::ObjectIdentifier& locoBaseIdentifier);

		bool LocoBaseIsInManualMode(const DataModel::ObjectIdentifier& locoBaseIdentifier) const;

		// the loco is in automode and has no route, journey or stop time
		bool LocoBaseIsWaiting(const DataModel::ObjectIdentifier& locoBaseIdentifier, const unsigned int standingSeconds = 0) const;

		bool LocoBaseStartAll();

		bool LocoBaseStop(const DataModel::ObjectIdentifier& locoBaseIdentifier);

		bool LocoBaseStopAll();

		void LocoBaseStopAllImmediately(const ControlType controlType);

		// Saves all objects and exports the database as SQL dump.
		// Only possible if no loco and no multiple unit is in automode.
		bool ExportDatabase(std::string& dump, std::string& result);

		// Returns true if any loco or multiple unit is not in manual mode
		bool IsAnyLocoBaseInAutoMode(std::string& locoBaseName) const;

		bool LocoBaseAddTimeTable(const DataModel::ObjectIdentifier& locoBaseIdentifier,
			const RouteID routeID,
			const bool automode);

		std::string GetCs2Lokomotive() const;
		static std::string GetCs2Magnetartikel(const DataModel::AccessoryBase* base, const std::string& type);
		std::string GetCs2Magnetartikel() const;
		std::string GetCs2GBS() const;
		std::string GetCs2GBS(const signed char gbs) const;

		inline DataModel::ObjectIdentifier GetLocoBaseIdentifierOfTrack(const TrackID trackId)
		{
			const DataModel::Track* track = GetTrack(trackId);
			return (track ? track->GetLocoBase() : DataModel::ObjectIdentifier());
		}

		// settings
		inline StartupInitLocos GetStartupInitLocos() const
		{
			return startupInitLocos;
		}

		inline DataModel::AccessoryPulseDuration GetDefaultAccessoryDuration() const
		{
			return defaultAccessoryDuration;
		}

		inline bool GetAutoAddFeedback() const
		{
			return autoAddFeedback;
		}

		inline bool GetStopOnFeedbackInFreeTrack() const
		{
			return stopOnFeedbackInFreeTrack;
		}

		inline bool GetExecuteAccessory() const
		{
			return executeAccessory;
		}

		inline DataModel::SelectRouteApproach GetSelectRouteApproach() const
		{
			return selectRouteApproach;
		}

		inline DataModel::Loco::NrOfTracksToReserve GetNrOfTracksToReserve() const
		{
			return nrOfTracksToReserve;
		}

		std::string GetSoundDevice() const;
		std::string GetSoundDirectory() const;

		// plays a sound file (absolute or relative to the sound directory, '\\' is replaced by '/') on the sound device
		bool PlaySound(const std::string& file) const;

		bool SoundSettingsSave(const std::string& device, const std::string& directory);

		inline const std::string& GetDefaultClientUrl() const
		{
			return defaultClientUrl;
		}

		bool SettingsSave(const Languages::Language language,
			const Logger::Logger::Level logLevel,
			const std::string& defaultClientUrl,
			const StartupInitLocos startupInitLocos,
			const DataModel::AccessoryPulseDuration duration,
			const bool executeAccessoryAlways,
			const bool autoAddFeedback,
			const bool stopOnFeedbackInFreeTrack,
			const DataModel::SelectRouteApproach selectRouteApproach,
			const DataModel::Loco::NrOfTracksToReserve nrOfTracksToReserve
		);

		ControlID GetPossibleControlForLoco() const;
		ControlID GetPossibleControlForAccessory() const;
		ControlID GetPossibleControlForFeedback() const;

		void ProgramReadMfx(const ControlID controlID, const Address address);
		void ProgramRead(const ControlID controlID, const ProgramMode mode, const Address address, const CvNumber cv);
		void ProgramWrite(const ControlID controlID, const ProgramMode mode, const Address address, const CvNumber cv, const CvValue value);
		void ProgramValue(const CvNumber cv, const CvValue value);
		void DecoderDataMfx(const Hardware::Protocols::DecoderDataMfx& decoderDataMfx);

		inline static void ProgramDccValueStatic(Manager* manager, const CvNumber cv, const CvValue value)
		{
			Utils::Utils::SetThreadName("ProgramDccValueStatic");
			manager->ProgramValue(cv, value);
		}

		bool CanHandle(const Hardware::Capabilities capability) const;
		bool CanHandle(const ControlID controlId, const Hardware::Capabilities capability) const;
		Hardware::Capabilities GetCapabilities(const ControlID controlID) const;

		bool LayoutItemRotate(const DataModel::ObjectIdentifier& identifier,
			std::string& result);

		bool LayoutItemNewPosition(const DataModel::ObjectIdentifier& identifier,
			const DataModel::LayoutItem::LayoutItemSize posX,
			const DataModel::LayoutItem::LayoutItemSize posY,
			std::string& result);

		// Moves all given layout items by the same offset (deltaX/deltaY).
		// All new positions are checked first; positions currently occupied by items
		// of the group itself are treated as free. If any item would collide with an
		// item outside the group or leave the valid layout area, nothing is moved.
		bool LayoutItemsMove(const std::vector<DataModel::ObjectIdentifier>& identifiers,
			const DataModel::LayoutItem::LayoutPosition deltaX,
			const DataModel::LayoutItem::LayoutPosition deltaY,
			std::string& result);

		// Changes the type of the track to the next (forward == true) or previous
		// (forward == false) type. If the new type does not fit at the current
		// position, the following type in the same direction is tried.
		bool TrackChangeType(const TrackID trackID,
			const bool forward,
			std::string& result);

		inline bool IsServerEnabled() const
		{
			return serverEnabled;
		}

		DataModel::LocoConfig GetLocoOfServerAddress(const Address serverAddress) const;

		// FIXME: replace with DataModel::AccessoryConfig GetAccessoryOfServerAddress(const Address serverAddress) const;
		DataModel::ObjectIdentifier GetIdentifierOfServerAccessoryAddress(const Address serverAddress) const;

	private:
		void FirmwareStatus(const std::string& text);

		Hardware::Protocols::GleisboxUpdater* gleisboxUpdater;

		bool ControlIsOfHardwareType(const ControlID controlID, const HardwareType hardwareType);

		ControlInterface* GetControl(const ControlID controlID) const;

		const std::string& GetLocoName(const LocoID locoID) const;

		DataModel::Loco* GetLocoInternal(const LocoID locoID) const;

		DataModel::Loco* GetLocoInternal(const ControlID controlID,
			const Protocol protocol,
			const Address address) const;

		const std::string& GetMultipleUnitName(const MultipleUnitID multipleUnitID) const;

		DataModel::MultipleUnit* GetMultipleUnitInternal(const MultipleUnitID multipleUnitId) const;

		// length and train type of a train (multiple unit with wagons): the sum of the lengths of the locos and
		// the wagons, the train type of the wagons (passenger with cargo if both are mixed)
		void TrainOfVehicles(const std::vector<DataModel::Relation*>& slaves,
			const std::vector<DataModel::Relation*>& wagonRelations,
			Length& length,
			TrainType& trainType) const;

	public:
		// FIXME: make this private
		DataModel::LocoBase* GetLocoBaseInternal(const DataModel::ObjectIdentifier& locoBaseIdentifier) const;
	private:

		bool LocoBaseSpeedInternal(DataModel::LocoBase* locoBase,
			const Speed speed);

		void LocoBasePublishSpeed(const ControlType controlType,
			const ControlID controlID,
			const LocoID locoID,
			const LocoType locoType,
			const Protocol protocol,
			const Address address,
			const Address serverAddress,
			const std::string& name,
			const Speed speed);

		bool LocoBaseOrientation(DataModel::LocoBase* loco,
			const Orientation orientation);

		void LocoBasePublishOrientation(const ControlType controlType,
			const ControlID controlID,
			const LocoID locoID,
			const LocoType locoType,
			const Protocol protocol,
			const Address address,
			const Address serverAddress,
			const std::string& name,
			const Orientation orientation);

		bool LocoBaseFunctionState(DataModel::LocoBase* loco,
			const DataModel::LocoFunctionNr function,
			const DataModel::LocoFunctionState on);

		void LocoBasePublishFunctionState(const ControlType controlType,
			const ControlID controlID,
			const LocoID locoID,
			const LocoType locoType,
			const Protocol protocol,
			const Address address,
			const Address serverAddress,
			const std::string& name,
			const DataModel::LocoFunctionNr function,
			const DataModel::LocoFunctionState state);

		void LocoBasePublishRelease(const DataModel::ObjectIdentifier& locoIdentifier,
			const std::string& locoName);

		DataModel::Accessory* GetAccessory(const ControlID controlID,
			const Protocol protocol,
			const Address address,
			const AddressPort port) const;

		DataModel::Switch* GetSwitch(const ControlID controlID, const Protocol protocol, const Address address) const;

		DataModel::Feedback* GetFeedback(const ControlID controlID,
			const FeedbackPin pin,
			const FeedbackDevice device,
			const FeedbackBus bus) const;

		DataModel::Feedback* GetFeedbackUnlocked(const FeedbackID feedbackID) const;

		DataModel::Signal* GetSignal(const ControlID controlID, const Protocol protocol, const Address address) const;

		void AccessoryState(const ControlType controlType, DataModel::Accessory* accessory, const DataModel::AccessoryState state, const bool force);

		void SwitchState(const ControlType controlType, DataModel::Switch* mySwitch, const DataModel::AccessoryState state, const bool force);

		bool AccessoryPosition(const AccessoryID accessoryID,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			std::string& result);

		bool FeedbackPosition(const FeedbackID feedbackID,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			std::string& result);

		bool RoutePosition(const RouteID routeID,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			std::string& result);

		bool SignalPosition(const SignalID signalID,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			std::string& result);

		bool SwitchPosition(const SwitchID switchID,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			std::string& result);

		bool TextPosition(const TextID textID,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			std::string& result);

		bool TrackPosition(const TrackID trackID,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			std::string& result);

		bool CounterPosition(const CounterID counterID,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			std::string& result);

		bool AccessoryRotate(const AccessoryID accessoryID,
			std::string& result);

		bool FeedbackRotate(const FeedbackID feedbackID,
			std::string& result);

		bool SignalRotate(const SignalID signalID,
			std::string& result);

		bool SwitchRotate(const SwitchID switchID,
			std::string& result);

		bool TextRotate(const TextID textID,
			std::string& result);

		bool TrackRotate(const TrackID trackID,
			std::string& result);

		bool CounterRotate(const CounterID counterID,
			std::string& result);

		bool TurntablePosition(const TurntableID turntableID,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			std::string& result);

		void AccessorySaveAndPublishSettings(const DataModel::Accessory* const accessory);
		void FeedbackSaveAndPublishSettings(const DataModel::Feedback* const feedback);
		void RouteSaveAndPublishSettings(const DataModel::Route* const route);
		void SignalSaveAndPublishSettings(const DataModel::Signal* const signal);
		void SignalPublishSettings(const DataModel::Signal* const signal);
		void SwitchSaveAndPublishSettings(const DataModel::Switch* const mySwitch);
		void TextSaveAndPublishSettings(const DataModel::Text* const text);
		void TrackSaveAndPublishSettings(const DataModel::Track* const track);
		void CounterSaveAndPublishSettings(const DataModel::Counter* const counter);
		void CounterPublishState(const DataModel::Counter* const counter);
		void TurntableSaveAndPublishSettings(const DataModel::Turntable* const turntable);
		void TurntablePublishState(const ControlType controlType, const DataModel::Turntable* const turntable);

		// layout
		bool CheckPositionFree(const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			const DataModel::LayoutItem::LayoutPosition posZ,
			std::string& result) const;
		bool CheckPositionFree(const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			const DataModel::LayoutItem::LayoutPosition posZ,
			const DataModel::LayoutItem::LayoutItemSize width,
			const DataModel::LayoutItem::LayoutItemSize height,
			const DataModel::LayoutItem::LayoutRotation rotation,
			std::string& result) const;

		template<class Type>
		bool CheckLayoutPositionFree(const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			const DataModel::LayoutItem::LayoutPosition posZ,
			std::string& result,
			const std::map<ObjectID, Type*>& layoutVector, std::mutex& mutex) const;

		// Same as CheckPositionFree, but items in ignoredItems are treated as not existing.
		bool CheckPositionFreeIgnoring(const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			const DataModel::LayoutItem::LayoutPosition posZ,
			const std::vector<const DataModel::LayoutItem*>& ignoredItems,
			std::string& result) const;

		template<class Type>
		bool CheckLayoutPositionFree(const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			const DataModel::LayoutItem::LayoutPosition posZ,
			const std::vector<const DataModel::LayoutItem*>& ignoredItems,
			std::string& result,
			const std::map<ObjectID, Type*>& layoutVector, std::mutex& mutex) const;

		bool CheckLayoutItemPosition(const DataModel::LayoutItem* layoutItem,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			const DataModel::LayoutItem::LayoutPosition posZ,
			std::string& result) const;

		bool CheckLayoutItemPosition(const DataModel::LayoutItem* item,
			const DataModel::LayoutItem::LayoutPosition posX,
			const DataModel::LayoutItem::LayoutPosition posY,
			const DataModel::LayoutItem::LayoutPosition posZ,
			const DataModel::LayoutItem::LayoutItemSize width,
			const DataModel::LayoutItem::LayoutItemSize height,
			const DataModel::LayoutItem::LayoutRotation rotation,
			std::string& result) const;

		bool CheckAddressLoco(const Protocol protocol, const Address address, std::string& result);
		bool CheckAddressAccessory(const Protocol protocol, const Address address, std::string& result);

		inline bool CheckControlLocoProtocolAddress(const ControlID controlID,
			const Protocol protocol,
			const Address address,
			std::string& result)
		{
			return CheckControlProtocolAddress(AddressTypeLoco, controlID, protocol, address, result);
		}

		inline bool CheckControlMultipleUnitProtocolAddress(const ControlID controlID,
			const Address address,
			std::string& result)
		{
			return CheckControlProtocolAddress(AddressTypeMultipleUnit, controlID, ProtocolNone, address, result);
		}

		inline bool CheckControlAccessoryProtocolAddress(const ControlID controlID,
			const Protocol protocol,
			const Address address,
			std::string& result)
		{
			return CheckControlProtocolAddress(AddressTypeAccessory, controlID, protocol, address, result);
		}

		bool CheckControlProtocolAddress(const AddressType type, const ControlID controlID, const Protocol protocol, const Address address, std::string& result);
		const std::map<std::string,Protocol> ProtocolsOfControl(const AddressType type, const ControlID) const;

		bool LayerHasElements(const DataModel::Layer* layer,
			std::string& result);

		template<class Key, class Value>
		void DeleteAllMapEntries(std::map<Key,Value*>& m, std::mutex& x)
		{
			std::lock_guard<std::mutex> Guard(x);
			while (m.size())
			{
				auto it = m.begin();
				Value* content = it->second;
				m.erase(it);
				if (storage != nullptr)
				{
					logger->Info(Languages::TextSaving, content->GetName());
					storage->Save(*content);
				}
				delete content;
			}
		}

		template<class Key, class Value>
		void SaveAllMapEntries(std::map<Key,Value*>& m, std::mutex& x)
		{
			std::lock_guard<std::mutex> Guard(x);
			Storage::TransactionGuard transactionGuard(storage);
			for (typename std::map<Key,Value*>::iterator it = m.begin(); it != m.end(); ++it)
			{
				storage->Save(*(it->second));
			}
		}

		void DebounceWorker();

		void ControlCheckerWorker();

		// FIXME: if all methods are fixed this should not be needed anymore (mutex using)
		template<class ID, class T>
		T* CreateAndAddObject(std::map<ID,T*>& objects, std::mutex& mutex)
		{
			std::lock_guard<std::mutex> Guard(mutex);
			return CreateAndAddObject(objects);
		}

		template<class ID, class T>
		T* CreateAndAddObject(std::map<ID,T*>& objects);

		Hardware::HardwareParams* CreateAndAddControl();

		template<class ID, class T>
		bool CheckObjectName(std::map<ID,T*>& objects, const std::string& name)
		{
			for (auto& object : objects)
			{
				if (object.second->GetName().compare(name) == 0)
				{
					return false;
				}
			}
			return true;
		}

		inline bool CheckIfNumber(const char& c)
		{
			return c >= '0' && c <= '9';
		}

		inline bool CheckIfThreeNumbers(const std::string& s)
		{
			const size_t sSize = s.size();
			return sSize >= 3
				&& CheckIfNumber(s.at(sSize - 1))
				&& CheckIfNumber(s.at(sSize - 2))
				&& CheckIfNumber(s.at(sSize - 3));
		}

		template<class ID, class T>
		std::string CheckObjectName(std::map<ID,T*>& objects, std::mutex& mutex, const ID objectID, const std::string& name)
		{
			std::lock_guard<std::mutex> Guard(mutex);
			if (objects.count(objectID) == 1)
			{
				const T* o = objects.at(objectID);
				const std::string& oldName = o->GetName();
				if (oldName.compare(name) == 0)
				{
					return name;
				}
			}
			if (CheckObjectName(objects, name))
			{
				return name;
			}
			unsigned int counter = 0;

			const std::string baseName = CheckIfThreeNumbers(name) ? name.substr(0, name.size() - 3) : name;

			while (true)
			{
				++counter;
				std::stringstream ss;
				ss << baseName << std::setw(3) << std::setfill('0') << counter;
				std::string newName = ss.str();
				if (CheckObjectName(objects, newName))
				{
					return newName;
				}
			}
		}

		bool LocoIntoTrack(Logger::Logger *logger,
			DataModel::Loco* loco,
			const ObjectType objectType,
			DataModel::Track* track);

		void InitLocos();
		void InitLocosWorker();
		void RequestInitLocos();

		static inline void InitLocosStatic(Manager* manager)
		{
			Utils::Utils::SetThreadName("InitLocos");
			manager->InitLocosWorker();
		}

		void ProgramCheckBooster(const ProgramMode mode);

		bool ObjectIsPartOfRoute(const DataModel::ObjectIdentifier& identifier,
			const DataModel::Object* object,
			std::string& result);

		bool IsUsedByTimetable(const DataModel::ObjectIdentifier& identifier,
			std::string& result) const;

		Logger::Logger* logger;
		volatile BoosterState boosterState;

		// FIXME: check usage of all mutexes

		// controls (Webserver & hardwareHandler. So each hardware is also added here).
		std::map<ControlID,ControlInterface*> controls;
		mutable std::mutex controlMutex;

		// hardware (virt, CS2, ...)
		std::map<ControlID,Hardware::HardwareParams*> hardwareParams;
		mutable std::mutex hardwareMutex;

		// loco
		std::map<LocoID,DataModel::Loco*> locos;
		mutable std::mutex locoMutex;
		Address lastMfxSid;

		// multiple unit
		std::map<LocoID,DataModel::MultipleUnit*> multipleUnits;
		mutable std::mutex multipleUnitMutex;

		// accessory
		std::map<AccessoryID,DataModel::Accessory*> accessories;
		mutable std::mutex accessoryMutex;

		// feedback
		std::map<FeedbackID,DataModel::Feedback*> feedbacks;
		mutable std::mutex feedbackMutex;

		// track
		std::map<TrackID,DataModel::Track*> tracks;
		mutable std::mutex trackMutex;

		// switch
		std::map<SwitchID,DataModel::Switch*> switches;
		mutable std::mutex switchMutex;

		// route
		std::map<RouteID,DataModel::Route*> routes;
		mutable std::mutex routeMutex;

		// layer
		std::map<LayerID,DataModel::Layer*> layers;
		mutable std::mutex layerMutex;

		// signal
		std::map<SignalID,DataModel::Signal*> signals;
		mutable std::mutex signalMutex;

		// cluster
		std::map<SignalID,DataModel::Cluster*> clusters;
		mutable std::mutex clusterMutex;

		// text
		std::map<TextID,DataModel::Text*> texts;
		mutable std::mutex textMutex;

		// counter
		std::map<CounterID,DataModel::Counter*> counters;
		mutable std::mutex counterMutex;

		// turntable
		std::map<TurntableID,DataModel::Turntable*> turntables;
		mutable std::mutex turntableMutex;

		// macro
		std::map<MacroID,DataModel::Macro*> macros;
		mutable std::mutex macroMutex;

		// journey
		std::map<JourneyID,DataModel::Journey*> journeys;
		mutable std::mutex journeyMutex;

		// timetable
		std::map<TimetableID,DataModel::Timetable*> timetables;
		mutable std::mutex timetableMutex;
		DataModel::TimetableRunner* timetableRunner;

		// wagon
		std::map<WagonID,DataModel::Wagon*> wagons;
		mutable std::mutex wagonMutex;

		// driving profile
		std::map<ProfileID,DataModel::Profile*> profiles;
		mutable std::mutex profileMutex;

		// sound
		mutable std::mutex soundMutex;
		std::string soundDevice;
		std::string soundDirectory;

		// storage
		Storage::StorageHandler* storage;

		std::string defaultClientUrl;
		StartupInitLocos startupInitLocos;
		DataModel::AccessoryPulseDuration defaultAccessoryDuration;
		bool executeAccessory;
		bool autoAddFeedback;
		bool stopOnFeedbackInFreeTrack;
		DataModel::SelectRouteApproach selectRouteApproach;
		DataModel::Loco::NrOfTracksToReserve nrOfTracksToReserve;

		volatile bool run;
		// debounceRun and controlCheckerRun are protected by workerMutex,
		// workerCondition wakes up the workers immediately on shutdown
		bool debounceRun;
		std::thread debounceThread;
		bool controlCheckerRun;
		std::thread controlCheckerThread;
		std::mutex workerMutex;
		std::condition_variable workerCondition;
		// held by DebounceWorker during a whole debounce pass and by FeedbackDelete before deleting a feedback,
		// so that a feedback is never deleted while it is being debounced.
		// Lock order: feedbackDebounceMutex before feedbackMutex
		std::mutex feedbackDebounceMutex;

		volatile bool initLocosDone;
		bool initLocosRun;
		bool initLocosRequested;
		std::mutex initLocosMutex;
		std::condition_variable initLocosCondition;
		std::thread initLocosThread;

		bool serverEnabled;

		const std::string unknownControl;
		const std::string unknownLoco;
		const std::string unknownMultipleUnit;
		const std::string unknownAccessory;
		const std::string unknownFeedback;
		const std::string unknownTrack;
		const std::string unknownSwitch;
		const std::string unknownRoute;
		const std::string unknownSignal;
};
