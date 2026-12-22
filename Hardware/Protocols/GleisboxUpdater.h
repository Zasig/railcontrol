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

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Logger/Logger.h"

namespace Hardware { namespace Protocols
{
	// Firmware update of the Maerklin Gleisbox 60112/60113/60116 over the Maerklin CAN bus
	// with the file 016-gb2.bin of the CS2/CS3 update images.
	//
	// The update sequence is the one used by the CS2 and reimplemented in gb2-update.c
	// (Gerhard Bertelsmann, github.com/GBert/railroad):
	// - System reset (0x00, subcommand 0x80, documented) sends the Gleisbox into its bootloader
	// - bootloader command 0x1B (not documented by Maerklin): select block (0x44),
	//   64 data frames of 8 bytes (hash 0x0300 + frame), CRC-16/CCITT (0x88)
	// - the blocks are sent from the last to the first, 512 bytes each,
	//   the two blocks of the bootloader itself (block 0 and 1) are never written.
	// It only works in the firmware update mode (MaerklinCANBridge::SetUpdateMode)
	// where RailControl and network clients send nothing to the bus.
	class GleisboxUpdater
	{
		public:
			typedef std::function<void(const std::string&)> StatusHandler;
			// true: the first block is written, the firmware of the Gleisbox is incomplete until the update finishes
			// false: the update finished, all blocks are confirmed by the Gleisbox
			typedef std::function<void(const bool incomplete)> IncompleteHandler;

			struct Device
			{
				uint32_t uid;
				unsigned char major;
				unsigned char minor;
				uint16_t type;
				bool inBootloader;
			};

			GleisboxUpdater() = delete;
			GleisboxUpdater(const GleisboxUpdater&) = delete;
			GleisboxUpdater& operator=(const GleisboxUpdater&) = delete;

			GleisboxUpdater(StatusHandler statusHandler, IncompleteHandler incompleteHandler);
			~GleisboxUpdater();

			// Checks file and bus. Returns true if an update can be started. The report describes the result.
			bool Check(const std::string& fileName, std::string& report);

			// Checks again and starts the update in the background
			bool Start(const std::string& fileName, std::string& report);

			inline bool IsRunning() const
			{
				return running;
			}

			std::string LastStatus() const;

			static uint16_t Crc(const unsigned char* data, const size_t length);

		private:
			typedef std::array<unsigned char, 13> Frame;

			struct Firmware
			{
				std::vector<unsigned char> data; // padded with 0xff to full blocks
				size_t fileSize;
				unsigned char major;
				unsigned char minor;
			};

			bool LoadFirmware(const std::string& fileName, Firmware& firmware, std::string& report) const;
			bool FindGleisbox(const Firmware& firmware, Device& device, std::string& report);
			void Worker(Firmware firmware, Device device);
			bool Transfer(const Firmware& firmware, const Device& device);
			bool TransferBlock(const Firmware& firmware, const Device& device, const unsigned char blockIndex);

			void Received(const unsigned char* buffer);
			void ClearReceived();
			// waits for a frame that fulfills the condition, frames before are discarded
			bool WaitFor(const std::function<bool(const Frame&)>& condition, const unsigned int timeoutMs, Frame& frame);
			bool Send(const unsigned char command, const uint16_t hash, const std::vector<unsigned char>& data);

			void SetStatus(const std::string& text);
			std::string DeviceText(const Device& device) const;

			Logger::Logger* logger;
			StatusHandler statusHandler;
			IncompleteHandler incompleteHandler;
			std::atomic_bool running;
			std::atomic_bool run;
			std::thread worker;

			std::mutex receivedMutex;
			std::condition_variable receivedCondition;
			std::deque<Frame> received;

			mutable std::mutex statusMutex;
			std::string lastStatus;
	};
}} // namespace Hardware::Protocols
