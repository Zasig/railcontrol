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
#include <vector>

#include "DataModel/ObjectIdentifier.h"
#include "DataModel/Timetable.h"
#include "DataModel/TimetableRunner.h"
#include "Manager.h"
#include "Server/Web/HtmlTag.h"
#include "Server/Web/WebClientBase.h"

namespace Server { namespace Web
{
	class WebClientTimetable : public WebClientBase
	{
		public:
			WebClientTimetable() = delete;
			WebClientTimetable(const WebClientTimetable&) = delete;
			WebClientTimetable& operator=(const WebClientTimetable&) = delete;

			inline WebClientTimetable(Manager& manager, WebClientReply& client, Logger::Logger* logger)
			:	WebClientBase(manager, client, logger)
			{
			}

			void RegisterCommands(WebClientCommands& commands) override;

			void HandleTimetableEdit(const std::map<std::string,std::string>& arguments);
			void HandleTimetableSave(const std::map<std::string,std::string>& arguments);
			void HandleTimetableList();
			void HandleTimetableAskDelete(const std::map<std::string,std::string>& arguments);
			void HandleTimetableDelete(const std::map<std::string,std::string>& arguments);
			void HandleTimetableAskStart(const std::map<std::string,std::string>& arguments);
			void HandleTimetableStart(const std::map<std::string,std::string>& arguments);
			void HandleTimetableStop();
			// adds an entry row (type ttentry) or a condition row (type ttcond<number of the entry>) to the edit form
			void HandleRowAdd(const std::map<std::string,std::string>& arguments);

			// timetable, weekday and time for the display, empty if no timetable is running
			static std::string StatusText(const DataModel::TimetableRunner::Status& status);

		private:
			typedef std::map<std::string,DataModel::ObjectIdentifier> ObjectOptions;

			ObjectOptions ActionOptions() const;
			ObjectOptions LocoOptions() const;
			ObjectOptions ConditionObjectOptions() const;
			static HtmlTag HtmlTagField(const Languages::TextSelector label, const HtmlTag& field);
			static HtmlTag HtmlTagEntry(const DataModel::Timetable::Entry& entry,
				const ObjectOptions& actionOptions,
				const ObjectOptions& locoOptions,
				const ObjectOptions& conditionObjectOptions);
			static HtmlTag HtmlTagCondition(const std::string& prefix,
				const DataModel::Timetable::Condition& condition,
				const ObjectOptions& conditionObjectOptions);
			// false if an object does not match its condition
			static bool ConditionsFromArguments(const std::map<std::string,std::string>& arguments,
				const unsigned int entryNumber,
				std::vector<DataModel::Timetable::Condition>& conditions);
			static const char* WeekdayName(const unsigned char weekday);
			static std::string WeekdaysText(const unsigned char weekdays);
	};
}} // namespace Server::Web
