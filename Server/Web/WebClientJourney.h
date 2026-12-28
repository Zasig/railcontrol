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

#include "DataModel/Journey.h"
#include "Manager.h"
#include "Server/Web/HtmlTag.h"
#include "Server/Web/WebClientBase.h"

namespace Server { namespace Web
{
	class WebClientJourney : public WebClientBase
	{
		public:
			WebClientJourney() = delete;
			WebClientJourney(const WebClientJourney&) = delete;
			WebClientJourney& operator=(const WebClientJourney&) = delete;

			inline WebClientJourney(Manager& manager, WebClientReply& client, Logger::Logger* logger)
			:	WebClientBase(manager, client, logger)
			{
			}

			void RegisterCommands(WebClientCommands& commands) override;

			void HandleJourneyEdit(const std::map<std::string,std::string>& arguments);
			void HandleJourneySave(const std::map<std::string,std::string>& arguments);
			void HandleJourneyList();
			void HandleJourneyAskDelete(const std::map<std::string,std::string>& arguments);
			void HandleJourneyDelete(const std::map<std::string,std::string>& arguments);
			// adds a stage row (type jstage) or a stop row (type jstop) to the edit form
			void HandleRowAdd(const std::map<std::string,std::string>& arguments);
			void HandleLocoStartJourney(const std::map<std::string,std::string>& arguments);

		private:
			static const unsigned int MinAlternatives = 4;
			static const unsigned int MaxAlternatives = 32;

			HtmlTag HtmlTagStage(const unsigned int number, const DataModel::Journey::Stage& stage) const;
			HtmlTag HtmlTagStop(const unsigned int number, const TrackID trackID, const Pause time) const;
			static HtmlTag HtmlTagDeleteRowButton(const std::string& name);
	};
}} // namespace Server::Web
