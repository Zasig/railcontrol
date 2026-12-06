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

#include <cstdint>
#include <string>
#include <vector>

namespace Import
{
	// Minimal read only ZIP reader (stored and deflated entries, no ZIP64, no encryption)
	class ZipArchive
	{
		public:
			struct Entry
			{
				std::string name;
				uint16_t method;
				uint32_t compressedSize;
				uint32_t uncompressedSize;
				uint32_t localHeaderOffset;
			};

			// data must stay unchanged as long as the object is used
			bool Open(const std::string& data, std::string& error);

			inline const std::vector<Entry>& GetEntries() const
			{
				return entries;
			}

			// Finds an entry by its file name (without directory), case insensitive.
			// Returns nullptr if not found.
			const Entry* Find(const std::string& fileName) const;

			bool Extract(const Entry& entry, std::string& out, std::string& error) const;

			// Find and extract in one step
			bool Extract(const std::string& fileName, std::string& out, std::string& error) const;

		private:
			const std::string* data = nullptr;
			std::vector<Entry> entries;
	};
}
