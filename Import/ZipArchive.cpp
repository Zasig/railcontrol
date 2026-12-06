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

#include <cstring>
#include <zlib.h>

#include "Import/ZipArchive.h"

using std::string;

namespace Import
{
	namespace
	{
		const uint32_t SignatureEndOfCentralDirectory = 0x06054b50;
		const uint32_t SignatureCentralDirectory = 0x02014b50;
		const uint32_t SignatureLocalHeader = 0x04034b50;
		const uint16_t MethodStored = 0;
		const uint16_t MethodDeflated = 8;
		const uint32_t MaxUncompressedSize = 256 * 1024 * 1024;

		inline uint16_t Get16(const uint8_t* p)
		{
			return static_cast<uint16_t>(p[0] | (p[1] << 8));
		}

		inline uint32_t Get32(const uint8_t* p)
		{
			return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8)
				| (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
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

		string BaseName(const string& path)
		{
			const size_t pos = path.find_last_of("/\\");
			return pos == string::npos ? path : path.substr(pos + 1);
		}
	}

	bool ZipArchive::Open(const string& newData, string& error)
	{
		data = &newData;
		entries.clear();
		const uint8_t* p = reinterpret_cast<const uint8_t*>(newData.data());
		const size_t size = newData.size();
		if (size < 22)
		{
			error = "File too small for a ZIP archive";
			return false;
		}
		// search end of central directory record (max comment length 65535)
		size_t eocd = 0;
		bool found = false;
		const size_t minPos = size > (22 + 65535) ? size - (22 + 65535) : 0;
		for (size_t pos = size - 22; ; --pos)
		{
			if (Get32(p + pos) == SignatureEndOfCentralDirectory)
			{
				eocd = pos;
				found = true;
				break;
			}
			if (pos == minPos)
			{
				break;
			}
		}
		if (!found)
		{
			error = "No ZIP archive";
			return false;
		}
		const uint16_t numberOfEntries = Get16(p + eocd + 10);
		const uint32_t centralDirectorySize = Get32(p + eocd + 12);
		const uint32_t centralDirectoryOffset = Get32(p + eocd + 16);
		if (centralDirectoryOffset == 0xFFFFFFFF || numberOfEntries == 0xFFFF)
		{
			error = "ZIP64 archives are not supported";
			return false;
		}
		if (static_cast<size_t>(centralDirectoryOffset) + centralDirectorySize > size)
		{
			error = "Corrupt ZIP archive";
			return false;
		}
		size_t pos = centralDirectoryOffset;
		for (uint16_t i = 0; i < numberOfEntries; ++i)
		{
			if (pos + 46 > size || Get32(p + pos) != SignatureCentralDirectory)
			{
				error = "Corrupt ZIP central directory";
				return false;
			}
			Entry entry;
			const uint16_t flags = Get16(p + pos + 8);
			entry.method = Get16(p + pos + 10);
			entry.compressedSize = Get32(p + pos + 20);
			entry.uncompressedSize = Get32(p + pos + 24);
			const uint16_t nameLength = Get16(p + pos + 28);
			const uint16_t extraLength = Get16(p + pos + 30);
			const uint16_t commentLength = Get16(p + pos + 32);
			entry.localHeaderOffset = Get32(p + pos + 42);
			if (pos + 46 + nameLength > size)
			{
				error = "Corrupt ZIP central directory";
				return false;
			}
			entry.name.assign(reinterpret_cast<const char*>(p + pos + 46), nameLength);
			if (!(flags & 0x0001)) // skip encrypted entries
			{
				entries.push_back(entry);
			}
			pos += 46 + nameLength + extraLength + commentLength;
		}
		return true;
	}

	const ZipArchive::Entry* ZipArchive::Find(const string& fileName) const
	{
		const string wanted = ToLower(fileName);
		const Entry* best = nullptr;
		for (auto& entry : entries)
		{
			if (entry.name.empty() || entry.name.back() == '/')
			{
				continue;
			}
			if (ToLower(BaseName(entry.name)) != wanted)
			{
				continue;
			}
			// prefer the entry with the shortest path (project root before backup subfolders)
			if (!best || entry.name.size() < best->name.size())
			{
				best = &entry;
			}
		}
		return best;
	}

	bool ZipArchive::Extract(const string& fileName, string& out, string& error) const
	{
		const Entry* entry = Find(fileName);
		if (!entry)
		{
			error = "File " + fileName + " not found in ZIP archive";
			return false;
		}
		return Extract(*entry, out, error);
	}

	bool ZipArchive::Extract(const Entry& entry, string& out, string& error) const
	{
		out.clear();
		const uint8_t* p = reinterpret_cast<const uint8_t*>(data->data());
		const size_t size = data->size();
		const size_t local = entry.localHeaderOffset;
		if (local + 30 > size || Get32(p + local) != SignatureLocalHeader)
		{
			error = "Corrupt ZIP local header of " + entry.name;
			return false;
		}
		const size_t start = local + 30 + Get16(p + local + 26) + Get16(p + local + 28);
		if (start + entry.compressedSize > size)
		{
			error = "Corrupt ZIP entry " + entry.name;
			return false;
		}
		if (entry.uncompressedSize > MaxUncompressedSize)
		{
			error = "ZIP entry too large: " + entry.name;
			return false;
		}
		if (entry.method == MethodStored)
		{
			out.assign(reinterpret_cast<const char*>(p + start), entry.compressedSize);
			return true;
		}
		if (entry.method != MethodDeflated)
		{
			error = "Unsupported ZIP compression method in " + entry.name;
			return false;
		}
		out.resize(entry.uncompressedSize);
		z_stream stream;
		memset(&stream, 0, sizeof(stream));
		if (inflateInit2(&stream, -MAX_WBITS) != Z_OK)
		{
			error = "zlib initialisation failed";
			return false;
		}
		stream.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(p + start));
		stream.avail_in = entry.compressedSize;
		stream.next_out = reinterpret_cast<Bytef*>(&out[0]);
		stream.avail_out = entry.uncompressedSize;
		const int ret = inflate(&stream, Z_FINISH);
		inflateEnd(&stream);
		if (ret != Z_STREAM_END || stream.total_out != entry.uncompressedSize)
		{
			error = "Decompression of " + entry.name + " failed";
			out.clear();
			return false;
		}
		return true;
	}
}
