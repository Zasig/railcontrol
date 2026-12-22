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
#include <chrono>
#include <functional>
#include <mutex>
#include <vector>

namespace Hardware { namespace Protocols
{
	// Connects the Maerklin CAN bus of the hardware (e.g. CC-Schnitte) with the
	// CS2 CAN gateway (TCP/UDP port 15731) so that network clients like updaters
	// or the mDecoderTool see the raw CAN bus like on a CS2.
	// Frames are always 13 bytes (4 bytes CAN ID, 1 byte length, 8 bytes data).
	class MaerklinCANBridge
	{
		public:
			static const unsigned char FrameLength = 13;

			typedef std::function<void(const unsigned char* buffer)> FrameHandler;
			typedef std::vector<std::array<unsigned char, FrameLength>> Frames;
			typedef std::function<void(const Frames& frames)> FileHandler;

			MaerklinCANBridge() = delete;

			// bus side: the first Maerklin CAN hardware registers itself
			// sendToBus: sends a frame of a network client to the bus
			// parseNetworkFrame: lets RailControl see the frame like a frame received from the bus
			static void RegisterBus(const void* owner, FrameHandler sendToBus, FrameHandler parseNetworkFrame);
			static void UnregisterBus(const void* owner);

			// a frame was received from (received = true) or sent to the bus by RailControl
			static void FrameOnBus(const void* owner, const unsigned char* buffer, const bool received);

			// network side: the CS2 gateway
			static void RegisterNetwork(FrameHandler sendToNetwork);
			static void UnregisterNetwork();

			// frame from a network client to the bus, returns false if no bus is available
			// sendFile: takes the files that RailControl sends as answer to this frame.
			// Without it the files go over the bus.
			static bool SendToBus(const unsigned char* buffer, const FileHandler& sendFile = nullptr);

			// Hands a file to the network client whose frame is handled by the calling thread.
			// Returns false if there is none, then the file has to go over the bus.
			// cs2.exe drops a file if another frame with the hash of RailControl (e.g. a speed command)
			// is between the data frames. On the bus this can not be avoided without delaying commands.
			static bool SendFileToRequester(const Frames& frames);

			// While a network client uses the CAN bootloader (e.g. a firmware updater),
			// RailControl must not answer bootloader requests nor send its own pings.
			static bool IsExternalBootloaderActive();

			// Firmware update mode: RailControl and the network clients send nothing to the bus,
			// only the built-in firmware updater does.
			static void SetUpdateMode(const bool on);
			static inline bool IsUpdateMode()
			{
				return updateMode;
			}

			// RailControl itself sends nothing (update mode) or no pings and bootloader answers (external updater)
			static inline bool IsRailControlQuiet()
			{
				return updateMode || IsExternalBootloaderActive();
			}

			static inline bool HasBus()
			{
				return busOwner != nullptr;
			}

			// built-in firmware updater: receives all frames received from the bus
			static void RegisterUpdater(FrameHandler receivedFromBus);
			static void UnregisterUpdater();
			// frame of the built-in firmware updater to the bus, returns false if no bus is available
			static bool SendFromUpdater(const unsigned char* buffer);

		private:
			static void CheckBootloaderActivity(const unsigned char* buffer);

			static std::mutex busMutex;
			static std::atomic<const void*> busOwner;
			static FrameHandler busHandler;
			static FrameHandler parseHandler;
			static thread_local const FileHandler* requesterFileHandler;

			static std::mutex networkMutex;
			static FrameHandler networkHandler;

			static std::mutex updaterMutex;
			static FrameHandler updaterHandler;
			static std::atomic_bool updateMode;

			static std::atomic<long long> bootloaderQuietUntil; // steady clock in milliseconds, 0 = never
			static std::atomic_bool bootloaderActiveLogged;
	};
}} // namespace Hardware::Protocols
