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

#include <cerrno>
#include <cstring>

#include <arpa/inet.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "Hardware/Protocols/MaerklinCANBridge.h"
#include "Languages.h"
#include "Network/Select.h"
#include "Server/CS2/CS2Gateway.h"
#include "Utils/Network.h"
#include "Utils/Utils.h"

using Hardware::Protocols::MaerklinCANBridge;

namespace Server { namespace CS2
{
	static const unsigned char FrameLength = MaerklinCANBridge::FrameLength;
	static const std::chrono::minutes UdpPeerTimeout(10);
	// a client that is more frames behind does not read anymore
	static const size_t MaxQueuedFrames = 5000;
	// pause after each frame of a file, never for bus traffic
	static const unsigned int FileFrameGap = 2; // ms

	CS2Gateway::CS2Gateway(const std::string& broadcastAddress)
	:	ControlInterface(ControlTypeCS2Server),
		Network::TcpServer("0.0.0.0", ReceiverPort, "CS2Gateway"),
		logger(Logger::Logger::GetLogger("CS2Gateway")),
		run(false),
		udpSocket(-1),
		hasBroadcast(false)
	{
		std::memset(&broadcast, 0, sizeof(broadcast));
		broadcast.sin_family = AF_INET;
		broadcast.sin_port = htons(SenderPort);
		if (broadcastAddress.size() && inet_pton(AF_INET, broadcastAddress.c_str(), &broadcast.sin_addr) == 1)
		{
			hasBroadcast = true;
		}
	}

	CS2Gateway::~CS2Gateway()
	{
		Stop();
	}

	void CS2Gateway::Start()
	{
		run = true;

		udpSocket = socket(AF_INET, SOCK_DGRAM, 0);
		if (udpSocket >= 0)
		{
			Utils::Network::SetCloseOnExec(udpSocket);
			int on = 1;
			setsockopt(udpSocket, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
			setsockopt(udpSocket, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
			struct sockaddr_in address;
			std::memset(&address, 0, sizeof(address));
			address.sin_family = AF_INET;
			address.sin_addr.s_addr = htonl(INADDR_ANY);
			address.sin_port = htons(ReceiverPort);
			if (bind(udpSocket, reinterpret_cast<struct sockaddr*>(&address), sizeof(address)) < 0)
			{
				logger->Error(Languages::TextUnableToBindUdpSocket);
				close(udpSocket);
				udpSocket = -1;
			}
			else
			{
				udpThread = std::thread(&CS2Gateway::UdpWorker, this);
			}
		}

		StartTcpServer();

		MaerklinCANBridge::RegisterNetwork([this](const unsigned char* buffer) { SendToNetwork(buffer); });
		logger->Info(Languages::TextCS2GatewayStarted, ReceiverPort);
	}

	void CS2Gateway::Stop()
	{
		if (!run)
		{
			return;
		}
		run = false;
		MaerklinCANBridge::UnregisterNetwork();
		TerminateTcpServer();
		if (udpThread.joinable())
		{
			udpThread.join();
		}
		if (udpSocket >= 0)
		{
			close(udpSocket);
			udpSocket = -1;
		}
		CleanUpTcpClients(true);
		logger->Info(Languages::TextCS2GatewayStopped);
	}

	void CS2Gateway::Work(Network::TcpConnection* connection)
	{
		if (!run)
		{
			delete connection;
			return;
		}
		CleanUpTcpClients(false);
		TcpClient* client = new TcpClient();
		client->connection = connection;
		client->terminated = false;
		client->receiver = std::thread(&CS2Gateway::TcpClientReceiver, this, client);
		client->sender = std::thread(&CS2Gateway::TcpClientSender, this, client);
		{
			std::lock_guard<std::mutex> guard(tcpClientsMutex);
			tcpClients.push_back(client);
		}
	}

	void CS2Gateway::TcpClientReceiver(TcpClient* client)
	{
		Utils::Utils::SetThreadName("CS2Gateway TCP");
		Network::TcpConnection* connection = client->connection;
		logger->Info(Languages::TextTcpConnectionEstablished, connection->AddressAsString());
		unsigned char buffer[FrameLength];
		size_t filled = 0;
		while (run && !client->terminated && connection->IsConnected())
		{
			const int ret = connection->Receive(buffer + filled, FrameLength - filled);
			if (ret < 0)
			{
				if (errno == ETIMEDOUT)
				{
					continue;
				}
				break;
			}
			filled += ret;
			if (filled < FrameLength)
			{
				continue;
			}
			filled = 0;
			ToBus(buffer, client);
		}
		logger->Info(Languages::TextTcpConnectionClosed, connection->AddressAsString());
		TerminateTcpClient(client);
	}

	void CS2Gateway::TcpClientSender(TcpClient* client)
	{
		Utils::Utils::SetThreadName("CS2Gateway Send");
		while (run && !client->terminated)
		{
			QueuedFrame frame;
			{
				std::unique_lock<std::mutex> lock(client->queueMutex);
				if (client->queue.empty())
				{
					client->queueCondition.wait_for(lock, std::chrono::seconds(1));
					continue;
				}
				frame = client->queue.front();
				client->queue.pop_front();
			}
			if (client->connection->Send(frame.data.data(), frame.data.size(), MSG_NOSIGNAL) != static_cast<int>(frame.data.size()))
			{
				// closed by the client or it does not read
				TerminateTcpClient(client);
			}
			if (frame.isFile)
			{
				Utils::Utils::SleepForMilliseconds(FileFrameGap);
			}
		}
	}

	void CS2Gateway::TerminateTcpClient(TcpClient* client)
	{
		client->terminated = true;
		client->connection->ShutdownReceive();
		client->queueCondition.notify_all();
	}

	void CS2Gateway::CleanUpTcpClients(const bool all)
	{
		std::list<TcpClient*> toDelete;
		{
			std::lock_guard<std::mutex> guard(tcpClientsMutex);
			for (auto iterator = tcpClients.begin(); iterator != tcpClients.end();)
			{
				TcpClient* client = *iterator;
				if (all || client->terminated)
				{
					toDelete.push_back(client);
					iterator = tcpClients.erase(iterator);
				}
				else
				{
					++iterator;
				}
			}
		}
		for (auto client : toDelete)
		{
			// the sender may wait up to five seconds for a client that does not read
			TerminateTcpClient(client);
			if (client->receiver.joinable())
			{
				client->receiver.join();
			}
			if (client->sender.joinable())
			{
				client->sender.join();
			}
			delete client->connection;
			delete client;
		}
	}

	void CS2Gateway::ToBus(const unsigned char* buffer, TcpClient* client)
	{
		logger->HexIn(buffer, FrameLength);
		if (MaerklinCANBridge::IsUpdateMode())
		{
			// firmware update mode: network clients must not disturb the update
			return;
		}
		MaerklinCANBridge::FileHandler sendFile;
		if (client)
		{
			sendFile = [this, client](const MaerklinCANBridge::Frames& frames) { SendFileToClient(client, frames); };
		}
		if (!MaerklinCANBridge::SendToBus(buffer, sendFile))
		{
			logger->Warning(Languages::TextCS2GatewayNoCanBus);
		}
	}

	void CS2Gateway::SendFileToClient(TcpClient* client, const MaerklinCANBridge::Frames& frames)
	{
		{
			std::lock_guard<std::mutex> guard(client->queueMutex);
			for (const auto& frame : frames)
			{
				logger->HexOut(frame.data(), 5 + frame[4]);
				client->queue.push_back(QueuedFrame{frame, true});
			}
		}
		client->queueCondition.notify_all();
	}

	void CS2Gateway::SendToNetwork(const unsigned char* buffer)
	{
		{
			std::lock_guard<std::mutex> guard(tcpClientsMutex);
			for (auto client : tcpClients)
			{
				if (client->terminated)
				{
					continue;
				}
				bool full = false;
				{
					std::lock_guard<std::mutex> queueGuard(client->queueMutex);
					full = client->queue.size() >= MaxQueuedFrames;
					if (!full)
					{
						QueuedFrame frame;
						std::memcpy(frame.data.data(), buffer, frame.data.size());
						frame.isFile = false;
						client->queue.push_back(frame);
					}
				}
				if (full)
				{
					TerminateTcpClient(client);
					continue;
				}
				client->queueCondition.notify_all();
			}
		}

		if (udpSocket < 0)
		{
			return;
		}
		const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
		std::lock_guard<std::mutex> guard(udpPeersMutex);
		for (auto iterator = udpPeers.begin(); iterator != udpPeers.end();)
		{
			if (now - iterator->second > UdpPeerTimeout)
			{
				iterator = udpPeers.erase(iterator);
				continue;
			}
			if (hasBroadcast && iterator->first == broadcast.sin_addr.s_addr)
			{
				++iterator;
				continue;
			}
			struct sockaddr_in peer;
			std::memset(&peer, 0, sizeof(peer));
			peer.sin_family = AF_INET;
			peer.sin_port = htons(SenderPort);
			peer.sin_addr.s_addr = iterator->first;
			sendto(udpSocket, buffer, FrameLength, MSG_DONTWAIT, reinterpret_cast<struct sockaddr*>(&peer), sizeof(peer));
			++iterator;
		}
		if (hasBroadcast)
		{
			sendto(udpSocket, buffer, FrameLength, MSG_DONTWAIT, reinterpret_cast<struct sockaddr*>(&broadcast), sizeof(broadcast));
		}
	}

	bool CS2Gateway::IsSearch(const unsigned char* buffer)
	{
		const unsigned char command = static_cast<unsigned char>((buffer[0] << 7) | (buffer[1] >> 1));
		const bool isResponse = buffer[1] & 0x01;
		return command == 0x18 && isResponse && buffer[4] == 8 && buffer[11] == 0xEE && buffer[12] == 0xEE;
	}

	void CS2Gateway::AnswerSearch(struct sockaddr_in client)
	{
		if (MaerklinCANBridge::IsUpdateMode())
		{
			return;
		}
		static const unsigned char Ping[FrameLength] = { 0x00, 0x30 };
		client.sin_port = htons(SenderPort);
		logger->HexOut(Ping, FrameLength);
		sendto(udpSocket, Ping, FrameLength, MSG_DONTWAIT, reinterpret_cast<struct sockaddr*>(&client), sizeof(client));
	}

	void CS2Gateway::UdpWorker()
	{
		Utils::Utils::SetThreadName("CS2Gateway UDP");
		unsigned char buffer[FrameLength * 32];
		// clients that search a CS2 -> number of answers still to send
		std::map<in_addr_t, std::pair<struct sockaddr_in, unsigned int>> searches;
		std::chrono::steady_clock::time_point nextAnswer = std::chrono::steady_clock::now();
		while (run)
		{
			if (!searches.empty() && std::chrono::steady_clock::now() >= nextAnswer)
			{
				nextAnswer = std::chrono::steady_clock::now() + std::chrono::seconds(1);
				for (auto iterator = searches.begin(); iterator != searches.end();)
				{
					AnswerSearch(iterator->second.first);
					if (--(iterator->second.second) == 0)
					{
						iterator = searches.erase(iterator);
						continue;
					}
					++iterator;
				}
			}
			fd_set set;
			FD_ZERO(&set);
			FD_SET(udpSocket, &set);
			struct timeval tv;
			tv.tv_sec = searches.empty() ? 1 : 0;
			tv.tv_usec = searches.empty() ? 0 : 200000;
			const int ret = TEMP_FAILURE_RETRY(select(udpSocket + 1, &set, NULL, NULL, &tv));
			if (ret <= 0)
			{
				continue;
			}
			struct sockaddr_in client;
			socklen_t clientLength = sizeof(client);
			const ssize_t size = recvfrom(udpSocket, buffer, sizeof(buffer), 0, reinterpret_cast<struct sockaddr*>(&client), &clientLength);
			if (size < FrameLength || client.sin_family != AF_INET)
			{
				continue;
			}
			{
				std::lock_guard<std::mutex> guard(udpPeersMutex);
				udpPeers[client.sin_addr.s_addr] = std::chrono::steady_clock::now();
			}
			// a datagram may contain several frames
			for (ssize_t offset = 0; offset + FrameLength <= size; offset += FrameLength)
			{
				if (IsSearch(buffer + offset))
				{
					// the first answer may come too early for the client or get lost, so it is repeated
					AnswerSearch(client);
					searches[client.sin_addr.s_addr] = std::make_pair(client, static_cast<unsigned int>(SearchRepeats));
					nextAnswer = std::chrono::steady_clock::now() + std::chrono::seconds(1);
				}
				ToBus(buffer + offset, nullptr);
			}
		}
	}
}} // namespace Server::CS2
