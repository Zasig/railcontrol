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

#include "Manager.h"
#include "Server/Web/WebClientBase.h"

namespace Server { namespace Web
{
	class WebClientRoute;

	class WebClientMacro : public WebClientBase
	{
		public:
			WebClientMacro() = delete;
			WebClientMacro(const WebClientMacro&) = delete;
			WebClientMacro& operator=(const WebClientMacro&) = delete;

			inline WebClientMacro(Manager& manager, WebClientReply& client, Logger::Logger* logger, WebClientRoute& route)
			:	WebClientBase(manager, client, logger),
				route(route)
			{
			}

			void RegisterCommands(WebClientCommands& commands) override;

			void HandleMacroEdit(const std::map<std::string,std::string>& arguments);
			void HandleMacroSave(const std::map<std::string,std::string>& arguments);
			void HandleMacroList();
			void HandleMacroAskDelete(const std::map<std::string,std::string>& arguments);
			void HandleMacroDelete(const std::map<std::string,std::string>& arguments);
			void HandleMacroExecute(const std::map<std::string,std::string>& arguments);

		private:
			WebClientRoute& route;
	};
}} // namespace Server::Web
