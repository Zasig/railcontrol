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

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include <unistd.h>

#include "Utils/Image.h"

using std::string;
using std::to_string;

namespace Utils
{
	namespace
	{
		const char* const ContentTypePng = "image/png";
		const char* const ContentTypeJpeg = "image/jpeg";
		const char* const ContentTypeGif = "image/gif";

		// an empty temporary file that is removed at the end of its scope
		class TemporaryFile
		{
			public:
				TemporaryFile()
				{
					char name[] = "/tmp/railcontrol-image-XXXXXX";
					const int file = mkstemp(name);
					if (file < 0)
					{
						return;
					}
					close(file);
					fileName = name;
				}

				TemporaryFile(const TemporaryFile&) = delete;
				TemporaryFile& operator=(const TemporaryFile&) = delete;

				~TemporaryFile()
				{
					if (!fileName.empty())
					{
						remove(fileName.c_str());
					}
				}

				const string& Name() const
				{
					return fileName;
				}

			private:
				string fileName;
		};

		bool Run(const string& tool, const string& arguments)
		{
			return system(("command -v " + tool + " >/dev/null 2>&1 && " + tool + arguments).c_str()) == 0;
		}
	}

	string Image::Scale(const string& image,
		const unsigned int width,
		const unsigned int height,
		bool& success)
	{
		success = true;
		if (image.empty())
		{
			return image;
		}

		success = false;
		const TemporaryFile input;
		const TemporaryFile output;
		if (input.Name().empty() || output.Name().empty())
		{
			return image;
		}
		{
			std::ofstream inputStream(input.Name(), std::ios::binary);
			inputStream.write(image.data(), image.size());
			inputStream.close();
			if (!inputStream)
			{
				return image;
			}
		}

		const string widthText = to_string(width);
		const string heightText = to_string(height);
		const string magickArguments = " \"" + input.Name() + "\" -auto-orient -resize \"" + widthText + "x" + heightText
			+ ">\" +repage \"png:" + output.Name() + "\"";
		bool scaled = Run("magick", magickArguments) || Run("convert", magickArguments);
		if (!scaled)
		{
			// ffmpeg gets the format of the file: it must not guess it, because it also knows formats that include other files
			const string contentType(ContentType(image));
			const string format(contentType == ContentTypeJpeg ? "jpeg_pipe" : contentType == ContentTypePng ? "png_pipe" : "");
			scaled = !format.empty() && Run("ffmpeg", " -nostdin -loglevel error -y -f " + format + " -i \"" + input.Name()
				+ "\" -vf \"scale='min(" + widthText + ",iw)':'min(" + heightText + ",ih)':force_original_aspect_ratio=decrease\""
				" -frames:v 1 -c:v png -f image2 -update 1 \"" + output.Name() + "\"");
		}
		if (!scaled)
		{
			return image;
		}

		std::ifstream outputStream(output.Name(), std::ios::binary);
		std::ostringstream buffer;
		buffer << outputStream.rdbuf();
		const string scaledImage = buffer.str();
		if (scaledImage.empty())
		{
			return image;
		}
		success = true;
		return scaledImage;
	}

	const char* Image::ContentType(const string& image)
	{
		if (image.compare(0, 3, "\xFF\xD8\xFF") == 0)
		{
			return ContentTypeJpeg;
		}
		if (image.compare(0, 4, "GIF8") == 0)
		{
			return ContentTypeGif;
		}
		return ContentTypePng;
	}
} // namespace Utils
