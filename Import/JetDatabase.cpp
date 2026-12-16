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

// Format knowledge based on the public documentation of the mdbtools project (HACKING.md)

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "Import/JetDatabase.h"

using std::map;
using std::string;
using std::vector;

namespace Import
{
	namespace
	{
		enum ColumnType : uint8_t
		{
			TypeBool = 0x01,
			TypeByte = 0x02,
			TypeInt = 0x03,
			TypeLong = 0x04,
			TypeMoney = 0x05,
			TypeFloat = 0x06,
			TypeDouble = 0x07,
			TypeDateTime = 0x08,
			TypeBinary = 0x09,
			TypeText = 0x0A,
			TypeOle = 0x0B,
			TypeMemo = 0x0C,
			TypeGuid = 0x0F,
			TypeNumeric = 0x10
		};

		const uint8_t PageTypeData = 0x01;
		const uint8_t PageTypeTableDefinition = 0x02;
		const uint16_t RowFlagDeleted = 0x8000;
		const uint16_t RowFlagOverflow = 0x4000;
		const uint16_t RowOffsetMask = 0x1FFF;
		const uint32_t MSysObjectsPage = 2;

		const string emptyString;

		string FormatDouble(const double value)
		{
			char buffer[64];
			snprintf(buffer, sizeof(buffer), "%.15g", value);
			return string(buffer);
		}

		string ToHex(const uint8_t* data, const size_t length)
		{
			static const char digits[] = "0123456789ABCDEF";
			string out;
			out.reserve(length * 2);
			for (size_t i = 0; i < length; ++i)
			{
				out.push_back(digits[data[i] >> 4]);
				out.push_back(digits[data[i] & 0x0F]);
			}
			return out;
		}
	}

	int JetTable::ColumnIndex(const string& name) const
	{
		for (size_t i = 0; i < columns.size(); ++i)
		{
			if (columns[i] == name)
			{
				return static_cast<int>(i);
			}
		}
		return -1;
	}

	const string& JetTable::Get(const size_t row, const string& column) const
	{
		const int index = ColumnIndex(column);
		if (index < 0 || row >= rows.size())
		{
			return emptyString;
		}
		return rows[row][index];
	}

	int JetTable::GetInt(const size_t row, const string& column, const int defaultValue) const
	{
		const string& value = Get(row, column);
		if (value.empty())
		{
			return defaultValue;
		}
		char* end = nullptr;
		const long result = strtol(value.c_str(), &end, 10);
		if (end == value.c_str())
		{
			return defaultValue;
		}
		return static_cast<int>(result);
	}

	bool JetTable::IsNull(const size_t row, const string& column) const
	{
		const int index = ColumnIndex(column);
		if (index < 0 || row >= nulls.size())
		{
			return true;
		}
		return nulls[row][index];
	}

	bool JetDatabase::Open(const string& newData, string& error)
	{
		data = &newData;
		tables.clear();
		if (newData.size() < 4096)
		{
			error = "File too small for an Access database";
			return false;
		}
		const uint8_t* header = reinterpret_cast<const uint8_t*>(newData.data());
		if (header[0] != 0x00 || header[1] != 0x01 || header[2] != 0x00 || header[3] != 0x00)
		{
			error = "No Access database (wrong magic number)";
			return false;
		}
		if (memcmp(header + 4, "Standard Jet DB", 15) != 0 && memcmp(header + 4, "Standard ACE DB", 15) != 0)
		{
			error = "No Access database (wrong signature)";
			return false;
		}
		jet4 = (header[0x14] != 0);
		pageSize = jet4 ? 4096 : 2048;
		numberOfPages = static_cast<uint32_t>(newData.size() / pageSize);

		TableDefinition systemObjects;
		if (!ReadTableDefinition(MSysObjectsPage, systemObjects, error))
		{
			return false;
		}
		JetTable objects;
		if (!ReadRows(systemObjects, objects, error))
		{
			return false;
		}
		for (size_t row = 0; row < objects.rows.size(); ++row)
		{
			if (objects.GetInt(row, "Type") != 1)
			{
				continue;
			}
			const uint32_t id = static_cast<uint32_t>(strtoul(objects.Get(row, "Id").c_str(), nullptr, 10));
			tables[objects.Get(row, "Name")] = id & 0x00FFFFFF;
		}
		return true;
	}

	vector<string> JetDatabase::GetTableNames() const
	{
		vector<string> names;
		for (auto& table : tables)
		{
			if (table.first.compare(0, 4, "MSys") == 0)
			{
				continue;
			}
			names.push_back(table.first);
		}
		return names;
	}

	bool JetDatabase::ReadTable(const string& name, JetTable& table, string& error) const
	{
		table = JetTable();
		auto entry = tables.find(name);
		if (entry == tables.end())
		{
			error = "Table " + name + " not found";
			return false;
		}
		TableDefinition definition;
		if (!ReadTableDefinition(entry->second, definition, error))
		{
			return false;
		}
		return ReadRows(definition, table, error);
	}

	const uint8_t* JetDatabase::Page(const uint32_t page) const
	{
		if (page >= numberOfPages)
		{
			return nullptr;
		}
		return reinterpret_cast<const uint8_t*>(data->data()) + (static_cast<size_t>(page) * pageSize);
	}

	bool JetDatabase::ReadTableDefinition(const uint32_t page, TableDefinition& definition, string& error) const
	{
		definition = TableDefinition();
		definition.page = page;
		const uint8_t* first = Page(page);
		if (!first || first[0] != PageTypeTableDefinition)
		{
			error = "Invalid table definition page " + std::to_string(page);
			return false;
		}
		// concatenate all pages of the table definition
		string buffer(reinterpret_cast<const char*>(first), pageSize);
		uint32_t next = Get32(first + 4);
		unsigned int guard = 0;
		while (next != 0 && guard++ < 1000)
		{
			const uint8_t* nextPage = Page(next);
			if (!nextPage || nextPage[0] != PageTypeTableDefinition)
			{
				error = "Invalid table definition continuation page";
				return false;
			}
			buffer.append(reinterpret_cast<const char*>(nextPage) + 8, pageSize - 8);
			next = Get32(nextPage + 4);
		}
		const uint8_t* tdef = reinterpret_cast<const uint8_t*>(buffer.data());
		const size_t size = buffer.size();

		const size_t numColsOffset = jet4 ? 45 : 25;
		const size_t numRealIndexesOffset = jet4 ? 51 : 31;
		const size_t colsStartOffset = jet4 ? 63 : 43;
		const size_t realIndexEntrySize = jet4 ? 12 : 8;
		const size_t columnEntrySize = jet4 ? 25 : 18;

		const uint16_t numberOfColumns = Get16(tdef + numColsOffset);
		const uint32_t numberOfRealIndexes = Get32(tdef + numRealIndexesOffset);
		size_t pos = colsStartOffset + (numberOfRealIndexes * realIndexEntrySize);
		if (numberOfRealIndexes > 1000 || pos + (numberOfColumns * columnEntrySize) > size)
		{
			error = "Corrupt table definition";
			return false;
		}
		definition.numberOfVarColumns = 0;
		for (uint16_t i = 0; i < numberOfColumns; ++i)
		{
			const uint8_t* entry = tdef + pos;
			Column column;
			column.type = entry[0];
			column.number = Get16(entry + (jet4 ? 5 : 1));
			column.varNumber = Get16(entry + (jet4 ? 7 : 3));
			column.fixed = (entry[jet4 ? 15 : 13] & 0x01) != 0;
			column.fixedOffset = Get16(entry + (jet4 ? 21 : 14));
			column.size = (column.type == TypeBool) ? 0 : Get16(entry + (jet4 ? 23 : 16));
			if (!column.fixed)
			{
				++definition.numberOfVarColumns;
			}
			definition.columns.push_back(column);
			pos += columnEntrySize;
		}
		for (auto& column : definition.columns)
		{
			if (jet4)
			{
				if (pos + 2 > size)
				{
					error = "Corrupt column names";
					return false;
				}
				const uint16_t length = Get16(tdef + pos);
				pos += 2;
				if (pos + length > size)
				{
					error = "Corrupt column names";
					return false;
				}
				column.name = ConvertText(tdef + pos, length);
				pos += length;
			}
			else
			{
				if (pos + 1 > size)
				{
					error = "Corrupt column names";
					return false;
				}
				const uint8_t length = tdef[pos];
				pos += 1;
				if (pos + length > size)
				{
					error = "Corrupt column names";
					return false;
				}
				column.name = ConvertText(tdef + pos, length);
				pos += length;
			}
		}
		// columns are stored in the rows in order of their column number
		std::stable_sort(definition.columns.begin(), definition.columns.end(),
			[](const Column& a, const Column& b) { return a.number < b.number; });
		return true;
	}

	bool JetDatabase::FindRow(const uint32_t page, const unsigned int row, const uint8_t*& start, size_t& length, uint16_t& flags) const
	{
		const uint8_t* p = Page(page);
		if (!p)
		{
			return false;
		}
		const size_t rowCountOffset = jet4 ? 12 : 8;
		const uint16_t numberOfRows = Get16(p + rowCountOffset);
		if (row >= numberOfRows)
		{
			return false;
		}
		const size_t offsetTable = rowCountOffset + 2;
		const uint16_t rowStart = Get16(p + offsetTable + (row * 2));
		const uint16_t begin = rowStart & RowOffsetMask;
		const uint16_t end = (row == 0) ? pageSize : (Get16(p + offsetTable + ((row - 1) * 2)) & RowOffsetMask);
		if (begin == 0 || end <= begin || end > pageSize)
		{
			return false;
		}
		flags = rowStart & (RowFlagDeleted | RowFlagOverflow);
		start = p + begin;
		length = end - begin;
		return true;
	}

	bool JetDatabase::ReadRows(const TableDefinition& definition, JetTable& table, string& error) const
	{
		table.columns.clear();
		for (auto& column : definition.columns)
		{
			table.columns.push_back(column.name);
		}
		const size_t rowCountOffset = jet4 ? 12 : 8;
		for (uint32_t page = 1; page < numberOfPages; ++page)
		{
			const uint8_t* p = Page(page);
			if (p[0] != PageTypeData || Get32(p + 4) != definition.page)
			{
				continue;
			}
			const uint16_t numberOfRows = Get16(p + rowCountOffset);
			for (unsigned int row = 0; row < numberOfRows; ++row)
			{
				const uint8_t* start;
				size_t length;
				uint16_t flags;
				if (!FindRow(page, row, start, length, flags))
				{
					continue;
				}
				if (flags & RowFlagDeleted)
				{
					continue;
				}
				if (flags & RowFlagOverflow)
				{
					// row has been moved, the row contains a pointer to the new location
					if (length < 4)
					{
						continue;
					}
					const unsigned int overflowRow = start[0];
					const uint32_t overflowPage = Get24(start + 1);
					if (!FindRow(overflowPage, overflowRow, start, length, flags))
					{
						continue;
					}
				}
				vector<string> values;
				vector<bool> nulls;
				if (!CrackRow(definition, start, length, values, nulls))
				{
					error = "Corrupt row on page " + std::to_string(page);
					continue;
				}
				table.rows.push_back(values);
				table.nulls.push_back(nulls);
			}
		}
		return true;
	}

	bool JetDatabase::CrackRow(const TableDefinition& definition, const uint8_t* row, const size_t length, vector<string>& values, vector<bool>& nulls) const
	{
		const size_t columnCountSize = jet4 ? 2 : 1;
		if (length < columnCountSize + 1)
		{
			return false;
		}
		const unsigned int rowColumns = jet4 ? Get16(row) : row[0];
		const size_t bitmaskSize = (rowColumns + 7) / 8;
		if (bitmaskSize + columnCountSize > length)
		{
			return false;
		}
		const size_t rowEnd = length - 1;
		const uint8_t* nullMask = row + length - bitmaskSize;

		unsigned int rowVarColumns = 0;
		vector<unsigned int> varOffsets;
		if (definition.numberOfVarColumns > 0)
		{
			if (jet4)
			{
				if (rowEnd < bitmaskSize + 1)
				{
					return false;
				}
				rowVarColumns = Get16(row + rowEnd - bitmaskSize - 1);
				if ((rowVarColumns * 2) + bitmaskSize + 3 > length)
				{
					return false;
				}
				for (unsigned int i = 0; i <= rowVarColumns; ++i)
				{
					varOffsets.push_back(Get16(row + rowEnd - bitmaskSize - 3 - (i * 2)));
				}
			}
			else
			{
				rowVarColumns = row[rowEnd - bitmaskSize];
				unsigned int numberOfJumps = static_cast<unsigned int>((length - 1) / 256);
				if (bitmaskSize + numberOfJumps + 1 + rowVarColumns + 1 > length)
				{
					return false;
				}
				const size_t columnPointer = rowEnd - bitmaskSize - numberOfJumps - 1;
				if ((columnPointer - rowVarColumns) / 256 < numberOfJumps)
				{
					--numberOfJumps;
				}
				unsigned int jumpsUsed = 0;
				for (unsigned int i = 0; i <= rowVarColumns; ++i)
				{
					while (jumpsUsed < numberOfJumps && i == row[rowEnd - bitmaskSize - jumpsUsed - 1])
					{
						++jumpsUsed;
					}
					varOffsets.push_back(row[columnPointer - i] + (jumpsUsed * 256));
				}
			}
		}
		const unsigned int rowFixedColumns = rowColumns - rowVarColumns;
		unsigned int fixedColumnsFound = 0;

		values.clear();
		nulls.clear();
		for (auto& column : definition.columns)
		{
			const unsigned int byteNumber = column.number / 8;
			const unsigned int bitNumber = column.number % 8;
			const bool bitSet = (byteNumber < bitmaskSize) && (nullMask[byteNumber] & (1 << bitNumber));
			if (column.type == TypeBool)
			{
				values.push_back(bitSet ? "1" : "0");
				nulls.push_back(false);
				if (column.fixed)
				{
					++fixedColumnsFound;
				}
				continue;
			}
			bool isNull = !bitSet;
			const uint8_t* value = nullptr;
			size_t size = 0;
			if (column.fixed && fixedColumnsFound < rowFixedColumns)
			{
				const size_t start = column.fixedOffset + columnCountSize;
				++fixedColumnsFound;
				if (start + column.size <= length)
				{
					value = row + start;
					size = column.size;
				}
				else
				{
					isNull = true;
				}
			}
			else if (!column.fixed && column.varNumber < rowVarColumns)
			{
				const unsigned int start = varOffsets[column.varNumber];
				const unsigned int end = varOffsets[column.varNumber + 1];
				if (start <= end && end <= length)
				{
					value = row + start;
					size = end - start;
				}
				else
				{
					isNull = true;
				}
			}
			else
			{
				isNull = true;
			}
			if (isNull || !value)
			{
				values.push_back(string());
				nulls.push_back(true);
				continue;
			}
			values.push_back(ConvertValue(column, value, size));
			nulls.push_back(false);
		}
		return true;
	}

	string JetDatabase::ConvertValue(const Column& column, const uint8_t* value, const size_t size) const
	{
		switch (column.type)
		{
			case TypeByte:
				return size >= 1 ? std::to_string(value[0]) : string();

			case TypeInt:
				return size >= 2 ? std::to_string(static_cast<int16_t>(Get16(value))) : string();

			case TypeLong:
				return size >= 4 ? std::to_string(static_cast<int32_t>(Get32(value))) : string();

			case TypeMoney:
			{
				if (size < 8)
				{
					return string();
				}
				int64_t money = static_cast<int64_t>(static_cast<uint64_t>(Get32(value)) | (static_cast<uint64_t>(Get32(value + 4)) << 32));
				const bool negative = money < 0;
				if (negative)
				{
					money = -money;
				}
				char buffer[48];
				snprintf(buffer, sizeof(buffer), "%s%lld.%04lld", negative ? "-" : "",
					static_cast<long long>(money / 10000), static_cast<long long>(money % 10000));
				return string(buffer);
			}

			case TypeFloat:
			{
				if (size < 4)
				{
					return string();
				}
				const uint32_t raw = Get32(value);
				float f;
				memcpy(&f, &raw, sizeof(f));
				return FormatDouble(f);
			}

			case TypeDouble:
			case TypeDateTime:
			{
				if (size < 8)
				{
					return string();
				}
				const uint64_t raw = static_cast<uint64_t>(Get32(value)) | (static_cast<uint64_t>(Get32(value + 4)) << 32);
				double d;
				memcpy(&d, &raw, sizeof(d));
				if (column.type == TypeDouble)
				{
					return FormatDouble(d);
				}
				// days since 1899-12-30
				const double seconds = std::round((d - 25569.0) * 86400.0);
				const time_t t = static_cast<time_t>(seconds);
				struct tm tm;
				gmtime_r(&t, &tm);
				char buffer[32];
				strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &tm);
				return string(buffer);
			}

			case TypeText:
				return ConvertText(value, size);

			case TypeMemo:
				return ReadMemo(value, size);

			case TypeOle:
				return string();

			case TypeBinary:
			case TypeGuid:
			case TypeNumeric:
			default:
				return ToHex(value, size);
		}
	}

	string JetDatabase::ReadMemo(const uint8_t* value, const size_t size) const
	{
		if (size < 12)
		{
			return string();
		}
		const uint32_t memoLength = Get32(value);
		const uint32_t length = memoLength & 0x3FFFFFFF;
		if (memoLength & 0x80000000)
		{
			// inline
			return ConvertText(value + 12, std::min(static_cast<size_t>(length), size - 12));
		}
		uint32_t pageRow = Get32(value + 4);
		if (memoLength & 0x40000000)
		{
			// single long value page
			const uint8_t* start;
			size_t rowLength;
			uint16_t flags;
			if (!FindRow(pageRow >> 8, pageRow & 0xFF, start, rowLength, flags))
			{
				return string();
			}
			return ConvertText(start, std::min(static_cast<size_t>(length), rowLength));
		}
		// chain of long value pages
		string buffer;
		unsigned int guard = 0;
		while (pageRow != 0 && guard++ < 10000 && buffer.size() < length)
		{
			const uint8_t* start;
			size_t rowLength;
			uint16_t flags;
			if (!FindRow(pageRow >> 8, pageRow & 0xFF, start, rowLength, flags) || rowLength < 4)
			{
				break;
			}
			pageRow = Get32(start);
			buffer.append(reinterpret_cast<const char*>(start + 4), rowLength - 4);
		}
		if (buffer.size() > length)
		{
			buffer.resize(length);
		}
		return ConvertText(reinterpret_cast<const uint8_t*>(buffer.data()), buffer.size());
	}

	string JetDatabase::ConvertText(const uint8_t* text, const size_t length) const
	{
		if (!jet4)
		{
			return Cp1252ToUtf8(text, length);
		}
		if (length >= 2 && text[0] == 0xFF && text[1] == 0xFE)
		{
			// compressed unicode: compressed parts store only the low byte, 0x00 toggles the mode
			string out;
			bool compressed = true;
			size_t pos = 2;
			while (pos < length)
			{
				if (compressed)
				{
					if (text[pos] == 0x00)
					{
						compressed = false;
						++pos;
						continue;
					}
					AppendUtf8(out, text[pos]);
					++pos;
				}
				else
				{
					if (pos + 1 >= length)
					{
						break;
					}
					if (text[pos] == 0x00 && text[pos + 1] == 0x00)
					{
						compressed = true;
						pos += 2;
						continue;
					}
					AppendUtf8(out, Get16(text + pos));
					pos += 2;
				}
			}
			return out;
		}
		return Ucs2ToUtf8(text, length);
	}

	void JetDatabase::AppendUtf8(string& out, const uint32_t c)
	{
		if (c < 0x80)
		{
			out.push_back(static_cast<char>(c));
		}
		else if (c < 0x800)
		{
			out.push_back(static_cast<char>(0xC0 | (c >> 6)));
			out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
		}
		else if (c < 0x10000)
		{
			out.push_back(static_cast<char>(0xE0 | (c >> 12)));
			out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
		}
		else
		{
			out.push_back(static_cast<char>(0xF0 | (c >> 18)));
			out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
		}
	}

	string JetDatabase::Cp1252ToUtf8(const uint8_t* text, const size_t length)
	{
		static const uint16_t table[32] =
		{
			0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
			0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
			0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
			0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
		};
		string out;
		out.reserve(length);
		for (size_t i = 0; i < length; ++i)
		{
			const uint8_t c = text[i];
			if (c >= 0x80 && c < 0xA0)
			{
				AppendUtf8(out, table[c - 0x80]);
			}
			else
			{
				AppendUtf8(out, c);
			}
		}
		return out;
	}

	string JetDatabase::Utf8ToCp1252(const string& text)
	{
		static const uint16_t table[32] =
		{
			0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
			0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
			0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
			0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
		};
		string out;
		out.reserve(text.size());
		for (size_t i = 0; i < text.size(); )
		{
			const uint8_t c = static_cast<uint8_t>(text[i]);
			uint32_t code = c;
			size_t length = 1;
			if (c >= 0xF0)
			{
				code = c & 0x07;
				length = 4;
			}
			else if (c >= 0xE0)
			{
				code = c & 0x0F;
				length = 3;
			}
			else if (c >= 0xC0)
			{
				code = c & 0x1F;
				length = 2;
			}
			for (size_t k = 1; k < length && i + k < text.size(); ++k)
			{
				code = (code << 6) | (static_cast<uint8_t>(text[i + k]) & 0x3F);
			}
			i += length;
			if (code < 0x80 || (code >= 0xA0 && code < 0x100))
			{
				out.push_back(static_cast<char>(code));
				continue;
			}
			char byte = '?';
			for (unsigned int k = 0; k < 32; ++k)
			{
				if (table[k] == code)
				{
					byte = static_cast<char>(0x80 + k);
					break;
				}
			}
			out.push_back(byte);
		}
		return out;
	}

	string JetDatabase::Ucs2ToUtf8(const uint8_t* text, const size_t length)
	{
		string out;
		out.reserve(length / 2);
		for (size_t i = 0; i + 1 < length; i += 2)
		{
			uint32_t c = Get16(text + i);
			if (c >= 0xD800 && c < 0xDC00 && i + 3 < length)
			{
				const uint32_t low = Get16(text + i + 2);
				if (low >= 0xDC00 && low < 0xE000)
				{
					c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
					i += 2;
				}
			}
			AppendUtf8(out, c);
		}
		return out;
	}
}
