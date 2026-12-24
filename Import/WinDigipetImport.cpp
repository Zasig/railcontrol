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
#include <cctype>
#include <cstdlib>
#include <limits>
#include <map>
#include <set>

#include "DataModel/Feedback.h"
#include "DataModel/Journey.h"
#include "DataModel/LocoConfig.h"
#include "DataModel/Macro.h"
#include "DataModel/Profile.h"
#include "DataModel/Relation.h"
#include "DataModel/Turntable.h"
#include "Import/JetDatabase.h"
#include "Import/WinDigipetImport.h"
#include "Import/ZipArchive.h"
#include "Manager.h"
#include "Utils/Image.h"

using std::map;
using std::set;
using std::string;
using std::to_string;
using std::vector;

namespace Import
{
	namespace
	{
		// Field numbers of a symbol entry in GPLAN.DAT (fields separated by '|')
		const size_t FieldSubSymbol = 0;
		const size_t FieldSymbolGroup = 1;
		const size_t FieldX = 2;
		const size_t FieldY = 3;
		const size_t FieldSymbol = 4;
		const size_t FieldType = 5;
		const size_t FieldAddress1 = 11;
		const size_t FieldAddress2 = 12;
		const size_t FieldContact = 21;
		const size_t FieldName = 31;
		const size_t FieldStates = 62;
		const size_t MinimumFields = 63;

		const int SymbolGroupSignal = 1;
		const int SymbolGroupTrackDecorationFirst = 14;
		const int SymbolGroupTrackDecorationLast = 16;

		// track symbols with fixed geometry
		const int SymbolStraightHorizontal = 68;
		const int SymbolStraightVertical = 69;
		const int SymbolTurnWestNorth = 72;
		const int SymbolTurnWestSouth = 73;
		const int SymbolTurnNorthEast = 74;
		const int SymbolTurnEastSouth = 75;

		int ToInt(const string& value)
		{
			return atoi(value.c_str());
		}

		// "<new item> = <existing item> (<address>)" for each item of after with an address that an item of before already uses,
		// the items of before keep their names, so the new items are those with a name that before does not contain
		template<typename Key>
		string AddressConflicts(const vector<std::pair<Key,string>>& before, const vector<std::pair<Key,string>>& after,
			string (*addressText)(const Key&))
		{
			set<string> namesBefore;
			map<Key,string> usedBy;
			for (auto& item : before)
			{
				namesBefore.insert(item.second);
				usedBy.insert(item);
			}
			string text;
			for (auto& item : after)
			{
				if (namesBefore.count(item.second))
				{
					continue;
				}
				auto used = usedBy.find(item.first);
				if (used != usedBy.end())
				{
					text += (text.empty() ? "" : ", ") + item.second + " = " + used->second + " (" + addressText(item.first) + ")";
				}
			}
			return text;
		}

		// adds the names (keys) of a map "name -> item" of the manager
		template<typename Map>
		void AddNames(const Map& items, set<string>& names)
		{
			for (auto& item : items)
			{
				names.insert(item.first);
			}
		}

		string AccessoryAddressText(const Address& address)
		{
			return "address " + to_string(address);
		}

		string FeedbackAddressText(const std::pair<FeedbackBus,FeedbackPin>& address)
		{
			// contacts 1001-2000 are the contacts 1-1000 of bus 1 and so on
			return "contact " + to_string(address.first * 1000 + address.second);
		}

		string Trim(const string& in)
		{
			const size_t start = in.find_first_not_of(" \t\r\n");
			if (start == string::npos)
			{
				return string();
			}
			const size_t end = in.find_last_not_of(" \t\r\n");
			return in.substr(start, end - start + 1);
		}

		string ToLower(const string& in)
		{
			string out(in);
			for (auto& c : out)
			{
				if (c >= 'A' && c <= 'Z')
				{
					c = static_cast<char>(c - 'A' + 'a');
				}
			}
			return out;
		}

		vector<string> Split(const string& in, const char separator)
		{
			vector<string> out;
			size_t start = 0;
			while (true)
			{
				const size_t pos = in.find(separator, start);
				if (pos == string::npos)
				{
					out.push_back(in.substr(start));
					return out;
				}
				out.push_back(in.substr(start, pos - start));
				start = pos + 1;
			}
		}

		// Win-Digipet writes the name of a traction with and without spaces ("RE3TW", "RE3 TW")
		string TractionKey(const string& name)
		{
			string key = ToLower(name);
			key.erase(std::remove(key.begin(), key.end(), ' '), key.end());
			return key;
		}

		bool Contains(const string& haystack, const char* needle)
		{
			return haystack.find(needle) != string::npos;
		}

		DataModel::LocoFunctionIcon IconFromName(const string& name)
		{
			using namespace DataModel;
			const string n = ToLower(name);
			if (Contains(n, "rangierlicht")) return LocoFunctionIconShuntingLight;
			if (Contains(n, "rangier")) return LocoFunctionIconShuntingMode;
			if (Contains(n, "verz") || Contains(n, "abv")) return LocoFunctionIconInertia;
			if (Contains(n, "führerstand") || Contains(n, "fuehrerstand")) return LocoFunctionIconCabLight1;
			if (Contains(n, "innen")) return LocoFunctionIconInteriorLight1;
			if (Contains(n, "fernlicht")) return LocoFunctionIconHeadlightHighBeamForward;
			if (Contains(n, "rücklicht") || Contains(n, "schlusslicht")) return LocoFunctionIconBacklightForward;
			if (Contains(n, "licht") || Contains(n, "beleucht") || Contains(n, "lampe")) return LocoFunctionIconLight;
			if (Contains(n, "rauch") || Contains(n, "dampf")) return LocoFunctionIconSmokeGenerator;
			if (Contains(n, "pfeif") || Contains(n, "pfiff")) return LocoFunctionIconWhistle1;
			if (Contains(n, "horn") || Contains(n, "tyfon") || Contains(n, "typhon")) return LocoFunctionIconHorn1;
			if (Contains(n, "glocke") || Contains(n, "läut")) return LocoFunctionIconBell;
			if (Contains(n, "durchsage") || Contains(n, "ansage")) return LocoFunctionIconStationAnnouncement1;
			if (Contains(n, "kupplung") || Contains(n, "telex") || Contains(n, "entkupp")) return LocoFunctionIconTelex12;
			if (Contains(n, "panto") || Contains(n, "stromabn") || Contains(n, "bügel")) return LocoFunctionIconPanto12;
			if (Contains(n, "lüfter") || Contains(n, "luefter")) return LocoFunctionIconFan;
			if (Contains(n, "kompressor") || Contains(n, "druckluft")) return LocoFunctionIconCompressedAir;
			if (Contains(n, "bremse") || Contains(n, "quietsch")) return LocoFunctionIconBreak1;
			if (Contains(n, "kran")) return LocoFunctionIconCrane;
			if (Contains(n, "haken")) return LocoFunctionIconCraneHook;
			if (Contains(n, "drehen")) return LocoFunctionIconTurn;
			if (Contains(n, "tür")) return LocoFunctionIconOpenDoor;
			if (Contains(n, "kohle") || Contains(n, "schaufel")) return LocoFunctionIconShovelCoal;
			if (Contains(n, "sand")) return LocoFunctionIconSand;
			if (Contains(n, "schienenstoß") || Contains(n, "schienenstoss")) return LocoFunctionIconRailJoint;
			if (Contains(n, "musik")) return LocoFunctionIconMusic1;
			if (Contains(n, "sound") || Contains(n, "geräusch") || Contains(n, "fahrger") || Contains(n, "motor")) return LocoFunctionIconSoundGeneral;
			return LocoFunctionIconNone;
		}

		DataModel::LocoFunctionIcon IconFromSymbol(const int symbol)
		{
			using namespace DataModel;
			switch (symbol)
			{
				case 3: return LocoFunctionIconWhistle1;
				case 11: return LocoFunctionIconLight;
				case 30: return LocoFunctionIconShuntingMode;
				case 31: return LocoFunctionIconInertia;
				case 37: return LocoFunctionIconCabLight1;
				case 42: return LocoFunctionIconStationAnnouncement1;
				case 51: return LocoFunctionIconHorn1;
				case 122: return LocoFunctionIconCrane;
				case 123: return LocoFunctionIconTurn;
				case 125: return LocoFunctionIconCraneHook;
				default: return LocoFunctionIconDefault;
			}
		}
	}

	bool WinDigipetImport::IsDccDecoder(const string& decoder, const string& decoderText, const Address address)
	{
		const string text = ToLower(decoderText);
		if (Contains(text, "dcc"))
		{
			return true;
		}
		if (Contains(text, "mm") || Contains(text, "mfx") || Contains(text, "motorola"))
		{
			return false;
		}
		if (decoder == "7" || decoder == "8" || decoder == "9")
		{
			return true;
		}
		if (decoder == "1" || decoder == "2" || decoder == "3" || decoder == "G")
		{
			return false;
		}
		// unknown decoder code: Motorola only supports addresses up to 255
		return address > 255;
	}

	vector<DataModel::LocoFunctionEntry> WinDigipetImport::ParseFunctions(const string& functions, const bool addLight)
	{
		vector<DataModel::LocoFunctionEntry> out;
		const vector<string> entries = Split(functions, '#');
		bool hasF0 = false;
		for (size_t nr = 0; nr < entries.size() && nr < DataModel::NumberOfLocoFunctions; ++nr)
		{
			// format: symbol/name/type/...
			const vector<string> fields = Split(entries[nr], '/');
			if (fields.size() < 3)
			{
				continue;
			}
			const int symbol = ToInt(fields[0]);
			const string name = Trim(fields[1]);
			if (symbol == 0 && name.empty())
			{
				continue;
			}
			DataModel::LocoFunctionEntry entry;
			entry.nr = static_cast<DataModel::LocoFunctionNr>(nr);
			entry.type = (fields[2] == "2") ? DataModel::LocoFunctionTypeMoment : DataModel::LocoFunctionTypePermanent;
			entry.icon = IconFromName(name);
			if (entry.icon == DataModel::LocoFunctionIconNone)
			{
				entry.icon = IconFromSymbol(symbol);
			}
			out.push_back(entry);
			hasF0 |= (nr == 0);
		}
		if (addLight && !hasF0)
		{
			DataModel::LocoFunctionEntry entry;
			entry.nr = 0;
			entry.type = DataModel::LocoFunctionTypePermanent;
			entry.icon = DataModel::LocoFunctionIconLight;
			out.insert(out.begin(), entry);
		}
		return out;
	}

	Protocol WinDigipetImport::ChooseLocoProtocol(const ControlID controlId, const bool dcc) const
	{
		set<Protocol> available;
		for (auto& protocol : manager.LocoProtocolsOfControl(controlId))
		{
			available.insert(protocol.second);
		}
		const vector<Protocol> dccPreference = { ProtocolDCC128, ProtocolDCC28, ProtocolDCC, ProtocolDCC14 };
		const vector<Protocol> mmPreference = { ProtocolMM2, ProtocolMM, ProtocolMM1, ProtocolMM15 };
		for (auto protocol : dcc ? dccPreference : mmPreference)
		{
			if (available.count(protocol))
			{
				return protocol;
			}
		}
		return available.empty() ? ProtocolNone : *available.begin();
	}

	Protocol WinDigipetImport::ChooseAccessoryProtocol(const ControlID controlId) const
	{
		set<Protocol> available;
		for (auto& protocol : manager.AccessoryProtocolsOfControl(controlId))
		{
			available.insert(protocol.second);
		}
		for (auto protocol : { ProtocolMM, ProtocolMM2, ProtocolDCC, ProtocolServer })
		{
			if (available.count(protocol))
			{
				return protocol;
			}
		}
		return available.empty() ? ProtocolNone : *available.begin();
	}

	bool WinDigipetImport::Import(const string& zipData, const Options& options, Result& result)
	{
		// a second import while one is running (e.g. the OK button clicked several times) would create every item again:
		// the names are not yet in use when it checks them, the manager then renames the items with a number
		std::unique_lock<std::mutex> running(importMutex, std::try_to_lock);
		if (!running.owns_lock())
		{
			result.messages.push_back("Another Win-Digipet import is running, wait until it is finished");
			return false;
		}
		ZipArchive zip;
		string error;
		if (!zip.Open(zipData, error))
		{
			result.messages.push_back(error);
			lastReport = Report(result);
			return false;
		}
		if (!zip.Find("WDIGILOK.MDB") && !zip.Find("GPLAN.DAT"))
		{
			result.messages.push_back("No Win-Digipet project found in ZIP archive (WDIGILOK.MDB and GPLAN.DAT missing)");
			lastReport = Report(result);
			return false;
		}
		const std::map<ControlID,string> locoControls = manager.ControlListNames(Hardware::CapabilityLoco);
		const std::map<ControlID,string> accessoryControls = manager.ControlListNames(Hardware::CapabilityAccessory);
		if (locoControls.count(options.controlId) == 0 && accessoryControls.count(options.controlId) == 0)
		{
			result.messages.push_back("Control " + std::to_string(options.controlId) + " does not exist");
			lastReport = Report(result);
			return false;
		}
		layer = options.layer;
		if (!manager.GetLayer(layer))
		{
			result.messages.push_back("Layer " + std::to_string(layer) + " does not exist");
			lastReport = Report(result);
			return false;
		}
		// "SBF" becomes "SBF ", a prefix that already ends with a separator is used as it is
		prefix = Trim(options.namePrefix);
		autoPrefix = false;
		namesBefore.clear();
		bool otherLayersUsed = false;
		bool targetLayerUsed = false;
		for (auto& track : manager.TrackListIdByName())
		{
			const DataModel::Track* existingTrack = manager.GetTrack(track.second);
			if (!existingTrack)
			{
				continue;
			}
			(existingTrack->GetPosZ() == layer ? targetLayerUsed : otherLayersUsed) = true;
		}
		if (prefix.empty() && otherLayersUsed && !targetLayerUsed)
		{
			// a second project on an empty layer without prefix: its tracks ("Track 70/12"), feedbacks and routes would have
			// the names of those of the first project and would not be created, the name of the project folder becomes the prefix.
			// A project imported again onto its own layer keeps its names, the existing items are skipped.
			string projectName;
			for (auto& zipEntry : zip.GetEntries())
			{
				const string lowerName = ToLower(zipEntry.name);
				const string planFile = "gplan.dat";
				if (lowerName.size() < planFile.size() || lowerName.compare(lowerName.size() - planFile.size(), planFile.size(), planFile) != 0)
				{
					continue;
				}
				string folder = zipEntry.name.substr(0, zipEntry.name.size() - planFile.size());
				while (!folder.empty() && (folder.back() == '/' || folder.back() == '\\'))
				{
					folder.pop_back();
				}
				const size_t separator = folder.find_last_of("/\\");
				projectName = Trim(separator == string::npos ? folder : folder.substr(separator + 1));
				break;
			}
			if (!projectName.empty())
			{
				prefix = projectName;
				autoPrefix = true;
				result.checks.push_back("The layout already has tracks on other layers and no name prefix was given: items whose Win-Digipet name"
					" is already used (e.g. \"Track 70/12\") get the prefix \"" + projectName + "\", all others keep their names");
			}
		}
		if (!prefix.empty() && string(" -_:/.").find(prefix.back()) == string::npos)
		{
			prefix += " ";
		}
		if (autoPrefix)
		{
			// names of all items before the import, the prefix is only needed for these
			AddNames(manager.LocoIdsByName(), namesBefore);
			AddNames(manager.AccessoryConfigByName(), namesBefore);
			AddNames(manager.FeedbackConfigByName(), namesBefore);
			AddNames(manager.TrackListIdByName(), namesBefore);
			AddNames(manager.SwitchConfigByName(), namesBefore);
			AddNames(manager.RouteListByName(), namesBefore);
			AddNames(manager.LayerListByName(), namesBefore);
			AddNames(manager.SignalConfigByName(), namesBefore);
			AddNames(manager.TurntableListByName(), namesBefore);
			AddNames(manager.MacroListByName(), namesBefore);
			AddNames(manager.JourneyListByName(), namesBefore);
			AddNames(manager.TimetableListByName(), namesBefore);
			AddNames(manager.ProfileListByName(), namesBefore);
		}
		accessoryProtocol = ChooseAccessoryProtocol(options.controlId);
		AccessoryAddresses accessoriesBefore;
		FeedbackAddresses feedbacksBefore;
		CollectAddresses(options.controlId, accessoriesBefore, feedbacksBefore);
		CollectSharedItems(options);
		LoadMatrixTexts(zip, result);
		if (options.tracks || options.routes)
		{
			LoadBlocks(zip, result);
			LoadJumps(zip, result);
		}
		LoadLissyReports(zip, result);
		if (options.locos)
		{
			ImportLocos(zip, options, result);
			ImportTractions(zip, result);
		}
		if (options.accessories || options.feedbacks || options.tracks || options.routes)
		{
			ImportPlan(zip, options, result);
		}
		ImportMacros(zip, result);
		if (options.routes)
		{
			ImportProfiles(result);
		}
		ReportSharedItems(result);
		CheckAddressConflicts(options.controlId, accessoriesBefore, feedbacksBefore, result);
		existingItems.clear();
		existingFeedbacks.clear();
		sharedItems.clear();
		sharedItemNames.clear();
		sharedContacts.clear();
		sharedContactTracks.clear();
		jumps.clear();
		blocks.clear();
		lissyReports.clear();
		namesBefore.clear();
		wdpProfiles.clear();
		routeStartContacts.clear();
		tractionNames.clear();
		journeyNames.clear();
		importedRoutes.clear();
		locoNamesById.clear();
		locoNamesByAddress.clear();
		lastReport = Report(result);
		return true;
	}

	void WinDigipetImport::ImportLocos(const ZipArchive& zip, const Options& options, Result& result)
	{
		string data;
		string error;
		if (!zip.Extract("WDIGILOK.MDB", data, error))
		{
			result.messages.push_back(error);
			return;
		}
		JetDatabase database;
		JetTable table;
		if (!database.Open(data, error) || !database.ReadTable("LokStamm", table, error))
		{
			result.messages.push_back("WDIGILOK.MDB: " + error);
			return;
		}
		set<string> usedNames;
		set<string> usedWagonNames;
		string unknownPropulsion;
		string locoPropulsions;
		string wagons;
		const unsigned int locosBefore = result.locosCreated;
		// the pictures of the vehicles are the files of the directory Lokbilder
		unsigned int locoImages = 0;
		unsigned int wagonImages = 0;
		bool imagesScaled = true;
		const auto vehicleImage = [&](const size_t row, const string& name) -> string
		{
			const string path = Trim(table.Get(row, "BildDatei"));
			const size_t directoryEnd = path.find_last_of("\\/");
			const string fileName = directoryEnd == string::npos ? path : path.substr(directoryEnd + 1);
			string image;
			if (fileName.empty())
			{
				return image;
			}
			string imageError;
			if (!zip.Extract(fileName, image, imageError))
			{
				result.messages.push_back("Picture of " + name + " skipped: " + imageError);
				return string();
			}
			return image;
		};
		const auto scaleImage = [&](const string& image, const unsigned int width, const unsigned int height) -> string
		{
			bool scaled = true;
			const string out = Utils::Image::Scale(image, width, height, scaled);
			imagesScaled = imagesScaled && scaled;
			return out;
		};
		for (size_t row = 0; row < table.rows.size(); ++row)
		{
			const string description = Trim(table.Get(row, "Beschreibung"));
			const string series = Trim(table.Get(row, "Baureihe"));
			const int address = table.GetInt(row, "Digitalnummer");
			string name = series.empty() ? description : series;
			if (name.empty())
			{
				name = "WDP " + table.Get(row, "ID");
			}
			const Length length = VehicleLength(table.Get(row, "R2"));
			if (address <= 0 || address > 0xFFFF)
			{
				// a vehicle without decoder is a wagon, the train type is the second column of the vehicle matrix
				const unsigned int trainTypeMask = ParseLokTyp(table.Get(row, "LokTyp"))[1];
				TrainType trainType = TrainTypeUnknown;
				string trainTypeText;
				for (unsigned int entry = 0; entry < MatrixEntries; ++entry)
				{
					if ((trainTypeMask & (1u << entry)) == 0)
					{
						continue;
					}
					trainTypeText = matrixTexts[MatrixEntries + entry];
					trainType = MatrixTrainType(trainTypeText);
					break;
				}
				if (trainType == TrainTypeUnknown)
				{
					trainType = LocoTrainType(description);
					trainTypeText = "description \"" + description + "\"";
				}
				string wagonName = name;
				if (usedWagonNames.count(wagonName))
				{
					wagonName += " (" + table.Get(row, "ID") + ")";
				}
				usedWagonNames.insert(wagonName);
				const map<string,DataModel::Wagon*> existingWagons = manager.WagonListByName();
				auto existingWagon = existingWagons.find(wagonName);
				if (existingWagon != existingWagons.end())
				{
					wagonIdsById[table.GetInt(row, "ID")] = existingWagon->second->GetID();
					result.messages.push_back("Wagon " + wagonName + " skipped: already exists");
					++result.skipped;
					continue;
				}
				WagonID wagonID = WagonNone;
				string saveResult;
				const string image = scaleImage(vehicleImage(row, wagonName), Utils::Image::VehicleWidth, Utils::Image::VehicleHeight);
				if (!manager.WagonSave(wagonID, wagonName, length, trainType, image, saveResult))
				{
					result.messages.push_back("Wagon " + wagonName + ": " + saveResult);
					++result.skipped;
					continue;
				}
				wagonIdsById[table.GetInt(row, "ID")] = wagonID;
				wagons += (wagons.empty() ? "" : ", ") + wagonName + " (" + to_string(length) + " cm, " + trainTypeText + ")";
				++result.wagonsCreated;
				wagonImages += image.empty() ? 0 : 1;
				continue;
			}
			if (usedNames.count(name) && !description.empty() && description != name)
			{
				name += " " + description;
			}
			if (usedNames.count(name))
			{
				name += " (" + table.Get(row, "ID") + ")";
			}
			usedNames.insert(name);
			locoNamesById[table.GetInt(row, "ID")] = name;
			locoNamesByAddress[address] = name;
			if (manager.GetLocoByName(name).GetType() != LocoTypeNone)
			{
				result.messages.push_back("Loco " + name + " skipped: already exists");
				++result.skipped;
				continue;
			}
			const bool dcc = IsDccDecoder(table.Get(row, "Decoder"), table.Get(row, "DecoderText"), static_cast<Address>(address));
			DataModel::LocoConfig config(LocoTypeLoco);
			config.SetLocoID(LocoNone);
			config.SetName(name);
			config.SetControlID(options.controlId);
			config.SetProtocol(ChooseLocoProtocol(options.controlId, dcc));
			config.SetAddress(static_cast<Address>(address));
			config.SetServerAddress(AddressNone);
			config.SetMaxSpeed(MaxSpeed);
			config.SetTravelSpeed(DefaultTravelSpeed);
			config.SetReducedSpeed(DefaultReducedSpeed);
			config.SetCreepingSpeed(DefaultCreepingSpeed);
			config.SetFunctionStates(ParseFunctions(table.Get(row, "Sonderfunktionen"), true));
			config.SetLength(length);
			// propulsion from the vehicle type (first column of the vehicle matrix), else from the description
			Propulsion propulsion = PropulsionUnknown;
			string typeText;
			const unsigned int typeMask = ParseLokTyp(table.Get(row, "LokTyp"))[0];
			for (unsigned int entry = 0; entry < MatrixEntries; ++entry)
			{
				if ((typeMask & (1u << entry)) == 0)
				{
					continue;
				}
				typeText = matrixTexts[entry];
				propulsion = MatrixTypePropulsion(typeText);
				break;
			}
			if (propulsion == PropulsionUnknown)
			{
				propulsion = LocoPropulsion(description);
				typeText = "description \"" + description + "\"";
			}
			locoPropulsions += (locoPropulsions.empty() ? "" : ", ") + name + " = " + typeText + ": " + PropulsionText(propulsion);
			config.SetPropulsion(propulsion);
			config.SetTrainType(LocoTrainType(description));
			// Win-Digipet lets every train change its direction of travel, RailControl only push-pull trains
			config.SetPushpull(true);
			if (propulsion == PropulsionUnknown)
			{
				unknownPropulsion += (unknownPropulsion.empty() ? "" : ", ") + name;
			}
			const string image = vehicleImage(row, name);
			config.SetImage(scaleImage(image, Utils::Image::VehicleWidth, Utils::Image::VehicleHeight));
			config.SetCs2Image(scaleImage(image, Utils::Image::Cs2Width, Utils::Image::Cs2Height));
			string saveResult;
			if (!manager.LocoSave(config, saveResult))
			{
				result.messages.push_back("Loco " + name + ": " + saveResult);
				++result.skipped;
				continue;
			}
			++result.locosCreated;
			locoImages += image.empty() ? 0 : 1;
		}
		if (result.locosCreated > locosBefore)
		{
			result.checks.push_back("Locos: the propulsion is taken from the vehicle type of the Win-Digipet vehicle matrix (from the description"
				" if the type is unknown), the train type (passenger or cargo local train) is derived from the description."
				" Routes are only used by locos with a matching propulsion and train type.");
			result.checks.push_back("Locos, propulsion: " + locoPropulsions);
			result.checks.push_back("Locos: all locos are imported as push-pull trains because Win-Digipet routes may change the direction of travel."
				" Clear this for locos that must not reverse with a train.");
		}
		if (locoImages > 0 || wagonImages > 0)
		{
			result.checks.push_back("Pictures: " + to_string(locoImages) + " of locos and " + to_string(wagonImages)
				+ " of wagons imported, a train shows the picture of its first loco"
				+ (imagesScaled ? "" : ". Some pictures could not be scaled: unknown format, or neither ImageMagick nor ffmpeg is installed"));
		}
		if (!unknownPropulsion.empty())
		{
			result.checks.push_back("Locos with unknown propulsion: " + unknownPropulsion);
		}
		if (result.locosCreated > locosBefore || !wagons.empty())
		{
			result.checks.push_back("Locos and wagons: the length is the length of the Win-Digipet vehicle in cm, the length of a train is the sum of its vehicles");
		}
		if (!wagons.empty())
		{
			result.checks.push_back("Vehicles without decoder (no digital address) imported as wagons, the train type is taken from the"
				" vehicle matrix (from the description if unknown): " + wagons);
		}
	}

	string WinDigipetImport::lastReport;
	std::mutex WinDigipetImport::importMutex;

	string WinDigipetImport::FeedbackName(const int contact) const
	{
		// a contact that an existing feedback of the control already uses is that feedback
		auto existing = existingFeedbacks.find(contact);
		if (existing != existingFeedbacks.end())
		{
			return existing->second;
		}
		return Named("RM " + to_string(contact));
	}

	void WinDigipetImport::CollectSharedItems(const Options& options)
	{
		existingItems.clear();
		existingFeedbacks.clear();
		sharedItems.clear();
		sharedItemNames.clear();
		sharedContacts.clear();
		sharedContactTracks.clear();
		if (!options.shareExisting)
		{
			return;
		}
		const ObjectType types[] = { ObjectTypeSwitch, ObjectTypeSignal, ObjectTypeAccessory };
		const map<string,DataModel::AccessoryConfig> lists[] = { manager.SwitchConfigByName(), manager.SignalConfigByName(), manager.AccessoryConfigByName() };
		for (size_t type = 0; type < 3; ++type)
		{
			for (auto& item : lists[type])
			{
				if (item.second.GetControlId() == options.controlId)
				{
					// several items with one address: the first one by name is used
					existingItems.insert(std::make_pair(std::make_pair(types[type], item.second.GetAddress()), item.first));
				}
			}
		}
		for (auto& feedback : manager.FeedbackConfigByName())
		{
			if (feedback.second.GetControlId() == options.controlId)
			{
				// contacts 1001-2000 are the contacts 1-1000 of bus 1 and so on
				const int contact = static_cast<int>(feedback.second.GetBus()) * 1000 + static_cast<int>(feedback.second.GetPin());
				existingFeedbacks.insert(std::make_pair(contact, feedback.first));
			}
		}
	}

	string WinDigipetImport::SharedItem(const ObjectType type, const Address address, const string& name, const PlanEntry& entry)
	{
		auto existing = existingItems.find(std::make_pair(type, address));
		if (existing == existingItems.end())
		{
			return "";
		}
		string& cells = sharedItems[name + " = " + existing->second + " (address " + to_string(address) + ")"];
		cells += (cells.empty() ? "" : ", ") + to_string(entry.x) + "/" + to_string(entry.y);
		sharedItemNames.insert(existing->second);
		return existing->second;
	}

	void WinDigipetImport::LinkSharedFeedbackTracks()
	{
		const map<string,DataModel::Feedback*> feedbacks = manager.FeedbackListByName();
		for (auto& track : plannedTracks)
		{
			if (track.contact <= 0 || sharedContactTracks.count(track.contact))
			{
				continue;
			}
			auto name = existingFeedbacks.find(track.contact);
			if (name == existingFeedbacks.end())
			{
				continue;
			}
			sharedContacts.insert(track.contact);
			auto feedback = feedbacks.find(name->second);
			if (feedback == feedbacks.end() || feedback->second->GetTrack() == nullptr)
			{
				// the feedback is not linked to a track yet: the track of this project gets it
				continue;
			}
			// the existing track is the block of the contact: it reports the occupation, the routes of this project reserve it
			// and the tracks of this project drawn with the contact are locked with it
			sharedContactTracks[track.contact] = feedback->second->GetTrack()->GetName();
			feedbackTracks[track.contact] = feedback->second->GetTrack()->GetName();
		}
	}

	void WinDigipetImport::ReportSharedItems(Result& result) const
	{
		if (!sharedItems.empty())
		{
			string text;
			for (auto& item : sharedItems)
			{
				text += (text.empty() ? "" : "; ") + item.first + " at " + item.second;
			}
			result.checks.push_back("Switches, signals and accessories with an address that an existing item of the control already uses are that item"
				" and were not created again (e.g. the transition area that two projects of the layout both show), their cells stay empty"
				" on this layer: " + text + ". The routes of this project switch the existing items. If they are different decoders,"
				" import again without sharing existing items and correct the addresses.");
		}
		if (!sharedContacts.empty())
		{
			string text;
			for (int contact : sharedContacts)
			{
				auto feedback = existingFeedbacks.find(contact);
				text += (text.empty() ? "" : "; ") + string("RM ") + to_string(contact) + " = " + feedback->second;
				auto track = sharedContactTracks.find(contact);
				if (track != sharedContactTracks.end())
				{
					text += " (block " + track->second + ")";
				}
			}
			result.checks.push_back("Contacts that an existing feedback of the control already uses are that feedback: " + text
				+ ". Routes of this project that start or end at such a contact use the existing block, so that routes of both projects"
				" reserve the same block; the direction in the block is taken from the track plan of this project, check it.");
		}
	}

	void WinDigipetImport::CollectAddresses(const ControlID controlId, AccessoryAddresses& accessories, FeedbackAddresses& feedbacks) const
	{
		accessories.clear();
		feedbacks.clear();
		for (auto list : { manager.SwitchConfigByName(), manager.SignalConfigByName(), manager.AccessoryConfigByName() })
		{
			for (auto& item : list)
			{
				if (item.second.GetControlId() == controlId)
				{
					accessories.push_back(std::make_pair(item.second.GetAddress(), item.first));
				}
			}
		}
		for (auto& turntable : manager.TurntableListByName())
		{
			if (turntable.second->GetControlID() == controlId)
			{
				accessories.push_back(std::make_pair(turntable.second->GetAddress(), turntable.first));
			}
		}
		for (auto& feedback : manager.FeedbackConfigByName())
		{
			if (feedback.second.GetControlId() == controlId)
			{
				feedbacks.push_back(std::make_pair(std::make_pair(feedback.second.GetBus(), feedback.second.GetPin()), feedback.first));
			}
		}
	}

	void WinDigipetImport::CheckAddressConflicts(const ControlID controlId, const AccessoryAddresses& accessoriesBefore,
		const FeedbackAddresses& feedbacksBefore, Result& result) const
	{
		AccessoryAddresses accessoriesAfter;
		FeedbackAddresses feedbacksAfter;
		CollectAddresses(controlId, accessoriesAfter, feedbacksAfter);
		const string accessoryConflicts = AddressConflicts<Address>(accessoriesBefore, accessoriesAfter, AccessoryAddressText);
		if (!accessoryConflicts.empty())
		{
			result.checks.push_back("Imported switches, signals, accessories or turntables with an address that an existing item of the control already uses: "
				+ accessoryConflicts + ". Correct the address if the items are different decoders.");
		}
		const string feedbackConflicts = AddressConflicts<std::pair<FeedbackBus,FeedbackPin>>(feedbacksBefore, feedbacksAfter, FeedbackAddressText);
		if (!feedbackConflicts.empty())
		{
			result.checks.push_back("Imported feedbacks with a contact that an existing feedback of the control already uses: "
				+ feedbackConflicts + ". Correct the contact if the feedbacks are different.");
		}
	}

	string WinDigipetImport::Report(const Result& result)
	{
		string report = "Win-Digipet import report\n\nCreated: "
			+ to_string(result.locosCreated) + " locos, "
			+ to_string(result.multipleUnitsCreated) + " multiple units and trains, "
			+ to_string(result.wagonsCreated) + " wagons, "
			+ to_string(result.switchesCreated) + " switches, "
			+ to_string(result.signalsCreated) + " signals, "
			+ to_string(result.accessoriesCreated) + " accessories, "
			+ to_string(result.feedbacksCreated) + " feedbacks, "
			+ to_string(result.tracksCreated) + " tracks, "
			+ to_string(result.routesCreated) + " routes, "
			+ to_string(result.turntablesCreated) + " turntables, "
			+ to_string(result.journeysCreated) + " journeys, "
			+ to_string(result.macrosCreated) + " macros, "
			+ to_string(result.timetablesCreated) + " timetables, "
			+ to_string(result.profilesCreated) + " driving profiles; "
			+ to_string(result.skipped) + " skipped\n";
		report += "\nPlease check (" + to_string(result.checks.size()) + "):\n";
		for (auto& check : result.checks)
		{
			report += "- " + check + "\n";
		}
		report += "\nNot imported and errors (" + to_string(result.messages.size()) + "):\n";
		for (auto& message : result.messages)
		{
			report += "- " + message + "\n";
		}
		return report;
	}

	Propulsion WinDigipetImport::LocoPropulsion(const string& description)
	{
		string text = description;
		std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
		if (text.find("diesel") != string::npos)
		{
			return PropulsionDiesel;
		}
		if (text.find("dampf") != string::npos || text.find("tender") != string::npos)
		{
			return PropulsionSteam;
		}
		if (text.find("akku") != string::npos)
		{
			return PropulsionAccu;
		}
		if (text.find("elektro") != string::npos || text.find("e-lok") != string::npos || text.find("ellok") != string::npos)
		{
			return PropulsionElectric;
		}
		return PropulsionUnknown;
	}

	vector<string> WinDigipetImport::DefaultMatrixTexts()
	{
		// texts of a new Win-Digipet 2021 project
		return {
			"Schlepptender", "Tender-Dampf", "E-Lok", "Diesellok", "Dampf-Triebw.", "Diesel-Triebw.", "Elektro-Triebw.",
			"Dampf-Rangier.", "Diesel-Rangier.", "Auto",
			"IC/ICE", "IC Wendezug", "Interregio", "IR Wendezug", "Regionalbahn", "RB Wendezug", "S-Bahn", "Güter", "Zubringer", "Bauzug",
			"Einzelfahrzeug", "Extrem kurz", "Sehr kurz", "Kurz", "Mittel", "Halblang", "Lang", "Sehr lang", "Extrem lang", "Mega lang",
			"Epoche I", "Epoche II", "Epoche III", "Epoche IV", "Epoche V", "Epoche VI", "??", "??", "??", "??"
		};
	}

	Propulsion WinDigipetImport::MatrixTypePropulsion(const string& text)
	{
		const string trimmed = Trim(text);
		if (trimmed.empty() || trimmed == "??")
		{
			return PropulsionUnknown;
		}
		const Propulsion propulsion = LocoPropulsion(trimmed);
		return propulsion == PropulsionUnknown ? PropulsionOther : propulsion;
	}

	TrainType WinDigipetImport::MatrixTrainType(const string& text)
	{
		string trimmed = Trim(text);
		std::transform(trimmed.begin(), trimmed.end(), trimmed.begin(), [](unsigned char c) { return std::tolower(c); });
		if (trimmed.empty() || trimmed == "??")
		{
			return TrainTypeUnknown;
		}
		if (trimmed.find("güter") != string::npos || trimmed.find("gueter") != string::npos)
		{
			return TrainTypeCargoLocal;
		}
		if (trimmed.find("bau") != string::npos)
		{
			return TrainTypeConstruction;
		}
		if (trimmed.find("ice") != string::npos || trimmed.compare(0, 2, "ic") == 0)
		{
			return TrainTypeNationalLongDistance;
		}
		if (trimmed.find("interregio") != string::npos || trimmed.compare(0, 2, "ir") == 0)
		{
			return TrainTypeLongDistanceFastLocal;
		}
		if (trimmed.find("s-bahn") != string::npos)
		{
			return TrainTypeSuburban;
		}
		// Regionalbahn, RB Wendezug, Zubringer and user defined texts
		return TrainTypeLocal;
	}

	Length WinDigipetImport::VehicleLength(const string& r2)
	{
		const vector<string> fields = Split(r2, '#');
		if (fields.size() < 14)
		{
			return 0;
		}
		string text = Trim(fields[13]);
		std::replace(text.begin(), text.end(), ',', '.');
		char* end = nullptr;
		const double length = std::strtod(text.c_str(), &end);
		if (end == text.c_str() || length <= 0 || length > 100000)
		{
			return 0;
		}
		return static_cast<Length>(length + 0.5);
	}

	vector<unsigned int> WinDigipetImport::ParseLokTyp(const string& lokTyp)
	{
		vector<unsigned int> masks(MatrixColumns, 0);
		const string text = Trim(lokTyp);
		for (unsigned int column = 0; column < MatrixColumns && (column + 1) * 4 <= text.size(); ++column)
		{
			masks[column] = static_cast<unsigned int>(ToInt(text.substr(column * 4, 4)));
		}
		return masks;
	}

	string WinDigipetImport::PropulsionText(const Propulsion propulsion)
	{
		static const vector<std::pair<Propulsion,string>> names =
		{
			{ PropulsionSteam, "steam" }, { PropulsionDiesel, "diesel" }, { PropulsionGas, "gas" }, { PropulsionElectric, "electric" },
			{ PropulsionHydrogen, "hydrogen" }, { PropulsionAccu, "accu" }, { PropulsionOther, "other" }
		};
		string text;
		for (auto& name : names)
		{
			if (propulsion & name.first)
			{
				text += (text.empty() ? "" : "/") + name.second;
			}
		}
		return text.empty() ? "unknown" : text;
	}

	void WinDigipetImport::LoadMatrixTexts(const ZipArchive& zip, Result& result)
	{
		matrixTexts = DefaultMatrixTexts();
		string data;
		string error;
		if (!zip.Find("MatrixTexte.DAT") || !zip.Extract("MatrixTexte.DAT", data, error))
		{
			result.checks.push_back("MatrixTexte.DAT not found, the vehicle types of a new Win-Digipet project are assumed"
				" (Schlepptender, Tender-Dampf, E-Lok, Diesellok, ...)");
			return;
		}
		const string text = JetDatabase::Cp1252ToUtf8(reinterpret_cast<const uint8_t*>(data.data()), data.size());
		vector<string> lines;
		size_t start = 0;
		while (start <= text.size() && lines.size() < MatrixColumns * MatrixEntries)
		{
			size_t end = text.find('\n', start);
			if (end == string::npos)
			{
				end = text.size();
			}
			string line = text.substr(start, end - start);
			if (!line.empty() && line.back() == '\r')
			{
				line.pop_back();
			}
			lines.push_back(Trim(line));
			start = end + 1;
		}
		if (lines.size() < MatrixColumns * MatrixEntries)
		{
			result.checks.push_back("MatrixTexte.DAT has only " + to_string(lines.size()) + " lines, the missing vehicle matrix texts are taken"
				" from a new Win-Digipet project");
		}
		for (size_t i = 0; i < lines.size(); ++i)
		{
			matrixTexts[i] = lines[i];
		}
	}

	void WinDigipetImport::LoadBlocks(const ZipArchive& zip, Result& result)
	{
		// Field numbers of a block, not documented by Win-Digipet, derived from project data:
		// the recorded trains of a block fit into the sum of the lengths of its contacts
		enum BlockField : unsigned char
		{
			BlockContact = 1,
			BlockName = 2,
			BlockMatrix = 6,
			BlockContacts = 14, // "96#0.0;2#0.0;1#0.0" in driving order
			BlockDistance1 = 17,
			BlockLengthCm = 18,
			BlockDistance2 = 19,
			BlockDistance3 = 21,
			BlockDistance4 = 24,
			BlockMaxSpeed = 42,
			BlockMinFields
		};
		blocks.clear();
		string data;
		string error;
		if (!zip.Find("ZNFELDER.DAT") || !zip.Extract("ZNFELDER.DAT", data, error))
		{
			result.checks.push_back("ZNFELDER.DAT not found, the blocks have no names and the routes no maximum train length");
			return;
		}
		const string text = JetDatabase::Cp1252ToUtf8(reinterpret_cast<const uint8_t*>(data.data()), data.size());
		unsigned int unmarkedBlocks = 0;
		for (auto& line : Split(text, '\n'))
		{
			vector<string> fields = Split(line, '|');
			if (fields.empty() || fields[0].empty())
			{
				continue;
			}
			const bool marked = (fields[0][0] == '@');
			int contact = 0;
			bool sizesKnown = true;
			if (marked)
			{
				if (fields.size() < BlockMinFields)
				{
					continue;
				}
				contact = ToInt(fields[BlockContact]);
			}
			else
			{
				// Win-Digipet 2018: no leading marker, the fields start one position earlier ("LE 8|name|1|8|1|matrix|...|8#0.0|...").
				// Field 2 is 1 for a used train number field, field 3 is its contact. The meaning of the length and speed fields
				// is not confirmed for this format (values like 1.0 or 15.0 for station tracks), they are not imported.
				if (fields.size() < static_cast<size_t>(BlockMinFields) - 1 || fields[2] != "1")
				{
					continue;
				}
				contact = ToInt(fields[3]);
				fields.insert(fields.begin(), string());
				sizesKnown = false;
			}
			if (contact <= 0)
			{
				continue;
			}
			if (!marked)
			{
				++unmarkedBlocks;
			}
			Block block;
			block.name = Trim(fields[BlockName]);
			if (block.name.find_first_not_of("0123456789") == string::npos)
			{
				block.name.clear();
			}
			block.length = sizesKnown ? static_cast<Length>(std::max(0, ToInt(fields[BlockLengthCm]))) : 0;
			if (!fields[BlockContacts].empty())
			{
				for (auto& part : Split(fields[BlockContacts], ';'))
				{
					const vector<string> values = Split(part, '#');
					if (values.empty() || ToInt(values[0]) <= 0)
					{
						continue;
					}
					block.contacts.push_back(std::make_pair(ToInt(values[0]),
						static_cast<Length>(sizesKnown && values.size() > 1 ? std::max(0, ToInt(values[1])) : 0)));
				}
			}
			if (fields[BlockMatrix] != "NO")
			{
				block.matrix = Trim(fields[BlockMatrix]);
			}
			block.maxSpeed = sizesKnown ? ToInt(fields[BlockMaxSpeed]) : 0;
			if (sizesKnown && (ToInt(fields[BlockDistance1]) || ToInt(fields[BlockDistance2]) || ToInt(fields[BlockDistance3]) || ToInt(fields[BlockDistance4])))
			{
				block.distances = fields[BlockDistance1] + "/" + fields[BlockDistance2] + "/" + fields[BlockDistance3] + "/" + fields[BlockDistance4];
			}
			blocks[contact] = block;
		}
		if (unmarkedBlocks)
		{
			result.checks.push_back("ZNFELDER.DAT (format of Win-Digipet 2018): names, contacts and vehicle matrix of " + to_string(unmarkedBlocks)
				+ " blocks imported, the block lengths and maximum speeds not (the meaning of these fields is not confirmed): set the maximum train length"
				" of the routes manually if needed");
		}
	}

	void WinDigipetImport::LoadJumps(const ZipArchive& zip, Result& result)
	{
		jumps.clear();
		string data;
		string error;
		if (!zip.Find("JUMP.DAT") || !zip.Extract("JUMP.DAT", data, error))
		{
			return;
		}
		// "x1#y1#side1#x2#y2#side2#..." : the track leaving cell 1 through side 1 continues at cell 2 in the direction side 2
		unsigned int count = 0;
		for (auto& line : Split(data, '\n'))
		{
			const vector<string> fields = Split(Trim(line), '#');
			if (fields.size() < 6)
			{
				continue;
			}
			const unsigned int side = static_cast<unsigned int>(ToInt(fields[2]));
			if (side != SideNorth && side != SideEast && side != SideSouth && side != SideWest)
			{
				continue;
			}
			jumps.insert(std::make_pair(std::make_pair(CellPosition(ToInt(fields[0]), ToInt(fields[1])), side),
				CellPosition(ToInt(fields[3]), ToInt(fields[4]))));
			++count;
		}
		if (count)
		{
			result.checks.push_back("Track plan: " + to_string(count) + " jump connections (JUMP.DAT) are used to find the blocks of the routes,"
				" RailControl does not show them: the track ends at the jump cells");
		}
	}

	Length WinDigipetImport::BlockLength(const Block& block) const
	{
		unsigned int length = 0;
		for (auto& contact : block.contacts)
		{
			auto contactBlock = blocks.find(contact.first);
			const Length contactLength = contact.second ? contact.second : (contactBlock == blocks.end() ? 0 : contactBlock->second.length);
			if (contactLength == 0)
			{
				return 0;
			}
			length += contactLength;
		}
		return static_cast<Length>(length);
	}

	string WinDigipetImport::BlockText(const int contact) const
	{
		auto block = blocks.find(contact);
		return "RM " + to_string(contact) + (block == blocks.end() || block->second.name.empty() ? "" : " " + block->second.name);
	}

	DataModel::Route::Speed WinDigipetImport::SpeedLevel(const int kmh)
	{
		return kmh >= 60 ? DataModel::Route::SpeedTravel : (kmh >= 25 ? DataModel::Route::SpeedReduced : DataModel::Route::SpeedCreeping);
	}

	bool WinDigipetImport::MatrixRestriction(const unsigned int column, unsigned int& mask, unsigned int& allowed, unsigned int& indistinguishable) const
	{
		auto entryType = [this, column](const unsigned int entry)
		{
			const string& text = matrixTexts[column * MatrixEntries + entry];
			return column == 0 ? static_cast<unsigned int>(MatrixTypePropulsion(text)) : static_cast<unsigned int>(MatrixTrainType(text));
		};
		allowed = 0;
		indistinguishable = 0;
		bool restricted = false;
		for (unsigned int entry = 0; entry < MatrixEntries; ++entry)
		{
			if (mask & (1u << entry))
			{
				allowed |= entryType(entry);
			}
		}
		for (unsigned int entry = 0; entry < MatrixEntries; ++entry)
		{
			const unsigned int type = entryType(entry); // 0 for an unused entry
			if (type == 0)
			{
				mask &= ~(1u << entry);
				continue;
			}
			if (mask & (1u << entry))
			{
				continue;
			}
			restricted = true;
			if (type & allowed)
			{
				indistinguishable |= 1u << entry;
			}
		}
		return restricted;
	}

	string WinDigipetImport::MatrixEntryNames(const unsigned int column, const unsigned int mask) const
	{
		string names;
		for (unsigned int entry = 0; entry < MatrixEntries; ++entry)
		{
			if (mask & (1u << entry))
			{
				const string& text = matrixTexts[column * MatrixEntries + entry];
				names += (names.empty() ? "" : ", ") + (text.empty() ? "entry " + to_string(entry + 1) : text);
			}
		}
		return names.empty() ? "none" : names;
	}

	void WinDigipetImport::ParseRouteMatrix(const string& nurLokTyp, RouteData& route, Result& result) const
	{
		route.propulsion = PropulsionAll;
		route.trainType = TrainTypeAll;
		route.matrixNote.clear();
		if (nurLokTyp.empty() || nurLokTyp == "NO")
		{
			return;
		}
		// Assumed layout of the 6 raw bytes (not confirmed by Win-Digipet documentation):
		// bytes 0-1 vehicle type, bytes 2-3 train type (little endian bitmasks, entry n is 2^(n-1)), byte 4 length, byte 5 epoch.
		// Everything allowed is FF FF FF FF 7F 7F.
		const string bytes = JetDatabase::Utf8ToCp1252(nurLokTyp);
		string hex;
		for (unsigned char c : bytes)
		{
			static const char digits[] = "0123456789ABCDEF";
			hex += (hex.empty() ? "" : " ") + string(1, digits[c >> 4]) + digits[c & 0x0F];
		}
		if (bytes.size() < 6)
		{
			result.messages.push_back("Route " + route.name + ": vehicle matrix restriction (NurLokTyp " + hex + ") has an unknown format, not imported");
			return;
		}
		auto byteAt = [&bytes](const size_t index) { return static_cast<unsigned int>(static_cast<unsigned char>(bytes[index])); };
		const unsigned int allEntries = (1u << MatrixEntries) - 1;
		unsigned int typeMask = (byteAt(0) | (byteAt(1) << 8)) & allEntries;
		unsigned int trainMask = (byteAt(2) | (byteAt(3) << 8)) & allEntries;

		// vehicle type -> propulsion of the route
		unsigned int allowed = 0;
		unsigned int indistinguishable = 0;
		if (MatrixRestriction(0, typeMask, allowed, indistinguishable))
		{
			route.propulsion = static_cast<Propulsion>(allowed);
			route.matrixNote = "Route " + route.name + ": only vehicle types " + MatrixEntryNames(0, typeMask)
				+ " (NurLokTyp " + hex + "): allowed propulsion " + PropulsionText(route.propulsion);
			if (indistinguishable)
			{
				unsigned int propulsions = 0;
				for (unsigned int entry = 0; entry < MatrixEntries; ++entry)
				{
					if (indistinguishable & (1u << entry))
					{
						propulsions |= MatrixTypePropulsion(matrixTexts[entry]) & allowed;
					}
				}
				route.matrixNote += "; the forbidden types " + MatrixEntryNames(0, indistinguishable)
					+ " can still use it, RailControl distinguishes only the propulsion (" + PropulsionText(static_cast<Propulsion>(propulsions)) + ")";
			}
			if (allowed == 0)
			{
				route.matrixNote += "; no vehicle type allowed, only locos with unknown propulsion can use it";
			}
		}
		// train type of the route
		if (MatrixRestriction(1, trainMask, allowed, indistinguishable))
		{
			route.trainType = static_cast<TrainType>(allowed);
			route.matrixNote += (route.matrixNote.empty() ? "Route " + route.name + " (NurLokTyp " + hex + "): " : string("; "))
				+ "only train types " + MatrixEntryNames(1, trainMask);
			if (indistinguishable)
			{
				route.matrixNote += "; RailControl can not distinguish the forbidden " + MatrixEntryNames(1, indistinguishable) + " from allowed types";
			}
		}
		if (byteAt(4) != 0x7F || byteAt(5) != 0x7F)
		{
			result.messages.push_back("Route " + route.name + ": vehicle matrix restriction by length or epoch not imported (NurLokTyp " + hex + ")");
		}
	}

	TrainType WinDigipetImport::LocoTrainType(const string& description)
	{
		string text = description;
		std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
		if (text.find("güter") != string::npos || text.find("gueter") != string::npos || text.find("rangier") != string::npos)
		{
			return TrainTypeCargoLocal;
		}
		return TrainTypeLocal;
	}

	bool WinDigipetImport::ParsePlan(const string& data, vector<PlanEntry>& entries, Result& result)
	{
		const string text = JetDatabase::Cp1252ToUtf8(reinterpret_cast<const uint8_t*>(data.data()), data.size());
		size_t start = 0;
		while (start < text.size())
		{
			size_t end = text.find('\n', start);
			if (end == string::npos)
			{
				end = text.size();
			}
			string line = text.substr(start, end - start);
			start = end + 1;
			if (!line.empty() && line.back() == '\r')
			{
				line.pop_back();
			}
			const vector<string> fields = Split(line, '|');
			if (fields.size() < MinimumFields)
			{
				continue;
			}
			PlanEntry entry;
			entry.type = fields[FieldType].empty() ? ' ' : fields[FieldType][0];
			entry.symbolGroup = ToInt(fields[FieldSymbolGroup]);
			entry.symbol = ToInt(fields[FieldSymbol]);
			entry.subSymbol = ToInt(fields[FieldSubSymbol]);
			entry.x = ToInt(fields[FieldX]);
			entry.y = ToInt(fields[FieldY]);
			entry.address1 = ToInt(fields[FieldAddress1]);
			entry.address2 = ToInt(fields[FieldAddress2]);
			entry.contact = ToInt(fields[FieldContact]);
			entry.name = Trim(fields[FieldName]);
			entry.states = static_cast<unsigned int>(Split(Split(fields[FieldStates], '@')[0], '#').size());
			entries.push_back(entry);
		}
		if (entries.empty())
		{
			result.messages.push_back("GPLAN.DAT contains no symbols");
			return false;
		}
		return true;
	}

	void WinDigipetImport::ImportPlan(const ZipArchive& zip, const Options& options, Result& result)
	{
		string data;
		string error;
		if (!zip.Extract("GPLAN.DAT", data, error))
		{
			result.messages.push_back(error);
			return;
		}
		vector<PlanEntry> entries;
		if (!ParsePlan(data, entries, result))
		{
			return;
		}
		CalculateConnections(entries);
		FillTrackGaps(entries);

		if (options.accessories)
		{
			set<string> done; // type + address, items can be shown more than once in the plan
			map<string,string> usedNames; // name -> key
			map<string,vector<ItemReference>> keyItems; // key -> created items
			// the second cell of a double slip switch (k) carries the same addresses as the first cell (K)
			map<string,const PlanEntry*> slipSecondCells;
			for (auto& entry : entries)
			{
				if (entry.type == 'k')
				{
					slipSecondCells[to_string(entry.address1) + "/" + to_string(entry.address2)] = &entry;
				}
			}
			CreateTurntables(entries, options, result);
			for (auto& entry : entries)
			{
				if (entry.address1 <= 0)
				{
					continue;
				}
				string turntableName;
				if (entry.type == 'X' && TurntableName(entry.name, turntableName))
				{
					continue;
				}
				const string key = string(1, entry.type) + to_string(entry.address1) + entry.name;
				if (done.count(key))
				{
					// item drawn more than once: the additional cells of signals become tracks
					auto known = keyItems.find(key);
					if (known != keyItems.end())
					{
						cellItems[CellPosition(entry.x, entry.y)] = known->second;
					}
					const unsigned int line = LineThrough(entry);
					if (IsSignal(entry) || line != SideNone)
					{
						AddTrackFillCell(entry, line);
					}
					continue;
				}
				done.insert(key);
				string name = Named(entry.name.empty() ? (string(1, entry.type) + " " + to_string(entry.address1)) : entry.name);
				// different items with the same name get the address appended
				auto usedName = usedNames.find(name);
				if (usedName != usedNames.end() && usedName->second != key)
				{
					name += " (" + to_string(entry.address1) + ")";
				}
				usedNames[name] = key;
				vector<ItemReference> items;
				switch (entry.type)
				{
					case 'G': // turnout (other symbol set)
					{
						// drawn as turnout, but without a track at the diverging side: a switching item on a straight track
						// (e.g. the power relay of a turntable connection), imported as accessory next to the track
						unsigned int entrySide;
						unsigned int branchSide;
						SwitchSides(entry, entrySide, branchSide);
						const CellPosition branch(entry.x + (branchSide == SideEast ? 1 : (branchSide == SideWest ? -1 : 0)),
							entry.y + (branchSide == SideSouth ? 1 : (branchSide == SideNorth ? -1 : 0)));
						if ((NeighbourSides(branch) & Opposite(branchSide)) == 0)
						{
							const unsigned int line = entrySide | Opposite(entrySide);
							AddTrackFillCell(entry, line);
							const CellPosition position = FreeNeighbour(entry, line);
							items.push_back({ ObjectTypeAccessory, CreateAccessory(entry, name, position, options, result), entry.type, 0, false });
							result.checks.push_back("Turnout " + name + " has no track at its diverging side and was imported as accessory at "
								+ to_string(position.first) + "/" + to_string(position.second) + ", the track runs straight through "
								+ to_string(entry.x) + "/" + to_string(entry.y));
							break;
						}
						items.push_back({ ObjectTypeSwitch, CreateSwitch(entry, name, static_cast<Address>(entry.address1), false, options, result), entry.type, 0, false });
						break;
					}

					case 'W': // turnout
						items.push_back({ ObjectTypeSwitch, CreateSwitch(entry, name, static_cast<Address>(entry.address1), false, options, result), entry.type, 0, false });
						break;

					case 'D': // three way turnout, uses two consecutive addresses
						if (entry.address2 != entry.address1 + 1)
						{
							result.messages.push_back("Three way switch " + name + ": addresses "
								+ to_string(entry.address1) + "/" + to_string(entry.address2) + " not consecutive, check second address");
						}
						items.push_back({ ObjectTypeSwitch, CreateSwitch(entry, name, static_cast<Address>(entry.address1), true, options, result), entry.type, 0, false });
						result.checks.push_back("Three way switch " + name + " (addresses " + to_string(entry.address1) + "/" + to_string(entry.address2)
							+ "): which Win-Digipet position is left and which is right is assumed, check the positions in the routes");
						break;

					case 'K': // double slip switch, two drives
						items.push_back({ ObjectTypeSwitch, CreateSwitch(entry, name + " 1", static_cast<Address>(entry.address1), false, options, result), entry.type, 1, false });
						if (entry.address2 > 0)
						{
							// place the second drive on the second cell if available, otherwise both drives would share a cell
							auto second = slipSecondCells.find(to_string(entry.address1) + "/" + to_string(entry.address2));
							PlanEntry secondEntry = (second != slipSecondCells.end()) ? *second->second : entry;
							if (second == slipSecondCells.end())
							{
								secondEntry.x = entry.x + 1;
							}
							items.push_back({ ObjectTypeSwitch, CreateSwitch(secondEntry, name + " 2", static_cast<Address>(entry.address2), false, options, result), entry.type, 2, false });
						}
						break;

					case 'k': // second half of double slip switch
						break;

					case 'M': // multi aspect signal with two addresses
					{
						const bool multiAspect = (entry.address2 == entry.address1 + 1);
						const string signalName = CreateSignal(entry, name, multiAspect ? DataModel::SignalTypeDeHVMain : DataModel::SignalTypeSimpleRight, options, result);
						items.push_back({ ObjectTypeSignal, signalName, entry.type, 0, multiAspect });
						if (multiAspect)
						{
							result.checks.push_back("Signal " + signalName + " (addresses " + to_string(entry.address1) + "/" + to_string(entry.address2)
								+ "): imported as main signal with Hp0, Hp1 and Hp2, check the aspects");
						}
						else
						{
							result.checks.push_back("Signal " + signalName + ": multi aspect signal without consecutive second address, imported as simple signal");
						}
					}
						break;

					case 'V': // block signal
						items.push_back({ ObjectTypeSignal, CreateSignal(entry, name, DataModel::SignalTypeSimpleRight, options, result), entry.type, 0, false });
						break;

					case 'S': // switchable item: signal or accessory
					case 'P': // sound
					case 'U': // monitoring (e.g. automode active)
					case 'X': // turntable command (e.g. turn by 180 degrees)
					case 'L': // multi state item
					{
						if (entry.type == 'L' && entry.states > 2)
						{
							result.checks.push_back("Item " + name + " has " + to_string(entry.states) + " states and was imported as accessory with two states");
						}
						if (entry.type == 'S' && IsSignal(entry))
						{
							items.push_back({ ObjectTypeSignal, CreateSignal(entry, name, DataModel::SignalTypeSimpleRight, options, result), entry.type, 0, false });
						}
						else
						{
							// accessories drawn on a track (e.g. level crossings) are moved next to the track
							CellPosition position(entry.x, entry.y);
							const unsigned int line = LineThrough(entry);
							if (line != SideNone)
							{
								AddTrackFillCell(entry, line);
								position = FreeNeighbour(entry, line);
								result.checks.push_back("Accessory " + name + " lies on a track and was moved from " + to_string(entry.x) + "/" + to_string(entry.y)
									+ " to " + to_string(position.first) + "/" + to_string(position.second));
							}
							items.push_back({ ObjectTypeAccessory, CreateAccessory(entry, name, position, options, result), entry.type, 0, false });
						}
						break;
					}

					default:
						result.messages.push_back("Item " + name + " (type " + string(1, entry.type) + ", address "
							+ to_string(entry.address1) + ") not imported: type not supported yet");
						++result.skipped;
						break;
				}
				cellItems[CellPosition(entry.x, entry.y)] = items;
				keyItems[key] = items;
				}
				// the second cell of a double slip switch refers to the drives of the first cell
				for (auto& entry : entries)
				{
					if (entry.type != 'k')
					{
						continue;
					}
					auto first = keyItems.find("K" + to_string(entry.address1) + entry.name);
					if (first != keyItems.end())
					{
						cellItems[CellPosition(entry.x, entry.y)] = first->second;
					}
				}
				}

		else
		{
			// without switches, signals and accessories the track runs through their cells
			for (auto& entry : entries)
			{
				if (IsSwitchCell(entry))
				{
					continue;
				}
				const unsigned int line = LineThrough(entry);
				if (IsSignal(entry) || line != SideNone)
				{
					AddTrackFillCell(entry, line);
				}
			}
		}

		if (options.routes)
		{
			// before the feedbacks: contacts of routes and driving profiles become feedbacks too
			LoadRoutes(zip, result);
			LoadProfiles(zip, result);
		}

		const map<int,set<string>> contacts = ProjectContacts(zip, entries);
		{
			// loco addresses reported by LISSY that no loco has: the LISSY transmitter of the vehicle has another address
			map<Address,string> unknownAddresses;
			for (auto& reader : lissyReports)
			{
				for (Address address : reader.second)
				{
					if (manager.GetLocoByDccAddress(address).IsSet())
					{
						continue;
					}
					string& readers = unknownAddresses[address];
					readers += (readers.empty() ? "RM " : ", RM ") + to_string(reader.first);
				}
			}
			string text;
			for (auto& address : unknownAddresses)
			{
				text += (text.empty() ? "" : "; ") + string("address ") + to_string(address.first) + " (" + address.second + ")";
			}
			if (!text.empty())
			{
				result.checks.push_back("LISSY reported vehicles with addresses that no loco has, set the LISSY address of these vehicles"
					" to their loco address: " + text);
			}
		}
		if (options.feedbacks)
		{
			// every contact of the project, also those that are not drawn in the track plan
			unsigned int notInPlan = 0;
			string notInPlanText;
			for (auto& contact : contacts)
			{
				if (contact.second.count("track plan"))
				{
					continue;
				}
				++notInPlan;
				string sources;
				for (auto& source : contact.second)
				{
					sources += (sources.empty() ? "" : ", ") + source;
				}
				notInPlanText += (notInPlanText.empty() ? "" : "; ") + string("RM ") + to_string(contact.first) + " (" + sources + ")";
			}
			if (notInPlan)
			{
				result.checks.push_back(to_string(notInPlan) + " contacts are used in the project but not drawn in the track plan, their feedbacks are created too: "
					+ notInPlanText);
			}
			const map<string,DataModel::FeedbackConfig> existing = manager.FeedbackConfigByName();
			for (auto& contactEntry : contacts)
			{
				const int contact = contactEntry.first;
				const string name = FeedbackName(contact);
				if (existing.count(name))
				{
					if (name == Named("RM " + to_string(contact)))
					{
						++result.skipped;
					}
					else
					{
						// existing feedback of the contact with another name, shared
						sharedContacts.insert(contact);
					}
					continue;
				}
				// contacts 1001-2000 are the contacts 1-1000 of bus 1 and so on
				const FeedbackBus bus = static_cast<FeedbackBus>((contact - 1) / 1000);
				const FeedbackPin pin = static_cast<FeedbackPin>((contact - 1) % 1000 + 1);
				string saveResult;
				if (!manager.FeedbackSave(FeedbackNone, name, DataModel::LayoutItem::VisibleNo, 0, 0, 0,
					DataModel::LayoutItem::Rotation0, options.controlId, "", pin,
					FeedbackDeviceNone, bus, false, DataModel::FeedbackTypeDefault, RouteNone, saveResult))
				{
					result.messages.push_back("Feedback " + name + ": " + saveResult);
					++result.skipped;
					continue;
				}
				++result.feedbacksCreated;
			}
		}

		PlanTracks(entries);
		AssignSignalsToTracks();
		LinkSharedFeedbackTracks();
		ChooseFeedbackTracks(result);
		if (options.tracks)
		{
			ImportTracks(result);
			CreateUnplacedBlocks(contacts, result);
		}
		if (options.routes)
		{
			ImportRoutes(result);
			ImportJourneys(zip, result);
			ImportTimetables(zip, result);
		}
		grid.clear();
		connections.clear();
		trackFillCells.clear();
		turntableCells.clear();
		movedCells.clear();
		cellItems.clear();
		plannedTracks.clear();
		trackCells.clear();
		routes.clear();
		routeProfiles.clear();
		feedbackTracks.clear();
		}

	void WinDigipetImport::AddTrackFillCell(const PlanEntry& entry, const unsigned int line)
	{
		const CellPosition position(entry.x, entry.y);
		trackFillCells.insert(position);
		if (line != SideNone)
		{
			connections[position] = line;
		}
	}

	unsigned int WinDigipetImport::LineThrough(const PlanEntry& entry) const
	{
		if (IsTrackCell(entry))
		{
			return SideNone;
		}
		static const unsigned int lines[] = { SideEast | SideWest, SideNorth | SideSouth };
		for (unsigned int line : lines)
		{
			const bool horizontal = (line == (SideEast | SideWest));
			const CellPosition first(entry.x + (horizontal ? -1 : 0), entry.y + (horizontal ? 0 : -1));
			const CellPosition second(entry.x + (horizontal ? 1 : 0), entry.y + (horizontal ? 0 : 1));
			const unsigned int firstSide = horizontal ? SideEast : SideSouth;
			const unsigned int secondSide = horizontal ? SideWest : SideNorth;
			if ((NeighbourSides(first) & firstSide) && (NeighbourSides(second) & secondSide))
			{
				return line;
			}
		}
		return SideNone;
	}

	unsigned int WinDigipetImport::NeighbourSides(const CellPosition& position) const
	{
		auto connection = connections.find(position);
		if (connection != connections.end())
		{
			return connection->second;
		}
		if (turntableCells.count(position))
		{
			return SideNorth | SideEast | SideSouth | SideWest;
		}
		auto cell = grid.find(position);
		if (cell == grid.end() || !cell->second)
		{
			return SideNone;
		}
		const PlanEntry& entry = *cell->second;
		if (entry.type != 'W' && entry.type != 'G' && entry.type != 'D')
		{
			return SideNone;
		}
		unsigned int entrySide;
		unsigned int branchSide;
		SwitchSides(entry, entrySide, branchSide);
		return entrySide | Opposite(entrySide) | branchSide;
	}

	void WinDigipetImport::FillTrackGaps(vector<PlanEntry>& entries)
	{
		// cells of a gap: empty or a symbol without address that is no track
		auto isGapCell = [this](const CellPosition& position)
		{
			if (NeighbourSides(position) != SideNone)
			{
				return false;
			}
			auto cell = grid.find(position);
			return cell == grid.end() || !cell->second || (cell->second->address1 <= 0 && !IsTrackCell(*cell->second));
		};
		vector<std::pair<CellPosition,unsigned int>> gapCells;
		for (auto& connection : connections)
		{
			const CellPosition& start = connection.first;
			for (unsigned int direction : { static_cast<unsigned int>(SideEast), static_cast<unsigned int>(SideSouth) })
			{
				if ((connection.second & direction) == 0)
				{
					continue;
				}
				const int dx = (direction == SideEast) ? 1 : 0;
				const int dy = (direction == SideSouth) ? 1 : 0;
				vector<CellPosition> gap;
				for (int step = 1; step <= MaxGapCells + 1; ++step)
				{
					const CellPosition position(start.first + step * dx, start.second + step * dy);
					if (isGapCell(position))
					{
						gap.push_back(position);
						continue;
					}
					if (!gap.empty() && gap.size() <= static_cast<size_t>(MaxGapCells) && (NeighbourSides(position) & Opposite(direction)))
					{
						for (auto& cell : gap)
						{
							gapCells.push_back({ cell, direction | Opposite(direction) });
						}
					}
					break;
				}
			}
		}
		if (gapCells.empty())
		{
			return;
		}
		for (auto& gapCell : gapCells)
		{
			if (grid.count(gapCell.first))
			{
				continue;
			}
			PlanEntry entry = { ' ', 0, 0, 0, gapCell.first.first, gapCell.first.second, 0, 0, 0, "", 0 };
			entries.push_back(entry);
		}
		CalculateConnections(entries);
		for (auto& gapCell : gapCells)
		{
			auto cell = grid.find(gapCell.first);
			if (cell != grid.end() && cell->second)
			{
				AddTrackFillCell(*cell->second, gapCell.second);
			}
		}
	}

	WinDigipetImport::CellPosition WinDigipetImport::FreeNeighbour(const PlanEntry& entry, const unsigned int line)
	{
		// prefer cells beside the track, then diagonal cells
		vector<CellPosition> candidates;
		if (line == (SideEast | SideWest))
		{
			candidates.push_back(CellPosition(entry.x, entry.y - 1));
			candidates.push_back(CellPosition(entry.x, entry.y + 1));
		}
		else
		{
			candidates.push_back(CellPosition(entry.x + 1, entry.y));
			candidates.push_back(CellPosition(entry.x - 1, entry.y));
		}
		candidates.push_back(CellPosition(entry.x + 1, entry.y - 1));
		candidates.push_back(CellPosition(entry.x - 1, entry.y - 1));
		candidates.push_back(CellPosition(entry.x + 1, entry.y + 1));
		candidates.push_back(CellPosition(entry.x - 1, entry.y + 1));
		for (auto& candidate : candidates)
		{
			if (candidate.first < 0 || candidate.second < 0 || movedCells.count(candidate)
				|| connections.count(candidate) || trackFillCells.count(candidate))
			{
				continue;
			}
			// decoration without address (e.g. a platform or a label) is not imported and does not block the cell
			auto cell = grid.find(candidate);
			if (cell != grid.end() && cell->second && (cell->second->address1 > 0 || IsTrackCell(*cell->second)))
			{
				continue;
			}
			movedCells.insert(candidate);
			return candidate;
		}
		return CellPosition(entry.x, entry.y);
	}

	bool WinDigipetImport::IsSignal(const PlanEntry& entry)
	{
		switch (entry.type)
		{
			case 'M':
			case 'V':
				return true;

			case 'S':
			{
				const string lowerName = ToLower(entry.name);
				return entry.symbolGroup == SymbolGroupSignal
					|| Contains(lowerName, "sig")
					|| (entry.symbol >= 264 && entry.symbol <= 287);
			}

			default:
				return false;
		}
	}

	bool WinDigipetImport::IsSwitchCell(const PlanEntry& entry)
	{
		switch (entry.type)
		{
			case 'W':
			case 'G':
			case 'D':
			case 'K':
			case 'k':
				return true;

			default:
				return false;
		}
	}

	bool WinDigipetImport::IsTrackCell(const PlanEntry& entry)
	{
		switch (entry.type)
		{
			case 'R': // track, contact track
			case 'E': // uncoupling track
				return true;

			case 'T': // groups 14 to 16 are track symbols like tunnel portals and bridges, others are decoration
				return entry.symbolGroup >= SymbolGroupTrackDecorationFirst && entry.symbolGroup <= SymbolGroupTrackDecorationLast;

			default:
				return IsSwitchCell(entry) || IsSignal(entry);
		}
	}

	unsigned int WinDigipetImport::FixedConnections(const PlanEntry& entry)
	{
		if (entry.type != 'R')
		{
			return SideNone;
		}
		switch (entry.symbol)
		{
			case SymbolStraightHorizontal:
				return SideEast | SideWest;

			case SymbolStraightVertical:
				return SideNorth | SideSouth;

			case SymbolTurnWestNorth:
				return SideWest | SideNorth;

			case SymbolTurnWestSouth:
				return SideWest | SideSouth;

			case SymbolTurnNorthEast:
				return SideNorth | SideEast;

			case SymbolTurnEastSouth:
				return SideEast | SideSouth;

			default:
				return SideNone;
		}
	}

	unsigned int WinDigipetImport::Opposite(const unsigned int side)
	{
		switch (side)
		{
			case SideNorth:
				return SideSouth;

			case SideEast:
				return SideWest;

			case SideSouth:
				return SideNorth;

			case SideWest:
				return SideEast;

			default:
				return SideNone;
		}
	}

	unsigned int WinDigipetImport::Connections(const PlanEntry& entry) const
	{
		auto it = connections.find(CellPosition(entry.x, entry.y));
		return it == connections.end() ? static_cast<unsigned int>(SideNone) : it->second;
	}

	unsigned int WinDigipetImport::CandidateConnections(const PlanEntry& entry) const
	{
		static const unsigned int sides[] = { SideNorth, SideEast, SideSouth, SideWest };
		static const int dx[] = { 0, 1, 0, -1 };
		static const int dy[] = { -1, 0, 1, 0 };
		unsigned int out = SideNone;
		for (unsigned int i = 0; i < 4; ++i)
		{
			const CellPosition neighbourPosition(entry.x + dx[i], entry.y + dy[i]);
			auto neighbour = grid.find(neighbourPosition);
			if (neighbour == grid.end() || !IsTrackCell(*neighbour->second))
			{
				continue;
			}
			auto neighbourConnections = connections.find(neighbourPosition);
			if (neighbourConnections == connections.end() || (neighbourConnections->second & Opposite(sides[i])))
			{
				// unknown neighbours are assumed to be connected
				out |= sides[i];
			}
		}
		return out;
	}

	void WinDigipetImport::CalculateConnections(const vector<PlanEntry>& entries)
	{
		grid.clear();
		connections.clear();
		for (auto& entry : entries)
		{
			grid[CellPosition(entry.x, entry.y)] = &entry;
			const unsigned int fixed = FixedConnections(entry);
			if (fixed != SideNone)
			{
				connections[CellPosition(entry.x, entry.y)] = fixed;
			}
		}
		// straight elements like contacts, signals and tunnel portals: orientation is derived from the neighbours
		vector<const PlanEntry*> straights;
		for (auto& entry : entries)
		{
			if (IsTrackCell(entry) && !IsSwitchCell(entry) && FixedConnections(entry) == SideNone)
			{
				straights.push_back(&entry);
			}
		}
		for (unsigned int round = 0; round < 3; ++round)
		{
			map<CellPosition,unsigned int> calculated;
			for (auto entry : straights)
			{
				const unsigned int candidates = CandidateConnections(*entry);
				const unsigned int horizontal = ((candidates & SideEast) ? 1 : 0) + ((candidates & SideWest) ? 1 : 0);
				const unsigned int vertical = ((candidates & SideNorth) ? 1 : 0) + ((candidates & SideSouth) ? 1 : 0);
				calculated[CellPosition(entry->x, entry->y)] = (vertical > horizontal) ? (SideNorth | SideSouth) : (SideEast | SideWest);
			}
			for (auto& cell : calculated)
			{
				connections[cell.first] = cell.second;
			}
		}
		// symbols without address drawn into a track (e.g. a track label like "05", symbol group 15) continue the track
		for (auto& entry : entries)
		{
			if (entry.address1 > 0 || IsTrackCell(entry) || connections.count(CellPosition(entry.x, entry.y)))
			{
				continue;
			}
			const unsigned int line = LineThrough(entry);
			if (line != SideNone)
			{
				AddTrackFillCell(entry, line);
			}
		}
	}

	void WinDigipetImport::SwitchSides(const PlanEntry& entry, unsigned int& entrySide, unsigned int& branchSide)
	{
		// Win-Digipet sub symbol of a turnout: entry side and side of the diverging track
		static const unsigned int entries[] = { SideEast, SideWest, SideEast, SideWest, SideSouth, SideNorth, SideSouth, SideNorth };
		static const unsigned int branches[] = { SideNorth, SideSouth, SideSouth, SideNorth, SideEast, SideWest, SideWest, SideEast };
		const unsigned int index = static_cast<unsigned int>(entry.subSymbol) & 0x07;
		if (entry.type == 'D')
		{
			// three way turnout: diverging tracks on both sides
			static const unsigned int threeWayEntries[] = { SideWest, SideEast, SideSouth, SideNorth };
			entrySide = threeWayEntries[index & 0x03];
			branchSide = SideNone;
			return;
		}
		entrySide = entries[index];
		branchSide = branches[index];
	}

	DataModel::LayoutItem::LayoutRotation WinDigipetImport::RotationForEntrySide(const unsigned int side)
	{
		// RailControl elements are drawn with the entry at the bottom, rotation is clockwise
		switch (side)
		{
			case SideWest:
				return DataModel::LayoutItem::Rotation90;

			case SideNorth:
				return DataModel::LayoutItem::Rotation180;

			case SideEast:
				return DataModel::LayoutItem::Rotation270;

			case SideSouth:
			default:
				return DataModel::LayoutItem::Rotation0;
		}
	}

	bool WinDigipetImport::IsPlainTrack(const PlanEntry& entry) const
	{
		if (trackFillCells.count(CellPosition(entry.x, entry.y)))
		{
			return Connections(entry) != SideNone;
		}
		return IsTrackCell(entry) && !IsSwitchCell(entry) && !IsSignal(entry);
	}

	void WinDigipetImport::PlanTracks(const vector<PlanEntry>& entries)
	{
		plannedTracks.clear();
		trackCells.clear();
		set<CellPosition> done;
		for (auto& entry : entries)
		{
			const CellPosition position(entry.x, entry.y);
			if (done.count(position) || !IsPlainTrack(entry))
			{
				continue;
			}
			done.insert(position);
			const unsigned int cellConnections = Connections(entry);
			PlannedTrack track;
			track.x = entry.x;
			track.y = entry.y;
			track.length = 1;
			track.contact = 0;
			switch (cellConnections)
			{
				case SideWest | SideSouth:
				case SideWest | SideNorth:
				case SideNorth | SideEast:
				case SideEast | SideSouth:
				{
					switch (cellConnections)
					{
						case SideWest | SideNorth:
							track.rotation = DataModel::LayoutItem::Rotation90;
							break;

						case SideNorth | SideEast:
							track.rotation = DataModel::LayoutItem::Rotation180;
							break;

						case SideEast | SideSouth:
							track.rotation = DataModel::LayoutItem::Rotation270;
							break;

						default:
							track.rotation = DataModel::LayoutItem::Rotation0;
							break;
					}
					track.name = Named("Track " + to_string(entry.x) + "/" + to_string(entry.y));
					track.type = DataModel::TrackTypeTurn;
					trackCells[position] = plannedTracks.size();
					plannedTracks.push_back(track);
					continue;
				}

				default:
					break;
			}

			// straight: merge following cells of the same kind (same contact) into one track
			const bool horizontal = (cellConnections != (SideNorth | SideSouth));
			const int dx = horizontal ? 1 : 0;
			const int dy = horizontal ? 0 : 1;
			trackCells[position] = plannedTracks.size();
			while (track.length < DataModel::Track::MaxLength)
			{
				const CellPosition next(entry.x + dx * track.length, entry.y + dy * track.length);
				auto nextEntry = grid.find(next);
				if (nextEntry == grid.end() || done.count(next))
				{
					break;
				}
				const PlanEntry& candidate = *nextEntry->second;
				if (!IsPlainTrack(candidate) || Connections(candidate) != cellConnections || candidate.contact != entry.contact)
				{
					break;
				}
				done.insert(next);
				trackCells[next] = plannedTracks.size();
				++track.length;
			}
			track.rotation = horizontal ? DataModel::LayoutItem::Rotation90 : DataModel::LayoutItem::Rotation0;
			track.type = DataModel::TrackTypeStraight;
			track.contact = entry.contact;
			if (entry.contact > 0)
			{
				auto block = blocks.find(entry.contact);
				const string blockName = block == blocks.end() ? "" : block->second.name;
				track.name = Named("Block RM " + to_string(entry.contact) + (blockName.empty() ? "" : " " + blockName)
					+ " (" + to_string(entry.x) + "/" + to_string(entry.y) + ")");
				// a longer name would be cut off in the layout
				static const size_t charactersPerCell = 5;
				track.displayName = (track.length > 1 ? "RM " : "") + to_string(entry.contact);
				if (!blockName.empty() && blockName.size() <= charactersPerCell * track.length)
				{
					track.displayName = blockName;
				}
			}
			else
			{
				track.name = Named("Track " + to_string(entry.x) + "/" + to_string(entry.y));
			}
			plannedTracks.push_back(track);
		}
	}

	void WinDigipetImport::AssignSignalsToTracks()
	{
		// the start signal of a route belongs to the start block of the route
		set<string> assigned;
		for (auto& route : routes)
		{
			if (route.startContact <= 0)
			{
				continue;
			}
			for (auto& cell : route.cells)
			{
				if (!cell.start)
				{
					continue;
				}
				auto items = cellItems.find(CellPosition(cell.x, cell.y));
				if (items == cellItems.end())
				{
					continue;
				}
				for (auto& item : items->second)
				{
					if (item.type != ObjectTypeSignal || assigned.count(item.name))
					{
						continue;
					}
					// nearest block track with the contact of the start block
					PlannedTrack* best = nullptr;
					int bestDistance = 0;
					for (auto& track : plannedTracks)
					{
						if (track.contact != route.startContact)
						{
							continue;
						}
						const bool horizontal = (track.rotation == DataModel::LayoutItem::Rotation90);
						for (int i = 0; i < static_cast<int>(track.length); ++i)
						{
							const int x = track.x + (horizontal ? i : 0);
							const int y = track.y + (horizontal ? 0 : i);
							const int distance = abs(x - cell.x) + abs(y - cell.y);
							if (!best || distance < bestDistance)
							{
								best = &track;
								bestDistance = distance;
							}
						}
					}
					if (best && bestDistance <= 3)
					{
						best->signals.push_back(item.name);
						assigned.insert(item.name);
					}
				}
			}
		}
	}

	void WinDigipetImport::ChooseFeedbackTracks(Result& result)
	{
		// Win-Digipet shows the occupation of a contact on every cell that is drawn with it, but it is one section.
		// RailControl reports a feedback to one track only and stops the booster when that track is not reserved.
		// The feedback is linked to the track used most as start or destination block, routes over the other
		// tracks of the contact lock it too.
		map<int,vector<const PlannedTrack*>> contactTracks;
		for (auto& track : plannedTracks)
		{
			if (track.contact > 0)
			{
				contactTracks[track.contact].push_back(&track);
			}
		}
		map<const PlannedTrack*,unsigned int> blockCount;
		for (auto& route : routes)
		{
			if (route.cells.empty())
			{
				continue;
			}
			const set<CellPosition> routeCells = RouteCells(route);
			const PlannedTrack* from = RouteBlock(route.startContact, routeCells);
			const PlannedTrack* to = RouteBlock(route.destinationContact, routeCells);
			if (from)
			{
				++blockCount[from];
			}
			if (to)
			{
				++blockCount[to];
			}
		}
		string linked;
		for (auto& contact : contactTracks)
		{
			// the block of a shared contact is the existing track
			if (contact.second.size() < 2 || sharedContactTracks.count(contact.first))
			{
				continue;
			}
			const PlannedTrack* best = nullptr;
			unsigned int blockTracks = 0;
			string names;
			for (auto track : contact.second)
			{
				const unsigned int count = blockCount.count(track) ? blockCount.at(track) : 0;
				if (count)
				{
					++blockTracks;
				}
				if (!best || count > blockCount[best] || (count == blockCount[best] && track->length > best->length))
				{
					best = track;
				}
				names += (names.empty() ? "" : ", ") + track->name;
			}
			feedbackTracks[contact.first] = best->name;
			linked += (linked.empty() ? "" : "; ") + string("RM ") + to_string(contact.first) + " -> " + best->name;
			if (blockTracks > 1)
			{
				result.checks.push_back("Contact RM " + to_string(contact.first) + " is the start or destination block of routes on several tracks ("
					+ names + "), only " + best->name + " reports the occupation: check the routes of the other tracks");
			}
		}
		if (!linked.empty())
		{
			result.checks.push_back("Contacts drawn on several tracks are linked to one track only, routes over the other tracks lock it too: " + linked);
		}
	}

	void WinDigipetImport::ImportTracks(Result& result)
	{
		for (auto& track : plannedTracks)
		{
			CreateTrack(track, result);
		}
	}

	void WinDigipetImport::CreateTrack(const PlannedTrack& track, Result& result)
	{
		if (manager.TrackListIdByName().count(track.name))
		{
			++result.skipped;
			return;
		}
		vector<DataModel::Relation*> feedbacks;
		auto feedbackTrack = feedbackTracks.find(track.contact);
		if (track.contact > 0 && (feedbackTrack == feedbackTracks.end() || feedbackTrack->second == track.name))
		{
			const map<string,DataModel::Feedback*> existing = manager.FeedbackListByName();
			auto feedback = existing.find(FeedbackName(track.contact));
			if (feedback != existing.end())
			{
				feedbacks.push_back(new DataModel::Relation(&manager,
					DataModel::ObjectIdentifier(ObjectTypeTrack, TrackNone),
					DataModel::ObjectIdentifier(ObjectTypeFeedback, feedback->second->GetID()),
					DataModel::Relation::RelationTypeTrackFeedback));
			}
		}
		vector<DataModel::Relation*> signals;
		if (!track.signals.empty())
		{
			const map<string,DataModel::AccessoryConfig> existing = manager.SignalConfigByName();
			for (auto& signalName : track.signals)
			{
				auto signal = existing.find(signalName);
				// a shared signal stays at the track of the existing layout
				if (signal == existing.end() || sharedItemNames.count(signalName))
				{
					continue;
				}
				signals.push_back(new DataModel::Relation(&manager,
					DataModel::ObjectIdentifier(ObjectTypeTrack, TrackNone),
					DataModel::ObjectIdentifier(ObjectTypeSignal, signal->second.GetObjectIdentifier().GetObjectID()),
					DataModel::Relation::RelationTypeTrackSignal));
			}
		}
		string saveResult;
		if (!manager.TrackSave(TrackNone, track.name, !track.displayName.empty(), track.displayName,
			static_cast<DataModel::LayoutItem::LayoutPosition>(track.x), static_cast<DataModel::LayoutItem::LayoutPosition>(track.y),
			layer, track.length, track.rotation, track.type, TrackNone, feedbacks, signals,
			DataModel::SelectRouteSystemDefault, true, false, saveResult))
		{
			for (auto relation : feedbacks)
			{
				delete relation;
			}
			for (auto relation : signals)
			{
				delete relation;
			}
			result.messages.push_back("Track " + track.name + ": " + saveResult);
			++result.skipped;
			return;
		}
		++result.tracksCreated;
	}

	map<int,set<string>> WinDigipetImport::ProjectContacts(const ZipArchive& zip, const vector<PlanEntry>& entries) const
	{
		map<int,set<string>> contacts;
		auto add = [&contacts](const int contact, const string& source)
		{
			if (contact > 0)
			{
				contacts[contact].insert(source);
			}
		};
		for (auto& entry : entries)
		{
			add(entry.contact, "track plan");
		}
		for (auto& block : blocks)
		{
			add(block.first, "block");
			for (auto& blockContact : block.second.contacts)
			{
				add(blockContact.first, "contact of block RM " + to_string(block.first));
			}
		}
		for (auto& route : routes)
		{
			add(route.startContact, "route start");
			add(route.destinationContact, "route destination");
			add(route.reducedContact, "route reduced speed");
			for (auto& cell : route.cells)
			{
				add(cell.contact, "route");
			}
		}
		for (auto& profile : wdpProfiles)
		{
			for (auto& event : profile.events)
			{
				add(event.contact, "driving profile");
			}
		}
		for (auto& reader : lissyReports)
		{
			add(reader.first, "LISSY receiver");
		}

		// contacts of the conditions and stops of the timetables (Zugfahrten-Automatik)
		const string extension = ".fam";
		for (auto& zipEntry : zip.GetEntries())
		{
			const string lowerName = ToLower(zipEntry.name);
			if (lowerName.size() <= extension.size() || lowerName.compare(lowerName.size() - extension.size(), extension.size(), extension) != 0)
			{
				continue;
			}
			string data;
			string error;
			if (!zip.Extract(zipEntry, data, error))
			{
				continue;
			}
			for (auto& line : ParseTimetable(JetDatabase::Cp1252ToUtf8(reinterpret_cast<const uint8_t*>(data.data()), data.size())))
			{
				add(line.startContact, "timetable");
				for (auto& stop : line.stops)
				{
					add(stop.first, "timetable");
				}
				for (auto& node : line.conditions)
				{
					if (node.id.empty())
					{
						continue;
					}
					const vector<string> fields = Split(node.data, '/');
					switch (node.id[0])
					{
						case 'R': // "<contact>/<occupied>/<free>"
							if (!fields.empty())
							{
								add(ToInt(fields[0]), "timetable condition");
							}
							break;

						case 'K': // "<loco>/<contact>/0"
							if (fields.size() > 1)
							{
								add(ToInt(fields[1]), "timetable condition");
							}
							break;

						case 'f': // route or journey running to a contact
							if (fields.size() > 5)
							{
								add(ToInt(fields[5]), "timetable condition");
							}
							break;

						default:
							break;
					}
				}
			}
		}
		return contacts;
	}

	void WinDigipetImport::LoadLissyReports(const ZipArchive& zip, Result& result)
	{
		lissyReports.clear();
		// "Es wurde ein Fahrzeug gemeldet vom 1. Uhlenbrock Intellibox II MARCo/Lissy Leser-Nr.6 mit nicht zugewiesener Digitaladresse 19!"
		const string readerText = "Leser-Nr.";
		const string addressText = "Digitaladresse ";
		unsigned int logbooks = 0;
		for (auto& zipEntry : zip.GetEntries())
		{
			const string lowerName = ToLower(zipEntry.name);
			if (lowerName.find("logbuch") == string::npos || lowerName.size() < 4 || lowerName.compare(lowerName.size() - 4, 4, ".txt") != 0)
			{
				continue;
			}
			string data;
			string error;
			if (!zip.Extract(zipEntry, data, error))
			{
				continue;
			}
			++logbooks;
			for (auto& line : Split(data, '\n'))
			{
				const size_t reader = line.find(readerText);
				if (reader == string::npos)
				{
					continue;
				}
				const int contact = ToInt(line.substr(reader + readerText.size()));
				if (contact <= 0)
				{
					continue;
				}
				set<Address>& addresses = lissyReports[contact];
				const size_t address = line.find(addressText, reader);
				if (address != string::npos)
				{
					const int locoAddress = ToInt(line.substr(address + addressText.size()));
					if (locoAddress > 0)
					{
						addresses.insert(static_cast<Address>(locoAddress));
					}
				}
			}
		}
		if (lissyReports.empty())
		{
			return;
		}
		string text;
		for (auto& reader : lissyReports)
		{
			text += (text.empty() ? "" : ", ") + string("RM ") + to_string(reader.first);
		}
		result.checks.push_back("LISSY: " + to_string(lissyReports.size()) + " receivers reported vehicles in " + to_string(logbooks)
			+ " logbooks of Win-Digipet: " + text + ". RailControl reports a LISSY receiver as the feedback with its number"
			" and puts a reported loco into the block of this feedback.");
	}

	void WinDigipetImport::CreateUnplacedBlocks(const map<int,set<string>>& contacts, Result& result)
	{
		set<int> placed;
		for (auto& track : plannedTracks)
		{
			placed.insert(track.contact);
		}
		vector<int> unplaced;
		for (auto& contact : contacts)
		{
			const set<string>& sources = contact.second;
			const bool isBlock = sources.count("block") || sources.count("route start") || sources.count("route destination") || sources.count("LISSY receiver");
			// a shared contact is a block of the other project
			if (!isBlock || placed.count(contact.first) || sharedContacts.count(contact.first) || sharedContactTracks.count(contact.first))
			{
				continue;
			}
			unplaced.push_back(contact.first);
		}
		if (unplaced.empty())
		{
			return;
		}

		const string layerName = Named("Blöcke ohne Gleisplan");
		map<string,LayerID> layers = manager.LayerListByName();
		if (!layers.count(layerName))
		{
			string saveResult;
			if (!manager.LayerSave(LayerNone, layerName, saveResult))
			{
				result.messages.push_back("Layer " + layerName + ": " + saveResult);
				return;
			}
			layers = manager.LayerListByName();
		}
		auto layerEntry = layers.find(layerName);
		if (layerEntry == layers.end())
		{
			return;
		}
		const LayerID planLayer = layer;
		layer = layerEntry->second;
		const unsigned int created = result.tracksCreated;
		string text;
		// a track with rotation 0 is vertical: the blocks stand side by side in rows of 20
		const int columns = 20;
		const int trackLength = 5;
		for (size_t i = 0; i < unplaced.size(); ++i)
		{
			const int contact = unplaced[i];
			auto block = blocks.find(contact);
			const string blockName = (block == blocks.end() ? string() : block->second.name);
			PlannedTrack track;
			track.name = Named("Block RM " + to_string(contact) + (blockName.empty() ? "" : " " + blockName));
			track.displayName = "RM " + to_string(contact) + (blockName.empty() ? "" : " " + blockName);
			track.x = static_cast<int>(i % columns) * 2;
			track.y = static_cast<int>(i / columns) * (trackLength + 2);
			if (track.y > std::numeric_limits<DataModel::LayoutItem::LayoutPosition>::max())
			{
				result.messages.push_back("Too many blocks without track plan, " + track.name + " and the following are not created");
				break;
			}
			track.length = static_cast<DataModel::LayoutItem::LayoutItemSize>(trackLength);
			track.rotation = DataModel::LayoutItem::Rotation0;
			track.type = DataModel::TrackTypeStraight;
			track.contact = contact;
			const unsigned int before = result.tracksCreated;
			CreateTrack(track, result);
			if (result.tracksCreated > before)
			{
				text += (text.empty() ? "" : ", ") + track.name;
			}
		}
		layer = planLayer;
		if (text.empty())
		{
			return;
		}
		result.checks.push_back(to_string(result.tracksCreated - created) + " blocks are not drawn in the track plan, their tracks with feedback are on the layer "
			+ layerName + ": " + text + ". Routes from or to them have no automode, their position in the track plan is unknown.");
	}

	void WinDigipetImport::LoadRoutes(const ZipArchive& zip, Result& result)
	{
		routes.clear();
		if (!zip.Find("WDROUTES.MDB"))
		{
			result.messages.push_back("WDROUTES.MDB not found, no routes imported");
			return;
		}
		string data;
		string error;
		JetDatabase database;
		JetTable table;
		if (!zip.Extract("WDROUTES.MDB", data, error) || !database.Open(data, error) || !database.ReadTable("Routes", table, error))
		{
			result.messages.push_back("WDROUTES.MDB: " + error);
			return;
		}
		set<string> usedRouteNames;
		for (size_t row = 0; row < table.rows.size(); ++row)
		{
			RouteData route;
			route.id = table.GetInt(row, "ID");
			string idText = Trim(table.Get(row, "IDText"));
			string description = Trim(table.Get(row, "Beschreibung"));
			// '<' and '>' are used by Win-Digipet as separator between start and destination
			for (auto& c : idText)
			{
				if (c == '<' || c == '>')
				{
					c = '-';
				}
			}
			for (auto& c : description)
			{
				if (c == '<' || c == '>')
				{
					c = '-';
				}
			}
			route.name = Named(description.empty() ? "Route " + idText : idText + " " + description);
			// Win-Digipet allows several routes with the same text (alternative ways)
			const string baseName = route.name;
			for (unsigned int number = 2; usedRouteNames.count(route.name); ++number)
			{
				route.name = baseName + " (" + to_string(number) + ")";
			}
			usedRouteNames.insert(route.name);
			if (table.ColumnIndex("StartK") >= 0)
			{
				route.startContact = table.GetInt(row, "StartK");
				route.destinationContact = table.GetInt(row, "ZielK");
			}
			else
			{
				// Win-Digipet 2021 has no columns StartK and ZielK: txtStartZiel is "FS<route>/<start contact>/<destination contact>/..."
				const vector<string> startDestination = Split(table.Get(row, "txtStartZiel"), '/');
				route.startContact = startDestination.size() > 2 ? ToInt(startDestination[1]) : 0;
				route.destinationContact = startDestination.size() > 2 ? ToInt(startDestination[2]) : 0;
			}
			const vector<string> brake = Split(table.Get(row, "txtBrems"), '/');
			route.reducedContact = brake.empty() ? 0 : ToInt(brake[0]);
			// Felder: type/contact/x/y/drawing/state/start flag/symbol number, separated by '#'
			for (auto& field : Split(table.Get(row, "Felder"), '#'))
			{
				const vector<string> parts = Split(field, '/');
				if (parts.size() < 7 || parts[0].size() != 1)
				{
					continue;
				}
				RouteCell cell;
				cell.type = parts[0][0];
				cell.contact = ToInt(parts[1]);
				cell.x = ToInt(parts[2]);
				cell.y = ToInt(parts[3]);
				cell.state = ToInt(parts[5]);
				cell.start = (ToInt(parts[6]) == 1);
				route.cells.push_back(cell);
			}
			ParseRouteMatrix(table.Get(row, "NurLokTyp"), route, result);
			// Reserve1 starts with three Win-Digipet loco IDs, probably the individual vehicles that are locked
			// or exclusively allowed for this route (meaning not confirmed)
			const vector<string> reserve = Split(table.Get(row, "Reserve1"), '/');
			string vehicles;
			for (size_t i = 0; i < reserve.size() && i < 3; ++i)
			{
				const int locoId = ToInt(reserve[i]);
				if (locoId <= 0)
				{
					continue;
				}
				auto loco = locoNamesById.find(locoId);
				vehicles += (vehicles.empty() ? "" : ", ") + (loco == locoNamesById.end() ? "Win-Digipet loco " + to_string(locoId) : loco->second);
			}
			if (!vehicles.empty())
			{
				result.messages.push_back("Route " + route.name + ": restriction to or against individual vehicles (" + vehicles + ") not imported");
			}
			routes.push_back(route);
		}
	}

	DataModel::Relation::Data WinDigipetImport::SwitchState(const ItemReference& item, const int state)
	{
		// Win-Digipet state 1 is red (diverging), 2 is green (straight)
		int value = state;
		if (item.drive > 0)
		{
			// double slip switch: state 1 = 1/1, 2 = 1/2, 3 = 2/2, 4 = 2/1 for the two drives
			static const int drive1[] = { 1, 1, 2, 2 };
			static const int drive2[] = { 1, 2, 2, 1 };
			const int index = (state >= 1 && state <= 4) ? state - 1 : 0;
			value = (item.drive == 1) ? drive1[index] : drive2[index];
		}
		else if (item.planType == 'D')
		{
			// three way switch: state 1 and 3 are the diverging tracks, 2 is straight
			switch (state)
			{
				case 2:
					return DataModel::SwitchStateStraight;

				case 3:
					return DataModel::SwitchStateThird;

				default:
					return DataModel::SwitchStateTurnout;
			}
		}
		return (value == 2) ? DataModel::SwitchStateStraight : DataModel::SwitchStateTurnout;
	}

	DataModel::Relation::Data WinDigipetImport::SignalState(const ItemReference& item, const int state)
	{
		switch (state)
		{
			case 1:
				return DataModel::SignalStateStop;

			case 3:
				return item.multiAspect ? DataModel::SignalStateAspect2 : DataModel::SignalStateClear;

			default:
				return DataModel::SignalStateClear;
		}
	}

	const WinDigipetImport::PlannedTrack* WinDigipetImport::RouteBlock(const int contact, const set<CellPosition>& routeCells) const
	{
		// the straight track with the contact that has most cells in the route
		const PlannedTrack* best = nullptr;
		int bestCount = 0;
		for (auto& track : plannedTracks)
		{
			if (contact <= 0 || track.contact != contact || track.type != DataModel::TrackTypeStraight)
			{
				continue;
			}
			const bool horizontal = (track.rotation == DataModel::LayoutItem::Rotation90);
			int count = 0;
			for (int i = 0; i < static_cast<int>(track.length); ++i)
			{
				count += static_cast<int>(routeCells.count(CellPosition(track.x + (horizontal ? i : 0), track.y + (horizontal ? 0 : i))));
			}
			if (count > bestCount)
			{
				best = &track;
				bestCount = count;
			}
		}
		return best;
	}

	map<WinDigipetImport::CellPosition,int> WinDigipetImport::RouteDistances(const PlannedTrack& track, const set<CellPosition>& routeCells,
		const PlannedTrack* blocked) const
	{
		// shortest paths along the track connections, starting at all cells of the track. Cells of the route cost 1,
		// other cells of the plan 5: Win-Digipet does not record all cells of a route, the gaps are bridged.
		const int RouteCost = 1;
		const int GapCost = 10;
		static const struct
		{
			unsigned int side;
			int dx;
			int dy;
		} Directions[] = { { SideNorth, 0, -1 }, { SideEast, 1, 0 }, { SideSouth, 0, 1 }, { SideWest, -1, 0 } };
		map<CellPosition,int> distances;
		set<std::pair<int,CellPosition>> queue;
		const bool horizontal = (track.rotation == DataModel::LayoutItem::Rotation90);
		for (int i = 0; i < static_cast<int>(track.length); ++i)
		{
			const CellPosition position(track.x + (horizontal ? i : 0), track.y + (horizontal ? 0 : i));
			distances[position] = 0;
			queue.insert(std::make_pair(0, position));
		}
		while (!queue.empty())
		{
			const std::pair<int,CellPosition> current = *queue.begin();
			queue.erase(queue.begin());
			const unsigned int currentSides = SearchSides(current.second);
			// jump connections of the track plan: the track continues at another cell
			for (auto& direction : Directions)
			{
				auto range = jumps.equal_range(std::make_pair(current.second, direction.side));
				for (auto jump = range.first; jump != range.second; ++jump)
				{
					const CellPosition& target = jump->second;
					if (!grid.count(target) && !trackCells.count(target))
					{
						continue;
					}
					if (blocked)
					{
						auto targetTrack = trackCells.find(target);
						if (targetTrack != trackCells.end() && &plannedTracks[targetTrack->second] == blocked)
						{
							continue;
						}
					}
					const int distance = current.first + (routeCells.count(target) ? RouteCost : GapCost);
					auto known = distances.find(target);
					if (known != distances.end())
					{
						if (known->second <= distance)
						{
							continue;
						}
						queue.erase(std::make_pair(known->second, target));
					}
					distances[target] = distance;
					queue.insert(std::make_pair(distance, target));
				}
			}
			for (auto& direction : Directions)
			{
				if (!(currentSides & direction.side))
				{
					continue;
				}
				const CellPosition neighbour(current.second.first + direction.dx, current.second.second + direction.dy);
				if (!grid.count(neighbour) && !trackCells.count(neighbour))
				{
					continue;
				}
				if (blocked)
				{
					auto neighbourTrack = trackCells.find(neighbour);
					if (neighbourTrack != trackCells.end() && &plannedTracks[neighbourTrack->second] == blocked)
					{
						continue;
					}
				}
				if (!(SearchSides(neighbour) & Opposite(direction.side)))
				{
					continue;
				}
				const int distance = current.first + (routeCells.count(neighbour) ? RouteCost : GapCost);
				auto known = distances.find(neighbour);
				if (known != distances.end())
				{
					if (known->second <= distance)
					{
						continue;
					}
					queue.erase(std::make_pair(known->second, neighbour));
				}
				distances[neighbour] = distance;
				queue.insert(std::make_pair(distance, neighbour));
			}
		}
		return distances;
	}

	bool WinDigipetImport::TrackSide(const PlannedTrack& track, const map<CellPosition,int>& distances, bool& after)
	{
		// which end of the track is nearer to the other block: before (west / north) or after (east / south)
		const bool horizontal = (track.rotation == DataModel::LayoutItem::Rotation90);
		const int dx = horizontal ? 1 : 0;
		const int dy = horizontal ? 0 : 1;
		const int length = static_cast<int>(track.length);
		auto before = distances.find(CellPosition(track.x - dx, track.y - dy));
		auto behind = distances.find(CellPosition(track.x + dx * length, track.y + dy * length));
		const bool hasBefore = (before != distances.end());
		const bool hasBehind = (behind != distances.end());
		if (!hasBefore && !hasBehind)
		{
			return false;
		}
		if (hasBefore && hasBehind)
		{
			if (before->second == behind->second)
			{
				return false;
			}
			after = (behind->second < before->second);
			return true;
		}
		after = hasBehind;
		return true;
	}

	unsigned int WinDigipetImport::SearchSides(const CellPosition& position) const
	{
		auto known = connections.find(position);
		if (known != connections.end())
		{
			return known->second;
		}
		// cells of straight tracks (e.g. signals) connect along the track, other cells (e.g. switches) to all sides
		auto track = trackCells.find(position);
		if (track != trackCells.end() && plannedTracks[track->second].type == DataModel::TrackTypeStraight)
		{
			return (plannedTracks[track->second].rotation == DataModel::LayoutItem::Rotation90) ? (SideEast | SideWest) : (SideNorth | SideSouth);
		}
		return SideNorth | SideEast | SideSouth | SideWest;
	}

	int WinDigipetImport::MinimalDistance(const PlannedTrack& track, const map<CellPosition,int>& distances)
	{
		int minimal = std::numeric_limits<int>::max();
		const bool horizontal = (track.rotation == DataModel::LayoutItem::Rotation90);
		for (int i = 0; i < static_cast<int>(track.length); ++i)
		{
			auto distance = distances.find(CellPosition(track.x + (horizontal ? i : 0), track.y + (horizontal ? 0 : i)));
			if (distance != distances.end() && distance->second < minimal)
			{
				minimal = distance->second;
			}
		}
		return minimal;
	}

	set<WinDigipetImport::CellPosition> WinDigipetImport::RouteCells(const RouteData& route) const
	{
		// cells of the route: recorded cells and all cells with a contact of the route (contact tracks are not always recorded)
		set<int> contacts;
		set<CellPosition> routeCells;
		for (auto& cell : route.cells)
		{
			routeCells.insert(CellPosition(cell.x, cell.y));
			if (cell.contact > 0)
			{
				contacts.insert(cell.contact);
			}
		}
		contacts.insert(route.startContact);
		contacts.insert(route.destinationContact);
		for (auto& cell : grid)
		{
			if (cell.second->contact > 0 && contacts.count(cell.second->contact))
			{
				routeCells.insert(cell.first);
			}
		}
		// Win-Digipet does not record all plain cells: add cells that lie between two cells of the route
		for (unsigned int round = 0; round < 3; ++round)
		{
			vector<CellPosition> gaps;
			for (auto& cell : grid)
			{
				if (routeCells.count(cell.first))
				{
					continue;
				}
				const unsigned int sides = SearchSides(cell.first);
				const int x = cell.first.first;
				const int y = cell.first.second;
				if ((sides == (SideEast | SideWest) && routeCells.count(CellPosition(x - 1, y)) && routeCells.count(CellPosition(x + 1, y)))
					|| (sides == (SideNorth | SideSouth) && routeCells.count(CellPosition(x, y - 1)) && routeCells.count(CellPosition(x, y + 1))))
				{
					gaps.push_back(cell.first);
				}
			}
			if (gaps.empty())
			{
				break;
			}
			routeCells.insert(gaps.begin(), gaps.end());
		}
		return routeCells;
	}

	bool WinDigipetImport::FindBlocks(const RouteData& route, TrackID& fromTrack, Orientation& fromOrientation,
		TrackID& toTrack, Orientation& toOrientation, set<string>& behindTracks,
		map<string,Orientation>& trackOrientations, bool& reverses, string& reason) const
	{
		reverses = false;
		reason.clear();
		const set<CellPosition> routeCells = RouteCells(route);
		const PlannedTrack* from = RouteBlock(route.startContact, routeCells);
		const PlannedTrack* to = RouteBlock(route.destinationContact, routeCells);
		if (!from || !to)
		{
			reason = string("no straight track with contact RM ") + to_string(!from ? route.startContact : route.destinationContact) + " in the track plan";
			return false;
		}
		if (from == to)
		{
			reason = "start contact RM " + to_string(route.startContact) + " and destination contact RM " + to_string(route.destinationContact)
				+ " lie on the same track " + from->name;
			return false;
		}
		bool fromAfter;
		bool toAfter;
		const map<CellPosition,int> fromDistances = RouteDistances(*from, routeCells);
		const map<CellPosition,int> toDistances = RouteDistances(*to, routeCells);
		if (!TrackSide(*from, toDistances, fromAfter) || !TrackSide(*to, fromDistances, toAfter))
		{
			reason = "no track connection from " + from->name + " to " + to->name + " in the track plan";
			return false;
		}
		// tracks of the route that can only be reached through the destination (or start) block lie behind it
		const map<CellPosition,int> fromDistancesBlocked = RouteDistances(*from, routeCells, to);
		const map<CellPosition,int> toDistancesBlocked = RouteDistances(*to, routeCells, from);
		const int fromToDistance = MinimalDistance(*to, fromDistances);
		const int toFromDistance = MinimalDistance(*from, toDistances);
		for (auto& track : plannedTracks)
		{
			if (&track == from || &track == to)
			{
				continue;
			}
			if (MinimalDistance(track, fromDistancesBlocked) > fromToDistance
				|| MinimalDistance(track, toDistancesBlocked) > toFromDistance)
			{
				behindTracks.insert(track.name);
				continue;
			}
			// the end nearer to the start block is passed first, travelling east or south is called right
			bool after;
			if (TrackSide(track, fromDistances, after))
			{
				trackOrientations[track.name] = after ? OrientationLeft : OrientationRight;
			}
		}
		// a reduced speed contact behind the destination or the start block: the train passes the destination, changes its
		// direction (Win-Digipet follow-up switching) and returns. RailControl can not change the direction within a route.
		if (route.reducedContact > 0 && route.reducedContact != route.destinationContact && route.reducedContact != route.startContact)
		{
			// tracks of the contact with recorded cells of the route, the contact may be drawn on other tracks too
			unsigned int reducedTracks = 0;
			unsigned int reducedBehind = 0;
			for (auto& cell : route.cells)
			{
				auto track = trackCells.find(CellPosition(cell.x, cell.y));
				if (track == trackCells.end() || plannedTracks[track->second].contact != route.reducedContact)
				{
					continue;
				}
				++reducedTracks;
				reducedBehind += static_cast<unsigned int>(behindTracks.count(plannedTracks[track->second].name));
			}
			if (reducedTracks > 0 && reducedBehind == reducedTracks)
			{
				reverses = true;
				return false;
			}
		}
		const map<string,TrackID> tracks = manager.TrackListIdByName();
		// the block of a shared contact is the existing track
		auto fromShared = sharedContactTracks.find(from->contact);
		auto toShared = sharedContactTracks.find(to->contact);
		auto fromId = tracks.find(fromShared == sharedContactTracks.end() ? from->name : fromShared->second);
		auto toId = tracks.find(toShared == sharedContactTracks.end() ? to->name : toShared->second);
		if (fromId == tracks.end() || toId == tracks.end())
		{
			reason = "block track " + (fromId == tracks.end() ? from->name : to->name) + " was not created";
			return false;
		}
		fromTrack = fromId->second;
		toTrack = toId->second;
		// travelling east or south is called right: leaving the start block at its end, entering the destination at its start
		fromOrientation = fromAfter ? OrientationRight : OrientationLeft;
		toOrientation = toAfter ? OrientationLeft : OrientationRight;
		return true;
	}

	bool WinDigipetImport::RoutePart(const RouteData& route, const int startContact, const int destinationContact, RouteData& part) const
	{
		const set<CellPosition> routeCells = RouteCells(route);
		const PlannedTrack* from = RouteBlock(startContact, routeCells);
		const PlannedTrack* to = RouteBlock(destinationContact, routeCells);
		if (!from || !to || from == to)
		{
			return false;
		}
		const map<CellPosition,int> fromDistances = RouteDistances(*from, routeCells);
		const map<CellPosition,int> toDistances = RouteDistances(*to, routeCells);
		const int total = MinimalDistance(*to, fromDistances);
		part = route;
		part.startContact = startContact;
		part.destinationContact = destinationContact;
		part.reducedContact = 0;
		part.cells.clear();
		// keep the cells on the way from the start to the destination block: the distance from the start plus the distance
		// to the destination is not longer than the whole way (the cell itself is counted twice)
		for (auto& cell : route.cells)
		{
			const CellPosition position(cell.x, cell.y);
			auto track = trackCells.find(position);
			if (track != trackCells.end() && (&plannedTracks[track->second] == from || &plannedTracks[track->second] == to))
			{
				part.cells.push_back(cell);
				continue;
			}
			auto fromDistance = fromDistances.find(position);
			auto toDistance = toDistances.find(position);
			if (fromDistance == fromDistances.end() || toDistance == toDistances.end())
			{
				continue;
			}
			const int cost = routeCells.count(position) ? 1 : 10;
			if (fromDistance->second + toDistance->second - cost <= total)
			{
				part.cells.push_back(cell);
			}
		}
		return true;
	}

	vector<WinDigipetImport::RouteData> WinDigipetImport::SplitReversingRoutes(Result& result) const
	{
		// RailControl can not change the direction within a route: a route that reverses at its reduced speed contact
		// becomes a route to the block of that contact and a route from there to the destination
		vector<RouteData> list;
		for (auto& route : routes)
		{
			TrackID fromTrack = TrackNone;
			TrackID toTrack = TrackNone;
			Orientation fromOrientation = OrientationRight;
			Orientation toOrientation = OrientationRight;
			set<string> behindTracks;
			map<string,Orientation> trackOrientations;
			bool reverses = false;
			string reason;
			RouteData first;
			RouteData second;
			if (route.cells.empty()
				|| FindBlocks(route, fromTrack, fromOrientation, toTrack, toOrientation, behindTracks, trackOrientations, reverses, reason)
				|| !reverses
				|| !RoutePart(route, route.startContact, route.reducedContact, first)
				|| !RoutePart(route, route.reducedContact, route.destinationContact, second))
			{
				list.push_back(route);
				continue;
			}
			first.part = true;
			second.part = true;
			first.name = route.name + " [1/2]";
			second.name = route.name + " [2/2]";
			result.checks.push_back("Route " + route.name + ": the train changes its direction at contact RM " + to_string(route.reducedContact)
				+ ", split into the routes " + first.name + " and " + second.name);
			list.push_back(first);
			list.push_back(second);
		}
		return list;
	}

	void WinDigipetImport::LoadProfiles(const ZipArchive& zip, Result& result)
	{
		routeProfiles.clear();
		wdpProfiles.clear();
		if (!zip.Find("WDPROFILE.MDB"))
		{
			return;
		}
		string data;
		string error;
		JetDatabase database;
		JetTable table;
		if (!zip.Extract("WDPROFILE.MDB", data, error) || !database.Open(data, error) || !database.ReadTable("Profile_DB", table, error))
		{
			result.messages.push_back("WDPROFILE.MDB: " + error);
			return;
		}
		for (size_t row = 0; row < table.rows.size(); ++row)
		{
			const string name = Trim(table.Get(row, "Profil_Text"));
			const int routeId = table.GetInt(row, "P_FS_ID");
			const string events = Trim(table.Get(row, "Profil_Events"));
			if (routeId <= 0 || events.empty())
			{
				if (!name.empty())
				{
					result.messages.push_back("Driving profile " + name + " not imported: " + (routeId <= 0 ? "no route" : "no events"));
				}
				continue;
			}
			// P_Lok_ID: 0 basic profile for all locos, -1 loco type pattern (P_Lok_Text), else the loco
			const int locoId = table.GetInt(row, "P_Lok_ID");
			// Profil_Events: events separated by '@', fields by '|': "contact>time" ("0061>01.5", "d" for a distance), action, ...
			vector<ProfileEvent> profile;
			for (auto& eventText : Split(events, '@'))
			{
				const vector<string> fields = Split(eventText, '|');
				const size_t separator = fields.empty() ? string::npos : fields[0].find('>');
				if (fields.size() < 2 || separator == string::npos)
				{
					continue;
				}
				ProfileEvent event;
				event.contact = ToInt(fields[0].substr(0, separator));
				const string time = fields[0].substr(separator + 1);
				event.distance = !time.empty() && time.back() == 'd';
				// RailControl has no distances: a distance in cm is converted to the time at an assumed speed
				const double seconds = event.distance ? std::atof(time.c_str()) / AssumedSpeedCmPerSecond : std::atof(time.c_str());
				event.delay = static_cast<Delay>(std::min(std::max(seconds * 10 + 0.5, 0.0), 65535.0));
				event.action = Trim(fields[1]);
				event.fields = fields;
				profile.push_back(event);
			}
			if (profile.empty())
			{
				result.messages.push_back("Driving profile " + name + " not imported: no readable event");
				continue;
			}
			if (locoId == 0)
			{
				routeProfiles[routeId] = profile;
			}
			WdpProfile wdpProfile;
			wdpProfile.name = Named(name);
			wdpProfile.routeId = routeId;
			wdpProfile.locoId = locoId;
			wdpProfile.locoText = Trim(table.Get(row, "P_Lok_Text"));
			wdpProfile.events = profile;
			wdpProfiles.push_back(wdpProfile);
		}
	}

	void WinDigipetImport::ImportRoutes(Result& result)
	{
		const map<string,TrackID> tracks = manager.TrackListIdByName();
		const map<string,DataModel::AccessoryConfig> switches = manager.SwitchConfigByName();
		const map<string,DataModel::AccessoryConfig> signals = manager.SignalConfigByName();
		const map<string,DataModel::AccessoryConfig> accessories = manager.AccessoryConfigByName();
		const map<string,DataModel::Feedback*> feedbacks = manager.FeedbackListByName();
		const map<string,DataModel::Route*> existingRoutes = manager.RouteListByName();
		const map<string,DataModel::Turntable*> turntables = manager.TurntableListByName();
		importedRoutes.clear();
		routeStartContacts.clear();
		bool matrixReported = false;
		std::map<int,string> blockLimits; // destination contact -> imported restrictions for the report
		for (auto& route : SplitReversingRoutes(result))
		{
			importedRoutes[route.id].push_back(std::make_pair(route.name, route.destinationContact));
			if (!route.part)
			{
				routeStartContacts[route.id] = route.startContact;
			}
			if (existingRoutes.count(route.name))
			{
				++result.skipped;
				continue;
			}
			if (route.cells.empty())
			{
				result.messages.push_back("Route " + route.name + " skipped: no recorded track");
				++result.skipped;
				continue;
			}
			TrackID fromTrack = TrackNone;
			TrackID toTrack = TrackNone;
			Orientation fromOrientation = OrientationRight;
			Orientation toOrientation = OrientationRight;
			set<string> behindTracks;
			map<string,Orientation> trackOrientations;
			bool reverses = false;
			string blockReason;
			const bool automode = FindBlocks(route, fromTrack, fromOrientation, toTrack, toOrientation, behindTracks, trackOrientations, reverses, blockReason);

			typedef std::pair<DataModel::ObjectIdentifier,DataModel::Relation::Data> StateOfObject;
			vector<StateOfObject> switchStates;
			vector<StateOfObject> accessoryStates;
			vector<StateOfObject> trackStates;
			vector<StateOfObject> signalStates;
			set<string> used;
			set<TrackID> usedTracks;
			bool complete = true;
			// the first cell of a double slip switch defines the state of both drives, the second cell is used as fallback
			for (unsigned int pass = 0; pass < 2; ++pass)
			{
				for (auto& cell : route.cells)
				{
					if ((pass == 1) != (cell.type == 'k'))
					{
						continue;
					}
					const CellPosition position(cell.x, cell.y);
					auto turntableItems = cellItems.find(position);
					if (turntableItems != cellItems.end())
					{
						for (auto& item : turntableItems->second)
						{
							if (item.type != ObjectTypeTurntable || !used.insert(item.name).second)
							{
								continue;
							}
							auto turntable = turntables.find(item.name);
							if (turntable == turntables.end())
							{
								complete = false;
								continue;
							}
							switchStates.push_back(StateOfObject(DataModel::ObjectIdentifier(ObjectTypeTurntable, turntable->second->GetID()),
								static_cast<DataModel::Relation::Data>(item.drive)));
						}
					}
					auto track = trackCells.find(position);
					if (track != trackCells.end())
					{
						const string& trackName = plannedTracks[track->second].name;
						auto id = tracks.find(trackName);
						if (id != tracks.end() && !behindTracks.count(trackName) && id->second != fromTrack && id->second != toTrack && usedTracks.insert(id->second).second)
						{
							auto orientation = trackOrientations.find(trackName);
							trackStates.push_back(StateOfObject(DataModel::ObjectIdentifier(ObjectTypeTrack, id->second),
								orientation == trackOrientations.end() ? OrientationRight : orientation->second));
						}
						// the track linked to the feedback of the contact is the same section
						auto feedbackTrack = feedbackTracks.find(plannedTracks[track->second].contact);
						if (id != tracks.end() && !behindTracks.count(trackName) && feedbackTrack != feedbackTracks.end())
						{
							auto feedbackId = tracks.find(feedbackTrack->second);
							if (feedbackId != tracks.end() && feedbackId->second != fromTrack && feedbackId->second != toTrack
								&& usedTracks.insert(feedbackId->second).second)
							{
								auto orientation = trackOrientations.find(feedbackTrack->second);
								if (orientation == trackOrientations.end())
								{
									orientation = trackOrientations.find(trackName);
								}
								trackStates.push_back(StateOfObject(DataModel::ObjectIdentifier(ObjectTypeTrack, feedbackId->second),
									orientation == trackOrientations.end() ? OrientationRight : orientation->second));
							}
						}
						// accessories and signals drawn on the track were moved next to it, they are still part of the route
					}
					auto items = cellItems.find(position);
					if (items == cellItems.end())
					{
						continue;
					}
					for (auto& item : items->second)
					{
						if (!used.insert(item.name).second)
						{
							continue;
						}
						switch (item.type)
						{
							case ObjectTypeSwitch:
							{
								auto config = switches.find(item.name);
								if (config == switches.end())
								{
									complete = false;
									break;
								}
								switchStates.push_back(StateOfObject(config->second.GetObjectIdentifier(), SwitchState(item, cell.state)));
								break;
							}

							case ObjectTypeSignal:
							{
								auto config = signals.find(item.name);
								if (config == signals.end())
								{
									complete = false;
									break;
								}
								signalStates.push_back(StateOfObject(config->second.GetObjectIdentifier(), SignalState(item, cell.state)));
								break;
							}

							case ObjectTypeAccessory:
							{
								auto config = accessories.find(item.name);
								if (config == accessories.end())
								{
									complete = false;
									break;
								}
								accessoryStates.push_back(StateOfObject(config->second.GetObjectIdentifier(),
									cell.state == 2 ? DataModel::AccessoryStateOn : DataModel::AccessoryStateOff));
								break;
							}

							default:
								break;
						}
					}
				}
			}

			// switches first, then accessories and tracks, signals at last
			vector<DataModel::Relation*> relationsAtLock;
			Priority priority = 1;
			for (auto states : { &switchStates, &accessoryStates, &trackStates, &signalStates })
			{
				for (auto& state : *states)
				{
					relationsAtLock.push_back(new DataModel::Relation(&manager,
						DataModel::ObjectIdentifier(ObjectTypeRoute, RouteNone),
						state.first,
						DataModel::Relation::RelationTypeRouteAtLock,
						priority++,
						state.second));
				}
			}
			const vector<DataModel::Relation*> noRelations;

			FeedbackID feedbackStop = FeedbackNone;
			FeedbackID feedbackReduced = FeedbackNone;
			auto feedback = feedbacks.find(FeedbackName(route.destinationContact));
			if (feedback != feedbacks.end())
			{
				feedbackStop = feedback->second->GetID();
			}
			if (route.reducedContact > 0 && route.reducedContact != route.destinationContact)
			{
				feedback = feedbacks.find(FeedbackName(route.reducedContact));
				if (feedback != feedbacks.end())
				{
					feedbackReduced = feedback->second->GetID();
				}
			}

			DataModel::Route::Speed speed = DataModel::Route::SpeedTravel;
			FeedbackID feedbackCreep = FeedbackNone;
			Delay reducedDelay = 0;
			Delay creepDelay = 0;
			Delay stopDelay = 0;
			auto profile = routeProfiles.find(route.id);
			if (profile != routeProfiles.end() && route.part)
			{
				result.checks.push_back("Route " + route.name + ": the driving profile of the Win-Digipet route is not imported for the split route");
			}
			else if (profile != routeProfiles.end())
			{
				// speeds of the profile: >= 60 travel, >= 25 reduced, else creeping; the speed at the start contact is the
				// speed of the route, later speed levels below it set the feedbacks to reduce and to creep
				int lastLevel = DataModel::Route::SpeedTravel;
				bool reducedSet = false;
				bool creepSet = false;
				bool stopSet = false;
				for (auto& event : profile->second)
				{
					const string feedbackName = FeedbackName(event.contact);
					auto eventFeedback = feedbacks.find(feedbackName);
					const FeedbackID eventFeedbackId = eventFeedback == feedbacks.end() ? FeedbackNone : eventFeedback->second->GetID();
					const Delay eventDelay = event.delay;
					if (event.action == "STOP")
					{
						if (!stopSet && eventFeedbackId != FeedbackNone)
						{
							feedbackStop = eventFeedbackId;
							stopDelay = eventDelay;
							stopSet = true;
						}
						continue;
					}
					if (event.action.size() == 4 && event.action[0] == 'V' && std::isdigit(static_cast<unsigned char>(event.action[1])))
					{
						const int eventSpeed = ToInt(event.action.substr(1));
						if (eventSpeed == 0)
						{
							// stopping within the route is imported as driving profile
							continue;
						}
						const int level = SpeedLevel(eventSpeed);
						if (event.contact == route.startContact && !reducedSet && !creepSet)
						{
							speed = static_cast<DataModel::Route::Speed>(level);
						}
						else if (level == DataModel::Route::SpeedReduced && lastLevel > level && !reducedSet && !creepSet && eventFeedbackId != FeedbackNone)
						{
							feedbackReduced = eventFeedbackId;
							reducedDelay = eventDelay;
							reducedSet = true;
						}
						else if (level == DataModel::Route::SpeedCreeping && lastLevel > level && !creepSet && eventFeedbackId != FeedbackNone)
						{
							feedbackCreep = eventFeedbackId;
							creepDelay = eventDelay;
							creepSet = true;
						}
						lastLevel = level;
						continue;
					}
					// other events are imported as driving profile
				}
			}

			// restrictions of the destination block
			TrainType trainType = route.trainType;
			Length maxTrainLength = 0;
			auto block = blocks.find(route.destinationContact);
			if (block != blocks.end())
			{
				string limits;
				maxTrainLength = BlockLength(block->second);
				if (maxTrainLength)
				{
					limits = "trains up to " + to_string(maxTrainLength) + " cm";
				}
				if (!block->second.matrix.empty())
				{
					DataModel::Timetable::Entry allowed;
					string notImported;
					const string matrixText = TimetableMatrix(block->second.matrix, allowed, notImported);
					route.propulsion = static_cast<Propulsion>(route.propulsion & allowed.propulsions);
					trainType = static_cast<TrainType>(trainType & allowed.trainTypes);
					if (!matrixText.empty())
					{
						limits += (limits.empty() ? "" : ", ") + matrixText;
					}
					if (!notImported.empty())
					{
						limits += (limits.empty() ? "" : ", ") + string("vehicle matrix not imported: ") + notImported;
					}
				}
				if (block->second.maxSpeed > 0)
				{
					const DataModel::Route::Speed maxSpeed = SpeedLevel(block->second.maxSpeed);
					speed = std::min(speed, maxSpeed);
					limits += (limits.empty() ? "" : ", ") + string("up to ") + to_string(block->second.maxSpeed) + " km/h";
				}
				if (!limits.empty())
				{
					blockLimits[route.destinationContact] = BlockText(route.destinationContact) + ": " + limits;
				}
			}

			string saveResult;
			if (!manager.RouteSave(RouteNone, route.name, DataModel::Route::DefaultDelay, DataModel::Route::PushpullTypeBoth,
				route.propulsion, trainType, 0, maxTrainLength, relationsAtLock, noRelations, noRelations,
				DataModel::LayoutItem::VisibleNo, 0, 0, layer,
				(automode && feedbackStop != FeedbackNone) ? AutomodeYes : AutomodeNo,
				fromTrack, fromOrientation, toTrack, toOrientation, speed,
				feedbackReduced, reducedDelay, feedbackCreep, creepDelay, feedbackStop, stopDelay, FeedbackNone, 0, RouteNone, saveResult))
			{
				for (auto relation : relationsAtLock)
				{
					delete relation;
				}
				result.messages.push_back("Route " + route.name + ": " + saveResult);
				++result.skipped;
				continue;
			}
			++result.routesCreated;
			if (!route.matrixNote.empty())
			{
				if (!matrixReported)
				{
					result.checks.push_back("Routes with vehicle type restriction (Win-Digipet vehicle matrix, NurLokTyp): the byte layout is"
						" not documented and only assumed, check each route below. RailControl checks the propulsion and the train type,"
						" locos with unknown propulsion use every route.");
					matrixReported = true;
				}
				result.checks.push_back(route.matrixNote);
			}
			if (reverses)
			{
				result.checks.push_back("Route " + route.name + ": the train changes its direction within the route at contact RM "
					+ to_string(route.reducedContact) + ", RailControl can not do this. Created without automode, split it into two routes");
			}
			else if (!automode && route.startContact == route.destinationContact)
			{
				result.checks.push_back("Route " + route.name + ": start and destination are the same block (move within the block), created without automode");
			}
			else if (!automode)
			{
				result.checks.push_back("Route " + route.name + ": start or destination block not found"
					+ (blockReason.empty() ? string() : " (" + blockReason + ")") + ", created without automode");
			}
			if (!complete)
			{
				result.messages.push_back("Route " + route.name + ": not all switches and signals found");
			}
		}
		if (!blockLimits.empty())
		{
			string text;
			for (auto& limit : blockLimits)
			{
				text += (text.empty() ? "" : "; ") + limit.second;
			}
			result.checks.push_back("Restrictions of blocks, set in the routes that end there (the meaning of the block settings is derived"
				" from the project data, the length is the sum of all contacts of the block): " + text);
		}
		string distances;
		for (auto& block : blocks)
		{
			if (!block.second.distances.empty())
			{
				distances += (distances.empty() ? "" : "; ") + BlockText(block.first) + ": " + block.second.distances;
			}
		}
		if (!distances.empty())
		{
			result.messages.push_back("Block settings that are probably the distances of signal and platform in cm are not imported,"
				" set the delay of the stop in the routes if necessary: " + distances);
		}
	}

	void WinDigipetImport::ImportTractions(const ZipArchive& zip, Result& result)
	{
		if (!zip.Find("TRACTION2.DAT"))
		{
			return;
		}
		string data;
		string error;
		if (!zip.Extract("TRACTION2.DAT", data, error))
		{
			result.messages.push_back("TRACTION2.DAT: " + error);
			return;
		}
		const string text = JetDatabase::Cp1252ToUtf8(reinterpret_cast<const uint8_t*>(data.data()), data.size());
		const map<string,DataModel::LocoConfig> existing = manager.MultipleUnitConfigByName();
		string trains;
		// one traction per line: lead loco ID#?#?#name#settings#vehicle ID/orientation|...#?
		for (auto& line : Split(text, '\n'))
		{
			const vector<string> fields = Split(Trim(line), '#');
			if (fields.size() < 6)
			{
				continue;
			}
			const string name = Trim(fields[3]);
			if (name.empty())
			{
				continue;
			}
			vector<LocoID> locos;
			vector<WagonID> wagonIds;
			unsigned int unknownVehicles = 0;
			string leadName;
			for (auto& member : Split(fields[5], '|'))
			{
				const vector<string> parts = Split(member, '/');
				if (parts.empty() || Trim(parts[0]).empty())
				{
					continue;
				}
				const int vehicleId = ToInt(parts[0]);
				auto wagon = wagonIdsById.find(vehicleId);
				if (wagon != wagonIdsById.end())
				{
					if (std::find(wagonIds.begin(), wagonIds.end(), wagon->second) == wagonIds.end())
					{
						wagonIds.push_back(wagon->second);
					}
					continue;
				}
				auto locoName = locoNamesById.find(vehicleId);
				if (locoName == locoNamesById.end())
				{
					++unknownVehicles;
					continue;
				}
				const DataModel::LocoConfig loco = manager.GetLocoByName(locoName->second);
				if (loco.GetType() != LocoTypeLoco)
				{
					++unknownVehicles;
					continue;
				}
				if (std::find(locos.begin(), locos.end(), loco.GetLocoID()) != locos.end())
				{
					continue;
				}
				if (locos.empty())
				{
					leadName = locoName->second;
				}
				locos.push_back(loco.GetLocoID());
			}
			// a multiple unit needs two locos, a train one loco and wagons
			if (locos.empty() || (locos.size() < 2 && wagonIds.empty()))
			{
				if (!locos.empty())
				{
					// timetables use the name of the traction for the loco
					tractionNames[TractionKey(name)] = leadName;
				}
				result.messages.push_back("Traction " + name + " skipped: " + to_string(locos.size()) + " loco and "
					+ to_string(wagonIds.size()) + " wagons, a train needs a loco and wagons, a multiple unit two locos");
				++result.skipped;
				continue;
			}
			// a traction is often named like its loco, RailControl needs unique names for locos and multiple units
			string unitName = name;
			if (manager.GetLocoByName(unitName).GetType() != LocoTypeNone)
			{
				unitName += " (Zug)";
			}
			tractionNames[TractionKey(name)] = unitName;
			if (existing.count(unitName))
			{
				++result.skipped;
				continue;
			}
			const DataModel::LocoConfig lead = manager.GetLocoByName(leadName);
			Length locoLength = 0;
			for (auto locoId : locos)
			{
				locoLength += manager.GetLoco(locoId).GetLength();
			}
			vector<DataModel::Relation*> slaves;
			Priority locoPriority = 1;
			for (auto locoId : locos)
			{
				slaves.push_back(new DataModel::Relation(&manager,
					DataModel::ObjectIdentifier(ObjectTypeMultipleUnit, MultipleUnitNone),
					DataModel::ObjectIdentifier(ObjectTypeLoco, locoId),
					DataModel::Relation::RelationTypeMultipleUnitLoco,
					locoPriority++));
			}
			vector<DataModel::Relation*> wagonRelations;
			Priority priority = 1;
			for (auto wagonId : wagonIds)
			{
				wagonRelations.push_back(new DataModel::Relation(&manager,
					DataModel::ObjectIdentifier(ObjectTypeMultipleUnit, MultipleUnitNone),
					DataModel::ObjectIdentifier(ObjectTypeWagon, wagonId),
					DataModel::Relation::RelationTypeMultipleUnitWagon,
					priority++));
			}
			string saveResult;
			if (!manager.MultipleUnitSave(MultipleUnitNone, unitName, ControlNone, "", AddressDefault, AddressNone, locoLength, true,
				MaxSpeed, DefaultTravelSpeed, DefaultReducedSpeed, DefaultCreepingSpeed, lead.GetTrainType(),
				lead.GetFunctionStates(), slaves, wagonRelations, saveResult))
			{
				for (auto slave : slaves)
				{
					delete slave;
				}
				for (auto wagonRelation : wagonRelations)
				{
					delete wagonRelation;
				}
				result.messages.push_back("Traction " + name + ": " + saveResult);
				++result.skipped;
				continue;
			}
			++result.multipleUnitsCreated;
			if (!wagonIds.empty())
			{
				const map<string,DataModel::LocoConfig> savedUnits = manager.MultipleUnitConfigByName();
				auto saved = savedUnits.find(unitName);
				trains += (trains.empty() ? "" : ", ") + unitName + " (" + to_string(locos.size()) + " loco, " + to_string(wagonIds.size())
					+ " wagons" + (saved == savedUnits.end() ? string() : ", " + to_string(saved->second.GetLength()) + " cm") + ")";
			}
			string check = (wagonIds.empty() ? "Multiple unit " : "Train ") + unitName + ": the direction of the single vehicles is not imported, the functions are those of the first loco";
			if (unknownVehicles > 0)
			{
				check += ", " + to_string(unknownVehicles) + " vehicles not found";
			}
			result.checks.push_back(check);
		}
		if (!trains.empty())
		{
			result.checks.push_back("Tractions with wagons imported as trains (multiple unit with wagons), length and train type are calculated from the vehicles: " + trains);
		}
	}

	void WinDigipetImport::ImportJourneys(const ZipArchive& zip, Result& result)
	{
		if (!zip.Find("WDZUGFAHRTEN.MDB"))
		{
			return;
		}
		string data;
		string error;
		JetDatabase database;
		JetTable table;
		if (!zip.Extract("WDZUGFAHRTEN.MDB", data, error) || !database.Open(data, error) || !database.ReadTable("Zugfahrten", table, error))
		{
			result.messages.push_back("WDZUGFAHRTEN.MDB: " + error);
			return;
		}
		const map<string,DataModel::Route*> routeList = manager.RouteListByName();
		const map<string,DataModel::Journey*> existingJourneys = manager.JourneyListByName();
		for (size_t row = 0; row < table.rows.size(); ++row)
		{
			const string text = Trim(table.Get(row, "ZF_Text"));
			const string description = Trim(table.Get(row, "ZF_Beschreibung"));
			string name = description.empty() ? text : text + " " + description;
			if (name.empty())
			{
				name = "Journey " + table.Get(row, "ZF_ID");
			}
			name = Named(name);
			journeyNames[ToInt(table.Get(row, "ZF_ID"))] = name;
			if (existingJourneys.count(name))
			{
				++result.skipped;
				continue;
			}
			// ZF_Fahrten: stages separated by '@', alternative routes of a stage by '/', each "text #route ID"
			vector<DataModel::Journey::Stage> stages;
			map<RouteID,int> destinationContacts;
			string missing;
			for (auto& stageText : Split(table.Get(row, "ZF_Fahrten"), '@'))
			{
				// a split route is driven as consecutive stages
				vector<DataModel::Journey::Stage> parts;
				for (auto& alternative : Split(stageText, '/'))
				{
					const size_t hash = alternative.find('#');
					if (hash == string::npos || Trim(alternative.substr(hash + 1)).empty())
					{
						continue;
					}
					const int wdpRoute = ToInt(Trim(alternative.substr(hash + 1)));
					auto imported = importedRoutes.find(wdpRoute);
					if (imported == importedRoutes.end())
					{
						missing += (missing.empty() ? "" : ", ") + Trim(alternative.substr(0, hash));
						continue;
					}
					vector<RouteID> routeIds;
					for (auto& part : imported->second)
					{
						auto route = routeList.find(part.first);
						if (route == routeList.end())
						{
							break;
						}
						routeIds.push_back(route->second->GetID());
						destinationContacts[route->second->GetID()] = part.second;
					}
					if (routeIds.size() != imported->second.size())
					{
						missing += (missing.empty() ? "" : ", ") + Trim(alternative.substr(0, hash));
						continue;
					}
					if (parts.empty())
					{
						parts.resize(routeIds.size());
					}
					if (parts.size() != routeIds.size())
					{
						missing += (missing.empty() ? "" : ", ") + Trim(alternative.substr(0, hash));
						continue;
					}
					for (size_t part = 0; part < routeIds.size(); ++part)
					{
						parts[part].push_back(routeIds[part]);
					}
				}
				for (auto& part : parts)
				{
					stages.push_back(part);
				}
			}
			if (stages.empty())
			{
				result.messages.push_back("Journey " + name + " skipped: no imported route");
				++result.skipped;
				continue;
			}
			if (!missing.empty())
			{
				result.messages.push_back("Journey " + name + ": routes not found: " + missing);
			}
			const DataModel::Route* firstRoute = manager.GetRoute(stages.front().front());
			const DataModel::Route* lastRoute = manager.GetRoute(stages.back().front());
			const TrackID fromTrack = firstRoute ? firstRoute->GetFromTrack() : TrackNone;
			const TrackID toTrack = lastRoute ? lastRoute->GetToTrack() : TrackNone;

			// ZF_ZHalt: stops separated by '$', each contact~?~?~?~stop time in seconds~...
			map<TrackID,Pause> stops;
			for (auto& stopText : Split(table.Get(row, "ZF_ZHalt"), '$'))
			{
				const vector<string> fields = Split(stopText, '~');
				if (fields.size() < 5 || ToInt(fields[0]) <= 0)
				{
					continue;
				}
				const int contact = ToInt(fields[0]);
				const int time = std::min(std::max(ToInt(fields[4]), 0), 255);
				TrackID stopTrack = TrackNone;
				for (auto& destination : destinationContacts)
				{
					if (destination.second != contact)
					{
						continue;
					}
					const DataModel::Route* route = manager.GetRoute(destination.first);
					if (route)
					{
						stopTrack = route->GetToTrack();
						break;
					}
				}
				if (stopTrack == TrackNone)
				{
					result.messages.push_back("Journey " + name + ": stop at contact RM " + to_string(contact) + " not found");
					continue;
				}
				stops[stopTrack] = static_cast<Pause>(time);
			}

			string saveResult;
			if (!manager.JourneySave(JourneyNone, name, fromTrack, toTrack, stages, stops, saveResult))
			{
				result.messages.push_back("Journey " + name + ": " + saveResult);
				++result.skipped;
				continue;
			}
			++result.journeysCreated;
			if (!stops.empty())
			{
				result.checks.push_back("Journey " + name + ": stop times are taken as seconds");
			}
		}
	}

	void WinDigipetImport::ImportTimetables(const ZipArchive& zip, Result& result)
	{
		const string extension = ".fam";
		// file names without folder, the ZIP archive may contain backslashes
		map<string,const ZipArchive::Entry*> files;
		vector<string> containers;
		for (auto& zipEntry : zip.GetEntries())
		{
			const size_t separator = zipEntry.name.find_last_of("/\\");
			const string fileName = separator == string::npos ? zipEntry.name : zipEntry.name.substr(separator + 1);
			const string lowerName = ToLower(fileName);
			if (lowerName.size() > extension.size() && lowerName.compare(lowerName.size() - extension.size(), extension.size(), extension) == 0)
			{
				files[fileName.substr(0, fileName.size() - extension.size())] = &zipEntry;
			}
			else if (lowerName.compare(0, 4, "fam_") == 0)
			{
				string data;
				string error;
				if (!zip.Extract(zipEntry, data, error))
				{
					result.messages.push_back(fileName + ": " + error);
					continue;
				}
				containers.push_back(JetDatabase::Cp1252ToUtf8(reinterpret_cast<const uint8_t*>(data.data()), data.size()));
			}
		}

		map<string,vector<TimetableLine>> timetableLines;
		for (auto& file : files)
		{
			string data;
			string error;
			if (!zip.Extract(*file.second, data, error))
			{
				result.messages.push_back("Timetable " + file.first + ": " + error);
				continue;
			}
			vector<TimetableLine> lines = ParseTimetable(JetDatabase::Cp1252ToUtf8(reinterpret_cast<const uint8_t*>(data.data()), data.size()));
			if (!lines.empty())
			{
				timetableLines[file.first] = lines;
			}
		}

		for (auto& file : timetableLines)
		{
			ImportTimetable(file.first, { &file.second }, result);
		}

		// FAM_<name>.dat: "<name>.FAM|<file>.FAM|<file>.FAM" if a timetable opens other timetables together with itself
		for (auto& container : containers)
		{
			for (auto& line : Split(container, '\n'))
			{
				vector<string> names;
				for (auto& name : Split(Trim(line), '|'))
				{
					if (name.size() > extension.size() && ToLower(name.substr(name.size() - extension.size())) == extension)
					{
						names.push_back(name.substr(0, name.size() - extension.size()));
					}
				}
				if (names.size() < 2)
				{
					continue;
				}
				string parts;
				vector<const vector<TimetableLine>*> lines;
				for (auto& name : names)
				{
					auto file = timetableLines.find(name);
					if (file != timetableLines.end())
					{
						lines.push_back(&file->second);
						parts += (parts.empty() ? "" : ", ") + name;
					}
				}
				if (lines.empty() || timetableLines.count(names.front()))
				{
					continue;
				}
				if (ImportTimetable(names.front(), lines, result))
				{
					result.checks.push_back("Timetable " + names.front() + ": contains the entries of " + parts);
				}
			}
		}
	}

	vector<WinDigipetImport::TimetableLine> WinDigipetImport::ParseTimetable(const string& text)
	{
		// lines with 37 or 77 fields separated by '@'
		const size_t FieldTime = 0;
		const size_t FieldFlags = 1;
		const size_t FieldStart = 2;
		const size_t FieldRoute = 3;
		const size_t FieldRouteId = 4;
		const size_t FieldProfile = 5;
		const size_t FieldOptions = 8;
		const size_t FieldFollowUpsFirst = 9;
		const size_t FieldFollowUpsLast = 28;
		const size_t FieldId = 32;
		const size_t FieldLastLoco = 35;
		// parts of FieldOptions separated by '|'
		const size_t OptionMatrix = 27;
		const size_t OptionMacro = 47;
		const size_t OptionConditions = 74;
		const size_t OptionStops = 78;
		const string partSeparator = "\u00A7";

		vector<TimetableLine> lines;
		for (auto& lineText : Split(text, '\n'))
		{
			const vector<string> fields = Split(lineText, '@');
			if (fields.size() <= FieldId)
			{
				continue;
			}
			const vector<string> options = Split(fields[FieldOptions], '|');
			TimetableLine line;
			line.routeId = ToInt(fields[FieldRouteId]);
			line.macro = options.size() > OptionMacro ? Trim(options[OptionMacro]) : "";
			if (line.routeId == 0 && line.macro.find(partSeparator + "P/") == string::npos)
			{
				continue; // headline
			}
			line.id = ToInt(fields[FieldId]);
			line.routeText = Trim(fields[FieldRoute]);
			line.journey = line.routeText.compare(0, 2, "[]") == 0;
			line.startContact = ToInt(fields[FieldStart]);
			line.profile = Trim(fields[FieldProfile]);

			const vector<string> flags = Split(fields[FieldFlags], '|');
			line.flags = flags[0];
			line.timed = line.flags.find('w') != string::npos;
			DataModel::Timetable::TimeFromString(Trim(fields[FieldTime]), line.minute);
			if (flags.size() > 3)
			{
				line.weekdays = static_cast<unsigned char>(ToInt(flags[1]) & DataModel::Timetable::EveryDay);
				const int interval = ToInt(flags[2]); // hhmm
				line.interval = static_cast<unsigned short>(interval / 100 * 60 + interval % 100);
				line.count = static_cast<unsigned short>(std::max(ToInt(flags[3]), 1));
			}

			// "--" is a delay after the arrival
			const size_t FlagDelay = 6;
			if (line.flags.find("--") != string::npos && flags.size() > FlagDelay)
			{
				line.delay = static_cast<unsigned int>(std::min(std::max(ToInt(flags[FlagDelay]), 0), 9999));
			}

			line.matrix = options.size() > OptionMatrix ? Trim(options[OptionMatrix]) : "";
			if (line.matrix == "NO")
			{
				line.matrix.clear();
			}
			if (options.size() > OptionConditions)
			{
				// nodes separated by '#', each "<id>§<parent group>§<data>§", the first one is the root group
				for (auto& nodeText : Split(options[OptionConditions], '#'))
				{
					vector<string> parts;
					size_t start = 0;
					for (size_t end = nodeText.find(partSeparator); end != string::npos; end = nodeText.find(partSeparator, start))
					{
						parts.push_back(Trim(nodeText.substr(start, end - start)));
						start = end + partSeparator.size();
					}
					parts.push_back(Trim(nodeText.substr(start)));
					if (parts.size() > 2 && !parts[0].empty())
					{
						line.conditions.push_back({ parts[0], parts[1], parts[2] });
					}
				}
				// a loco condition in the root group with "and" is imported as loco of the entry
				if (!line.conditions.empty() && line.conditions[0].data == "U")
				{
					const string root = line.conditions[0].id;
					auto isLoco = [&root](const TimetableLine::ConditionNode& node)
					{
						return node.id[0] == 'N' && node.parent == root && node.data.compare(0, 2, "3/") == 0;
					};
					auto loco = std::find_if(line.conditions.begin(), line.conditions.end(), isLoco);
					if (loco != line.conditions.end())
					{
						line.locoName = Trim(Split(loco->data, '/')[1]);
						line.conditions.erase(loco);
					}
				}
				if (line.conditions.size() < 2)
				{
					line.conditions.clear();
				}
			}
			if (options.size() > OptionStops)
			{
				// stops separated by '$', each contact~?~condition~?~stop time in seconds~...
				for (auto& stopText : Split(options[OptionStops], '$'))
				{
					const vector<string> stop = Split(stopText, '~');
					if (stop.size() < 5 || ToInt(stop[0]) <= 0)
					{
						continue;
					}
					line.stops[ToInt(stop[0])] = static_cast<Pause>(std::min(std::max(ToInt(stop[4]), 0), 255));
					line.stopConditions |= stop[2].find('#') != string::npos;
				}
			}
			for (size_t field = FieldFollowUpsFirst; field <= FieldFollowUpsLast; ++field)
			{
				// "-> # 31|24||0||"
				const vector<string> followUp = Split(fields[field], '|');
				if (followUp.size() > 1 && ToInt(followUp[1]) > 0)
				{
					line.followUps.push_back(ToInt(followUp[1]));
				}
			}
			if (fields.size() > FieldLastLoco)
			{
				line.lastLoco = Trim(fields[FieldLastLoco].substr(0, fields[FieldLastLoco].find(partSeparator)));
			}
			lines.push_back(line);
		}
		return lines;
	}

	bool WinDigipetImport::TimetableConditions(const vector<TimetableLine::ConditionNode>& nodes, const TimetableLine::ConditionNode& node, const bool negated,
		const map<int,set<TrackID>>& tracks, const map<string,DataModel::Feedback*>& feedbacks, ConditionGroups& groups) const
	{
		using DataModel::Timetable;
		const size_t maxGroups = 32;
		auto add = [&groups](const Timetable::ConditionType type, const DataModel::ObjectIdentifier& object, const bool newGroup)
		{
			Timetable::Condition condition;
			condition.type = type;
			condition.object = object;
			if (newGroup)
			{
				groups.push_back({});
			}
			groups.back().push_back(condition);
		};
		auto addTracks = [&](const int contact, const Timetable::ConditionType type, const Timetable::ConditionType negatedType)
		{
			// a contact may belong to several tracks: a train on one of them, no train on all of them
			auto contactTracks = tracks.find(contact);
			if (contactTracks == tracks.end())
			{
				return false;
			}
			bool first = true;
			for (auto trackId : contactTracks->second)
			{
				add(negated ? negatedType : type, DataModel::ObjectIdentifier(ObjectTypeTrack, trackId), first || negated);
				first = false;
			}
			return true;
		};

		const vector<string> fields = Split(node.data, '/');
		switch (node.id[0])
		{
			case 'G':
			{
				vector<const TimetableLine::ConditionNode*> children;
				for (auto& child : nodes)
				{
					if (child.parent == node.id && child.id != node.id)
					{
						children.push_back(&child);
					}
				}
				const bool isNot = node.data == "N";
				if (children.empty() || (!isNot && node.data != "U" && node.data != "O") || (isNot && children.size() != 1))
				{
					return false;
				}
				if (isNot)
				{
					return TimetableConditions(nodes, *children[0], !negated, tracks, feedbacks, groups);
				}
				const bool all = (node.data == "U") != negated;
				ConditionGroups result;
				for (size_t child = 0; child < children.size(); ++child)
				{
					ConditionGroups childGroups;
					if (!TimetableConditions(nodes, *children[child], negated, tracks, feedbacks, childGroups))
					{
						return false;
					}
					if (all || child == 0)
					{
						result.insert(result.end(), childGroups.begin(), childGroups.end());
					}
					else
					{
						// (a and b) or (c and d) = (a or c) and (a or d) and (b or c) and (b or d)
						ConditionGroups product;
						for (auto& left : result)
						{
							for (auto& right : childGroups)
							{
								product.push_back(left);
								product.back().insert(product.back().end(), right.begin(), right.end());
							}
						}
						result = product;
					}
					if (result.size() > maxGroups)
					{
						return false;
					}
				}
				groups.insert(groups.end(), result.begin(), result.end());
				return true;
			}

			case 'K':
				// "<loco>/<contact>/0", loco 0 is any train
				if (fields.size() < 3 || ToInt(fields[0]) != 0 || ToInt(fields[1]) <= 0 || ToInt(fields[2]) != 0)
				{
					return false;
				}
				return addTracks(ToInt(fields[1]), Timetable::ConditionTrainOnTrack, Timetable::ConditionNoTrainOnTrack);

			case 'f':
				// "2/1/0//2/071/0/0//0/-1": any route or journey is running to contact 71
				if (fields.size() != 11 || node.data.compare(0, 9, "2/1/0//2/") != 0 || ToInt(fields[5]) <= 0
					|| fields[6] != "0" || fields[7] != "0" || !fields[8].empty() || fields[9] != "0" || fields[10] != "-1")
				{
					return false;
				}
				return addTracks(ToInt(fields[5]), Timetable::ConditionTrainToTrack, Timetable::ConditionNoTrainToTrack);

			case 'R':
			{
				// "<contact>/<occupied>/<free>"
				if (fields.size() < 3 || (fields[1] == "1") == (fields[2] == "1"))
				{
					return false;
				}
				auto feedback = feedbacks.find(FeedbackName(ToInt(fields[0])));
				if (feedback == feedbacks.end())
				{
					return false;
				}
				const bool occupied = (fields[1] == "1") != negated;
				add(occupied ? Timetable::ConditionFeedbackOccupied : Timetable::ConditionFeedbackFree,
					DataModel::ObjectIdentifier(ObjectTypeFeedback, feedback->second->GetID()), true);
				return true;
			}

			default:
				return false;
		}
	}

	string WinDigipetImport::TimetableConditionsText(const vector<DataModel::Timetable::Condition>& conditions) const
	{
		static const char* const names[DataModel::Timetable::ConditionTypes] =
		{
			"train on ", "no train on ", "train driving to ", "no train driving to ", "occupied ", "free "
		};
		string text;
		for (auto& condition : conditions)
		{
			const ObjectID id = condition.object.GetObjectID();
			text += (text.empty() ? "" : (condition.orPrevious ? " or " : " and ")) + string(names[condition.type])
				+ (condition.object.GetObjectType() == ObjectTypeTrack ? manager.GetTrackName(id) : manager.GetFeedbackName(id));
		}
		return text;
	}

	string WinDigipetImport::TimetableMatrix(const string& matrix, DataModel::Timetable::Entry& entry, string& notImported) const
	{
		// 4 groups of 4 decimal digits like the vehicle type of a loco, followed by an unknown digit
		if (matrix.size() < MatrixColumns * 4)
		{
			notImported = "unknown format " + matrix;
			return "";
		}
		vector<unsigned int> masks = ParseLokTyp(matrix);
		const unsigned int allEntries = (1u << MatrixEntries) - 1;
		string text;
		string indistinguishableNames;
		unsigned int allowed = 0;
		unsigned int indistinguishable = 0;
		if (MatrixRestriction(0, masks[0], allowed, indistinguishable))
		{
			entry.propulsions = static_cast<Propulsion>(allowed);
			text = "only vehicle types " + MatrixEntryNames(0, masks[0]);
			if (indistinguishable)
			{
				indistinguishableNames = MatrixEntryNames(0, indistinguishable);
			}
		}
		if (MatrixRestriction(1, masks[1], allowed, indistinguishable))
		{
			// TrainTypeUnknown allows no train
			entry.trainTypes = static_cast<TrainType>(allowed);
			text += (text.empty() ? "" : ", ") + string("only train types ") + MatrixEntryNames(1, masks[1]);
			if (indistinguishable)
			{
				indistinguishableNames += (indistinguishableNames.empty() ? "" : ", ") + MatrixEntryNames(1, indistinguishable);
			}
		}
		if (!indistinguishableNames.empty())
		{
			text += "; RailControl can not distinguish the forbidden " + indistinguishableNames + " from allowed types";
		}
		if ((masks[2] & allEntries) != allEntries || (masks[3] & allEntries) != allEntries)
		{
			notImported = "restriction of length and epoch";
		}
		return text;
	}

	MacroID WinDigipetImport::TimetableMacro(const string& text, Result& result, string& unknown)
	{
		// "M0", "P/060/016/628/609/1/1622/0" (x, y, symbol, address, state, ...), "00001" separated by a paragraph sign
		vector<std::pair<DataModel::ObjectIdentifier,DataModel::Relation::Data>> states;
		string name;
		for (auto& part : Split(text, '\xA7'))
		{
			// the paragraph sign has two bytes in UTF-8, the first one is still at the end of the part
			const vector<string> fields = Split(part, '/');
			if (fields.size() < 6 || fields[0] != "P")
			{
				continue;
			}
			const int state = ToInt(fields[5]);
			const string position = to_string(ToInt(fields[1])) + "/" + to_string(ToInt(fields[2]));
			auto items = cellItems.find(CellPosition(ToInt(fields[1]), ToInt(fields[2])));
			bool found = false;
			if (items != cellItems.end())
			{
				for (auto& item : items->second)
				{
					if (item.type != ObjectTypeAccessory)
					{
						continue;
					}
					auto accessories = manager.AccessoryConfigByName();
					auto accessory = accessories.find(item.name);
					if (accessory == accessories.end())
					{
						continue;
					}
					const bool on = state == 2;
					states.push_back(std::make_pair(accessory->second.GetObjectIdentifier(),
						static_cast<DataModel::Relation::Data>(on ? DataModel::AccessoryStateOn : DataModel::AccessoryStateOff)));
					name += (name.empty() ? "" : ", ") + item.name + (on ? " on" : " off");
					found = true;
					break;
				}
			}
			if (!found)
			{
				unknown += (unknown.empty() ? "" : ", ") + position;
			}
		}
		if (states.empty())
		{
			return MacroNone;
		}
		const map<string,DataModel::Macro*> existingMacros = manager.MacroListByName();
		auto existing = existingMacros.find(name);
		if (existing != existingMacros.end())
		{
			return existing->second->GetID();
		}
		vector<DataModel::Relation*> steps;
		Priority priority = 1;
		for (auto& state : states)
		{
			steps.push_back(new DataModel::Relation(&manager,
				DataModel::ObjectIdentifier(ObjectTypeMacro, MacroNone),
				state.first,
				DataModel::Relation::RelationTypeMacroStep,
				priority++,
				state.second));
		}
		string saveResult;
		if (!manager.MacroSave(MacroNone, name, steps, saveResult))
		{
			result.messages.push_back("Macro " + name + ": " + saveResult);
			return MacroNone;
		}
		++result.macrosCreated;
		result.checks.push_back("Macro " + name + ": created for a timetable, check the state of the accessories");
		const map<string,DataModel::Macro*> macros = manager.MacroListByName();
		auto created = macros.find(name);
		return created == macros.end() ? MacroNone : created->second->GetID();
	}

	void WinDigipetImport::TimetableJourneyStops(const JourneyID journeyId, const map<int,Pause>& timetableStops, string& notFound, string& different)
	{
		DataModel::Journey* journey = manager.GetJourney(journeyId);
		if (!journey || timetableStops.empty())
		{
			return;
		}
		const map<string,DataModel::Route*> routeList = manager.RouteListByName();
		map<RouteID,int> contacts;
		for (auto& imported : importedRoutes)
		{
			for (auto& part : imported.second)
			{
				auto route = routeList.find(part.first);
				if (route != routeList.end())
				{
					contacts[route->second->GetID()] = part.second;
				}
			}
		}
		map<TrackID,Pause> stops = journey->GetStops();
		bool changed = false;
		for (auto& stop : timetableStops)
		{
			TrackID trackId = TrackNone;
			for (auto& stage : journey->GetStages())
			{
				for (auto routeId : stage)
				{
					auto contact = contacts.find(routeId);
					const DataModel::Route* route = manager.GetRoute(routeId);
					if (trackId == TrackNone && route && contact != contacts.end() && contact->second == stop.first)
					{
						trackId = route->GetToTrack();
					}
				}
			}
			const string contactText = "RM " + to_string(stop.first);
			if (trackId == TrackNone)
			{
				notFound += (notFound.empty() ? "" : ", ") + contactText;
				continue;
			}
			auto existing = stops.find(trackId);
			if (existing == stops.end())
			{
				stops[trackId] = stop.second;
				changed = true;
			}
			else if (existing->second != stop.second)
			{
				different += (different.empty() ? "" : ", ") + contactText;
			}
		}
		if (!changed)
		{
			return;
		}
		string saveResult;
		if (!manager.JourneySave(journeyId, journey->GetName(), journey->GetFromTrack(), journey->GetToTrack(),
			vector<DataModel::Journey::Stage>(journey->GetStages()), stops, saveResult))
		{
			notFound += (notFound.empty() ? "" : ", ") + saveResult;
		}
	}

	bool WinDigipetImport::ImportTimetable(const string& fileName, const vector<const vector<TimetableLine>*>& files, Result& result)
	{
		const string name = Named(fileName);
		const string timetableText = "Timetable " + name;
		if (manager.TimetableListByName().count(name))
		{
			++result.skipped;
			return false;
		}
		const map<string,DataModel::Route*> routeList = manager.RouteListByName();
		const map<string,DataModel::Journey*> journeyList = manager.JourneyListByName();
		const map<string,LocoID> locos = manager.LocoIdsByName();
		const map<string,DataModel::LocoConfig> multipleUnits = manager.MultipleUnitConfigByName();

		auto add = [](string& list, const string& text)
		{
			list += (list.empty() ? "" : ", ") + text;
		};
		string missing;
		string noAutomode;
		string conditions;
		string unknownConditions;
		string matrix;
		string unknownMatrix;
		string delays;
		string profiles;
		string stopConditions;
		string lastLocos;
		string unknownFollowUps;
		string unknownStops;
		string differentStops;
		string unknownMacros;
		string unknownLocos;
		string locoEntries;

		const map<string,DataModel::Feedback*> feedbacks = manager.FeedbackListByName();
		map<int,set<TrackID>> contactTracks;
		for (auto& imported : importedRoutes)
		{
			for (auto& part : imported.second)
			{
				auto route = routeList.find(part.first);
				if (route != routeList.end() && route->second->GetToTrack() != TrackNone)
				{
					contactTracks[part.second].insert(route->second->GetToTrack());
				}
			}
		}

		vector<DataModel::Timetable::Entry> entries;
		for (auto lines : files)
		{
			struct Imported
			{
				const TimetableLine* line;
				size_t lastEntry;
				int destinationContact;
			};
			vector<Imported> importedLines;
			map<int,unsigned short> numbers; // Win-Digipet line ID -> number of the first entry of the line
			map<int,int> startContacts; // Win-Digipet line ID -> start contact
			for (auto& line : *lines)
			{
				const string lineText = line.routeText.empty() ? "macro" : line.routeText;
				DataModel::Timetable::Entry entry;
				entry.timed = line.timed;
				entry.minute = line.timed ? line.minute : 0;
				entry.weekdays = line.weekdays;
				entry.interval = line.interval;
				entry.count = line.count;
				if (!line.locoName.empty())
				{
					auto traction = tractionNames.find(TractionKey(line.locoName));
					const string locoName = traction == tractionNames.end() ? line.locoName : traction->second;
					auto loco = locos.find(locoName);
					auto multipleUnit = multipleUnits.find(locoName);
					if (loco != locos.end())
					{
						entry.loco = DataModel::ObjectIdentifier(ObjectTypeLoco, loco->second);
					}
					else if (multipleUnit != multipleUnits.end())
					{
						entry.loco = multipleUnit->second.GetObjectIdentifier();
					}
					else
					{
						add(unknownLocos, lineText + " (" + line.locoName + ")");
						continue;
					}
					add(locoEntries, lineText + " (" + line.locoName + (locoName == line.locoName ? "" : " = " + locoName) + ")");
				}

				entry.delay = static_cast<unsigned short>(line.delay);
				if (line.delay > 0)
				{
					add(delays, lineText + " (" + to_string(line.delay) + " s)");
				}
				if (!line.matrix.empty())
				{
					string notImported;
					const string text = TimetableMatrix(line.matrix, entry, notImported);
					if (!text.empty())
					{
						add(matrix, lineText + " (" + text + ")");
					}
					if (!notImported.empty())
					{
						add(unknownMatrix, lineText + " (" + notImported + ")");
					}
				}
				if (!line.conditions.empty())
				{
					ConditionGroups groups;
					if (TimetableConditions(line.conditions, line.conditions[0], false, contactTracks, feedbacks, groups))
					{
						for (auto& group : groups)
						{
							for (size_t condition = 0; condition < group.size(); ++condition)
							{
								entry.conditions.push_back(group[condition]);
								entry.conditions.back().orPrevious = condition > 0;
							}
						}
						add(conditions, lineText + " (" + TimetableConditionsText(entry.conditions) + ")");
					}
					else
					{
						add(unknownConditions, lineText);
					}
				}

				vector<DataModel::Timetable::Entry> lineEntries;
				int destinationContact = 0;
				if (line.routeId == 0)
				{
					entry.action = DataModel::ObjectIdentifier(ObjectTypeMacro, TimetableMacro(line.macro, result, unknownMacros));
					if (entry.action.GetObjectID() == MacroNone)
					{
						continue;
					}
					if (!line.timed)
					{
						add(missing, "macro without start time");
						continue;
					}
					lineEntries.push_back(entry);
				}
				else if (line.journey)
				{
					auto journeyName = journeyNames.find(line.routeId);
					auto journey = journeyName == journeyNames.end() ? journeyList.end() : journeyList.find(journeyName->second);
					if (journey == journeyList.end())
					{
						add(missing, lineText);
						continue;
					}
					const JourneyID journeyId = journey->second->GetID();
					TimetableJourneyStops(journeyId, line.stops, unknownStops, differentStops);
					entry.action = DataModel::ObjectIdentifier(ObjectTypeJourney, journeyId);
					const size_t separator = line.routeText.find('>');
					destinationContact = separator == string::npos ? 0 : ToInt(line.routeText.substr(separator + 1));
					lineEntries.push_back(entry);
				}
				else
				{
					auto imported = importedRoutes.find(line.routeId);
					if (imported == importedRoutes.end())
					{
						add(missing, lineText);
						continue;
					}
					set<int> usedStops;
					for (auto& part : imported->second)
					{
						auto route = routeList.find(part.first);
						if (route == routeList.end())
						{
							lineEntries.clear();
							break;
						}
						if (route->second->GetAutomode() != AutomodeYes)
						{
							add(noAutomode, part.first);
						}
						DataModel::Timetable::Entry partEntry = entry;
						if (!lineEntries.empty())
						{
							// only the first part of a split route has a start time, a delay and conditions
							partEntry.timed = false;
							partEntry.minute = 0;
							partEntry.interval = 0;
							partEntry.count = 1;
							partEntry.delay = 0;
							partEntry.conditions.clear();
						}
						partEntry.action = DataModel::ObjectIdentifier(ObjectTypeRoute, route->second->GetID());
						destinationContact = part.second;
						auto stop = line.stops.find(part.second);
						if (stop != line.stops.end())
						{
							partEntry.stop = stop->second;
							usedStops.insert(stop->first);
						}
						lineEntries.push_back(partEntry);
					}
					if (lineEntries.empty())
					{
						add(missing, lineText);
						continue;
					}
					for (auto& stop : line.stops)
					{
						if (!usedStops.count(stop.first))
						{
							add(unknownStops, "RM " + to_string(stop.first) + " (" + lineText + ")");
						}
					}
				}

				numbers[line.id] = static_cast<unsigned short>(entries.size() + 1);
				startContacts[line.id] = line.startContact;
				for (size_t part = 0; part < lineEntries.size(); ++part)
				{
					lineEntries[part].number = static_cast<unsigned short>(entries.size() + 1);
					if (part + 1 < lineEntries.size())
					{
						lineEntries[part].followUps.push_back(static_cast<unsigned short>(entries.size() + 2));
					}
					entries.push_back(lineEntries[part]);
				}
				importedLines.push_back({ &line, entries.size() - 1, destinationContact });

				if (line.stopConditions && line.locoName.empty())
				{
					add(stopConditions, lineText);
				}
				if (!line.profile.empty() && line.profile.compare(0, 2, "1 ") != 0)
				{
					add(profiles, lineText + " (" + line.profile + ")");
				}
				if (!line.lastLoco.empty())
				{
					auto traction = tractionNames.find(TractionKey(line.lastLoco));
					add(lastLocos, lineText + " (" + line.lastLoco + (traction == tractionNames.end() || traction->second == line.lastLoco ? "" : " = " + traction->second) + ")");
				}
			}

			for (auto& imported : importedLines)
			{
				if (imported.line->followUps.empty())
				{
					continue;
				}
				// follow-ups that are all possible lines need no restriction
				size_t possibleLines = 0;
				for (auto& start : startContacts)
				{
					possibleLines += start.second != 0 && start.second == imported.destinationContact;
				}
				set<unsigned short> followUps;
				bool found = true;
				for (auto id : imported.line->followUps)
				{
					auto number = numbers.find(id);
					if (number == numbers.end())
					{
						found = false;
						continue;
					}
					if (startContacts[id] == imported.destinationContact)
					{
						followUps.insert(number->second);
					}
				}
				if (!found)
				{
					add(unknownFollowUps, imported.line->routeText);
				}
				if (!followUps.empty() && followUps.size() < possibleLines)
				{
					entries[imported.lastEntry].followUps.assign(followUps.begin(), followUps.end());
				}
			}
		}

		auto report = [&timetableText](vector<string>& list, const string& text, const string& items)
		{
			if (!items.empty())
			{
				list.push_back(timetableText + ": " + text + ": " + items);
			}
		};
		report(result.messages, "routes and journeys not imported", missing);
		report(result.messages, "entries with unknown locos not imported", unknownLocos);
		report(result.messages, "stops not found", unknownStops);
		report(result.messages, "accessories of macros not found at the positions", unknownMacros);
		if (entries.empty())
		{
			result.messages.push_back(timetableText + " skipped: no imported entry");
			++result.skipped;
			return false;
		}

		bool timed = false;
		unsigned short startMinute = DataModel::Timetable::MinutesPerDay;
		for (auto& entry : entries)
		{
			if (entry.timed)
			{
				timed = true;
				startMinute = std::min(startMinute, entry.minute);
			}
		}
		// one minute before the first entry
		startMinute = timed
			? static_cast<unsigned short>((startMinute + DataModel::Timetable::MinutesPerDay - 1) % DataModel::Timetable::MinutesPerDay)
			: static_cast<unsigned short>(DataModel::Timetable::DefaultStartMinute);
		string saveResult;
		if (!manager.TimetableSave(TimetableNone, name, startMinute, DataModel::Timetable::DefaultFactor, entries, saveResult))
		{
			result.messages.push_back(timetableText + ": " + saveResult);
			++result.skipped;
			return false;
		}
		++result.timetablesCreated;
		report(result.checks, "routes without automode are not used", noAutomode);
		report(result.checks, "entries for one loco only", locoEntries);
		report(result.checks, "conditions, the meaning is derived from the project data (\"or\" is evaluated before \"and\")", conditions);
		report(result.messages, "conditions not imported, the entries are used without them", unknownConditions);
		report(result.checks, "conditions of stops are not imported", stopConditions);
		report(result.checks, "vehicle matrix", matrix);
		report(result.messages, "vehicle matrix not completely imported", unknownMatrix);
		report(result.checks, "waiting time after the arrival on the start track", delays);
		report(result.checks, "the entries use the basic driving profile", profiles);
		report(result.checks, "follow-ups without an imported entry", unknownFollowUps);
		report(result.checks, "the stops of the journey are kept, they differ from the timetable at", differentStops);
		report(result.checks, "imported for every loco, last driven in Win-Digipet by", lastLocos);
		return true;
	}

	LocoID WinDigipetImport::MacroLoco(const int reference) const
	{
		// Win-Digipet macros reference a loco, try the loco ID first, then the digital address
		auto name = locoNamesById.find(reference);
		if (name == locoNamesById.end())
		{
			name = locoNamesByAddress.find(reference);
			if (name == locoNamesByAddress.end())
			{
				return LocoNone;
			}
		}
		const DataModel::LocoConfig loco = manager.GetLocoByName(name->second);
		return loco.GetType() == LocoTypeLoco ? loco.GetLocoID() : LocoNone;
	}

	void WinDigipetImport::MacroLocoSteps(const string& field, vector<DataModel::Relation*>& steps, Priority& priority, string& unknownLocos) const
	{
		for (auto& function : Split(field, '/'))
		{
			const size_t sign = function.find_first_of("+-");
			if (sign == string::npos || sign == 0)
			{
				continue;
			}
			const int reference = ToInt(function.substr(0, sign));
			const int number = ToInt(function.substr(sign + 1));
			const LocoID locoId = MacroLoco(reference);
			if (locoId == LocoNone || number < 0 || number > 31)
			{
				unknownLocos += (unknownLocos.empty() ? "" : ", ") + function.substr(0, sign);
				continue;
			}
			steps.push_back(new DataModel::Relation(&manager,
				DataModel::ObjectIdentifier(ObjectTypeMacro, MacroNone),
				DataModel::ObjectIdentifier(ObjectTypeLoco, locoId),
				DataModel::Relation::RelationTypeMacroStep,
				priority++,
				DataModel::Macro::LocoStepData(static_cast<ObjectID>(number),
					function[sign] == '+' ? DataModel::LocoFunctionStateOn : DataModel::LocoFunctionStateOff)));
		}
	}

	namespace
	{
		// "W0%A7Sound%5CAb6%2Emp3" -> "W0\xA7Sound\\Ab6.mp3" (bytes in Windows-1252)
		string UrlDecode(const string& text)
		{
			string decoded;
			for (size_t i = 0; i < text.size(); ++i)
			{
				if (text[i] == '%' && i + 2 < text.size() && std::isxdigit(static_cast<unsigned char>(text[i + 1])) && std::isxdigit(static_cast<unsigned char>(text[i + 2])))
				{
					decoded += static_cast<char>(std::strtol(text.substr(i + 1, 2).c_str(), nullptr, 16));
					i += 2;
					continue;
				}
				decoded += text[i];
			}
			return decoded;
		}

		bool IsFunctionField(const string& field)
		{
			if (field.size() < 2 || (field[0] != 'f' && field[0] != 'F'))
			{
				return false;
			}
			for (size_t i = 1; i < field.size(); ++i)
			{
				if (!std::isdigit(static_cast<unsigned char>(field[i])))
				{
					return false;
				}
			}
			return true;
		}
	}

	void WinDigipetImport::ImportProfiles(Result& result)
	{
		if (wdpProfiles.empty())
		{
			return;
		}
		const map<string,DataModel::Feedback*> feedbacks = manager.FeedbackListByName();
		const map<string,LocoID> locos = manager.LocoIdsByName();
		const map<string,DataModel::Profile*> existingProfiles = manager.ProfileListByName();
		map<string,RouteID> routeIds;
		for (auto& route : manager.RouteListByName())
		{
			routeIds[route.first] = route.second->GetID();
		}
		bool functionsImported = false;
		for (auto& wdpProfile : wdpProfiles)
		{
			const string profileText = "Driving profile " + wdpProfile.name;
			if (existingProfiles.count(wdpProfile.name))
			{
				++result.skipped;
				continue;
			}
			auto imported = importedRoutes.find(wdpProfile.routeId);
			if (imported == importedRoutes.end())
			{
				result.messages.push_back(profileText + " not imported: the route has not been imported");
				continue;
			}
			if (imported->second.size() != 1)
			{
				result.messages.push_back(profileText + " not imported: the route is split at its direction change");
				continue;
			}
			auto routeId = routeIds.find(imported->second[0].first);
			if (routeId == routeIds.end())
			{
				result.messages.push_back(profileText + " not imported: route " + imported->second[0].first + " not found");
				continue;
			}

			DataModel::Profile::Scope scope = DataModel::Profile::ScopeAll;
			LocoID locoId = LocoNone;
			TrainType trainTypes = TrainTypeUnknown;
			if (wdpProfile.locoId == -1)
			{
				// the loco import sets the train type cargo for locos with "Güter" or "Rangier" in the description
				if (LocoTrainType(wdpProfile.locoText) != TrainTypeCargoLocal)
				{
					result.messages.push_back(profileText + " not imported: loco pattern " + wdpProfile.locoText + " can not be mapped to train types");
					continue;
				}
				scope = DataModel::Profile::ScopeTrainType;
				trainTypes = TrainTypeCargo;
				result.checks.push_back(profileText + ": loco pattern " + wdpProfile.locoText + " imported as profile for all cargo train types, check the train types of the locos");
			}
			else if (wdpProfile.locoId != 0)
			{
				auto locoName = locoNamesById.find(wdpProfile.locoId);
				auto loco = locoName == locoNamesById.end() ? locos.end() : locos.find(locoName->second);
				if (loco == locos.end())
				{
					result.messages.push_back(profileText + " not imported: loco " + to_string(wdpProfile.locoId) + " has not been imported");
					continue;
				}
				scope = DataModel::Profile::ScopeLoco;
				locoId = loco->second;
			}

			auto startContact = routeStartContacts.find(wdpProfile.routeId);
			vector<DataModel::Profile::Event> events;
			set<unsigned int> functionsOn; // functions of the last snapshot
			string notImported;
			bool distance = false;
			unsigned int macroNumber = 0;
			// Win-Digipet does not keep the events of one contact in time order ("0016>060.0d" before "0016>01.0"),
			// the snapshots of the loco functions need the time order
			vector<ProfileEvent> wdpEvents = wdpProfile.events;
			for (size_t first = 0; first < wdpEvents.size(); )
			{
				size_t last = first + 1;
				while (last < wdpEvents.size() && wdpEvents[last].contact == wdpEvents[first].contact)
				{
					++last;
				}
				std::stable_sort(wdpEvents.begin() + first, wdpEvents.begin() + last,
					[](const ProfileEvent& a, const ProfileEvent& b) { return a.delay < b.delay; });
				first = last;
			}
			for (auto& wdpEvent : wdpEvents)
			{
				const string contactText = "RM " + to_string(wdpEvent.contact);
				const string feedbackName = FeedbackName(wdpEvent.contact);
				DataModel::Profile::Event event;
				if (wdpEvent.contact == 0 || (startContact != routeStartContacts.end() && wdpEvent.contact == startContact->second))
				{
					event.feedback = FeedbackNone;
				}
				else
				{
					auto feedback = feedbacks.find(feedbackName);
					if (feedback == feedbacks.end())
					{
						notImported += (notImported.empty() ? "" : ", ") + contactText + " (feedback not found)";
						continue;
					}
					event.feedback = feedback->second->GetID();
				}
				event.delay = wdpEvent.delay;
				distance |= wdpEvent.distance;
				const string& action = wdpEvent.action;

				if (action == "STOP" || (action.size() == 4 && action[0] == 'V' && std::isdigit(static_cast<unsigned char>(action[1]))))
				{
					const int speed = action == "STOP" ? 0 : ToInt(action.substr(1));
					event.action = DataModel::Profile::ActionSpeedLevel;
					event.value = speed == 0 ? DataModel::Profile::SpeedLevelStop
						: (speed >= 60 ? DataModel::Profile::SpeedLevelTravel
						: (speed >= 25 ? DataModel::Profile::SpeedLevelReduced : DataModel::Profile::SpeedLevelCreeping));
					events.push_back(event);
				}
				else if (action == "<< >>")
				{
					event.action = DataModel::Profile::ActionOrientation;
					event.value = OrientationChange;
					events.push_back(event);
				}
				else if (action == "SWITCH")
				{
					const string payload = wdpEvent.fields.size() > 2 ? wdpEvent.fields[2] : "";
					const string decoded = JetDatabase::Cp1252ToUtf8(reinterpret_cast<const uint8_t*>(UrlDecode(payload).data()), UrlDecode(payload).size());
					const string separator = "\xC2\xA7"; // section sign in UTF-8
					const size_t start = decoded.find(separator);
					if (decoded.compare(0, 2, "W0") == 0 && start != string::npos)
					{
						// sound: W0§Sound\Ab6.mp3/0/100/0
						string file = decoded.substr(start + separator.size());
						file = file.substr(0, file.find('/'));
						if (!file.empty())
						{
							event.action = DataModel::Profile::ActionSound;
							event.file = file;
							events.push_back(event);
							result.checks.push_back(profileText + ": sound " + file + " is played on the server, copy the sound files into the sound directory and select the sound device in the settings");
							continue;
						}
					}
					string text = decoded;
					std::replace(text.begin(), text.end(), '\n', ' ');
					notImported += (notImported.empty() ? "" : ", ") + contactText + " SWITCH " + text;
					continue;
				}
				else if (action != "OHNE_V" && !action.empty())
				{
					notImported += (notImported.empty() ? "" : ", ") + contactText + " " + action;
				}

				// functions of the driving loco: events of loco profiles hold a snapshot, field 3 is "F+" or "F-" and
				// field 3 + n is "f<n>" while function n is on and empty while it is off. The first snapshot switches
				// the listed functions on, later snapshots switch the changed functions on or off.
				if (wdpEvent.fields.size() > 3 && (wdpEvent.fields[3] == "F+" || wdpEvent.fields[3] == "F-"))
				{
					set<unsigned int> functionsNow;
					for (size_t field = 4; field < wdpEvent.fields.size(); ++field)
					{
						const string functionText = Trim(wdpEvent.fields[field]);
						if (IsFunctionField(functionText) && functionText[0] == 'f')
						{
							functionsNow.insert(static_cast<unsigned int>(ToInt(functionText.substr(1))));
						}
					}
					vector<std::pair<unsigned int,bool>> changes;
					for (auto number : functionsOn)
					{
						if (!functionsNow.count(number))
						{
							changes.push_back(std::make_pair(number, false));
						}
					}
					for (auto number : functionsNow)
					{
						if (!functionsOn.count(number))
						{
							changes.push_back(std::make_pair(number, true));
						}
					}
					functionsOn = functionsNow;
					for (auto& change : changes)
					{
						DataModel::Profile::Event functionEvent = event;
						functionEvent.action = DataModel::Profile::ActionFunction;
						functionEvent.value = change.first;
						functionEvent.value2 = change.second ? 1 : 0;
						functionEvent.file.clear();
						events.push_back(functionEvent);
						functionsImported = true;
					}
				}

				// functions of other locos (coaches with function decoders): "012+15/078+15/" in field 5 of basic profiles
				if (wdpEvent.fields.size() > 5 && wdpEvent.fields[5].find_first_of("+-") != string::npos)
				{
					vector<DataModel::Relation*> steps;
					Priority priority = 1;
					string unknownLocos;
					MacroLocoSteps(wdpEvent.fields[5], steps, priority, unknownLocos);
					if (!unknownLocos.empty())
					{
						result.checks.push_back(profileText + " " + contactText + ": loco references " + unknownLocos
							+ " match neither a Win-Digipet loco ID nor a digital address, add the loco functions manually");
					}
					if (steps.empty())
					{
						continue;
					}
					const string macroName = wdpProfile.name + " " + contactText + " #" + to_string(++macroNumber);
					string saveResult;
					if (!manager.MacroSave(MacroNone, macroName, steps, saveResult))
					{
						result.messages.push_back("Macro " + macroName + ": " + saveResult);
						continue;
					}
					++result.macrosCreated;
					const map<string,DataModel::Macro*> macros = manager.MacroListByName();
					auto macro = macros.find(macroName);
					if (macro == macros.end())
					{
						continue;
					}
					DataModel::Profile::Event macroEvent = event;
					macroEvent.action = DataModel::Profile::ActionMacro;
					macroEvent.value = macro->second->GetID();
					macroEvent.value2 = 0;
					macroEvent.file.clear();
					events.push_back(macroEvent);
				}
			}

			if (events.empty())
			{
				result.messages.push_back(profileText + " not imported: no event can be imported");
				continue;
			}
			string saveResult;
			if (!manager.ProfileSave(ProfileNone, wdpProfile.name, routeId->second, scope, locoId, trainTypes, events, saveResult))
			{
				result.messages.push_back(profileText + ": " + saveResult);
				++result.skipped;
				continue;
			}
			++result.profilesCreated;
			if (!notImported.empty())
			{
				result.messages.push_back(profileText + ": events not imported: " + notImported);
			}
			if (distance)
			{
				result.checks.push_back(profileText + ": delays given as distance are converted to time at "
					+ to_string(static_cast<int>(AssumedSpeedCmPerSecond)) + " cm/s, check them");
			}
		}
		if (functionsImported)
		{
			result.checks.push_back("Driving profiles: each event of Win-Digipet lists the loco functions that are on, the import switches a function on when it is listed and off when it is no longer listed, check the loco functions of the profiles");
		}
	}

	void WinDigipetImport::ImportMacros(const ZipArchive& zip, Result& result)
	{
		if (!zip.Find("WDPROFILE.MDB"))
		{
			return;
		}
		string data;
		string error;
		JetDatabase database;
		JetTable table;
		if (!zip.Extract("WDPROFILE.MDB", data, error) || !database.Open(data, error) || !database.ReadTable("Makro_DB", table, error))
		{
			result.messages.push_back("WDPROFILE.MDB: " + error);
			return;
		}
		const map<string,DataModel::Macro*> existingMacros = manager.MacroListByName();
		for (size_t row = 0; row < table.rows.size(); ++row)
		{
			const string macroText = Trim(table.Get(row, "Profil_Text"));
			const string events = Trim(table.Get(row, "Profil_Events"));
			// "!Neues Makro !" is the template of Win-Digipet, "*" a placeholder
			if (macroText.empty() || macroText == "*" || macroText == "!Neues Makro !" || events.empty())
			{
				continue;
			}
			const string name = Named(macroText);
			if (existingMacros.count(name))
			{
				++result.skipped;
				continue;
			}
			// Profil_Events: events separated by '@', fields by '|': time ("---->02.0"), ..., loco functions ("012+15/078-15/")
			vector<DataModel::Relation*> steps;
			Priority priority = 1;
			int lastTime = 0; // 0.1 s
			string unknownLocos;
			bool unknownEvents = false;
			for (auto& event : Split(events, '@'))
			{
				const vector<string> fields = Split(event, '|');
				if (fields.size() < 6)
				{
					continue;
				}
				string timeText = fields[0];
				timeText.erase(0, timeText.find_first_not_of("->"));
				const int time = static_cast<int>(std::atof(timeText.c_str()) * 10 + 0.5);
				if (time > lastTime)
				{
					steps.push_back(new DataModel::Relation(&manager,
						DataModel::ObjectIdentifier(ObjectTypeMacro, MacroNone),
						DataModel::ObjectIdentifier(ObjectTypePause, ObjectNone),
						DataModel::Relation::RelationTypeMacroStep,
						priority++,
						static_cast<DataModel::Relation::Data>(std::min(time - lastTime, 0xFFFF))));
					lastTime = time;
				}
				MacroLocoSteps(fields[5], steps, priority, unknownLocos);
				for (size_t field = 1; field < fields.size(); ++field)
				{
					if (field == 1 || field == 4 || field == 5 || field == 12)
					{
						continue;
					}
					if (!Trim(fields[field]).empty())
					{
						unknownEvents = true;
					}
				}
			}
			string saveResult;
			if (!manager.MacroSave(MacroNone, name, steps, saveResult))
			{
				result.messages.push_back("Macro " + name + ": " + saveResult);
				++result.skipped;
				continue;
			}
			++result.macrosCreated;
			if (!unknownLocos.empty())
			{
				result.checks.push_back("Macro " + name + ": loco references " + unknownLocos
					+ " match neither a Win-Digipet loco ID nor a digital address, add the loco functions manually");
			}
			if (unknownEvents)
			{
				result.checks.push_back("Macro " + name + ": only pauses and loco functions are imported, check the other events");
			}
		}
	}

	string WinDigipetImport::CreateSwitch(const PlanEntry& entry, const string& name, const Address address,
		const bool threeWay, const Options& options, Result& result)
	{
		if (manager.SwitchConfigByName().count(name))
		{
			result.messages.push_back("Switch " + name + " skipped: already exists");
			++result.skipped;
			return name;
		}
		const string shared = SharedItem(ObjectTypeSwitch, address, name, entry);
		if (!shared.empty())
		{
			return shared;
		}
		unsigned int entrySide;
		unsigned int branchSide;
		SwitchSides(entry, entrySide, branchSide);
		// the diverging track is on the left side if it is 90 degrees counter clockwise of the travel direction
		static const map<unsigned int,unsigned int> leftOfTravel = {
			{ SideNorth, SideWest }, { SideEast, SideNorth }, { SideSouth, SideEast }, { SideWest, SideSouth } };
		const DataModel::AccessoryType type = threeWay ? DataModel::SwitchTypeThreeWay
			: (leftOfTravel.at(Opposite(entrySide)) == branchSide ? DataModel::SwitchTypeLeft : DataModel::SwitchTypeRight);
		string saveResult;
		if (!manager.SwitchSave(SwitchNone, name, static_cast<DataModel::LayoutItem::LayoutPosition>(entry.x),
			static_cast<DataModel::LayoutItem::LayoutPosition>(entry.y), layer, RotationForEntrySide(entrySide),
			options.controlId, "", accessoryProtocol, address, AddressNone, type, DataModel::DefaultAccessoryPulseDuration, false, saveResult))
		{
			result.messages.push_back("Switch " + name + ": " + saveResult);
			++result.skipped;
			return name;
		}
		++result.switchesCreated;
		return name;
	}

	string WinDigipetImport::CreateSignal(const PlanEntry& entry, const string& uniqueName, const DataModel::AccessoryType type, const Options& options, Result& result)
	{
		const string name = entry.name.empty() ? Named("Signal " + to_string(entry.address1)) : uniqueName;
		if (manager.SignalConfigByName().count(name))
		{
			result.messages.push_back("Signal " + name + " skipped: already exists");
			++result.skipped;
			return name;
		}
		const string shared = SharedItem(ObjectTypeSignal, static_cast<Address>(entry.address1), name, entry);
		if (!shared.empty())
		{
			return shared;
		}
		map<DataModel::AccessoryState,DataModel::AddressOffset> offsets;
		offsets[DataModel::SignalStateStop] = 0;
		offsets[DataModel::SignalStateClear] = 1;
		if (type == DataModel::SignalTypeDeHVMain)
		{
			offsets[DataModel::SignalStateAspect2] = 2;
			offsets[DataModel::SignalStateAspect3] = 3;
		}
		// travel direction of the signal: even sub symbol eastbound / northbound, odd westbound / southbound
		const bool horizontal = (Connections(entry) != (SideNorth | SideSouth));
		const bool even = (entry.subSymbol % 2) == 0;
		const unsigned int travel = horizontal ? (even ? SideEast : SideWest) : (even ? SideNorth : SideSouth);
		string saveResult;
		if (!manager.SignalSave(SignalNone, name, static_cast<DataModel::LayoutItem::LayoutPosition>(entry.x),
			static_cast<DataModel::LayoutItem::LayoutPosition>(entry.y), layer, DataModel::LayoutItem::Height1,
			RotationForEntrySide(Opposite(travel)), options.controlId, "", accessoryProtocol, static_cast<Address>(entry.address1),
			AddressNone, type, offsets, DataModel::DefaultAccessoryPulseDuration, false, saveResult))
		{
			result.messages.push_back("Signal " + name + ": " + saveResult);
			++result.skipped;
			return name;
		}
		++result.signalsCreated;
		return name;
	}

	bool WinDigipetImport::TurntableName(const string& itemName, string& turntableName)
	{
		const string name = Trim(itemName);
		const size_t dash = name.rfind('-');
		if (dash == string::npos || dash == 0 || dash + 1 >= name.size() || !isdigit(static_cast<unsigned char>(name[dash - 1])))
		{
			return false;
		}
		for (size_t i = dash + 1; i < name.size(); ++i)
		{
			if (!isdigit(static_cast<unsigned char>(name[i])))
			{
				return false;
			}
		}
		turntableName = Trim(name.substr(0, dash));
		return true;
	}

	void WinDigipetImport::CreateTurntables(const vector<PlanEntry>& entries, const Options& options, Result& result)
	{
		map<string,vector<const PlanEntry*>> connections;
		for (auto& entry : entries)
		{
			string turntableName;
			if (entry.type == 'X' && entry.address1 > 0 && TurntableName(entry.name, turntableName))
			{
				connections[turntableName].push_back(&entry);
			}
		}
		const map<string,DataModel::Turntable*> existing = manager.TurntableListByName();
		for (auto& turntable : connections)
		{
			const string name = Named(turntable.first);
			vector<const PlanEntry*>& list = turntable.second;
			// Win-Digipet switches a connection with address and port: the first connection of an address is red, the second green
			std::stable_sort(list.begin(), list.end(), [](const PlanEntry* a, const PlanEntry* b) { return a->address1 < b->address1; });
			const int firstAddress = list.front()->address1;
			map<int,int> portsOfAddress;
			map<const PlanEntry*,int> positions;
			int maxPosition = 1;
			string positionText;
			for (auto entry : list)
			{
				const int port = portsOfAddress[entry->address1]++;
				if (port > 1)
				{
					result.messages.push_back("Turntable " + name + ": connection " + entry->name + " uses address " + to_string(entry->address1)
						+ " a third time, not imported");
					continue;
				}
				const int position = (entry->address1 - firstAddress) * 2 + port + 1;
				positions[entry] = position;
				maxPosition = std::max(maxPosition, position);
				positionText += (positionText.empty() ? "" : ", ") + entry->name + " = " + to_string(position);
			}
			if (!existing.count(name))
			{
				string saveResult;
				if (!manager.TurntableSave(TurntableNone, name, static_cast<DataModel::LayoutItem::LayoutPosition>(list.front()->x),
					static_cast<DataModel::LayoutItem::LayoutPosition>(list.front()->y), layer, DataModel::LayoutItem::Width1,
					options.controlId, accessoryProtocol, static_cast<Address>(firstAddress), static_cast<unsigned char>(maxPosition),
					DataModel::Turntable::DefaultTurnDuration, DataModel::DefaultAccessoryPulseDuration, saveResult))
				{
					result.messages.push_back("Turntable " + name + ": " + saveResult);
					++result.skipped;
					continue;
				}
				++result.turntablesCreated;
			}
			else
			{
				result.messages.push_back("Turntable " + name + " skipped: already exists");
				++result.skipped;
			}
			turntableCells.insert(CellPosition(list.front()->x, list.front()->y));
			for (auto& position : positions)
			{
				cellItems[CellPosition(position.first->x, position.first->y)] = { { ObjectTypeTurntable, name, 'X', position.second, false } };
			}
			// further connections drawn apart from the turntable (e.g. at the edge of the turntable pit) become track pieces
			for (auto& position : positions)
			{
				const PlanEntry& entry = *position.first;
				if (entry.x == list.front()->x && entry.y == list.front()->y)
				{
					continue;
				}
				unsigned int line = LineThrough(entry);
				if (line == SideNone)
				{
					const bool horizontal = (NeighbourSides(CellPosition(entry.x + 1, entry.y)) & SideWest) || (NeighbourSides(CellPosition(entry.x - 1, entry.y)) & SideEast);
					const bool vertical = (NeighbourSides(CellPosition(entry.x, entry.y + 1)) & SideNorth) || (NeighbourSides(CellPosition(entry.x, entry.y - 1)) & SideSouth);
					line = horizontal ? (SideEast | SideWest) : (vertical ? (SideNorth | SideSouth) : SideNone);
				}
				if (line != SideNone)
				{
					AddTrackFillCell(entry, line);
				}
			}
			result.checks.push_back("Turntable " + name + ": address " + to_string(firstAddress) + " is used for position 1, the positions are derived from the addresses of the connections ("
				+ positionText + "), check them with the turntable decoder");
		}
	}

	string WinDigipetImport::CreateAccessory(const PlanEntry& entry, const string& uniqueName, const CellPosition& position, const Options& options, Result& result)
	{
		const string name = entry.name.empty() ? Named("Accessory " + to_string(entry.address1)) : uniqueName;
		if (manager.AccessoryConfigByName().count(name))
		{
			result.messages.push_back("Accessory " + name + " skipped: already exists");
			++result.skipped;
			return name;
		}
		const string shared = SharedItem(ObjectTypeAccessory, static_cast<Address>(entry.address1), name, entry);
		if (!shared.empty())
		{
			return shared;
		}
		const string lowerName = ToLower(name);
		const DataModel::AccessoryType type = (Contains(lowerName, "licht") || Contains(lowerName, "beleucht"))
			? DataModel::AccessoryTypeLight : DataModel::AccessoryTypeDefault;
		string saveResult;
		if (!manager.AccessorySave(AccessoryNone, name, static_cast<DataModel::LayoutItem::LayoutPosition>(position.first),
			static_cast<DataModel::LayoutItem::LayoutPosition>(position.second), layer, DataModel::LayoutItem::Rotation0,
			options.controlId, "", accessoryProtocol, static_cast<Address>(entry.address1), AddressPortRed, AddressNone,
			type, DataModel::DefaultAccessoryPulseDuration, false, saveResult))
		{
			result.messages.push_back("Accessory " + name + ": " + saveResult);
			++result.skipped;
			return name;
		}
		++result.accessoriesCreated;
		return name;
	}
}
