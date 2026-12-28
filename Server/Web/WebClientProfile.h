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

#include "DataModel/Profile.h"
#include "Manager.h"
#include "Server/Web/HtmlTag.h"
#include "Server/Web/WebClientBase.h"

namespace Server { namespace Web
{
	class WebClientProfile : public WebClientBase
	{
		public:
			WebClientProfile() = delete;
			WebClientProfile(const WebClientProfile&) = delete;
			WebClientProfile& operator=(const WebClientProfile&) = delete;

			inline WebClientProfile(Manager& manager, WebClientReply& client, Logger::Logger* logger)
			:	WebClientBase(manager, client, logger)
			{
			}

			void RegisterCommands(WebClientCommands& commands) override;

			void HandleProfileEdit(const std::map<std::string,std::string>& arguments);
			void HandleProfileSave(const std::map<std::string,std::string>& arguments);
			void HandleProfileList();
			void HandleProfileAskDelete(const std::map<std::string,std::string>& arguments);
			void HandleProfileDelete(const std::map<std::string,std::string>& arguments);
			// adds an event row (type pevent) to the edit form
			void HandleRowAdd(const std::map<std::string,std::string>& arguments);
			// plays a sound file on the sound device of the server
			void HandleSoundTest(const std::map<std::string,std::string>& arguments);

		private:
			HtmlTag HtmlTagEvent(const unsigned int number, const DataModel::Profile::Event& event) const;
	};
}} // namespace Server::Web
