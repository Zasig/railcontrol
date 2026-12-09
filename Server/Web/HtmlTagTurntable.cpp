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

#include <cmath>
#include <string>

#include "DataModel/Turntable.h"
#include "Logger/Logger.h"
#include "Server/Web/HtmlTagTurntable.h"

using std::string;
using std::to_string;

namespace Server { namespace Web
{
	HtmlTagTurntable::HtmlTagTurntable(const DataModel::Turntable* turntable)
	:	HtmlTagLayoutItem(dynamic_cast<const DataModel::LayoutItem*>(turntable))
	{
		const string idString = to_string(turntable->GetID());
		const int size = EdgeLength * turntable->GetWidth();
		const int center = size / 2;
		const int radius = center - 2;
		const unsigned int position = turntable->GetAccessoryState();
		const unsigned int positions = turntable->GetPositions();
		const string centerString = to_string(center);

		// pit with the connections, the bridge points to the current position (position 1 points to the right)
		image = "<circle cx=\"" + centerString + "\" cy=\"" + centerString + "\" r=\"" + to_string(radius) + "\" class=\"turntable_pit\"/>";
		for (unsigned int i = 0; i < positions; ++i)
		{
			const double angle = (2.0 * M_PI * i) / positions;
			const int x1 = center + static_cast<int>(std::lround(std::cos(angle) * (radius - 3)));
			const int y1 = center + static_cast<int>(std::lround(std::sin(angle) * (radius - 3)));
			const int x2 = center + static_cast<int>(std::lround(std::cos(angle) * radius));
			const int y2 = center + static_cast<int>(std::lround(std::sin(angle) * radius));
			image += "<line x1=\"" + to_string(x1) + "\" y1=\"" + to_string(y1) + "\" x2=\"" + to_string(x2) + "\" y2=\"" + to_string(y2) + "\" class=\"turntable_connection\"/>";
		}
		const double bridgeAngle = (position >= 1 && position <= positions) ? (360.0 * (position - 1)) / positions : 0.0;
		image += "<g transform=\"rotate(" + to_string(bridgeAngle) + " " + centerString + " " + centerString + ")\">"
			"<rect x=\"" + to_string(center - radius + 2) + "\" y=\"" + to_string(center - 3) + "\" width=\"" + to_string(2 * radius - 4) + "\" height=\"6\" class=\"turntable_bridge\"/>"
			"<circle cx=\"" + to_string(center + radius - 6) + "\" cy=\"" + centerString + "\" r=\"2\" class=\"turntable_head\"/></g>";
		image += "<text x=\"" + to_string(center - 5) + "\" y=\"" + to_string(center + 15) + "\" class=\"turntable_text\">" + (position ? to_string(position) : "?") + "</text>";

		imageDiv.AddClass("turntable_item");

		const string& name = turntable->GetName();
		AddToolTip(name + " (" + Logger::Logger::Format(Languages::GetText(Languages::TextTurntablePosition), position) + ")");
		AddOnClickMenuEntry(name);
		for (unsigned int i = 1; i <= positions; ++i)
		{
			AddOnClickMenuEntry(Logger::Logger::Format(Languages::GetText(Languages::TextTurntablePosition), i),
				"fireRequestAndForget('/?cmd=turntablestate&turntable=" + idString + "&position=" + to_string(i) + "');",
				i == position ? "turntable_current" : "");
		}
		AddContextMenuEntry(name);
		AddContextMenuEntry(Languages::TextEditTurntable, "loadPopup('/?cmd=turntableedit&turntable=" + idString + "');");
		AddContextMenuEntry(Languages::TextDeleteTurntable, "loadPopup('/?cmd=turntableaskdelete&turntable=" + idString + "');");
		FinishInit();
	}
}} // namespace Server::Web
