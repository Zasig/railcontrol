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
	// Import of Win-Digipet projects
	class WebClientWdpImport : public WebClientBase
	{
		public:
			WebClientWdpImport() = delete;
			WebClientWdpImport(const WebClientWdpImport&) = delete;
			WebClientWdpImport& operator=(const WebClientWdpImport&) = delete;

			inline WebClientWdpImport(Manager& manager, WebClientReply& client, Logger::Logger* logger)
			:	WebClientBase(manager, client, logger)
			{
			}

			void RegisterCommands(WebClientCommands& commands) override;

			void HandleWdpImport();
			void HandleWdpImportReport();
			void HandleWdpImportRun(const std::map<std::string,std::string>& arguments, const std::string& postFile);
	};
}} // namespace Server::Web
