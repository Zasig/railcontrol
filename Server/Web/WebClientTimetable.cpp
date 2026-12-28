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

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "DataModel/Timetable.h"
#include "Utils/Integer.h"
#include "Utils/Utils.h"
#include "Server/Web/HtmlTag.h"
#include "Server/Web/HtmlTagButton.h"
#include "Server/Web/HtmlTagButtonCancel.h"
#include "Server/Web/HtmlTagButtonCommandWide.h"
#include "Server/Web/HtmlTagButtonOK.h"
#include "Server/Web/HtmlTagButtonPopupWide.h"
#include "Server/Web/HtmlTagInputHidden.h"
#include "Server/Web/HtmlTagInputInteger.h"
#include "Server/Web/HtmlTagInputIntegerWithLabel.h"
#include "Server/Web/HtmlTagInputText.h"
#include "Server/Web/HtmlTagInputTextWithLabel.h"
#include "Server/Web/HtmlTagSelect.h"
#include "Server/Web/HtmlTagSelectMultiple.h"
#include "Server/Web/HtmlTagSelectWithLabel.h"
#include "Server/Web/WebClientReply.h"
#include "Server/Web/WebClientStatic.h"
#include "Server/Web/WebClientTimetable.h"

using namespace DataModel;
using std::map;
using std::string;
using std::to_string;
using std::vector;

namespace Server { namespace Web
{
	const char* WebClientTimetable::WeekdayName(const unsigned char weekday)
	{
		static const Languages::TextSelector names[Timetable::DaysPerWeek] =
		{
			Languages::TextMonday,
			Languages::TextTuesday,
			Languages::TextWednesday,
			Languages::TextThursday,
			Languages::TextFriday,
			Languages::TextSaturday,
			Languages::TextSunday
		};
		return Languages::GetText(names[weekday % Timetable::DaysPerWeek]);
	}

	string WebClientTimetable::WeekdaysText(const unsigned char weekdays)
	{
		switch (weekdays)
		{
			case Timetable::EveryDay:
				return Languages::GetText(Languages::TextEveryDay);

			case 0x1F:
				return Languages::GetText(Languages::TextMondayToFriday);

			case 0x60:
				return Languages::GetText(Languages::TextWeekend);

			default:
				break;
		}
		string text;
		for (unsigned char day = 0; day < Timetable::DaysPerWeek; ++day)
		{
			if (weekdays & (1 << day))
			{
				text += (text.empty() ? "" : ", ") + string(WeekdayName(day));
			}
		}
		return text.empty() ? "-" : text;
	}

	string WebClientTimetable::StatusText(const TimetableRunner::Status& status)
	{
		switch (status.state)
		{
			case TimetableRunner::StateRunning:
				return status.name + ": " + WeekdayName(status.weekday) + " " + Timetable::TimeToString(status.minute);

			case TimetableRunner::StateStopping:
				return Logger::Logger::Format(Languages::GetText(Languages::TextTimetableStopping), status.name);

			default:
				return "";
		}
	}

	WebClientTimetable::ObjectOptions WebClientTimetable::ActionOptions() const
	{
		ObjectOptions options;
		options["-"] = ObjectIdentifier();
		// routes, journeys and macros may have the same name
		for (auto& route : manager.RouteListByName())
		{
			options[string(Languages::GetText(Languages::TextRoute)) + ": " + route.first] = ObjectIdentifier(ObjectTypeRoute, route.second->GetID());
		}
		for (auto& journey : manager.JourneyListByName())
		{
			options[string(Languages::GetText(Languages::TextJourney)) + ": " + journey.first] = ObjectIdentifier(ObjectTypeJourney, journey.second->GetID());
		}
		for (auto& macro : manager.MacroListByName())
		{
			options[string(Languages::GetText(Languages::TextMacro)) + ": " + macro.first] = ObjectIdentifier(ObjectTypeMacro, macro.second->GetID());
		}
		return options;
	}

	WebClientTimetable::ObjectOptions WebClientTimetable::LocoOptions() const
	{
		ObjectOptions options;
		options[string("- ") + Languages::GetText(Languages::TextEveryLoco) + " -"] = ObjectIdentifier();
		for (auto& loco : manager.LocoIdsByName())
		{
			options[loco.first] = ObjectIdentifier(ObjectTypeLoco, loco.second);
		}
		for (auto& multipleUnit : manager.MultipleUnitConfigByName())
		{
			options[multipleUnit.first] = multipleUnit.second.GetObjectIdentifier();
		}
		return options;
	}

	WebClientTimetable::ObjectOptions WebClientTimetable::ConditionObjectOptions() const
	{
		ObjectOptions options;
		options["-"] = ObjectIdentifier();
		// tracks and feedbacks may have the same name
		for (auto& track : manager.TrackListByName())
		{
			options[string(Languages::GetText(Languages::TextTrack)) + ": " + track.first] = ObjectIdentifier(ObjectTypeTrack, track.second->GetID());
		}
		for (auto& feedback : manager.FeedbackListByName())
		{
			options[string(Languages::GetText(Languages::TextFeedback)) + ": " + feedback.first] = ObjectIdentifier(ObjectTypeFeedback, feedback.second->GetID());
		}
		return options;
	}

	HtmlTag WebClientTimetable::HtmlTagField(const Languages::TextSelector label, const HtmlTag& field)
	{
		HtmlTag content("div");
		content.AddClass("timetable_field");
		content.AddChildTag(HtmlTag("div").AddContent(label));
		content.AddChildTag(field);
		return content;
	}

	HtmlTag WebClientTimetable::HtmlTagEntry(const Timetable::Entry& entry,
		const ObjectOptions& actionOptions,
		const ObjectOptions& locoOptions,
		const ObjectOptions& conditionObjectOptions)
	{
		const string prefix = "ttentry_" + to_string(entry.number);
		const string name = "relation_" + prefix;
		map<int,string> weekdayOptions;
		weekdayOptions[Timetable::EveryDay] = WeekdaysText(Timetable::EveryDay);
		weekdayOptions[0x1F] = WeekdaysText(0x1F);
		weekdayOptions[0x60] = WeekdaysText(0x60);
		for (unsigned char day = 0; day < Timetable::DaysPerWeek; ++day)
		{
			weekdayOptions[1 << day] = WeekdayName(day);
		}
		weekdayOptions[entry.weekdays] = WeekdaysText(entry.weekdays);

		HtmlTagButton deleteButton(Languages::TextDelete, "delete_" + name);
		deleteButton.AddAttribute("onclick", "deleteElement('" + name + "');return false;");
		deleteButton.AddClass("wide_button");

		HtmlTag content("div");
		content.AddId(name);
		content.AddClass("timetable_entry");
		content.AddChildTag(HtmlTag("div").AddContent(Logger::Logger::Format(Languages::GetText(Languages::TextTimetableEntryNumber), static_cast<unsigned int>(entry.number))));
		content.AddChildTag(HtmlTagField(Languages::TextTimetableAction, HtmlTagSelect(prefix + "_action", actionOptions, entry.action).AddClass("select_relation_id")));
		content.AddChildTag(HtmlTagField(Languages::TextLoco, HtmlTagSelect(prefix + "_loco", locoOptions, entry.loco).AddClass("select_relation_id")));
		content.AddChildTag(HtmlTagField(Languages::TextTimetableStartTime, HtmlTagInputText(prefix + "_time", entry.timed ? Timetable::TimeToString(entry.minute) : "")));
		content.AddChildTag(HtmlTagField(Languages::TextTimetableWeekdays, HtmlTagSelect(prefix + "_weekdays", weekdayOptions, static_cast<int>(entry.weekdays)).AddClass("select_relation_id")));
		content.AddChildTag(HtmlTagField(Languages::TextTimetableInterval, HtmlTagInputInteger(prefix + "_interval", entry.interval, 0, Timetable::MinutesPerDay)));
		content.AddChildTag(HtmlTagField(Languages::TextTimetableCount, HtmlTagInputInteger(prefix + "_count", entry.count, 1, 9999)));
		content.AddChildTag(HtmlTagField(Languages::TextStopTime, HtmlTagInputInteger(prefix + "_stop", entry.stop, 0, 255)));
		content.AddChildTag(HtmlTagField(Languages::TextTimetableFollowUps, HtmlTagInputText(prefix + "_followups", Timetable::FollowUpsToString(entry.followUps))));
		content.AddChildTag(HtmlTagField(Languages::TextTimetableDelay, HtmlTagInputInteger(prefix + "_delay", entry.delay, 0, 9999)));
		content.AddChildTag(HtmlTagField(Languages::TextAllowedPropulsions, HtmlTagSelectMultiple(prefix + "_propulsion", WebClientStatic::PropulsionOptions(), entry.propulsions)));
		content.AddChildTag(HtmlTagField(Languages::TextAllowedTrainTypes, HtmlTagSelectMultiple(prefix + "_traintype", WebClientStatic::TrainTypeOptions(), entry.trainTypes)));

		const string conditionType = "ttcond" + to_string(entry.number);
		HtmlTag conditionsDiv("div");
		conditionsDiv.AddId("relation" + conditionType);
		conditionsDiv.AddClass("timetable_conditions");
		conditionsDiv.AddChildTag(HtmlTag("div").AddContent(Languages::TextTimetableConditions));
		unsigned int conditionNumber = 1;
		for (auto& condition : entry.conditions)
		{
			conditionsDiv.AddChildTag(HtmlTagCondition(conditionType + "_" + to_string(conditionNumber), condition, conditionObjectOptions));
			++conditionNumber;
		}
		const string conditionCounter = to_string(conditionNumber);
		conditionsDiv.AddChildTag(HtmlTagInputHidden("relationcounter" + conditionType, conditionCounter));
		conditionsDiv.AddChildTag(HtmlTag("div").AddId("new_" + conditionType + "_priority_" + conditionCounter));
		content.AddChildTag(conditionsDiv);
		HtmlTagButton conditionButton(Languages::TextTimetableNewCondition, "newrelation" + conditionType);
		conditionButton.AddAttribute("onclick", "addRelation('" + conditionType + "');return false;");
		conditionButton.AddClass("wide_button");
		content.AddChildTag(conditionButton);
		content.AddChildTag(deleteButton);
		return content;
	}

	HtmlTag WebClientTimetable::HtmlTagCondition(const string& prefix,
		const Timetable::Condition& condition,
		const ObjectOptions& conditionObjectOptions)
	{
		map<int,Languages::TextSelector> joinOptions;
		joinOptions[0] = Languages::TextTimetableAnd;
		joinOptions[1] = Languages::TextTimetableOr;
		map<int,Languages::TextSelector> typeOptions;
		typeOptions[Timetable::ConditionTrainOnTrack] = Languages::TextTimetableConditionTrainOnTrack;
		typeOptions[Timetable::ConditionNoTrainOnTrack] = Languages::TextTimetableConditionNoTrainOnTrack;
		typeOptions[Timetable::ConditionTrainToTrack] = Languages::TextTimetableConditionTrainToTrack;
		typeOptions[Timetable::ConditionNoTrainToTrack] = Languages::TextTimetableConditionNoTrainToTrack;
		typeOptions[Timetable::ConditionFeedbackOccupied] = Languages::TextTimetableConditionFeedbackOccupied;
		typeOptions[Timetable::ConditionFeedbackFree] = Languages::TextTimetableConditionFeedbackFree;

		const string name = "relation_" + prefix;
		HtmlTagButton deleteButton(Languages::TextDelete, "delete_" + name);
		deleteButton.AddAttribute("onclick", "deleteElement('" + name + "');return false;");
		deleteButton.AddClass("wide_button");

		HtmlTag content("div");
		content.AddId(name);
		content.AddChildTag(HtmlTagSelect(prefix + "_join", joinOptions, condition.orPrevious ? 1 : 0).AddClass("select_relation_state"));
		content.AddChildTag(HtmlTagSelect(prefix + "_type", typeOptions, static_cast<int>(condition.type)).AddClass("select_relation_id"));
		content.AddChildTag(HtmlTagSelect(prefix + "_object", conditionObjectOptions, condition.object).AddClass("select_relation_id"));
		content.AddChildTag(deleteButton);
		return content;
	}

	void WebClientTimetable::HandleRowAdd(const map<string, string>& arguments)
	{
		const string type = Utils::Utils::GetStringMapEntry(arguments, "type");
		const unsigned short priority = static_cast<unsigned short>(Utils::Utils::GetIntegerMapEntry(arguments, "priority", 1));
		HtmlTag container;
		if (type.compare(0, 6, "ttcond") == 0)
		{
			// the type is used as element name in the reply
			const string conditionType = "ttcond" + to_string(Utils::Integer::StringToInteger(type.substr(6), 0));
			container.AddChildTag(HtmlTagCondition(conditionType + "_" + to_string(priority), Timetable::Condition(), ConditionObjectOptions()));
			container.AddChildTag(HtmlTag("div").AddId("new_" + conditionType + "_priority_" + to_string(priority + 1)));
			client.ReplyHtmlWithHeader(container);
			return;
		}
		Timetable::Entry entry;
		entry.number = priority;
		container.AddChildTag(HtmlTagEntry(entry, ActionOptions(), LocoOptions(), ConditionObjectOptions()));
		container.AddChildTag(HtmlTag("div").AddId("new_ttentry_priority_" + to_string(entry.number + 1)));
		client.ReplyHtmlWithHeader(container);
	}

	bool WebClientTimetable::ConditionsFromArguments(const map<string, string>& arguments,
		const unsigned int entryNumber,
		vector<Timetable::Condition>& conditions)
	{
		const string conditionType = "ttcond" + to_string(entryNumber);
		const unsigned int counter = Utils::Utils::GetIntegerMapEntry(arguments, "relationcounter" + conditionType, 0);
		// an empty first condition of a group must not connect the next one with the previous group
		bool orPrevious = true;
		for (unsigned int number = 1; number < counter; ++number)
		{
			const string prefix = conditionType + "_" + to_string(number);
			const int type = Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_type", -1);
			if (type < 0 || type >= Timetable::ConditionTypes)
			{
				continue;
			}
			orPrevious &= Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_join", 0) == 1;
			Timetable::Condition condition;
			condition.type = static_cast<Timetable::ConditionType>(type);
			condition.object = ObjectIdentifier(Utils::Utils::GetStringMapEntry(arguments, prefix + "_object"));
			if (condition.object.GetObjectID() == ObjectNone)
			{
				continue;
			}
			if (condition.object.GetObjectType() != Timetable::Condition::GetObjectTypeOf(condition.type))
			{
				return false;
			}
			condition.orPrevious = orPrevious && !conditions.empty();
			conditions.push_back(condition);
			orPrevious = true;
		}
		return true;
	}

	void WebClientTimetable::HandleTimetableEdit(const map<string, string>& arguments)
	{
		const TimetableID timetableID = Utils::Utils::GetIntegerMapEntry(arguments, "timetable", TimetableNone);
		string name = Languages::GetText(Languages::TextNew);
		unsigned short startMinute = Timetable::DefaultStartMinute;
		unsigned char factor = Timetable::DefaultFactor;
		vector<Timetable::Entry> entries;
		const Timetable* timetable = manager.GetTimetable(timetableID);
		if (timetable)
		{
			name = timetable->GetName();
			startMinute = timetable->GetStartMinute();
			factor = timetable->GetFactor();
			entries = timetable->GetEntries();
		}

		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(name).AddId("popup_title"));
		HtmlTag tabMenu("div");
		tabMenu.AddChildTag(WebClientStatic::HtmlTagTabMenuItem("basic", Languages::TextBasic, true));
		tabMenu.AddChildTag(WebClientStatic::HtmlTagTabMenuItem("entries", Languages::TextTimetableEntries));
		content.AddChildTag(tabMenu);

		HtmlTag formContent("form");
		formContent.AddId("editform");
		formContent.AddChildTag(HtmlTagInputHidden("cmd", "timetablesave"));
		formContent.AddChildTag(HtmlTagInputHidden("timetable", to_string(timetableID)));

		HtmlTag basicContent("div");
		basicContent.AddId("tab_basic");
		basicContent.AddClass("tab_content");
		basicContent.AddChildTag(HtmlTagInputTextWithLabel("name", Languages::TextName, name).AddAttribute("onkeyup", "updateName();"));
		basicContent.AddChildTag(HtmlTagInputTextWithLabel("start", Languages::TextTimetableStartTime, Timetable::TimeToString(startMinute)));
		basicContent.AddChildTag(HtmlTagInputIntegerWithLabel("factor", Languages::TextTimetableFactor, factor, 1, Timetable::MaxFactor));
		formContent.AddChildTag(basicContent);

		const ObjectOptions actionOptions = ActionOptions();
		const ObjectOptions locoOptions = LocoOptions();
		const ObjectOptions conditionObjectOptions = ConditionObjectOptions();
		HtmlTag entriesDiv("div");
		entriesDiv.AddId("relationttentry");
		unsigned int nextNumber = 1;
		for (auto& entry : entries)
		{
			entriesDiv.AddChildTag(HtmlTagEntry(entry, actionOptions, locoOptions, conditionObjectOptions));
			nextNumber = std::max(nextNumber, entry.number + 1u);
		}
		const string counter = to_string(nextNumber);
		entriesDiv.AddChildTag(HtmlTagInputHidden("relationcounterttentry", counter));
		entriesDiv.AddChildTag(HtmlTag("div").AddId("new_ttentry_priority_" + counter));
		HtmlTag entriesContent("div");
		entriesContent.AddId("tab_entries");
		entriesContent.AddClass("tab_content");
		entriesContent.AddClass("hidden");
		entriesContent.AddChildTag(HtmlTag("p").AddContent(Languages::TextTimetableEntriesHint));
		entriesContent.AddChildTag(entriesDiv);
		HtmlTagButton newButton(Languages::TextNew, "newrelationttentry");
		newButton.AddAttribute("onclick", "addRelation('ttentry');return false;");
		newButton.AddClass("wide_button");
		entriesContent.AddChildTag(newButton);
		formContent.AddChildTag(entriesContent);

		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(formContent));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientTimetable::HandleTimetableSave(const map<string, string>& arguments)
	{
		const TimetableID timetableID = Utils::Utils::GetIntegerMapEntry(arguments, "timetable", TimetableNone);
		const string name = Utils::Utils::GetStringMapEntry(arguments, "name");
		const string start = Utils::Utils::GetStringMapEntry(arguments, "start");
		const unsigned int factor = Utils::Utils::GetIntegerMapEntry(arguments, "factor", Timetable::DefaultFactor);
		unsigned short startMinute = Timetable::DefaultStartMinute;
		if (!Timetable::TimeFromString(start, startMinute))
		{
			client.ReplyResponse(WebClientReply::ResponseError, Languages::TextTimetableTimeInvalid, start);
			return;
		}

		vector<Timetable::Entry> entries;
		const unsigned int counter = Utils::Utils::GetIntegerMapEntry(arguments, "relationcounterttentry", 0);
		for (unsigned int number = 1; number <= counter; ++number)
		{
			const string prefix = "ttentry_" + to_string(number);
			const string action = Utils::Utils::GetStringMapEntry(arguments, prefix + "_action");
			if (action.empty())
			{
				continue;
			}
			Timetable::Entry entry;
			entry.number = static_cast<unsigned short>(number);
			entry.action = ObjectIdentifier(action);
			const ObjectType actionType = entry.action.GetObjectType();
			if (entry.action.GetObjectID() == ObjectNone
				|| (actionType != ObjectTypeRoute && actionType != ObjectTypeJourney && actionType != ObjectTypeMacro))
			{
				continue;
			}
			const ObjectIdentifier loco(Utils::Utils::GetStringMapEntry(arguments, prefix + "_loco"));
			if (loco.GetObjectID() != ObjectNone && (loco.GetObjectType() == ObjectTypeLoco || loco.GetObjectType() == ObjectTypeMultipleUnit))
			{
				entry.loco = loco;
			}
			const string time = Utils::Utils::GetStringMapEntry(arguments, prefix + "_time");
			if (!time.empty())
			{
				if (!Timetable::TimeFromString(time, entry.minute))
				{
					client.ReplyResponse(WebClientReply::ResponseError, Languages::TextTimetableTimeInvalid, time);
					return;
				}
				entry.timed = true;
			}
			entry.weekdays = static_cast<unsigned char>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_weekdays", Timetable::EveryDay) & Timetable::EveryDay);
			entry.interval = static_cast<unsigned short>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_interval", 0));
			entry.count = static_cast<unsigned short>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_count", 1));
			entry.stop = static_cast<Pause>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_stop", 0) & 0xFF);
			entry.followUps = Timetable::FollowUpsFromString(Utils::Utils::GetStringMapEntry(arguments, prefix + "_followups"));
			entry.delay = static_cast<unsigned short>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_delay", 0));
			entry.propulsions = static_cast<Propulsion>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_propulsion", PropulsionAll));
			if (entry.propulsions == PropulsionUnknown)
			{
				entry.propulsions = PropulsionAll;
			}
			entry.trainTypes = static_cast<TrainType>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_traintype", TrainTypeAll));
			if (entry.trainTypes == TrainTypeUnknown)
			{
				entry.trainTypes = TrainTypeAll;
			}
			if (!ConditionsFromArguments(arguments, number, entry.conditions))
			{
				client.ReplyResponse(WebClientReply::ResponseError, Languages::TextTimetableConditionInvalid, number);
				return;
			}
			entries.push_back(entry);
		}

		string result;
		if (!manager.TimetableSave(timetableID, name, startMinute, factor, entries, result))
		{
			client.ReplyResponse(WebClientReply::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextTimetableSaved, name);
	}

	void WebClientTimetable::HandleTimetableList()
	{
		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(Languages::TextTimetables));
		const TimetableRunner::Status status = manager.TimetableStatus();
		HtmlTag table("table");
		map<string,string> timetableArgument;
		for (auto& timetable : manager.TimetableListByName())
		{
			HtmlTag row("tr");
			row.AddChildTag(HtmlTag("td").AddContent(timetable.first));
			const string idString = to_string(timetable.second->GetID());
			timetableArgument["timetable"] = idString;
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextEdit, "timetableedit_" + idString, timetableArgument, "timetablelist")));
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextDelete, "timetableaskdelete_" + idString, timetableArgument)));
			if (status.state == TimetableRunner::StateStopped)
			{
				row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextTimetableStart, "timetableaskstart_" + idString, timetableArgument)));
			}
			else if (status.timetableID == timetable.second->GetID())
			{
				row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonCommandWide(Languages::TextStop, "timetablestop", timetableArgument, "cancelEditForm();")));
			}
			table.AddChildTag(row);
		}
		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(table));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonPopupWide(Languages::TextNew, "timetableedit_0", "timetablelist"));
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientTimetable::HandleTimetableAskDelete(const map<string, string>& arguments)
	{
		const TimetableID timetableID = Utils::Utils::GetIntegerMapEntry(arguments, "timetable", TimetableNone);
		const Timetable* timetable = manager.GetTimetable(timetableID);
		if (!timetable)
		{
			client.ReplyHtmlWithHeaderAndParagraph(Languages::TextTimetableDoesNotExist);
			return;
		}

		HtmlTag content;
		content.AddContent(HtmlTag("h1").AddContent(Languages::TextDeleteTimetable));
		content.AddContent(HtmlTag("p").AddContent(Languages::TextAreYouSureToDelete, timetable->GetName()));
		content.AddContent(HtmlTag("form").AddId("editform")
			.AddContent(HtmlTagInputHidden("cmd", "timetabledelete"))
			.AddContent(HtmlTagInputHidden("timetable", to_string(timetableID)))
			);
		content.AddContent(HtmlTagButtonCancel());
		content.AddContent(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientTimetable::HandleTimetableDelete(const map<string, string>& arguments)
	{
		const TimetableID timetableID = Utils::Utils::GetIntegerMapEntry(arguments, "timetable", TimetableNone);
		const Timetable* timetable = manager.GetTimetable(timetableID);
		if (!timetable)
		{
			client.ReplyResponse(WebClientReply::ResponseError, Languages::TextTimetableDoesNotExist);
			return;
		}
		const string name = timetable->GetName();
		string result;
		if (!manager.TimetableDelete(timetableID, result))
		{
			client.ReplyResponse(WebClientReply::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextTimetableDeleted, name);
	}

	void WebClientTimetable::HandleTimetableAskStart(const map<string, string>& arguments)
	{
		const TimetableID timetableID = Utils::Utils::GetIntegerMapEntry(arguments, "timetable", TimetableNone);
		const Timetable* timetable = manager.GetTimetable(timetableID);
		if (!timetable)
		{
			client.ReplyHtmlWithHeaderAndParagraph(Languages::TextTimetableDoesNotExist);
			return;
		}

		map<int,string> weekdayOptions;
		for (unsigned char day = 0; day < Timetable::DaysPerWeek; ++day)
		{
			weekdayOptions[day] = WeekdayName(day);
		}

		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(timetable->GetName()));
		HtmlTag formContent("form");
		formContent.AddId("editform");
		formContent.AddChildTag(HtmlTagInputHidden("cmd", "timetablestart"));
		formContent.AddChildTag(HtmlTagInputHidden("timetable", to_string(timetableID)));
		formContent.AddChildTag(HtmlTagSelectWithLabel("weekday", Languages::TextWeekday, weekdayOptions, 0));
		formContent.AddChildTag(HtmlTagInputTextWithLabel("time", Languages::TextTimetableStartTime, Timetable::TimeToString(timetable->GetStartMinute())));
		formContent.AddChildTag(HtmlTagInputIntegerWithLabel("factor", Languages::TextTimetableFactor, timetable->GetFactor(), 1, Timetable::MaxFactor));
		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(formContent));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientTimetable::HandleTimetableStart(const map<string, string>& arguments)
	{
		const TimetableID timetableID = Utils::Utils::GetIntegerMapEntry(arguments, "timetable", TimetableNone);
		const Timetable* timetable = manager.GetTimetable(timetableID);
		if (!timetable)
		{
			client.ReplyResponse(WebClientReply::ResponseError, Languages::TextTimetableDoesNotExist);
			return;
		}
		const string name = timetable->GetName();
		const unsigned char weekday = static_cast<unsigned char>(Utils::Utils::GetIntegerMapEntry(arguments, "weekday", 0) % Timetable::DaysPerWeek);
		const unsigned int factor = Utils::Utils::GetIntegerMapEntry(arguments, "factor", timetable->GetFactor());
		const string time = Utils::Utils::GetStringMapEntry(arguments, "time");
		unsigned short minute = timetable->GetStartMinute();
		if (!time.empty() && !Timetable::TimeFromString(time, minute))
		{
			client.ReplyResponse(WebClientReply::ResponseError, Languages::TextTimetableTimeInvalid, time);
			return;
		}
		string result;
		if (!manager.TimetableStart(timetableID, weekday, minute, factor, result))
		{
			client.ReplyResponse(WebClientReply::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextTimetableStarted, name);
	}

	void WebClientTimetable::HandleTimetableStop()
	{
		const string name = manager.TimetableStatus().name;
		if (!manager.TimetableStop())
		{
			client.ReplyHtmlWithHeaderAndParagraph(Languages::TextTimetableNotRunning);
			return;
		}
		client.ReplyHtmlWithHeaderAndParagraph(Logger::Logger::Format(Languages::GetText(Languages::TextTimetableStopping), name));
	}

	void WebClientTimetable::RegisterCommands(WebClientCommands& commands)
	{
		commands.Add("timetablelist", [this](const Arguments&) { HandleTimetableList(); });
		commands.Add("timetableedit", [this](const Arguments& arguments) { HandleTimetableEdit(arguments); });
		commands.Add("timetablesave", [this](const Arguments& arguments) { HandleTimetableSave(arguments); });
		commands.Add("timetableaskdelete", [this](const Arguments& arguments) { HandleTimetableAskDelete(arguments); });
		commands.Add("timetabledelete", [this](const Arguments& arguments) { HandleTimetableDelete(arguments); });
		commands.Add("timetableaskstart", [this](const Arguments& arguments) { HandleTimetableAskStart(arguments); });
		commands.Add("timetablestart", [this](const Arguments& arguments) { HandleTimetableStart(arguments); });
		commands.Add("timetablestop", [this](const Arguments&) { HandleTimetableStop(); });
	}
}} // namespace Server::Web
