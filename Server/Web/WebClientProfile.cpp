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

#include <map>
#include <string>
#include <vector>

#include "DataModel/Profile.h"
#include "Utils/Utils.h"
#include "Server/Web/HtmlTag.h"
#include "Server/Web/HtmlTagButton.h"
#include "Server/Web/HtmlTagButtonCancel.h"
#include "Server/Web/HtmlTagButtonOK.h"
#include "Server/Web/HtmlTagButtonPopupWide.h"
#include "Server/Web/HtmlTagInputDelay.h"
#include "Server/Web/HtmlTagInputHidden.h"
#include "Server/Web/HtmlTagInputInteger.h"
#include "Server/Web/HtmlTagInputText.h"
#include "Server/Web/HtmlTagInputTextWithLabel.h"
#include "Server/Web/HtmlTagSelect.h"
#include "Server/Web/HtmlTagSelectMultipleWithLabel.h"
#include "Server/Web/HtmlTagSelectWithLabel.h"
#include "Server/Web/WebClient.h"
#include "Server/Web/WebClientProfile.h"
#include "Server/Web/WebClientStatic.h"

using namespace DataModel;
using std::map;
using std::pair;
using std::string;
using std::to_string;
using std::vector;

namespace Server { namespace Web
{
	namespace
	{
		const unsigned int FunctionStateOff = 0;
		const unsigned int FunctionStateOn = 1;
		const unsigned int FunctionStatePulse = 2;

		// wraps the fields that are only needed for some actions, see the onchange handler of the action select
		HtmlTag ActionField(const string& actions, HtmlTag field, const Profile::Action selectedAction)
		{
			HtmlTag span("span");
			span.AddClass("profile_event_field");
			span.AddAttribute("data-actions", actions);
			if ((" " + actions + " ").find(" " + to_string(selectedAction) + " ") == string::npos)
			{
				span.AddAttribute("style", "display:none");
			}
			span.AddChildTag(field);
			return span;
		}

		Languages::TextSelector ScopeText(const Profile::Scope scope)
		{
			switch (scope)
			{
				case Profile::ScopeLoco:
					return Languages::TextProfileScopeLoco;

				case Profile::ScopeTrainType:
					return Languages::TextProfileScopeTrainType;

				default:
					return Languages::TextProfileScopeAll;
			}
		}
	}

	HtmlTag WebClientProfile::HtmlTagEvent(const unsigned int number, const Profile::Event& event) const
	{
		const string numberString = to_string(number);
		const string name = "relation_pevent_" + numberString;
		const string prefix = "pevent_" + numberString + "_";

		map<string,FeedbackID> feedbackOptions;
		// "(" is sorted before letters and digits
		feedbackOptions[string("(") + Languages::GetText(Languages::TextProfileRouteStart) + ")"] = FeedbackNone;
		for (auto& feedback : manager.FeedbackListByName())
		{
			feedbackOptions[feedback.first] = feedback.second->GetID();
		}

		map<Profile::Action,Languages::TextSelector> actionOptions;
		actionOptions[Profile::ActionSpeedLevel] = Languages::TextSpeed;
		actionOptions[Profile::ActionSpeedPercent] = Languages::TextProfileSpeedPercent;
		actionOptions[Profile::ActionFunction] = Languages::TextFunction;
		actionOptions[Profile::ActionOrientation] = Languages::TextOrientation;
		actionOptions[Profile::ActionMacro] = Languages::TextMacro;
		actionOptions[Profile::ActionSound] = Languages::TextSound;

		map<Profile::SpeedLevel,Languages::TextSelector> levelOptions;
		levelOptions[Profile::SpeedLevelStop] = Languages::TextStop;
		levelOptions[Profile::SpeedLevelCreeping] = Languages::TextCreepingSpeed;
		levelOptions[Profile::SpeedLevelReduced] = Languages::TextReducedSpeed;
		levelOptions[Profile::SpeedLevelTravel] = Languages::TextTravelSpeed;
		levelOptions[Profile::SpeedLevelMax] = Languages::TextMaxSpeed;

		map<unsigned int,Languages::TextSelector> stateOptions;
		stateOptions[FunctionStateOff] = Languages::TextOff;
		stateOptions[FunctionStateOn] = Languages::TextOn;
		stateOptions[FunctionStatePulse] = Languages::TextProfileFunctionPulse;

		map<Orientation,Languages::TextSelector> orientationOptions;
		orientationOptions[OrientationLeft] = Languages::TextLeft;
		orientationOptions[OrientationRight] = Languages::TextRight;
		orientationOptions[OrientationChange] = Languages::TextChange;

		map<string,MacroID> macroOptions;
		macroOptions["-"] = MacroNone;
		for (auto& macro : manager.MacroListByName())
		{
			macroOptions[macro.first] = macro.second->GetID();
		}

		const Profile::Action action = event.action;
		const bool isFunction = action == Profile::ActionFunction;
		const unsigned int functionState = event.value2 > FunctionStateOn ? FunctionStatePulse : event.value2;

		HtmlTag content("div");
		content.AddId(name);
		content.AddClass("profile_event");
		HtmlTagButton deleteButton(Languages::TextDelete, "delete_" + name);
		deleteButton.AddAttribute("onclick", "deleteElement('" + name + "');return false;");
		deleteButton.AddClass("wide_button");
		content.AddChildTag(deleteButton);
		content.AddChildTag(HtmlTagSelect(prefix + "feedback", feedbackOptions, event.feedback).AddClass("select_relation_id"));
		content.AddChildTag(HtmlTagInputDelay(prefix + "delay", event.delay, 0, 6000));

		HtmlTagSelect actionSelect(prefix + "action", actionOptions, action);
		actionSelect.AddAttribute("onchange", "var a=this.value;document.getElementById('" + name + "').querySelectorAll('[data-actions]').forEach(function(e){e.style.display=(' '+e.dataset.actions+' ').indexOf(' '+a+' ')>=0?'':'none';});");
		content.AddChildTag(actionSelect);

		content.AddChildTag(ActionField(to_string(Profile::ActionSpeedLevel),
			HtmlTagSelect(prefix + "level", levelOptions, action == Profile::ActionSpeedLevel ? static_cast<Profile::SpeedLevel>(event.value) : Profile::SpeedLevelReduced),
			action));
		content.AddChildTag(ActionField(to_string(Profile::ActionSpeedPercent),
			HtmlTag("span").AddChildTag(HtmlTagInputInteger(prefix + "percent", action == Profile::ActionSpeedPercent ? event.value : 50, 0, 100)).AddContent("%"),
			action));
		content.AddChildTag(ActionField(to_string(Profile::ActionFunction),
			HtmlTag("span").AddContent("F").AddChildTag(HtmlTagInputInteger(prefix + "function", isFunction ? event.value : 0, 0, 127)),
			action));
		// the duration is only needed for a pulse
		const bool isPulse = isFunction && (functionState == FunctionStatePulse);
		HtmlTagSelect stateSelect(prefix + "state", stateOptions, isFunction ? functionState : FunctionStateOn);
		stateSelect.AddAttribute("onchange", "document.getElementById('" + name + "_pulse').style.display=(this.value==='" + to_string(FunctionStatePulse) + "'?'':'none');");
		content.AddChildTag(ActionField(to_string(Profile::ActionFunction), stateSelect, action));
		HtmlTag pulseField("span");
		pulseField.AddId(name + "_pulse");
		if (!isPulse)
		{
			pulseField.AddAttribute("style", "display:none");
		}
		pulseField.AddChildTag(HtmlTagInputDelay(prefix + "duration", isPulse ? event.value2 : 10, 2, 600));
		content.AddChildTag(ActionField(to_string(Profile::ActionFunction), pulseField, action));
		content.AddChildTag(ActionField(to_string(Profile::ActionOrientation),
			HtmlTagSelect(prefix + "orientation", orientationOptions, action == Profile::ActionOrientation ? static_cast<Orientation>(event.value) : OrientationChange),
			action));
		content.AddChildTag(ActionField(to_string(Profile::ActionMacro),
			HtmlTagSelect(prefix + "macro", macroOptions, action == Profile::ActionMacro ? event.value : MacroNone),
			action));

		HtmlTag soundField("span");
		soundField.AddChildTag(HtmlTagInputText(prefix + "file", action == Profile::ActionSound ? event.file : ""));
		HtmlTagButton testButton(Languages::TextProfileSoundTest, "test_" + name);
		testButton.AddAttribute("onclick", "var f=document.querySelector('#" + name + " [name=" + prefix + "file]');fetch('/?cmd=soundtest&file='+encodeURIComponent(f.value));return false;");
		soundField.AddChildTag(testButton);
		content.AddChildTag(ActionField(to_string(Profile::ActionSound), soundField, action));
		return content;
	}

	void WebClientProfile::HandleRowAdd(const map<string, string>& arguments)
	{
		const string type = Utils::Utils::GetStringMapEntry(arguments, "type");
		const unsigned int number = Utils::Utils::GetIntegerMapEntry(arguments, "priority", 1);
		HtmlTag container;
		container.AddChildTag(HtmlTagEvent(number, Profile::Event()));
		container.AddChildTag(HtmlTag("div").AddId("new_" + type + "_priority_" + to_string(number + 1)));
		client.ReplyHtmlWithHeader(container);
	}

	void WebClientProfile::HandleProfileEdit(const map<string, string>& arguments)
	{
		const ProfileID profileID = Utils::Utils::GetIntegerMapEntry(arguments, "profile", ProfileNone);
		string name = Languages::GetText(Languages::TextNew);
		RouteID routeID = Utils::Utils::GetIntegerMapEntry(arguments, "route", RouteNone);
		Profile::Scope scope = Profile::ScopeAll;
		LocoID locoID = LocoNone;
		TrainType trainTypes = TrainTypeUnknown;
		vector<Profile::Event> events;
		const Profile* profile = manager.GetProfile(profileID);
		if (profile)
		{
			name = profile->GetName();
			routeID = profile->GetRoute();
			scope = profile->GetScope();
			locoID = profile->GetLoco();
			trainTypes = profile->GetTrainTypes();
			events = profile->GetEvents();
		}

		map<string,RouteID> routeOptions;
		routeOptions["-"] = RouteNone;
		for (auto& route : manager.RouteListByName())
		{
			routeOptions[route.first] = route.second->GetID();
		}

		map<Profile::Scope,Languages::TextSelector> scopeOptions;
		scopeOptions[Profile::ScopeAll] = Languages::TextProfileScopeAll;
		scopeOptions[Profile::ScopeLoco] = Languages::TextProfileScopeLoco;
		scopeOptions[Profile::ScopeTrainType] = Languages::TextProfileScopeTrainType;

		map<string,LocoID> locoOptions;
		locoOptions["-"] = LocoNone;
		for (auto& loco : manager.LocoIdsByName())
		{
			locoOptions[loco.first] = loco.second;
		}

		vector<pair<TrainType,Languages::TextSelector>> trainTypeOptions;
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypePassenger,Languages::TextTrainTypePassenger));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeInternationalHighSpeed,Languages::TextTrainTypeInternationalHighSpeed));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeNationalHighSpeed,Languages::TextTrainTypeNationalHighSpeed));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeInternationalLongDistance,Languages::TextTrainTypeInternationalLongDistance));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeNationalLongDistance,Languages::TextTrainTypeNationalLongDistance));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeInternationalNight,Languages::TextTrainTypeInternationalNight));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeNationalNight,Languages::TextTrainTypeNationalNight));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeLongDistanceFastLocal,Languages::TextTrainTypeLongDistanceFastLocal));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeFastLocal,Languages::TextTrainTypeFastLocal));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeLocal,Languages::TextTrainTypeLocal));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeSuburban,Languages::TextTrainTypeSuburban));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeUnderground,Languages::TextTrainTypeUnderground));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeHistoric,Languages::TextTrainTypeHistoric));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeExtra,Languages::TextTrainTypeExtra));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypePassengerWithCargo,Languages::TextTrainTypePassengerWithCargo));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeCargo,Languages::TextTrainTypeCargo));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeCargoLongDistance,Languages::TextTrainTypeCargoLongDistance));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeCargoLocal,Languages::TextTrainTypeCargoLocal));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeCargoBlock,Languages::TextTrainTypeCargoBlock));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeCargoTractor,Languages::TextTrainTypeCargoTractor));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeCargoExpress,Languages::TextTrainTypeCargoExpress));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeCargoWithPassenger,Languages::TextTrainTypeCargoWithPassenger));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeRescue,Languages::TextTrainTypeRescue));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeConstruction,Languages::TextTrainTypeConstruction));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeEmpty,Languages::TextTrainTypeEmpty));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeLoco,Languages::TextTrainTypeLoco));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeCleaning,Languages::TextTrainTypeCleaning));
		trainTypeOptions.push_back(pair<TrainType,Languages::TextSelector>(TrainTypeOther,Languages::TextTrainTypeOther));

		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(name).AddId("popup_title"));
		HtmlTag tabMenu("div");
		tabMenu.AddChildTag(WebClientStatic::HtmlTagTabMenuItem("basic", Languages::TextBasic, true));
		tabMenu.AddChildTag(WebClientStatic::HtmlTagTabMenuItem("events", Languages::TextProfileEvents));
		content.AddChildTag(tabMenu);

		HtmlTag formContent("form");
		formContent.AddId("editform");
		formContent.AddChildTag(HtmlTagInputHidden("cmd", "profilesave"));
		formContent.AddChildTag(HtmlTagInputHidden("profile", to_string(profileID)));

		HtmlTag basicContent("div");
		basicContent.AddId("tab_basic");
		basicContent.AddClass("tab_content");
		basicContent.AddChildTag(HtmlTagInputTextWithLabel("name", Languages::TextName, name).AddAttribute("onkeyup", "updateName();"));
		basicContent.AddChildTag(HtmlTagSelectWithLabel("route", Languages::TextRoute, routeOptions, routeID));
		basicContent.AddChildTag(HtmlTagSelectWithLabel("scope", Languages::TextProfileScope, scopeOptions, scope));
		basicContent.AddChildTag(HtmlTagSelectWithLabel("loco", Languages::TextLoco, locoOptions, locoID));
		basicContent.AddChildTag(HtmlTagSelectMultipleWithLabel("traintype", Languages::TextProfileTrainTypes, trainTypeOptions, trainTypes));
		basicContent.AddChildTag(HtmlTag("p").AddContent(Languages::TextProfileScopeHint));
		formContent.AddChildTag(basicContent);

		HtmlTag eventsDiv("div");
		eventsDiv.AddId("relationpevent");
		unsigned int number = 1;
		for (auto& event : events)
		{
			eventsDiv.AddChildTag(HtmlTagEvent(number, event));
			++number;
		}
		const string eventCounter = to_string(number);
		eventsDiv.AddChildTag(HtmlTagInputHidden("relationcounterpevent", eventCounter));
		eventsDiv.AddChildTag(HtmlTag("div").AddId("new_pevent_priority_" + eventCounter));
		HtmlTag eventsContent("div");
		eventsContent.AddId("tab_events");
		eventsContent.AddClass("tab_content");
		eventsContent.AddClass("hidden");
		eventsContent.AddChildTag(HtmlTag("p").AddContent(Languages::TextProfileEventsHint));
		eventsContent.AddChildTag(eventsDiv);
		HtmlTagButton newEventButton(Languages::TextNew, "newrelationpevent");
		newEventButton.AddAttribute("onclick", "addRelation('pevent');return false;");
		newEventButton.AddClass("wide_button");
		eventsContent.AddChildTag(newEventButton);
		formContent.AddChildTag(eventsContent);

		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(formContent));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientProfile::HandleProfileSave(const map<string, string>& arguments)
	{
		const ProfileID profileID = Utils::Utils::GetIntegerMapEntry(arguments, "profile", ProfileNone);
		const string name = Utils::Utils::GetStringMapEntry(arguments, "name");
		const RouteID routeID = Utils::Utils::GetIntegerMapEntry(arguments, "route", RouteNone);
		const Profile::Scope scope = static_cast<Profile::Scope>(Utils::Utils::GetIntegerMapEntry(arguments, "scope", Profile::ScopeAll));
		const LocoID locoID = Utils::Utils::GetIntegerMapEntry(arguments, "loco", LocoNone);
		const TrainType trainTypes = static_cast<TrainType>(Utils::Utils::GetIntegerMapEntry(arguments, "traintype", TrainTypeUnknown));

		vector<Profile::Event> events;
		const unsigned int eventCounter = Utils::Utils::GetIntegerMapEntry(arguments, "relationcounterpevent", 0);
		for (unsigned int number = 1; number <= eventCounter; ++number)
		{
			const string prefix = "pevent_" + to_string(number) + "_";
			if (arguments.count(prefix + "action") == 0)
			{
				// row has been deleted
				continue;
			}
			Profile::Event event;
			event.feedback = Utils::Utils::GetIntegerMapEntry(arguments, prefix + "feedback", FeedbackNone);
			event.delay = static_cast<Delay>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "delay", 0));
			event.action = static_cast<Profile::Action>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "action", Profile::ActionSpeedLevel));
			switch (event.action)
			{
				case Profile::ActionSpeedLevel:
					event.value = Utils::Utils::GetIntegerMapEntry(arguments, prefix + "level", Profile::SpeedLevelReduced);
					break;

				case Profile::ActionSpeedPercent:
					event.value = Utils::Utils::GetIntegerMapEntry(arguments, prefix + "percent", 50);
					break;

				case Profile::ActionFunction:
				{
					event.value = Utils::Utils::GetIntegerMapEntry(arguments, prefix + "function", 0);
					const unsigned int state = Utils::Utils::GetIntegerMapEntry(arguments, prefix + "state", FunctionStateOn);
					if (state == FunctionStatePulse)
					{
						const unsigned int duration = Utils::Utils::GetIntegerMapEntry(arguments, prefix + "duration", 10);
						event.value2 = duration < 2 ? 2 : duration;
					}
					else
					{
						event.value2 = state == FunctionStateOff ? 0 : 1;
					}
					break;
				}

				case Profile::ActionOrientation:
					event.value = Utils::Utils::GetIntegerMapEntry(arguments, prefix + "orientation", OrientationChange);
					break;

				case Profile::ActionMacro:
					event.value = Utils::Utils::GetIntegerMapEntry(arguments, prefix + "macro", MacroNone);
					if (event.value == MacroNone)
					{
						continue;
					}
					break;

				case Profile::ActionSound:
					event.file = Utils::Utils::GetStringMapEntry(arguments, prefix + "file");
					if (event.file.empty())
					{
						continue;
					}
					break;

				default:
					continue;
			}
			events.push_back(event);
		}

		string result;
		if (!manager.ProfileSave(profileID, name, routeID, scope, locoID, trainTypes, events, result))
		{
			client.ReplyResponse(WebClient::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClient::ResponseInfo, Languages::TextProfileSaved, name);
	}

	void WebClientProfile::HandleProfileList()
	{
		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(Languages::TextProfiles));
		HtmlTag table("table");
		const map<string,Profile*> profileList = manager.ProfileListByName();
		map<string,string> profileArgument;
		for (auto& profile : profileList)
		{
			HtmlTag row("tr");
			row.AddChildTag(HtmlTag("td").AddContent(profile.first));
			const Route* route = manager.GetRoute(profile.second->GetRoute());
			row.AddChildTag(HtmlTag("td").AddContent(route ? route->GetName() : "-"));
			row.AddChildTag(HtmlTag("td").AddContent(Languages::GetText(ScopeText(profile.second->GetScope()))));
			const string idString = to_string(profile.second->GetID());
			profileArgument["profile"] = idString;
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextEdit, "profileedit_" + idString, profileArgument, "profilelist")));
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextDelete, "profileaskdelete_" + idString, profileArgument)));
			table.AddChildTag(row);
		}
		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(table));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonPopupWide(Languages::TextNew, "profileedit_0", "profilelist"));
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientProfile::HandleProfileAskDelete(const map<string, string>& arguments)
	{
		const ProfileID profileID = Utils::Utils::GetIntegerMapEntry(arguments, "profile", ProfileNone);
		const Profile* profile = manager.GetProfile(profileID);
		if (!profile)
		{
			client.ReplyHtmlWithHeaderAndParagraph(Languages::TextProfileDoesNotExist);
			return;
		}

		HtmlTag content;
		content.AddContent(HtmlTag("h1").AddContent(Languages::TextDeleteProfile));
		content.AddContent(HtmlTag("p").AddContent(Languages::TextAreYouSureToDelete, profile->GetName()));
		content.AddContent(HtmlTag("form").AddId("editform")
			.AddContent(HtmlTagInputHidden("cmd", "profiledelete"))
			.AddContent(HtmlTagInputHidden("profile", to_string(profileID))
			));
		content.AddContent(HtmlTagButtonCancel());
		content.AddContent(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientProfile::HandleProfileDelete(const map<string, string>& arguments)
	{
		const ProfileID profileID = Utils::Utils::GetIntegerMapEntry(arguments, "profile", ProfileNone);
		const Profile* profile = manager.GetProfile(profileID);
		if (!profile)
		{
			client.ReplyResponse(WebClient::ResponseError, Languages::TextProfileDoesNotExist);
			return;
		}
		const string name = profile->GetName();
		string result;
		if (!manager.ProfileDelete(profileID, result))
		{
			client.ReplyResponse(WebClient::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClient::ResponseInfo, Languages::TextProfileDeleted, name);
	}

	void WebClientProfile::HandleSoundTest(const map<string, string>& arguments)
	{
		const string file = Utils::Utils::GetStringMapEntry(arguments, "file");
		if (!manager.PlaySound(file))
		{
			client.ReplyResponse(WebClient::ResponseError, Languages::TextProfileSoundTestFailed, file);
			return;
		}
		client.ReplyResponse(WebClient::ResponseInfo, Languages::TextProfileSoundTestStarted, file);
	}
}} // namespace Server::Web
