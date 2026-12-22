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

#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>

#include "Hardware/Protocols/GleisboxUpdater.h"
#include "Hardware/Protocols/MaerklinCANBridge.h"
#include "Languages.h"
#include "Utils/Integer.h"
#include "Utils/Utils.h"

using std::string;
using std::vector;

namespace Hardware { namespace Protocols
{
	static const uint16_t UpdaterHash = 0x4711;       // hash used by the CS2 and gb2-update for the update
	static const unsigned char CommandSystem = 0x00;
	static const unsigned char CommandPing = 0x18;
	static const unsigned char CommandBootloader = 0x1B;
	static const unsigned char SubCommandReset = 0x80;
	static const unsigned char BootloaderSelectBlock = 0x44;
	static const unsigned char BootloaderBlockCrc = 0x88;  // also the positive answer
	static const unsigned char BootloaderNack1 = 0xF1;
	static const unsigned char BootloaderNack2 = 0xF2;
	static const size_t BlockSize = 512;
	static const unsigned char BootBlocks = 2;            // blocks 0 and 1 hold the bootloader and are never written
	static const unsigned int AnswerTimeoutMs = 5000;    // like gb2-update
	static const unsigned int ScanTimeMs = 1500;
	static const unsigned char GleisboxUidPrefix = 0x47;
	static const size_t MinFileSize = 4 * 1024;
	static const size_t MaxFileSize = 120 * 1024;

	static inline unsigned char FrameCommand(const unsigned char* frame)
	{
		return static_cast<unsigned char>((frame[0] << 7) | (frame[1] >> 1));
	}

	static inline bool FrameIsResponse(const unsigned char* frame)
	{
		return frame[1] & 0x01;
	}

	static inline uint32_t FrameUid(const unsigned char* frame)
	{
		return (static_cast<uint32_t>(frame[5]) << 24) | (static_cast<uint32_t>(frame[6]) << 16)
			| (static_cast<uint32_t>(frame[7]) << 8) | frame[8];
	}

	static inline bool IsGleisboxPingType(const uint16_t type)
	{
		return type == 0x0010 || type == 0x0011;
	}

	// device type byte in the answer of the bootloader, as accepted by gb2-update
	static inline bool IsGleisboxBootloaderType(const unsigned char type)
	{
		return type == 0x10 || type == 0x11 || type == 0x32;
	}

	static inline bool IsAllowedOtherDevice(const uint16_t type)
	{
		return type == 0x0040; // Link S88 is a passive bus member
	}

	GleisboxUpdater::GleisboxUpdater(StatusHandler statusHandler, IncompleteHandler incompleteHandler)
	:	logger(Logger::Logger::GetLogger("GleisboxUpdater")),
		statusHandler(statusHandler),
		incompleteHandler(incompleteHandler),
		running(false),
		run(true)
	{
	}

	GleisboxUpdater::~GleisboxUpdater()
	{
		run = false;
		receivedCondition.notify_all();
		if (worker.joinable())
		{
			worker.join();
		}
		MaerklinCANBridge::UnregisterUpdater();
	}

	uint16_t GleisboxUpdater::Crc(const unsigned char* data, const size_t length)
	{
		// CRC-16/CCITT, polynomial 0x1021, start value 0xffff
		uint16_t crc = 0xFFFF;
		for (size_t i = 0; i < length; ++i)
		{
			crc ^= static_cast<uint16_t>(data[i]) << 8;
			for (int bit = 0; bit < 8; ++bit)
			{
				crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021) : static_cast<uint16_t>(crc << 1);
			}
		}
		return crc;
	}

	string GleisboxUpdater::LastStatus() const
	{
		std::lock_guard<std::mutex> guard(statusMutex);
		return lastStatus;
	}

	void GleisboxUpdater::SetStatus(const string& text)
	{
		{
			std::lock_guard<std::mutex> guard(statusMutex);
			lastStatus = text;
		}
		logger->Info(Languages::TextFirmwareStatus, text);
		if (statusHandler)
		{
			statusHandler(text);
		}
	}

	string GleisboxUpdater::DeviceText(const Device& device) const
	{
		string name;
		switch (device.type)
		{
			case 0x0010:
			case 0x0011:
				name = "Gleisbox";
				break;

			case 0x0030:
			case 0x0032:
			case 0x0033:
			case 0x0034:
				name = "MS2";
				break;

			case 0x0040:
				name = "Link S88";
				break;

			case 0x0020:
				name = "Connect 6021";
				break;

			case 0x0000:
				name = "GFP";
				break;

			case 0xFFFF:
			case 0xFFF0:
			case 0xEEEE:
				name = "CS2";
				break;

			case 0xFFE0:
				name = "Wireless";
				break;

			default:
				name = "0x" + Utils::Integer::IntegerToHex(device.type, 4);
				break;
		}
		char text[80];
		snprintf(text, sizeof(text), "%s UID 0x%08X %u.%u%s", name.c_str(), device.uid, device.major, device.minor,
			device.inBootloader ? " (Bootloader)" : "");
		return string(text);
	}

	bool GleisboxUpdater::LoadFirmware(const string& fileName, Firmware& firmware, string& report) const
	{
		FILE* file = fopen(fileName.c_str(), "rb");
		if (!file)
		{
			report = Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareFileNotReadable), fileName);
			return false;
		}
		vector<unsigned char> data(MaxFileSize + 1);
		const size_t size = fread(data.data(), 1, data.size(), file);
		fclose(file);
		data.resize(size);

		// 016-gb2.bin starts with 00 00 00 ff ff ff and the version (major, minor) in byte 6 and 7
		static const unsigned char Signature[] = { 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF };
		if (size < MinFileSize || size > MaxFileSize || memcmp(data.data(), Signature, sizeof(Signature)) != 0
			|| data[6] == 0 || data[6] > 9)
		{
			report = Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareFileInvalid), fileName);
			return false;
		}
		const size_t blocks = (size + BlockSize - 1) / BlockSize;
		if (blocks + BootBlocks > 0xFF)
		{
			report = Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareFileInvalid), fileName);
			return false;
		}
		firmware.fileSize = size;
		firmware.major = data[6];
		firmware.minor = data[7];
		data.resize(blocks * BlockSize, 0xFF);
		firmware.data = data;
		report = Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareFileVersion), fileName, firmware.major, firmware.minor, size);
		return true;
	}

	bool GleisboxUpdater::FindGleisbox(const Firmware& firmware, Device& device, string& report)
	{
		if (!MaerklinCANBridge::IsUpdateMode())
		{
			report += string("<br>") + Languages::GetText(Languages::TextFirmwareNeedsUpdateMode);
			return false;
		}
		if (!MaerklinCANBridge::HasBus())
		{
			report += string("<br>") + Languages::GetText(Languages::TextFirmwareNoCanBus);
			return false;
		}

		std::map<uint32_t,Device> devices;
		Frame frame;

		// 1. every running device answers the ping
		ClearReceived();
		if (!Send(CommandPing, UpdaterHash, {}))
		{
			report += string("<br>") + Languages::GetText(Languages::TextFirmwareNoCanBus);
			return false;
		}
		const auto pingEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(ScanTimeMs);
		while (true)
		{
			const auto now = std::chrono::steady_clock::now();
			if (now >= pingEnd)
			{
				break;
			}
			const unsigned int left = static_cast<unsigned int>(std::chrono::duration_cast<std::chrono::milliseconds>(pingEnd - now).count());
			if (!WaitFor([](const Frame& f) { return FrameCommand(f.data()) == CommandPing && FrameIsResponse(f.data()) && f[4] == 8; }, left, frame))
			{
				break;
			}
			Device found = { FrameUid(frame.data()), frame[9], frame[10], static_cast<uint16_t>((frame[11] << 8) | frame[12]), false };
			devices[found.uid] = found;
		}

		// 2. a Gleisbox waiting in its bootloader (e.g. after an interrupted update) answers the bootloader query
		ClearReceived();
		if (!Send(CommandBootloader, UpdaterHash, {}))
		{
			report += string("<br>") + Languages::GetText(Languages::TextFirmwareNoCanBus);
			return false;
		}
		const auto bootEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(ScanTimeMs);
		while (true)
		{
			const auto now = std::chrono::steady_clock::now();
			if (now >= bootEnd)
			{
				break;
			}
			const unsigned int left = static_cast<unsigned int>(std::chrono::duration_cast<std::chrono::milliseconds>(bootEnd - now).count());
			if (!WaitFor([](const Frame& f) { return FrameCommand(f.data()) == CommandBootloader && FrameIsResponse(f.data()) && f[4] == 8; }, left, frame))
			{
				break;
			}
			const uint32_t uid = FrameUid(frame.data());
			if (devices.count(uid))
			{
				// a running device that also answers the bootloader query
				continue;
			}
			Device found = { uid, frame[9], frame[10], frame[12], true };
			devices[uid] = found;
		}

		vector<Device> gleisboxes;
		bool ok = true;
		for (auto& entry : devices)
		{
			const Device& d = entry.second;
			report += string("<br>") + Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareDeviceFound), DeviceText(d));
			const bool isGleisbox = (static_cast<unsigned char>(d.uid >> 24) == GleisboxUidPrefix)
				&& (d.inBootloader ? IsGleisboxBootloaderType(static_cast<unsigned char>(d.type)) : IsGleisboxPingType(d.type));
			if (isGleisbox)
			{
				gleisboxes.push_back(d);
				continue;
			}
			if (!d.inBootloader && IsAllowedOtherDevice(d.type))
			{
				continue;
			}
			report += string("<br>") + Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareOtherDevice), DeviceText(d));
			ok = false;
		}

		if (gleisboxes.size() == 0)
		{
			report += string("<br>") + Languages::GetText(Languages::TextFirmwareNoGleisbox);
			return false;
		}
		if (gleisboxes.size() > 1)
		{
			report += string("<br>") + Languages::GetText(Languages::TextFirmwareSeveralGleisboxes);
			return false;
		}
		if (!ok)
		{
			return false;
		}

		device = gleisboxes.front();
		if (device.inBootloader)
		{
			report += string("<br>") + Languages::GetText(Languages::TextFirmwareReadyBootloader);
			return true;
		}
		const unsigned int deviceVersion = (device.major << 8) | device.minor;
		const unsigned int fileVersion = (firmware.major << 8) | firmware.minor;
		if (deviceVersion >= fileVersion)
		{
			report += string("<br>") + Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareAlreadyUpToDate),
				device.major, device.minor, firmware.major, firmware.minor);
			return false;
		}
		report += string("<br>") + Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareReady),
			device.major, device.minor, firmware.major, firmware.minor);
		return true;
	}

	bool GleisboxUpdater::Check(const string& fileName, string& report)
	{
		if (running)
		{
			report = Languages::GetText(Languages::TextFirmwareAlreadyRunning);
			return false;
		}
		Firmware firmware;
		if (!LoadFirmware(fileName, firmware, report))
		{
			return false;
		}
		MaerklinCANBridge::RegisterUpdater([this](const unsigned char* buffer) { Received(buffer); });
		Device device;
		const bool ok = FindGleisbox(firmware, device, report);
		MaerklinCANBridge::UnregisterUpdater();
		return ok;
	}

	bool GleisboxUpdater::Start(const string& fileName, string& report)
	{
		if (running.exchange(true))
		{
			report = Languages::GetText(Languages::TextFirmwareAlreadyRunning);
			return false;
		}
		if (worker.joinable())
		{
			worker.join();
		}
		Firmware firmware;
		if (!LoadFirmware(fileName, firmware, report))
		{
			running = false;
			return false;
		}
		MaerklinCANBridge::RegisterUpdater([this](const unsigned char* buffer) { Received(buffer); });
		Device device;
		if (!FindGleisbox(firmware, device, report))
		{
			MaerklinCANBridge::UnregisterUpdater();
			running = false;
			return false;
		}
		report += string("<br>") + Languages::GetText(Languages::TextFirmwareStarted);
		worker = std::thread(&GleisboxUpdater::Worker, this, firmware, device);
		return true;
	}

	void GleisboxUpdater::Worker(Firmware firmware, Device device)
	{
		Utils::Utils::SetThreadName("GleisboxUpdater");
		Transfer(firmware, device);
		MaerklinCANBridge::UnregisterUpdater();
		running = false;
	}

	bool GleisboxUpdater::Transfer(const Firmware& firmware, const Device& device)
	{
		const unsigned char uid[4] = { static_cast<unsigned char>(device.uid >> 24), static_cast<unsigned char>(device.uid >> 16),
			static_cast<unsigned char>(device.uid >> 8), static_cast<unsigned char>(device.uid) };
		const unsigned char blocks = static_cast<unsigned char>(firmware.data.size() / BlockSize);
		SetStatus(Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareStartedDetail), DeviceText(device), firmware.major, firmware.minor, blocks));

		ClearReceived();
		if (!device.inBootloader)
		{
			// documented system reset: the Gleisbox restarts into its bootloader
			if (!Send(CommandSystem, UpdaterHash, { uid[0], uid[1], uid[2], uid[3], SubCommandReset, 0xFF }))
			{
				SetStatus(Languages::GetText(Languages::TextFirmwareSendError));
				return false;
			}
			Utils::Utils::SleepForMilliseconds(500);
		}

		// wait for the bootloader, nothing has been written until here
		Frame frame;
		bool inBootloader = false;
		for (int attempt = 0; attempt < 3 && run && !inBootloader; ++attempt)
		{
			if (!Send(CommandBootloader, UpdaterHash, {}))
			{
				SetStatus(Languages::GetText(Languages::TextFirmwareSendError));
				return false;
			}
			inBootloader = WaitFor([&uid](const Frame& f)
				{
					return FrameCommand(f.data()) == CommandBootloader && FrameIsResponse(f.data()) && f[4] == 8
						&& memcmp(f.data() + 5, uid, 4) == 0 && IsGleisboxBootloaderType(f[12]);
				}, 2000, frame);
		}
		if (!inBootloader)
		{
			SetStatus(Languages::GetText(Languages::TextFirmwareBootloaderNotReached));
			return false;
		}

		// From now on the firmware of the Gleisbox is incomplete until the last block is confirmed.
		// Starting the application now could make the Gleisbox unusable, so the update mode must stay on.
		if (incompleteHandler)
		{
			incompleteHandler(true);
		}

		// blocks from the last to the first like the CS2 and gb2-update
		for (int index = blocks - 1; index >= 0; --index)
		{
			if (!run)
			{
				SetStatus(Languages::GetText(Languages::TextFirmwareAbortedShutdown));
				return false;
			}
			if (!TransferBlock(firmware, device, static_cast<unsigned char>(index)))
			{
				return false;
			}
			const unsigned int done = blocks - index;
			if (done == 1 || done % 5 == 0 || index == 0)
			{
				SetStatus(Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareBlock), done, blocks));
			}
		}

		if (incompleteHandler)
		{
			incompleteHandler(false);
		}

		// the Gleisbox may announce itself with the new version
		string finished = Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareFinished), blocks);
		if (WaitFor([&uid](const Frame& f)
			{
				return FrameCommand(f.data()) == CommandPing && FrameIsResponse(f.data()) && f[4] == 8 && memcmp(f.data() + 5, uid, 4) == 0;
			}, 3000, frame))
		{
			finished += " " + Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareFinishedVersion), frame[9], frame[10]);
		}
		SetStatus(finished);
		return true;
	}

	bool GleisboxUpdater::TransferBlock(const Firmware& firmware, const Device& device, const unsigned char blockIndex)
	{
		const unsigned char uid[4] = { static_cast<unsigned char>(device.uid >> 24), static_cast<unsigned char>(device.uid >> 16),
			static_cast<unsigned char>(device.uid >> 8), static_cast<unsigned char>(device.uid) };
		const unsigned char blockId = static_cast<unsigned char>(blockIndex + BootBlocks);
		const unsigned int blockNumber = static_cast<unsigned int>(blockId);
		const unsigned char* data = firmware.data.data() + blockIndex * BlockSize;
		Frame frame;

		// select block, the bootloader echoes the selection
		ClearReceived();
		if (!Send(CommandBootloader, UpdaterHash, { uid[0], uid[1], uid[2], uid[3], BootloaderSelectBlock, blockId }))
		{
			SetStatus(Languages::GetText(Languages::TextFirmwareSendError));
			return false;
		}
		if (!WaitFor([&uid, blockId](const Frame& f)
			{
				return FrameCommand(f.data()) == CommandBootloader && FrameIsResponse(f.data()) && f[4] == 6
					&& memcmp(f.data() + 5, uid, 4) == 0 && f[9] == BootloaderSelectBlock && f[10] == blockId;
			}, AnswerTimeoutMs, frame))
		{
			SetStatus(Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareTimeout), blockNumber));
			return false;
		}

		// 64 data frames with 8 bytes each, the hash holds the frame number
		for (unsigned int part = 0; part < BlockSize / 8; ++part)
		{
			vector<unsigned char> partData(data + part * 8, data + part * 8 + 8);
			if (!Send(CommandBootloader, static_cast<uint16_t>(0x0300 | part), partData))
			{
				SetStatus(Languages::GetText(Languages::TextFirmwareSendError));
				return false;
			}
		}

		// CRC of the block, the bootloader answers 0x88 (ok) or 0xf1/0xf2 (rejected)
		const uint16_t crc = Crc(data, BlockSize);
		if (!Send(CommandBootloader, UpdaterHash, { uid[0], uid[1], uid[2], uid[3], BootloaderBlockCrc,
			static_cast<unsigned char>(crc >> 8), static_cast<unsigned char>(crc & 0xFF) }))
		{
			SetStatus(Languages::GetText(Languages::TextFirmwareSendError));
			return false;
		}
		if (!WaitFor([&uid](const Frame& f)
			{
				return FrameCommand(f.data()) == CommandBootloader && FrameIsResponse(f.data()) && f[4] == 5
					&& memcmp(f.data() + 5, uid, 4) == 0
					&& (f[9] == BootloaderBlockCrc || f[9] == BootloaderNack1 || f[9] == BootloaderNack2);
			}, AnswerTimeoutMs, frame))
		{
			SetStatus(Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareTimeout), blockNumber));
			return false;
		}
		if (frame[9] != BootloaderBlockCrc)
		{
			SetStatus(Logger::Logger::Format(Languages::GetText(Languages::TextFirmwareNack), blockNumber));
			return false;
		}
		return true;
	}

	void GleisboxUpdater::Received(const unsigned char* buffer)
	{
		Frame frame;
		memcpy(frame.data(), buffer, frame.size());
		{
			std::lock_guard<std::mutex> guard(receivedMutex);
			received.push_back(frame);
			while (received.size() > 1000)
			{
				received.pop_front();
			}
		}
		receivedCondition.notify_all();
	}

	void GleisboxUpdater::ClearReceived()
	{
		std::lock_guard<std::mutex> guard(receivedMutex);
		received.clear();
	}

	bool GleisboxUpdater::WaitFor(const std::function<bool(const Frame&)>& condition, const unsigned int timeoutMs, Frame& frame)
	{
		const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
		std::unique_lock<std::mutex> lock(receivedMutex);
		while (run)
		{
			while (!received.empty())
			{
				Frame next = received.front();
				received.pop_front();
				if (condition(next))
				{
					frame = next;
					return true;
				}
			}
			if (receivedCondition.wait_until(lock, end) == std::cv_status::timeout && received.empty())
			{
				return false;
			}
		}
		return false;
	}

	bool GleisboxUpdater::Send(const unsigned char command, const uint16_t hash, const vector<unsigned char>& data)
	{
		unsigned char buffer[13];
		memset(buffer, 0, sizeof(buffer));
		buffer[0] = static_cast<unsigned char>(command >> 7);
		buffer[1] = static_cast<unsigned char>(command << 1);
		buffer[2] = static_cast<unsigned char>(hash >> 8);
		buffer[3] = static_cast<unsigned char>(hash & 0xFF);
		buffer[4] = static_cast<unsigned char>(data.size());
		memcpy(buffer + 5, data.data(), data.size() > 8 ? 8 : data.size());
		return MaerklinCANBridge::SendFromUpdater(buffer);
	}
}} // namespace Hardware::Protocols
