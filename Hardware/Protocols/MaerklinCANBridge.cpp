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

#include "Hardware/Protocols/MaerklinCANBridge.h"
#include "Languages.h"
#include "Logger/Logger.h"

namespace Hardware { namespace Protocols
{
	std::mutex MaerklinCANBridge::busMutex;
	std::atomic<const void*> MaerklinCANBridge::busOwner(nullptr);
	MaerklinCANBridge::FrameHandler MaerklinCANBridge::busHandler;
	MaerklinCANBridge::FrameHandler MaerklinCANBridge::parseHandler;
	thread_local const MaerklinCANBridge::FileHandler* MaerklinCANBridge::requesterFileHandler = nullptr;

	std::mutex MaerklinCANBridge::networkMutex;
	MaerklinCANBridge::FrameHandler MaerklinCANBridge::networkHandler;

	std::mutex MaerklinCANBridge::updaterMutex;
	MaerklinCANBridge::FrameHandler MaerklinCANBridge::updaterHandler;
	std::atomic_bool MaerklinCANBridge::updateMode(false);

	std::atomic<long long> MaerklinCANBridge::bootloaderQuietUntil(0);
	std::atomic_bool MaerklinCANBridge::bootloaderActiveLogged(false);

	// bootloader requests of a network client keep RailControl quiet for this time
	// long enough that a stalled updater is never interrupted by a "start application" answer
	static const long long BootloaderQuietTime = 300000; // ms
	// a query without data is also sent by cs2.exe at every start, an updater continues within this time
	static const long long BootloaderQueryQuietTime = 10000; // ms

	static long long NowMs()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	void MaerklinCANBridge::RegisterBus(const void* owner, FrameHandler sendToBus, FrameHandler parseNetworkFrame)
	{
		std::lock_guard<std::mutex> guard(busMutex);
		if (busOwner)
		{
			return;
		}
		busOwner = owner;
		busHandler = sendToBus;
		parseHandler = parseNetworkFrame;
	}

	void MaerklinCANBridge::UnregisterBus(const void* owner)
	{
		std::lock_guard<std::mutex> guard(busMutex);
		if (busOwner != owner)
		{
			return;
		}
		busOwner = nullptr;
		busHandler = nullptr;
		parseHandler = nullptr;
	}

	void MaerklinCANBridge::FrameOnBus(const void* owner, const unsigned char* buffer, const bool received)
	{
		if (owner != busOwner)
		{
			return;
		}
		if (received)
		{
			std::lock_guard<std::mutex> guard(updaterMutex);
			if (updaterHandler)
			{
				updaterHandler(buffer);
			}
		}
		std::lock_guard<std::mutex> guard(networkMutex);
		if (networkHandler)
		{
			networkHandler(buffer);
		}
	}

	void MaerklinCANBridge::SetUpdateMode(const bool on)
	{
		updateMode = on;
	}

	void MaerklinCANBridge::RegisterUpdater(FrameHandler receivedFromBus)
	{
		std::lock_guard<std::mutex> guard(updaterMutex);
		updaterHandler = receivedFromBus;
	}

	void MaerklinCANBridge::UnregisterUpdater()
	{
		std::lock_guard<std::mutex> guard(updaterMutex);
		updaterHandler = nullptr;
	}

	bool MaerklinCANBridge::SendFromUpdater(const unsigned char* buffer)
	{
		std::lock_guard<std::mutex> guard(busMutex);
		if (!busHandler)
		{
			return false;
		}
		busHandler(buffer);
		return true;
	}

	void MaerklinCANBridge::RegisterNetwork(FrameHandler sendToNetwork)
	{
		std::lock_guard<std::mutex> guard(networkMutex);
		networkHandler = sendToNetwork;
	}

	void MaerklinCANBridge::UnregisterNetwork()
	{
		std::lock_guard<std::mutex> guard(networkMutex);
		networkHandler = nullptr;
	}

	bool MaerklinCANBridge::SendToBus(const unsigned char* buffer, const FileHandler& sendFile)
	{
		if (updateMode)
		{
			// in update mode only the built-in updater uses the bus
			return true;
		}
		CheckBootloaderActivity(buffer);
		std::lock_guard<std::mutex> guard(busMutex);
		if (!busHandler)
		{
			return false;
		}
		busHandler(buffer);
		requesterFileHandler = sendFile ? &sendFile : nullptr;
		parseHandler(buffer);
		requesterFileHandler = nullptr;
		return true;
	}

	bool MaerklinCANBridge::SendFileToRequester(const Frames& frames)
	{
		if (!requesterFileHandler)
		{
			return false;
		}
		(*requesterFileHandler)(frames);
		return true;
	}

	void MaerklinCANBridge::CheckBootloaderActivity(const unsigned char* buffer)
	{
		const unsigned char command = static_cast<unsigned char>((buffer[0] << 7) | (buffer[1] >> 1));
		const unsigned char length = buffer[4];
		const bool isBootloader = (command == 0x1B);
		// system command reset (subcommand 0x80) sends a device into its bootloader
		const bool isReset = (command == 0x00) && (length >= 5) && (buffer[9] == 0x80);
		if (!isBootloader && !isReset)
		{
			return;
		}
		const bool isQuery = isBootloader && (length == 0);
		const long long quietUntil = NowMs() + (isQuery ? BootloaderQueryQuietTime : BootloaderQuietTime);
		if (quietUntil > bootloaderQuietUntil)
		{
			bootloaderQuietUntil = quietUntil;
		}
		if (!isQuery && !bootloaderActiveLogged.exchange(true))
		{
			Logger::Logger::GetLogger("CS2Gateway")->Info(Languages::TextCS2GatewayUpdaterActive);
		}
	}

	bool MaerklinCANBridge::IsExternalBootloaderActive()
	{
		if (NowMs() < bootloaderQuietUntil)
		{
			return true;
		}
		if (bootloaderActiveLogged.exchange(false))
		{
			Logger::Logger::GetLogger("CS2Gateway")->Info(Languages::TextCS2GatewayUpdaterFinished);
		}
		return false;
	}
}} // namespace Hardware::Protocols
