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

#include "DataModel/Journey.h"
#include "Utils/Integer.h"
#include "Utils/Utils.h"
#include "Server/Web/HtmlTag.h"
#include "Server/Web/HtmlTagButton.h"
#include "Server/Web/HtmlTagButtonCancel.h"
#include "Server/Web/HtmlTagButtonOK.h"
#include "Server/Web/HtmlTagButtonPopupWide.h"
#include "Server/Web/HtmlTagInputHidden.h"
#include "Server/Web/HtmlTagInputInteger.h"
#include "Server/Web/HtmlTagInputTextWithLabel.h"
#include "Server/Web/HtmlTagSelect.h"
#include "Server/Web/HtmlTagSelectWithLabel.h"
#include "Server/Web/WebClientReply.h"
#include "Server/Web/WebClientJourney.h"
#include "Server/Web/WebClientStatic.h"

using namespace DataModel;
using std::map;
using std::string;
using std::to_string;
using std::vector;

namespace Server { namespace Web
{
	HtmlTag WebClientJourney::HtmlTagDeleteRowButton(const string& name)
	{
		HtmlTagButton deleteButton(Languages::TextDelete, "delete_" + name);
		deleteButton.AddAttribute("onclick", "deleteElement('" + name + "');return false;");
		deleteButton.AddClass("wide_button");
		return deleteButton;
	}

	HtmlTag WebClientJourney::HtmlTagStage(const unsigned int number, const Journey::Stage& stage) const
	{
		const string numberString = to_string(number);
		const string name = "relation_jstage_" + numberString;
		map<string,RouteID> routeOptions;
		routeOptions["-"] = RouteNone;
		for (auto& route : manager.RouteListByName())
		{
			routeOptions[route.first] = route.second->GetID();
		}
		HtmlTag content("div");
		content.AddId(name);
		content.AddChildTag(HtmlTagDeleteRowButton(name));
		content.AddChildTag(HtmlTag("span").AddContent(Logger::Logger::Format(Languages::GetText(Languages::TextJourneyStage), number)));
		const size_t alternatives = std::max(static_cast<size_t>(MinAlternatives), stage.size());
		for (size_t alternative = 0; alternative < alternatives; ++alternative)
		{
			const RouteID routeID = alternative < stage.size() ? stage[alternative] : RouteNone;
			content.AddChildTag(HtmlTagSelect("jstage_" + numberString + "_" + to_string(alternative + 1), routeOptions, routeID).AddClass("select_relation_id"));
		}
		return content;
	}

	HtmlTag WebClientJourney::HtmlTagStop(const unsigned int number, const TrackID trackID, const Pause time) const
	{
		const string numberString = to_string(number);
		const string name = "relation_jstop_" + numberString;
		map<string,TrackID> trackOptions;
		trackOptions["-"] = TrackNone;
		for (auto& track : manager.TrackListByName())
		{
			trackOptions[track.first] = track.second->GetID();
		}
		HtmlTag content("div");
		content.AddId(name);
		content.AddChildTag(HtmlTagDeleteRowButton(name));
		content.AddChildTag(HtmlTagSelect("jstop_" + numberString + "_track", trackOptions, trackID).AddClass("select_relation_id"));
		content.AddChildTag(HtmlTagInputInteger("jstop_" + numberString + "_time", time, 0, 255).AddClass("select_relation_state"));
		return content;
	}

	void WebClientJourney::HandleRowAdd(const map<string, string>& arguments)
	{
		const string type = Utils::Utils::GetStringMapEntry(arguments, "type");
		const unsigned int number = Utils::Utils::GetIntegerMapEntry(arguments, "priority", 1);
		HtmlTag container;
		if (type.compare("jstop") == 0)
		{
			container.AddChildTag(HtmlTagStop(number, TrackNone, 30));
		}
		else
		{
			container.AddChildTag(HtmlTagStage(number, Journey::Stage()));
		}
		container.AddChildTag(HtmlTag("div").AddId("new_" + type + "_priority_" + to_string(number + 1)));
		client.ReplyHtmlWithHeader(container);
	}

	void WebClientJourney::HandleJourneyEdit(const map<string, string>& arguments)
	{
		const JourneyID journeyID = Utils::Utils::GetIntegerMapEntry(arguments, "journey", JourneyNone);
		string name = Languages::GetText(Languages::TextNew);
		TrackID fromTrack = TrackNone;
		TrackID toTrack = TrackNone;
		vector<Journey::Stage> stages;
		map<TrackID,Pause> stops;
		const Journey* journey = manager.GetJourney(journeyID);
		if (journey)
		{
			name = journey->GetName();
			fromTrack = journey->GetFromTrack();
			toTrack = journey->GetToTrack();
			stages = journey->GetStages();
			stops = journey->GetStops();
		}

		map<string,TrackID> trackOptions;
		trackOptions["-"] = TrackNone;
		for (auto& track : manager.TrackListByName())
		{
			trackOptions[track.first] = track.second->GetID();
		}

		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(name).AddId("popup_title"));
		HtmlTag tabMenu("div");
		tabMenu.AddChildTag(WebClientStatic::HtmlTagTabMenuItem("basic", Languages::TextBasic, true));
		tabMenu.AddChildTag(WebClientStatic::HtmlTagTabMenuItem("stages", Languages::TextStages));
		tabMenu.AddChildTag(WebClientStatic::HtmlTagTabMenuItem("stops", Languages::TextStops));
		content.AddChildTag(tabMenu);

		HtmlTag formContent("form");
		formContent.AddId("editform");
		formContent.AddChildTag(HtmlTagInputHidden("cmd", "journeysave"));
		formContent.AddChildTag(HtmlTagInputHidden("journey", to_string(journeyID)));

		HtmlTag basicContent("div");
		basicContent.AddId("tab_basic");
		basicContent.AddClass("tab_content");
		basicContent.AddChildTag(HtmlTagInputTextWithLabel("name", Languages::TextName, name).AddAttribute("onkeyup", "updateName();"));
		basicContent.AddChildTag(HtmlTagSelectWithLabel("fromtrack", Languages::TextStartTrack, trackOptions, fromTrack));
		basicContent.AddChildTag(HtmlTagSelectWithLabel("totrack", Languages::TextDestinationTrack, trackOptions, toTrack));
		formContent.AddChildTag(basicContent);

		HtmlTag stagesDiv("div");
		stagesDiv.AddId("relationjstage");
		unsigned int number = 1;
		for (auto& stage : stages)
		{
			stagesDiv.AddChildTag(HtmlTagStage(number, stage));
			++number;
		}
		const string stageCounter = to_string(number);
		stagesDiv.AddChildTag(HtmlTagInputHidden("relationcounterjstage", stageCounter));
		stagesDiv.AddChildTag(HtmlTag("div").AddId("new_jstage_priority_" + stageCounter));
		HtmlTag stagesContent("div");
		stagesContent.AddId("tab_stages");
		stagesContent.AddClass("tab_content");
		stagesContent.AddClass("hidden");
		stagesContent.AddChildTag(HtmlTag("p").AddContent(Languages::TextStagesHint));
		stagesContent.AddChildTag(stagesDiv);
		HtmlTagButton newStageButton(Languages::TextNew, "newrelationjstage");
		newStageButton.AddAttribute("onclick", "addRelation('jstage');return false;");
		newStageButton.AddClass("wide_button");
		stagesContent.AddChildTag(newStageButton);
		formContent.AddChildTag(stagesContent);

		HtmlTag stopsDiv("div");
		stopsDiv.AddId("relationjstop");
		number = 1;
		for (auto& stop : stops)
		{
			stopsDiv.AddChildTag(HtmlTagStop(number, stop.first, stop.second));
			++number;
		}
		const string stopCounter = to_string(number);
		stopsDiv.AddChildTag(HtmlTagInputHidden("relationcounterjstop", stopCounter));
		stopsDiv.AddChildTag(HtmlTag("div").AddId("new_jstop_priority_" + stopCounter));
		HtmlTag stopsContent("div");
		stopsContent.AddId("tab_stops");
		stopsContent.AddClass("tab_content");
		stopsContent.AddClass("hidden");
		stopsContent.AddChildTag(HtmlTag("p").AddContent(Languages::TextStopTime));
		stopsContent.AddChildTag(stopsDiv);
		HtmlTagButton newStopButton(Languages::TextNew, "newrelationjstop");
		newStopButton.AddAttribute("onclick", "addRelation('jstop');return false;");
		newStopButton.AddClass("wide_button");
		stopsContent.AddChildTag(newStopButton);
		formContent.AddChildTag(stopsContent);

		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(formContent));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientJourney::HandleJourneySave(const map<string, string>& arguments)
	{
		const JourneyID journeyID = Utils::Utils::GetIntegerMapEntry(arguments, "journey", JourneyNone);
		const string name = Utils::Utils::GetStringMapEntry(arguments, "name");
		const TrackID fromTrack = Utils::Utils::GetIntegerMapEntry(arguments, "fromtrack", TrackNone);
		const TrackID toTrack = Utils::Utils::GetIntegerMapEntry(arguments, "totrack", TrackNone);

		vector<Journey::Stage> stages;
		const unsigned int stageCounter = Utils::Utils::GetIntegerMapEntry(arguments, "relationcounterjstage", 0);
		for (unsigned int number = 1; number <= stageCounter; ++number)
		{
			Journey::Stage stage;
			for (unsigned int alternative = 1; alternative <= MaxAlternatives; ++alternative)
			{
				const RouteID routeID = Utils::Utils::GetIntegerMapEntry(arguments, "jstage_" + to_string(number) + "_" + to_string(alternative), RouteNone);
				if (routeID != RouteNone && std::find(stage.begin(), stage.end(), routeID) == stage.end())
				{
					stage.push_back(routeID);
				}
			}
			if (!stage.empty())
			{
				stages.push_back(stage);
			}
		}

		map<TrackID,Pause> stops;
		const unsigned int stopCounter = Utils::Utils::GetIntegerMapEntry(arguments, "relationcounterjstop", 0);
		for (unsigned int number = 1; number <= stopCounter; ++number)
		{
			const string prefix = "jstop_" + to_string(number);
			const TrackID trackID = Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_track", TrackNone);
			if (trackID != TrackNone)
			{
				stops[trackID] = static_cast<Pause>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_time", 0) & 0xFF);
			}
		}

		string result;
		if (!manager.JourneySave(journeyID, name, fromTrack, toTrack, stages, stops, result))
		{
			client.ReplyResponse(WebClientReply::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextJourneySaved, name);
	}

	void WebClientJourney::HandleJourneyList()
	{
		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(Languages::TextJourneys));
		HtmlTag table("table");
		const map<string,Journey*> journeyList = manager.JourneyListByName();
		map<string,string> journeyArgument;
		for (auto& journey : journeyList)
		{
			HtmlTag row("tr");
			row.AddChildTag(HtmlTag("td").AddContent(journey.first));
			const string idString = to_string(journey.second->GetID());
			journeyArgument["journey"] = idString;
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextEdit, "journeyedit_" + idString, journeyArgument, "journeylist")));
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextDelete, "journeyaskdelete_" + idString, journeyArgument)));
			table.AddChildTag(row);
		}
		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(table));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonPopupWide(Languages::TextNew, "journeyedit_0", "journeylist"));
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientJourney::HandleJourneyAskDelete(const map<string, string>& arguments)
	{
		const JourneyID journeyID = Utils::Utils::GetIntegerMapEntry(arguments, "journey", JourneyNone);
		const Journey* journey = manager.GetJourney(journeyID);
		if (!journey)
		{
			client.ReplyHtmlWithHeaderAndParagraph(Languages::TextJourneyDoesNotExist);
			return;
		}

		HtmlTag content;
		content.AddContent(HtmlTag("h1").AddContent(Languages::TextDeleteJourney));
		content.AddContent(HtmlTag("p").AddContent(Languages::TextAreYouSureToDelete, journey->GetName()));
		content.AddContent(HtmlTag("form").AddId("editform")
			.AddContent(HtmlTagInputHidden("cmd", "journeydelete"))
			.AddContent(HtmlTagInputHidden("journey", to_string(journeyID))
			));
		content.AddContent(HtmlTagButtonCancel());
		content.AddContent(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientJourney::HandleJourneyDelete(const map<string, string>& arguments)
	{
		const JourneyID journeyID = Utils::Utils::GetIntegerMapEntry(arguments, "journey", JourneyNone);
		const Journey* journey = manager.GetJourney(journeyID);
		if (!journey)
		{
			client.ReplyResponse(WebClientReply::ResponseError, Languages::TextJourneyDoesNotExist);
			return;
		}
		const string name = journey->GetName();
		string result;
		if (!manager.JourneyDelete(journeyID, result))
		{
			client.ReplyResponse(WebClientReply::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextJourneyDeleted, name);
	}

	void WebClientJourney::HandleLocoStartJourney(const map<string, string>& arguments)
	{
		const TrackID trackID = Utils::Utils::GetIntegerMapEntry(arguments, "track", TrackNone);
		const JourneyID journeyID = Utils::Utils::GetIntegerMapEntry(arguments, "journey", JourneyNone);
		const string afterText = Utils::Utils::GetStringMapEntry(arguments, "after", "stop");
		Journey::After after = Journey::AfterStop;
		if (afterText.compare("automode") == 0)
		{
			after = Journey::AfterAutomode;
		}
		else if (afterText.compare("repeat") == 0)
		{
			after = Journey::AfterRepeat;
		}
		string result;
		if (!manager.LocoBaseStartJourney(trackID, journeyID, after, result))
		{
			client.ReplyHtmlWithHeaderAndParagraph(result);
			return;
		}
		client.ReplyHtmlWithHeaderAndParagraph("Journey started");
	}

	void WebClientJourney::RegisterCommands(WebClientCommands& commands)
	{
		commands.Add("journeylist", [this](const Arguments&) { HandleJourneyList(); });
		commands.Add("journeyedit", [this](const Arguments& arguments) { HandleJourneyEdit(arguments); });
		commands.Add("journeysave", [this](const Arguments& arguments) { HandleJourneySave(arguments); });
		commands.Add("journeyaskdelete", [this](const Arguments& arguments) { HandleJourneyAskDelete(arguments); });
		commands.Add("journeydelete", [this](const Arguments& arguments) { HandleJourneyDelete(arguments); });
		commands.Add("locostartjourney", [this](const Arguments& arguments) { HandleLocoStartJourney(arguments); });
	}
}} // namespace Server::Web
