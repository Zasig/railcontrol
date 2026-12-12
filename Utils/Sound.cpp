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
#include <fcntl.h>
#include <fstream>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "Logger/Logger.h"
#include "Utils/Sound.h"
#include "Utils/Utils.h"

extern char** environ;

using std::map;
using std::string;
using std::vector;

namespace Utils
{
	const char* const Sound::DeviceNone = "";
	const char* const Sound::DeviceDefault = "default";

	static string Trim(const string& text)
	{
		const size_t start = text.find_first_not_of(" \t\r\n");
		if (start == string::npos)
		{
			return "";
		}
		const size_t end = text.find_last_not_of(" \t\r\n");
		return text.substr(start, end - start + 1);
	}

	map<string,string> Sound::Devices()
	{
		map<string,string> devices;
		devices[DeviceDefault] = "default";

		// /proc/asound/cards: " 0 [PCH            ]: HDA-Intel - HDA Intel PCH"
		map<int,std::pair<string,string>> cards;
		std::ifstream cardsFile("/proc/asound/cards");
		string line;
		while (std::getline(cardsFile, line))
		{
			const size_t open = line.find('[');
			const size_t close = line.find(']');
			if (open == string::npos || close == string::npos || close < open)
			{
				continue;
			}
			const int number = std::atoi(line.substr(0, open).c_str());
			const string id = Trim(line.substr(open + 1, close - open - 1));
			const size_t dash = line.find(" - ", close);
			const string name = dash == string::npos ? id : Trim(line.substr(dash + 3));
			cards[number] = std::make_pair(id, name);
		}

		// /proc/asound/pcm: "00-00: ALC233 Analog : ALC233 Analog : playback 1 : capture 1"
		std::ifstream pcmFile("/proc/asound/pcm");
		while (std::getline(pcmFile, line))
		{
			if (line.find("playback") == string::npos || line.size() < 6 || line[2] != '-')
			{
				continue;
			}
			const int card = std::atoi(line.substr(0, 2).c_str());
			const int device = std::atoi(line.substr(3, 2).c_str());
			if (cards.count(card) != 1)
			{
				continue;
			}
			const size_t colon = line.find(':');
			const size_t colon2 = line.find(" : ", colon + 1);
			const string pcmName = Trim(line.substr(colon + 1, colon2 == string::npos ? string::npos : colon2 - colon - 1));
			const string name = "plughw:CARD=" + cards[card].first + ",DEV=" + std::to_string(device);
			devices[name] = cards[card].second + ": " + pcmName + " (" + name + ")";
		}
		return devices;
	}

	bool Sound::Play(Logger::Logger* logger, const string& device, const string& path)
	{
		if (device.empty() || path.empty())
		{
			return false;
		}
		if (access(path.c_str(), R_OK) != 0)
		{
			logger->Warning(Languages::TextSoundFileNotFound, path);
			return false;
		}

		vector<string> arguments = { "ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-i", path, "-f", "alsa", device };
		vector<char*> argv;
		for (auto& argument : arguments)
		{
			argv.push_back(const_cast<char*>(argument.c_str()));
		}
		argv.push_back(nullptr);

		posix_spawn_file_actions_t actions;
		posix_spawn_file_actions_init(&actions);
		posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
		posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
		posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
		pid_t pid;
		const int ret = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
		posix_spawn_file_actions_destroy(&actions);
		if (ret != 0)
		{
			logger->Warning(Languages::TextUnableToStartSoundPlayer, path, std::strerror(ret));
			return false;
		}
		logger->Info(Languages::TextPlayingSoundFile, path, device);

		std::thread([logger, pid, path, device]()
			{
				Utils::SetThreadName("Sound");
				int status = 0;
				waitpid(pid, &status, 0);
				if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
				{
					logger->Warning(Languages::TextSoundFileNotPlayed, path, device);
				}
			}).detach();
		return true;
	}
} // namespace Utils
