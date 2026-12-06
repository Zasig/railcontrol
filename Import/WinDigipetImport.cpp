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

#include <cstdlib>
#include <map>
#include <set>

#include "DataModel/LocoConfig.h"
#include "Import/JetDatabase.h"
#include "Import/WinDigipetImport.h"
#include "Import/ZipArchive.h"
#include "Manager.h"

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

		int ToInt(const string& value)
		{
			return atoi(value.c_str());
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
		ZipArchive zip;
		string error;
		if (!zip.Open(zipData, error))
		{
			result.messages.push_back(error);
			return false;
		}
		if (!zip.Find("WDIGILOK.MDB") && !zip.Find("GPLAN.DAT"))
		{
			result.messages.push_back("No Win-Digipet project found in ZIP archive (WDIGILOK.MDB and GPLAN.DAT missing)");
			return false;
		}
		const std::map<ControlID,string> locoControls = manager.ControlListNames(Hardware::CapabilityLoco);
		const std::map<ControlID,string> accessoryControls = manager.ControlListNames(Hardware::CapabilityAccessory);
		if (locoControls.count(options.controlId) == 0 && accessoryControls.count(options.controlId) == 0)
		{
			result.messages.push_back("Control " + std::to_string(options.controlId) + " does not exist");
			return false;
		}
		accessoryProtocol = ChooseAccessoryProtocol(options.controlId);
		if (options.locos)
		{
			ImportLocos(zip, options, result);
		}
		if (options.accessories || options.feedbacks)
		{
			ImportPlan(zip, options, result);
		}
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
			if (address <= 0 || address > 0xFFFF)
			{
				result.messages.push_back("Loco " + name + " skipped: no digital address");
				++result.skipped;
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
			string saveResult;
			if (!manager.LocoSave(config, saveResult))
			{
				result.messages.push_back("Loco " + name + ": " + saveResult);
				++result.skipped;
				continue;
			}
			++result.locosCreated;
		}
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

		if (options.accessories)
		{
			set<string> done; // type + address, items can be shown more than once in the plan
			// the second cell of a double slip switch (k) carries the same addresses as the first cell (K)
			map<string,const PlanEntry*> slipSecondCells;
			for (auto& entry : entries)
			{
				if (entry.type == 'k')
				{
					slipSecondCells[to_string(entry.address1) + "/" + to_string(entry.address2)] = &entry;
				}
			}
			for (auto& entry : entries)
			{
				if (entry.address1 <= 0)
				{
					continue;
				}
				const string key = string(1, entry.type) + to_string(entry.address1) + entry.name;
				if (done.count(key))
				{
					continue;
				}
				done.insert(key);
				const string name = entry.name.empty() ? (string(1, entry.type) + " " + to_string(entry.address1)) : entry.name;
				switch (entry.type)
				{
					case 'W': // turnout
					case 'G': // turnout (other symbol set)
						CreateSwitch(entry, name, static_cast<Address>(entry.address1),
							(entry.subSymbol & 0x01) ? DataModel::SwitchTypeRight : DataModel::SwitchTypeLeft, options, result);
						break;

					case 'D': // three way turnout, uses two consecutive addresses
						if (entry.address2 != entry.address1 + 1)
						{
							result.messages.push_back("Three way switch " + name + ": addresses "
								+ to_string(entry.address1) + "/" + to_string(entry.address2) + " not consecutive, check second address");
						}
						CreateSwitch(entry, name, static_cast<Address>(entry.address1), DataModel::SwitchTypeThreeWay, options, result);
						break;

					case 'K': // double slip switch, two drives
						CreateSwitch(entry, name + " 1", static_cast<Address>(entry.address1), DataModel::SwitchTypeLeft, options, result);
						if (entry.address2 > 0)
						{
							// place the second drive on the second cell if available, otherwise both drives would share a cell
							auto second = slipSecondCells.find(to_string(entry.address1) + "/" + to_string(entry.address2));
							PlanEntry secondEntry = (second != slipSecondCells.end()) ? *second->second : entry;
							if (second == slipSecondCells.end())
							{
								secondEntry.x = entry.x + 1;
							}
							CreateSwitch(secondEntry, name + " 2", static_cast<Address>(entry.address2), DataModel::SwitchTypeRight, options, result);
						}
						break;

					case 'k': // second half of double slip switch
						break;

					case 'M': // multi aspect signal with two addresses
						CreateSignal(entry, (entry.address2 == entry.address1 + 1) ? DataModel::SignalTypeDeHVMain : DataModel::SignalTypeSimpleLeft, options, result);
						break;

					case 'V': // block signal
						CreateSignal(entry, DataModel::SignalTypeSimpleLeft, options, result);
						break;

					case 'S': // switchable item: signal or accessory
					{
						const string lowerName = ToLower(entry.name);
						const bool isSignal = entry.symbolGroup == SymbolGroupSignal
							|| Contains(lowerName, "sig")
							|| (entry.symbol >= 264 && entry.symbol <= 287);
						if (isSignal)
						{
							CreateSignal(entry, DataModel::SignalTypeSimpleLeft, options, result);
						}
						else
						{
							CreateAccessory(entry, options, result);
						}
						break;
					}

					default:
						result.messages.push_back("Item " + name + " (type " + string(1, entry.type) + ", address "
							+ to_string(entry.address1) + ") not imported: type not supported yet");
						++result.skipped;
						break;
				}
			}
		}

		if (options.feedbacks)
		{
			set<int> contacts;
			for (auto& entry : entries)
			{
				if (entry.contact > 0)
				{
					contacts.insert(entry.contact);
				}
			}
			const map<string,DataModel::FeedbackConfig> existing = manager.FeedbackConfigByName();
			for (int contact : contacts)
			{
				const string name = "RM " + to_string(contact);
				if (existing.count(name))
				{
					++result.skipped;
					continue;
				}
				string saveResult;
				if (!manager.FeedbackSave(FeedbackNone, name, DataModel::LayoutItem::VisibleNo, 0, 0, 0,
					DataModel::LayoutItem::Rotation0, options.controlId, "", static_cast<FeedbackPin>(contact),
					FeedbackDeviceNone, FeedbackBusNone, false, DataModel::FeedbackTypeDefault, RouteNone, saveResult))
				{
					result.messages.push_back("Feedback " + name + ": " + saveResult);
					++result.skipped;
					continue;
				}
				++result.feedbacksCreated;
			}
		}
	}

	void WinDigipetImport::CreateSwitch(const PlanEntry& entry, const string& name, const Address address,
		const DataModel::AccessoryType type, const Options& options, Result& result)
	{
		if (manager.SwitchConfigByName().count(name))
		{
			result.messages.push_back("Switch " + name + " skipped: already exists");
			++result.skipped;
			return;
		}
		string saveResult;
		if (!manager.SwitchSave(SwitchNone, name, static_cast<DataModel::LayoutItem::LayoutPosition>(entry.x),
			static_cast<DataModel::LayoutItem::LayoutPosition>(entry.y), LayerUndeletable, DataModel::LayoutItem::Rotation0,
			options.controlId, "", accessoryProtocol, address, AddressNone, type, DataModel::DefaultAccessoryPulseDuration, false, saveResult))
		{
			result.messages.push_back("Switch " + name + ": " + saveResult);
			++result.skipped;
			return;
		}
		++result.switchesCreated;
	}

	void WinDigipetImport::CreateSignal(const PlanEntry& entry, const DataModel::AccessoryType type, const Options& options, Result& result)
	{
		const string name = entry.name.empty() ? "Signal " + to_string(entry.address1) : entry.name;
		if (manager.SignalConfigByName().count(name))
		{
			result.messages.push_back("Signal " + name + " skipped: already exists");
			++result.skipped;
			return;
		}
		map<DataModel::AccessoryState,DataModel::AddressOffset> offsets;
		offsets[DataModel::SignalStateStop] = 0;
		offsets[DataModel::SignalStateClear] = 1;
		if (type == DataModel::SignalTypeDeHVMain)
		{
			offsets[DataModel::SignalStateAspect2] = 2;
			offsets[DataModel::SignalStateAspect3] = 3;
		}
		string saveResult;
		if (!manager.SignalSave(SignalNone, name, static_cast<DataModel::LayoutItem::LayoutPosition>(entry.x),
			static_cast<DataModel::LayoutItem::LayoutPosition>(entry.y), LayerUndeletable, DataModel::LayoutItem::Height1,
			DataModel::LayoutItem::Rotation0, options.controlId, "", accessoryProtocol, static_cast<Address>(entry.address1),
			AddressNone, type, offsets, DataModel::DefaultAccessoryPulseDuration, false, saveResult))
		{
			result.messages.push_back("Signal " + name + ": " + saveResult);
			++result.skipped;
			return;
		}
		++result.signalsCreated;
	}

	void WinDigipetImport::CreateAccessory(const PlanEntry& entry, const Options& options, Result& result)
	{
		const string name = entry.name.empty() ? "Accessory " + to_string(entry.address1) : entry.name;
		if (manager.AccessoryConfigByName().count(name))
		{
			result.messages.push_back("Accessory " + name + " skipped: already exists");
			++result.skipped;
			return;
		}
		const string lowerName = ToLower(name);
		const DataModel::AccessoryType type = (Contains(lowerName, "licht") || Contains(lowerName, "beleucht"))
			? DataModel::AccessoryTypeLight : DataModel::AccessoryTypeDefault;
		string saveResult;
		if (!manager.AccessorySave(AccessoryNone, name, static_cast<DataModel::LayoutItem::LayoutPosition>(entry.x),
			static_cast<DataModel::LayoutItem::LayoutPosition>(entry.y), LayerUndeletable, DataModel::LayoutItem::Rotation0,
			options.controlId, "", accessoryProtocol, static_cast<Address>(entry.address1), AddressPortRed, AddressNone,
			type, DataModel::DefaultAccessoryPulseDuration, false, saveResult))
		{
			result.messages.push_back("Accessory " + name + ": " + saveResult);
			++result.skipped;
			return;
		}
		++result.accessoriesCreated;
	}
}
