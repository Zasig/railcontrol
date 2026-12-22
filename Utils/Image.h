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

#include <string>

namespace Utils
{
	// Pictures of vehicles
	class Image
	{
		public:
			// Scales a picture down to fit into width x height, the proportions are kept. The result is a PNG.
			// The work is done by ImageMagick, or by ffmpeg if ImageMagick is not installed.
			// Without a working tool the picture is returned unchanged and success is false.
			static std::string Scale(const std::string& image,
				const unsigned int width,
				const unsigned int height,
				bool& success);

			// the MIME type of a picture, taken from its first bytes
			static const char* ContentType(const std::string& image);

			// the size of the pictures in the web interface
			static const unsigned int VehicleWidth = 235;
			static const unsigned int VehicleHeight = 100;

			// the size of the pictures for the CS2
			static const unsigned int Cs2Width = 128;
			static const unsigned int Cs2Height = 48;
	};
} // namespace Utils
