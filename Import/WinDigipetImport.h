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
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "DataTypes.h"
#include "DataModel/AccessoryBase.h"
#include "DataModel/LayoutItem.h"
#include "DataModel/LocoFunctions.h"
#include "DataModel/Relation.h"
#include "DataModel/Route.h"
#include "DataModel/Timetable.h"
#include "DataModel/Track.h"

class Manager;

namespace Import
{
	class ZipArchive;

	// Imports a Win-Digipet (2021) project from a ZIP archive of the project folder.
	// Locos with functions, switches, signals, accessories, feedbacks, track layout and routes.
	class WinDigipetImport
	{
		public:
			struct Options
			{
				ControlID controlId = ControlIdNone;
				bool locos = true;
				bool accessories = true; // switches, signals and accessories
				bool feedbacks = true;
				bool tracks = true; // track layout
				bool routes = true; // routes, need the track layout
				// layer of the track layout, switches, signals and accessories: a second project can be imported on its own layer
				LayerID layer = LayerUndeletable;
				// put in front of the names of the layout items, feedbacks, routes, journeys, macros, timetables and driving profiles
				// so that the items of a second project do not collide with those of the first one (locos and wagons keep their names)
				std::string namePrefix;
				// switches, signals and accessories with an address and feedbacks with a contact that an item of the control already
				// uses are the same item (e.g. the transition area that two projects of one layout both show): the existing item is used
				bool shareExisting = true;
			};

			struct Result
			{
				unsigned int locosCreated = 0;
				unsigned int multipleUnitsCreated = 0;
				unsigned int wagonsCreated = 0;
				unsigned int switchesCreated = 0;
				unsigned int signalsCreated = 0;
				unsigned int accessoriesCreated = 0;
				unsigned int feedbacksCreated = 0;
				unsigned int tracksCreated = 0;
				unsigned int routesCreated = 0;
				unsigned int turntablesCreated = 0;
				unsigned int journeysCreated = 0;
				unsigned int macrosCreated = 0;
				unsigned int timetablesCreated = 0;
				unsigned int profilesCreated = 0;
				unsigned int skipped = 0;
				std::vector<std::string> messages; // items not imported and errors
				std::vector<std::string> checks; // assumptions of the import that should be checked by the user
			};

			explicit WinDigipetImport(Manager& manager)
			:	manager(manager)
			{
			}

			bool Import(const std::string& zipData, const Options& options, Result& result);

			// plain text report of an import, the report of the last import is kept for the web interface
			static std::string Report(const Result& result);
			static const std::string& LastReport()
			{
				return lastReport;
			}

			// Parses a Win-Digipet function list (field "Sonderfunktionen") into RailControl functions.
			// Index k of the list is function Fk.
			static std::vector<DataModel::LocoFunctionEntry> ParseFunctions(const std::string& functions, const bool addLight);

			// Maps the Win-Digipet decoder code to a protocol family
			static bool IsDccDecoder(const std::string& decoder, const std::string& decoderText, const Address address);

			// Fallback when the vehicle type of the vehicle matrix is unknown: propulsion and train type are
			// derived from the description (e.g. "Diesellok")
			static Propulsion LocoPropulsion(const std::string& description);
			static TrainType LocoTrainType(const std::string& description);

			// Win-Digipet vehicle matrix (MatrixTexte.DAT): 4 columns (vehicle type, train type, length, epoch)
			// with 10 user defined texts each. Unused entries are empty or "??".
			static constexpr unsigned int MatrixColumns = 4;
			static constexpr unsigned int MatrixEntries = 10;
			static std::vector<std::string> DefaultMatrixTexts();
			// propulsion of a vehicle type text, PropulsionUnknown for unused entries, PropulsionOther for e.g. "Auto"
			static Propulsion MatrixTypePropulsion(const std::string& text);
			// the 4 groups of 4 decimal digits of LokTyp ("0004003200010008"), each a bitmask (entry n is 2^(n-1))
			static std::vector<unsigned int> ParseLokTyp(const std::string& lokTyp);
			static std::string PropulsionText(const Propulsion propulsion);
			// train type of a train type text of the vehicle matrix (second column), TrainTypeUnknown for unused entries
			static TrainType MatrixTrainType(const std::string& text);
			// length of a vehicle in cm (field 14 of R2, "12.2"), 0 if unknown
			static Length VehicleLength(const std::string& r2);

		private:
			struct PlanEntry
			{
				char type;
				int symbolGroup;
				int symbol;
				int subSymbol;
				int x;
				int y;
				int address1;
				int address2;
				int contact;
				std::string name;
				unsigned int states;
			};

			// sides of a layout cell, used as bit mask for the connections of a cell
			enum Side : unsigned int
			{
				SideNone = 0,
				SideNorth = 1,
				SideEast = 2,
				SideSouth = 4,
				SideWest = 8
			};

			typedef std::pair<int,int> CellPosition;

			// switch, signal or accessory created for a cell of the plan
			struct ItemReference
			{
				ObjectType type;
				std::string name;
				char planType;
				int drive; // 1 or 2 for the drives of a double slip switch, the position of a turntable, 0 otherwise
				bool multiAspect;
			};

			struct PlannedTrack
			{
				std::string name;
				std::string displayName;
				int x;
				int y;
				DataModel::LayoutItem::LayoutItemSize length;
				DataModel::LayoutItem::LayoutRotation rotation;
				DataModel::TrackType type;
				int contact;
				std::vector<std::string> signals;
			};

			struct RouteCell
			{
				char type;
				int contact;
				int x;
				int y;
				int state;
				bool start;
			};

			struct RouteData
			{
				int id; // Win-Digipet route ID
				bool part = false; // part of a route split at its direction change
				std::string name;
				int startContact;
				int destinationContact;
				int reducedContact;
				std::vector<RouteCell> cells;
				Propulsion propulsion = PropulsionAll; // from the vehicle type column of the vehicle matrix (NurLokTyp)
				TrainType trainType = TrainTypeAll; // from the train type column of the vehicle matrix
				std::string matrixNote; // imported vehicle matrix restriction for the report, empty if none
			};

			// line of a Win-Digipet Zugfahrten-Automatik (*.FAM)
			struct TimetableLine
			{
				int id = 0;
				std::string routeText; // "005>018", journeys "[]030>030"
				int routeId = 0; // Win-Digipet route or journey ID, 0 for a line that only switches accessories
				bool journey = false;
				int startContact = 0;
				std::string flags;
				bool timed = false;
				unsigned short minute = 0;
				unsigned char weekdays = 0x7F; // bit 0 is Monday
				unsigned short interval = 0; // minutes
				unsigned short count = 1;
				std::string profile;
				std::string macro;
				std::string locoName; // condition that allows only this loco
				// tree of the conditions, the first node is the root group
				struct ConditionNode
				{
					std::string id; // "G0" group, "K0" loco on contact, "f0" route or journey, "R0" feedback contact
					std::string parent;
					std::string data; // of a group "O" (or), "U" (and), "N" (not)
				};
				std::vector<ConditionNode> conditions;
				std::string matrix; // empty for no restriction
				unsigned int delay = 0; // seconds after the arrival at the start contact
				bool stopConditions = false;
				std::map<int,Pause> stops; // contact -> stop in seconds
				std::vector<int> followUps; // line IDs
				std::string lastLoco;
			};

			// reads MatrixTexte.DAT, the default texts of Win-Digipet if it is missing
			void LoadMatrixTexts(const ZipArchive& zip, Result& result);
			// vehicle matrix of a route (field NurLokTyp, "NO" or 6 raw bytes): sets propulsion and train type of the route,
			// reports restrictions that can not be imported
			void ParseRouteMatrix(const std::string& nurLokTyp, RouteData& route, Result& result) const;
			// Union of the RailControl types of the allowed entries of a matrix column with vehicle types or train types.
			// indistinguishable: forbidden entries with an allowed RailControl type. Removes unused entries from the mask.
			// False if all used entries are allowed.
			bool MatrixRestriction(const unsigned int column, unsigned int& mask, unsigned int& allowed, unsigned int& indistinguishable) const;
			// names of the set entries of a matrix column
			std::string MatrixEntryNames(const unsigned int column, const unsigned int mask) const;

			// settings of a block (Zugnummernfeld)
			struct Block
			{
				std::string name; // empty if it has only the contact number as name
				Length length = 0; // length of the contact in cm, 0 if unknown
				std::vector<std::pair<int,Length>> contacts; // contacts of an intelligent Zugnummernfeld with own length (0: length of the contact)
				std::string matrix; // allowed vehicles, empty for no restriction
				int maxSpeed = 0; // km/h, 0 for no limit
				std::string distances; // values that are not imported, empty if none is set
			};

			// reads ZNFELDER.DAT, the settings of the blocks
			void LoadBlocks(const ZipArchive& zip, Result& result);
			// JUMP.DAT: jump connections of the track plan (a track that leaves a cell continues at another cell)
			void LoadJumps(const ZipArchive& zip, Result& result);
			// Length of all contacts of the block in cm, 0 if one of them is unknown or the block has no list of contacts
			Length BlockLength(const Block& block) const;
			// contact and name of a block for the report
			std::string BlockText(const int contact) const;
			static DataModel::Route::Speed SpeedLevel(const int kmh);

			void ImportLocos(const ZipArchive& zip, const Options& options, Result& result);
			// Win-Digipet Traktionen with at least two locos as multiple units, needs the imported locos
			void ImportTractions(const ZipArchive& zip, Result& result);
			void ImportPlan(const ZipArchive& zip, const Options& options, Result& result);
			bool ParsePlan(const std::string& data, std::vector<PlanEntry>& entries, Result& result);

			// calculates the connections of all track like cells of the plan
			void CalculateConnections(const std::vector<PlanEntry>& entries);
			unsigned int CandidateConnections(const PlanEntry& entry) const;
			unsigned int Connections(const PlanEntry& entry) const;
			void AddTrackFillCell(const PlanEntry& entry, const unsigned int line);
			bool IsPlainTrack(const PlanEntry& entry) const;
			void PlanTracks(const std::vector<PlanEntry>& entries);
			void AssignSignalsToTracks();
			// a contact drawn on several tracks is linked to one of them only, RailControl reports a feedback to one track
			void ChooseFeedbackTracks(Result& result);
			void ImportTracks(Result& result);
			void CreateTrack(const PlannedTrack& track, Result& result);
			// all contacts of the project, not only those drawn in the track plan -> where they are used,
			// needs the plan entries, blocks, routes, driving profiles and LISSY reports
			std::map<int,std::set<std::string>> ProjectContacts(const ZipArchive& zip, const std::vector<PlanEntry>& entries) const;
			// LISSY (MARCo) receivers that reported vehicles in the logbooks of Win-Digipet, the receiver number is its feedback contact
			void LoadLissyReports(const ZipArchive& zip, Result& result);
			// blocks (Zugnummernfelder, start and destination of routes, LISSY receivers) without a track in the plan:
			// a track with the feedback on an own layer, so that RailControl knows where a reported loco is
			void CreateUnplacedBlocks(const std::map<int,std::set<std::string>>& contacts, Result& result);
			void LoadRoutes(const ZipArchive& zip, Result& result);
			void ImportRoutes(Result& result);
			// Win-Digipet driving profiles (Fahrprofile), the basic profile of a route sets the speeds and feedbacks of the route
			void LoadProfiles(const ZipArchive& zip, Result& result);
			// all Win-Digipet driving profiles as driving profiles, needs the imported routes, locos and macros
			void ImportProfiles(Result& result);
			// loco functions of a macro or profile event ("012+15/078-15/") as macro steps
			void MacroLocoSteps(const std::string& field, std::vector<DataModel::Relation*>& steps, Priority& priority, std::string& unknownLocos) const;
			// Win-Digipet Zugfahrten (route sequences) as journeys, needs the imported routes
			void ImportJourneys(const ZipArchive& zip, Result& result);
			// Win-Digipet Zugfahrten-Automatik (*.FAM) as timetables, needs the imported routes and journeys
			void ImportTimetables(const ZipArchive& zip, Result& result);
			static std::vector<TimetableLine> ParseTimetable(const std::string& text);
			// creates one timetable from the lines of one or more files
			bool ImportTimetable(const std::string& name, const std::vector<const std::vector<TimetableLine>*>& files, Result& result);
			// groups of conditions, all groups have to be fulfilled, a group is fulfilled by one of its conditions
			typedef std::vector<std::vector<DataModel::Timetable::Condition>> ConditionGroups;
			// converts a node with its children, false if RailControl has no equivalent
			bool TimetableConditions(const std::vector<TimetableLine::ConditionNode>& nodes, const TimetableLine::ConditionNode& node, const bool negated,
				const std::map<int,std::set<TrackID>>& tracks, const std::map<std::string,DataModel::Feedback*>& feedbacks, ConditionGroups& groups) const;
			std::string TimetableConditionsText(const std::vector<DataModel::Timetable::Condition>& conditions) const;
			// allowed propulsions and train types of the vehicle matrix, returns a text for the report
			std::string TimetableMatrix(const std::string& matrix, DataModel::Timetable::Entry& entry, std::string& notImported) const;
			// macro that switches the accessories of a timetable line
			MacroID TimetableMacro(const std::string& text, Result& result, std::string& unknown);
			// adds the stops of a timetable line to the journey
			void TimetableJourneyStops(const JourneyID journeyId, const std::map<int,Pause>& timetableStops, std::string& notFound, std::string& different);
			// Win-Digipet Makros as macros
			void ImportMacros(const ZipArchive& zip, Result& result);
			LocoID MacroLoco(const int reference) const;
			// recorded cells of the route, cells with a contact of the route and the gaps between them
			std::set<CellPosition> RouteCells(const RouteData& route) const;
			const PlannedTrack* RouteBlock(const int contact, const std::set<CellPosition>& routeCells) const;
			// distances from the track to the cells of the plan, the cells of the blocked track are not entered
			std::map<CellPosition,int> RouteDistances(const PlannedTrack& track, const std::set<CellPosition>& routeCells,
				const PlannedTrack* blocked = nullptr) const;
			unsigned int SearchSides(const CellPosition& position) const;
			static int MinimalDistance(const PlannedTrack& track, const std::map<CellPosition,int>& distances);
			static bool TrackSide(const PlannedTrack& track, const std::map<CellPosition,int>& distances, bool& after);
			// finds start and destination block, the tracks behind them (recorded by Win-Digipet up to the far signal)
			// and the direction of travel on the other tracks. reverses is set if the train changes its direction within the route.
			bool FindBlocks(const RouteData& route, TrackID& fromTrack, Orientation& fromOrientation,
				TrackID& toTrack, Orientation& toOrientation, std::set<std::string>& behindTracks,
				std::map<std::string,Orientation>& trackOrientations, bool& reverses, std::string& reason) const;
			// the cells of the route between two of its contacts
			bool RoutePart(const RouteData& route, const int startContact, const int destinationContact, RouteData& part) const;
			std::vector<RouteData> SplitReversingRoutes(Result& result) const;
			static DataModel::Relation::Data SwitchState(const ItemReference& item, const int state);
			static DataModel::Relation::Data SignalState(const ItemReference& item, const int state);


			// connections of a straight line through a non track cell (both opposite neighbours connect to it), SideNone otherwise
			unsigned int LineThrough(const PlanEntry& entry) const;
			// sides a cell connects to: the connections of a track, the entry, straight and diverging side of a turnout
			unsigned int NeighbourSides(const CellPosition& position) const;
			// a track may be interrupted by empty cells or symbols without address (e.g. covered by a long label):
			// adds track entries for gaps of up to MaxGapCells cells between two track ends pointing at each other
			void FillTrackGaps(std::vector<PlanEntry>& entries);
			static constexpr int MaxGapCells = 4;
			// free cell next to the given cell for an item that is moved away from a track
			CellPosition FreeNeighbour(const PlanEntry& entry, const unsigned int line);

			static bool IsSignal(const PlanEntry& entry);
			static bool IsTrackCell(const PlanEntry& entry);
			static bool IsSwitchCell(const PlanEntry& entry);
			static unsigned int FixedConnections(const PlanEntry& entry);
			static unsigned int Opposite(const unsigned int side);
			static DataModel::LayoutItem::LayoutRotation RotationForEntrySide(const unsigned int side);
			static void SwitchSides(const PlanEntry& entry, unsigned int& entrySide, unsigned int& branchSide);

			// returns the name of the switch, the name of the existing switch if it is shared
			std::string CreateSwitch(const PlanEntry& entry, const std::string& name, const Address address,
				const bool threeWay, const Options& options, Result& result);
			// name of an existing item of the type with the address that is used instead of a new one, empty if there is none
			std::string SharedItem(const ObjectType type, const Address address, const std::string& name, const PlanEntry& entry);
			// existing items and feedbacks of the control that the import shares
			void CollectSharedItems(const Options& options);
			// the tracks of the existing feedbacks of shared contacts are the blocks of these contacts
			void LinkSharedFeedbackTracks();
			void ReportSharedItems(Result& result) const;
			std::string CreateSignal(const PlanEntry& entry, const std::string& uniqueName, const DataModel::AccessoryType type, const Options& options, Result& result);
			// Win-Digipet draws each track connection of a turntable as item X named "<turntable> <number>-<connection>"
			static bool TurntableName(const std::string& itemName, std::string& turntableName);
			void CreateTurntables(const std::vector<PlanEntry>& entries, const Options& options, Result& result);
			std::string CreateAccessory(const PlanEntry& entry, const std::string& uniqueName, const CellPosition& position, const Options& options, Result& result);

			Protocol ChooseLocoProtocol(const ControlID controlId, const bool dcc) const;
			Protocol ChooseAccessoryProtocol(const ControlID controlId) const;

			static std::string lastReport;
			// only one import at a time
			static std::mutex importMutex;

			// name of the feedback of a Win-Digipet contact
			std::string FeedbackName(const int contact) const;
			// address -> name of the switches, signals, accessories and turntables, bus and pin -> name of the feedbacks of a control
			typedef std::vector<std::pair<Address,std::string>> AccessoryAddresses;
			typedef std::vector<std::pair<std::pair<FeedbackBus,FeedbackPin>,std::string>> FeedbackAddresses;
			void CollectAddresses(const ControlID controlId, AccessoryAddresses& accessories, FeedbackAddresses& feedbacks) const;
			// reports the imported items with an address that an item of the control already used before the import
			// (e.g. an item of the first project when a second project is imported)
			void CheckAddressConflicts(const ControlID controlId, const AccessoryAddresses& accessoriesBefore,
				const FeedbackAddresses& feedbacksBefore, Result& result) const;

			Manager& manager;
			Protocol accessoryProtocol = ProtocolNone;
			LayerID layer = LayerUndeletable;
			std::string prefix;
			// automatic prefix (second layer of the layout without a given prefix): only names that already existed before
			// the import get the prefix, all others keep the Win-Digipet name
			bool autoPrefix = false;
			std::set<std::string> namesBefore;
			// name of a created item: prefix + base, with the automatic prefix only if base was already used
			std::string Named(const std::string& base) const
			{
				return (!autoPrefix || namesBefore.count(base)) ? prefix + base : base;
			}
			// items of the control before the import: (type, address) -> name, contact -> feedback name
			std::map<std::pair<ObjectType,Address>,std::string> existingItems;
			std::map<int,std::string> existingFeedbacks;
			// shared items for the report: name -> cells of this project, contacts used of the existing feedbacks
			std::map<std::string,std::string> sharedItems;
			std::set<std::string> sharedItemNames;
			std::set<int> sharedContacts;
			// shared contact -> existing track linked to its feedback
			std::map<int,std::string> sharedContactTracks;
			std::map<CellPosition,const PlanEntry*> grid;
			std::map<CellPosition,unsigned int> connections;
			std::set<CellPosition> turntableCells; // cells of the turntables in the layout, connected to all sides
			std::set<CellPosition> trackFillCells; // cells of signals and accessories that are drawn as track
			std::set<CellPosition> movedCells; // cells used by moved accessories
			std::map<CellPosition,std::vector<ItemReference>> cellItems;
			std::vector<PlannedTrack> plannedTracks;
			std::map<CellPosition,size_t> trackCells; // cell -> index in plannedTracks
			std::vector<RouteData> routes;
			std::vector<std::string> matrixTexts; // MatrixColumns * MatrixEntries texts of the vehicle matrix
			std::map<int,Block> blocks; // contact -> block settings
			std::map<int,std::set<Address>> lissyReports; // LISSY receiver (contact) -> loco addresses reported in the logbooks
			std::map<int,std::string> feedbackTracks; // contact drawn on several tracks -> the track linked to its feedback
			std::multimap<std::pair<CellPosition,unsigned int>,CellPosition> jumps; // cell and side it is left through -> cell where the track continues
			// Win-Digipet route ID -> names and destination contacts of the RailControl routes (a split route has two)
			std::map<int,std::vector<std::pair<std::string,int>>> importedRoutes;
			std::map<std::string,std::string> tractionNames; // Win-Digipet traction without spaces -> RailControl loco or multiple unit
			std::map<int,std::string> journeyNames; // Win-Digipet journey ID -> RailControl journey name
			// speed to convert distances of driving profiles into delays, about 60 km/h in H0
			static constexpr double AssumedSpeedCmPerSecond = 20.0;
			struct ProfileEvent
			{
				int contact;
				Delay delay; // 0.1 s after the contact
				bool distance; // the delay is given as distance and converted with AssumedSpeedCmPerSecond
				std::string action; // Vnnn (speed), STOP, OHNE_V (no speed change), << >> (change direction), SWITCH
				std::vector<std::string> fields; // all fields of the event
			};
			struct WdpProfile
			{
				std::string name;
				int routeId;
				int locoId; // 0 basic profile, -1 loco pattern, else the Win-Digipet loco ID
				std::string locoText; // loco pattern ("Güter*")
				std::vector<ProfileEvent> events;
			};
			std::vector<WdpProfile> wdpProfiles;
			std::map<int,int> routeStartContacts; // Win-Digipet route ID -> start contact
			std::map<int,std::vector<ProfileEvent>> routeProfiles; // Win-Digipet route ID -> events of the basic profile
			std::map<int,std::string> locoNamesById; // Win-Digipet loco ID -> RailControl loco name
			std::map<int,std::string> locoNamesByAddress; // digital address -> RailControl loco name
			std::map<int,WagonID> wagonIdsById; // Win-Digipet vehicle ID of a wagon (no decoder) -> RailControl wagon
	};
}
