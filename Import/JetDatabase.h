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
#include <map>
#include <string>
#include <vector>

namespace Import
{
	// Read only access to Microsoft Access (Jet 3 / Jet 4) database files.
	// Supports reading complete tables. Values are converted to UTF-8 strings.
	// Indexes, queries and encryption are not supported.
	class JetTable
	{
		public:
			std::vector<std::string> columns;
			std::vector<std::vector<std::string>> rows;
			std::vector<std::vector<bool>> nulls;

			int ColumnIndex(const std::string& name) const;

			const std::string& Get(const size_t row, const std::string& column) const;

			int GetInt(const size_t row, const std::string& column, const int defaultValue = 0) const;

			bool IsNull(const size_t row, const std::string& column) const;
	};

	class JetDatabase
	{
		public:
			JetDatabase()
			:	jet4(false),
				pageSize(2048),
				numberOfPages(0)
			{
			}

			// data must stay unchanged as long as the object is used
			bool Open(const std::string& data, std::string& error);

			std::vector<std::string> GetTableNames() const;

			bool ReadTable(const std::string& name, JetTable& table, std::string& error) const;

			inline bool IsJet4() const
			{
				return jet4;
			}

			static std::string Cp1252ToUtf8(const uint8_t* data, const size_t length);
			// reverse of Cp1252ToUtf8, gives back the raw bytes of a Jet3 text field
			static std::string Utf8ToCp1252(const std::string& text);

		private:
			struct Column
			{
				uint8_t type;
				uint16_t number;
				uint16_t varNumber;
				uint16_t fixedOffset;
				uint16_t size;
				bool fixed;
				std::string name;
			};

			struct TableDefinition
			{
				uint32_t page;
				std::vector<Column> columns;
				unsigned int numberOfVarColumns;
			};

			const uint8_t* Page(const uint32_t page) const;
			bool ReadTableDefinition(const uint32_t page, TableDefinition& definition, std::string& error) const;
			bool ReadRows(const TableDefinition& definition, JetTable& table, std::string& error) const;
			bool FindRow(const uint32_t page, const unsigned int row, const uint8_t*& start, size_t& length, uint16_t& flags) const;
			bool CrackRow(const TableDefinition& definition, const uint8_t* row, const size_t length, std::vector<std::string>& values, std::vector<bool>& nulls) const;
			std::string ReadMemo(const uint8_t* data, const size_t length) const;
			std::string ConvertText(const uint8_t* data, const size_t length) const;
			std::string ConvertValue(const Column& column, const uint8_t* data, const size_t length) const;

			static std::string Ucs2ToUtf8(const uint8_t* data, const size_t length);
			static void AppendUtf8(std::string& out, const uint32_t codepoint);

			static inline uint16_t Get16(const uint8_t* p)
			{
				return static_cast<uint16_t>(p[0] | (p[1] << 8));
			}

			static inline uint32_t Get24(const uint8_t* p)
			{
				return static_cast<uint32_t>(p[0] | (p[1] << 8) | (p[2] << 16));
			}

			static inline uint32_t Get32(const uint8_t* p)
			{
				return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8)
					| (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
			}

			const std::string* data;
			bool jet4;
			uint32_t pageSize;
			uint32_t numberOfPages;
			std::map<std::string,uint32_t> tables; // name -> tdef page
	};
}
