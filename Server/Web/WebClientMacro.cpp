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

#include "DataModel/Macro.h"
#include "Utils/Utils.h"
#include "Server/Web/HtmlTag.h"
#include "Server/Web/HtmlTagButton.h"
#include "Server/Web/HtmlTagButtonCancel.h"
#include "Server/Web/HtmlTagButtonCommandWide.h"
#include "Server/Web/HtmlTagButtonOK.h"
#include "Server/Web/HtmlTagButtonPopupWide.h"
#include "Server/Web/HtmlTagInputHidden.h"
#include "Server/Web/HtmlTagInputTextWithLabel.h"
#include "Server/Web/WebClientReply.h"
#include "Server/Web/WebClientMacro.h"
#include "Server/Web/WebClientRoute.h"
#include "Server/Web/WebClientStatic.h"

using namespace DataModel;
using std::map;
using std::string;
using std::to_string;
using std::vector;

namespace Server { namespace Web
{
	void WebClientMacro::HandleMacroEdit(const map<string, string>& arguments)
	{
		const MacroID macroID = Utils::Utils::GetIntegerMapEntry(arguments, "macro", MacroNone);
		string name = Languages::GetText(Languages::TextNew);
		HtmlTag stepsDiv("div");
		stepsDiv.AddId("relationmacro");
		Priority priority = 1;
		const Macro* macro = manager.GetMacro(macroID);
		if (macro)
		{
			name = macro->GetName();
			for (auto step : macro->GetSteps())
			{
				stepsDiv.AddChildTag(route.HtmlTagRelation("macro", step->GetPriority(), step->ObjectType2(), step->ObjectID2(), step->GetData()));
				priority = step->GetPriority() + 1;
			}
		}
		const string priorityString = to_string(priority);
		stepsDiv.AddChildTag(HtmlTagInputHidden("relationcountermacro", priorityString));
		stepsDiv.AddChildTag(HtmlTag("div").AddId("new_macro_priority_" + priorityString));

		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(name).AddId("popup_title"));
		HtmlTag tabMenu("div");
		tabMenu.AddChildTag(WebClientStatic::HtmlTagTabMenuItem("basic", Languages::TextBasic, true));
		tabMenu.AddChildTag(WebClientStatic::HtmlTagTabMenuItem("steps", Languages::TextMacroSteps));
		content.AddChildTag(tabMenu);

		HtmlTag formContent("form");
		formContent.AddId("editform");
		formContent.AddChildTag(HtmlTagInputHidden("cmd", "macrosave"));
		formContent.AddChildTag(HtmlTagInputHidden("macro", to_string(macroID)));

		HtmlTag basicContent("div");
		basicContent.AddId("tab_basic");
		basicContent.AddClass("tab_content");
		basicContent.AddChildTag(HtmlTagInputTextWithLabel("name", Languages::TextName, name).AddAttribute("onkeyup", "updateName();"));
		formContent.AddChildTag(basicContent);

		HtmlTag stepsContent("div");
		stepsContent.AddId("tab_steps");
		stepsContent.AddClass("tab_content");
		stepsContent.AddClass("hidden");
		stepsContent.AddChildTag(stepsDiv);
		HtmlTagButton newButton(Languages::TextNew, "newrelationmacro");
		newButton.AddAttribute("onclick", "addRelation('macro');return false;");
		newButton.AddClass("wide_button");
		stepsContent.AddChildTag(newButton);
		stepsContent.AddChildTag(HtmlTag("br"));
		formContent.AddChildTag(stepsContent);

		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(formContent));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientMacro::HandleMacroSave(const map<string, string>& arguments)
	{
		const MacroID macroID = Utils::Utils::GetIntegerMapEntry(arguments, "macro", MacroNone);
		const string name = Utils::Utils::GetStringMapEntry(arguments, "name");
		const Priority counter = Utils::Utils::GetIntegerMapEntry(arguments, "relationcountermacro", 0);
		vector<Relation*> steps;
		Priority priority = 1;
		for (Priority relationId = 1; relationId <= counter; ++relationId)
		{
			const string prefix = "relation_macro_" + to_string(relationId);
			if (arguments.count(prefix + "_type") == 0)
			{
				// deleted step
				continue;
			}
			const ObjectType objectType = static_cast<ObjectType>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_type"));
			const ObjectID objectId = Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_id", ObjectNone);
			if (objectId == ObjectNone && objectType != ObjectTypePause && objectType != ObjectTypeBooster)
			{
				continue;
			}
			Relation::Data data = static_cast<Relation::Data>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_state"));
			if (objectType == ObjectTypeLoco)
			{
				const ObjectID function = static_cast<ObjectID>(Utils::Utils::GetIntegerMapEntry(arguments, prefix + "_function"));
				data = Macro::LocoStepData(function, data);
			}
			steps.push_back(new Relation(&manager,
				ObjectIdentifier(ObjectTypeMacro, macroID),
				ObjectIdentifier(objectType, objectId),
				Relation::RelationTypeMacroStep,
				priority,
				data));
			++priority;
		}

		string result;
		if (!manager.MacroSave(macroID, name, steps, result))
		{
			client.ReplyResponse(WebClientReply::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextMacroSaved, name);
	}

	void WebClientMacro::HandleMacroList()
	{
		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(Languages::TextMacros));
		HtmlTag table("table");
		const map<string,Macro*> macroList = manager.MacroListByName();
		map<string,string> macroArgument;
		for (auto& macro : macroList)
		{
			HtmlTag row("tr");
			row.AddChildTag(HtmlTag("td").AddContent(macro.first));
			const string idString = to_string(macro.second->GetID());
			macroArgument["macro"] = idString;
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonCommandWide(Languages::TextExecute, "macroexecute_" + idString, macroArgument, "")));
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextEdit, "macroedit_" + idString, macroArgument, "macrolist")));
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextDelete, "macroaskdelete_" + idString, macroArgument)));
			table.AddChildTag(row);
		}
		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(table));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonPopupWide(Languages::TextNew, "macroedit_0", "macrolist"));
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientMacro::HandleMacroAskDelete(const map<string, string>& arguments)
	{
		const MacroID macroID = Utils::Utils::GetIntegerMapEntry(arguments, "macro", MacroNone);
		const Macro* macro = manager.GetMacro(macroID);
		if (!macro)
		{
			client.ReplyHtmlWithHeaderAndParagraph(Languages::TextMacroDoesNotExist);
			return;
		}

		HtmlTag content;
		content.AddContent(HtmlTag("h1").AddContent(Languages::TextDeleteMacro));
		content.AddContent(HtmlTag("p").AddContent(Languages::TextAreYouSureToDelete, macro->GetName()));
		content.AddContent(HtmlTag("form").AddId("editform")
			.AddContent(HtmlTagInputHidden("cmd", "macrodelete"))
			.AddContent(HtmlTagInputHidden("macro", to_string(macroID))
			));
		content.AddContent(HtmlTagButtonCancel());
		content.AddContent(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientMacro::HandleMacroDelete(const map<string, string>& arguments)
	{
		const MacroID macroID = Utils::Utils::GetIntegerMapEntry(arguments, "macro", MacroNone);
		const Macro* macro = manager.GetMacro(macroID);
		if (!macro)
		{
			client.ReplyResponse(WebClientReply::ResponseError, Languages::TextMacroDoesNotExist);
			return;
		}
		const string name = macro->GetName();
		string result;
		if (!manager.MacroDelete(macroID, result))
		{
			client.ReplyResponse(WebClientReply::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextMacroDeleted, name);
	}

	void WebClientMacro::HandleMacroExecute(const map<string, string>& arguments)
	{
		const MacroID macroID = Utils::Utils::GetIntegerMapEntry(arguments, "macro", MacroNone);
		const Macro* macro = manager.GetMacro(macroID);
		if (!macro || !manager.MacroExecute(macroID))
		{
			client.ReplyResponse(WebClientReply::ResponseError, Languages::TextMacroDoesNotExist);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextMacroExecuted, macro->GetName());
	}

	void WebClientMacro::RegisterCommands(WebClientCommands& commands)
	{
		commands.Add("macrolist", [this](const Arguments&) { HandleMacroList(); });
		commands.Add("macroedit", [this](const Arguments& arguments) { HandleMacroEdit(arguments); });
		commands.Add("macrosave", [this](const Arguments& arguments) { HandleMacroSave(arguments); });
		commands.Add("macroaskdelete", [this](const Arguments& arguments) { HandleMacroAskDelete(arguments); });
		commands.Add("macrodelete", [this](const Arguments& arguments) { HandleMacroDelete(arguments); });
		commands.Add("macroexecute", [this](const Arguments& arguments) { HandleMacroExecute(arguments); });
	}
}} // namespace Server::Web
