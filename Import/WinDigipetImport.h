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

#include <string>
#include <vector>

#include "DataTypes.h"
#include "DataModel/AccessoryBase.h"
#include "DataModel/LocoFunctions.h"

class Manager;

namespace Import
{
	class ZipArchive;

	// Imports a Win-Digipet (2021) project from a ZIP archive of the project folder.
	// Stage 1: locos with functions, switches, signals, accessories and feedbacks.
	class WinDigipetImport
	{
		public:
			struct Options
			{
				ControlID controlId = ControlIdNone;
				bool locos = true;
				bool accessories = true; // switches, signals and accessories
				bool feedbacks = true;
			};

			struct Result
			{
				unsigned int locosCreated = 0;
				unsigned int switchesCreated = 0;
				unsigned int signalsCreated = 0;
				unsigned int accessoriesCreated = 0;
				unsigned int feedbacksCreated = 0;
				unsigned int skipped = 0;
				std::vector<std::string> messages;
			};

			explicit WinDigipetImport(Manager& manager)
			:	manager(manager)
			{
			}

			bool Import(const std::string& zipData, const Options& options, Result& result);

			// Parses a Win-Digipet function list (field "Sonderfunktionen") into RailControl functions.
			// Index k of the list is function Fk.
			static std::vector<DataModel::LocoFunctionEntry> ParseFunctions(const std::string& functions, const bool addLight);

			// Maps the Win-Digipet decoder code to a protocol family
			static bool IsDccDecoder(const std::string& decoder, const std::string& decoderText, const Address address);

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

			void ImportLocos(const ZipArchive& zip, const Options& options, Result& result);
			void ImportPlan(const ZipArchive& zip, const Options& options, Result& result);
			bool ParsePlan(const std::string& data, std::vector<PlanEntry>& entries, Result& result);

			void CreateSwitch(const PlanEntry& entry, const std::string& name, const Address address,
				const DataModel::AccessoryType type, const Options& options, Result& result);
			void CreateSignal(const PlanEntry& entry, const DataModel::AccessoryType type, const Options& options, Result& result);
			void CreateAccessory(const PlanEntry& entry, const Options& options, Result& result);

			Protocol ChooseLocoProtocol(const ControlID controlId, const bool dcc) const;
			Protocol ChooseAccessoryProtocol(const ControlID controlId) const;

			Manager& manager;
			Protocol accessoryProtocol = ProtocolNone;
	};
}
