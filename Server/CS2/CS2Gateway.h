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
#include <condition_variable>
#include <deque>
#include <list>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include <netinet/in.h>

#include "ControlInterface.h"
#include "Hardware/Protocols/MaerklinCANBridge.h"
#include "Logger/Logger.h"
#include "Network/TcpConnection.h"
#include "Network/TcpServer.h"

namespace Server { namespace CS2
{
	// Transparent CAN gateway like the CS2 "CAN2LAN" interface:
	// every frame of the Maerklin CAN bus (received by or sent from RailControl)
	// goes to all network clients, every frame of a network client goes to the bus.
	// TCP: port 15731 in both directions.
	// UDP: clients send to port 15731, the gateway answers to port 15730 of
	// every client that has sent within the last 10 minutes (and optionally to a broadcast address).
	// Files (locos, layout, ...) requested by a TCP client are sent to this client only, not over the bus.
	// SendToNetwork is called by the thread that receives from the CAN bus and never waits for a client:
	// every TCP client has its own queue and sender thread, a client that does not read is disconnected.
	class CS2Gateway : public ControlInterface, private Network::TcpServer
	{
		public:
			static const unsigned short ReceiverPort = 15731;
			static const unsigned short SenderPort = 15730;

			CS2Gateway() = delete;
			CS2Gateway(const CS2Gateway&) = delete;
			CS2Gateway& operator=(const CS2Gateway&) = delete;

			CS2Gateway(const std::string& broadcastAddress);
			~CS2Gateway();

			void Start() override;

			void Stop() override;

			inline const std::string& GetName() const override
			{
				static const std::string Name("CS2Gateway");
				return Name;
			}

		private:
			// repeated answers to a search, one per second
			static constexpr unsigned int SearchRepeats = 5;

			struct QueuedFrame
			{
				std::array<unsigned char, 13> data;
				bool isFile; // belongs to a file of RailControl, not to the bus traffic
			};

			struct TcpClient
			{
				Network::TcpConnection* connection;
				std::thread receiver;
				std::thread sender;
				std::atomic_bool terminated;
				std::mutex queueMutex;
				std::condition_variable queueCondition;
				std::deque<QueuedFrame> queue; // frames to the client
			};

			void Work(Network::TcpConnection* connection) override;

			void TcpClientReceiver(TcpClient* client);

			void TcpClientSender(TcpClient* client);

			// ends both threads of the client, does not wait for them
			static void TerminateTcpClient(TcpClient* client);

			void CleanUpTcpClients(const bool all);

			void SendToNetwork(const unsigned char* buffer);

			void UdpWorker();

			// cs2.exe searches for a CS2 with a ping answer of device type 0xeeee and expects a ping
			static bool IsSearch(const unsigned char* buffer);

			void AnswerSearch(struct sockaddr_in client);

			// client: the TCP client that sent the frame, nullptr for UDP
			void ToBus(const unsigned char* buffer, TcpClient* client);

			// queues all frames of a file without other frames in between
			void SendFileToClient(TcpClient* client, const Hardware::Protocols::MaerklinCANBridge::Frames& frames);

			Logger::Logger* logger;
			std::atomic_bool run;

			std::mutex tcpClientsMutex;
			std::list<TcpClient*> tcpClients;

			int udpSocket;
			std::thread udpThread;
			std::mutex udpPeersMutex;
			// IPv4 address of the client -> last time a frame was received from it
			std::map<in_addr_t, std::chrono::steady_clock::time_point> udpPeers;
			bool hasBroadcast;
			struct sockaddr_in broadcast;
	};
}} // namespace Server::CS2
