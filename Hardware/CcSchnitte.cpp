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

#include "Hardware/CcSchnitte.h"
#include <thread>

#include "Utils/Utils.h"

// OS X does not define B500000
#ifdef __APPLE__
#ifndef B500000
#define B500000 500000
#endif
#endif

namespace Hardware
{
	const std::chrono::milliseconds CcSchnitte::MinimalSendGap(20);

	CcSchnitte::CcSchnitte(const HardwareParams* params)
	:	MaerklinCAN(params,
			"CC-Schnitte / " + params->GetName() + " at serial port " + params->GetArg1(),
			params->GetName(),
			IsCS2MainEmulation(params->GetArg2())),
		serialLine(HardwareInterface::logger, params->GetArg1(), B500000, 8, 'N', 1, true)
	{
		HardwareInterface::logger->Info(Languages::TextStarting, GetFullName());

		if (!serialLine.IsConnected())
		{
			SetCommunicationError();
			return;
		}
		Init();
	}

	CcSchnitte::~CcSchnitte()
	{
		Stop();
	}

	void CcSchnitte::Send(const unsigned char* buffer)
	{
		if (!serialLine.IsConnected())
		{
			SetCommunicationError();
			return;
		}
		std::lock_guard<std::mutex> guard(sendMutex);
		const std::chrono::steady_clock::duration sinceLastSend = std::chrono::steady_clock::now() - lastSend;
		if (sinceLastSend < MinimalSendGap)
		{
			std::this_thread::sleep_for(MinimalSendGap - sinceLastSend);
		}
		const ssize_t sent = serialLine.Send(buffer, CANCommandBufferLength);
		lastSend = std::chrono::steady_clock::now();
		if (sent == -1)
		{
			HardwareInterface::logger->Error(Languages::TextUnableToSendDataToControl);
			SetCommunicationError();
		}
	}

	void CcSchnitte::Receiver()
	{
		while (run)
		{
			if (!serialLine.IsConnected())
			{
				HardwareInterface::logger->Error(Languages::TextUnableToReceiveData);
				SetCommunicationError();
				return;
			}
			unsigned char buffer[CANCommandBufferLength];
			ssize_t datalen = serialLine.ReceiveExact(buffer, CANCommandBufferLength);
			if (!run)
			{
				break;
			}
			if (datalen == 0)
			{
				// no data received
				continue;
			}
			if (datalen != CANCommandBufferLength)
			{
				HardwareInterface::logger->Error(Languages::TextInvalidDataReceived);
				SetCommunicationError();
				continue;
			}
			Parse(buffer);
		}
	}
} // namespace
