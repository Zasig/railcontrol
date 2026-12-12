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

#include <map>
#include <string>

namespace Logger
{
	class Logger;
}

namespace Utils
{
	// Plays sound files (mp3, wav, ...) on a local sound device of the server.
	// The files are played by ffmpeg on an ALSA device in the background.
	class Sound
	{
		public:
			static const char* const DeviceNone;
			static const char* const DeviceDefault;

			// ALSA device name -> description of the playback devices of the server
			static std::map<std::string,std::string> Devices();

			// returns false if the player could not be started
			static bool Play(Logger::Logger* logger, const std::string& device, const std::string& path);
	};
} // namespace Utils
