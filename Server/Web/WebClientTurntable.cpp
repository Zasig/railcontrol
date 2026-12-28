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

#include "DataModel/Turntable.h"
#include "Utils/Utils.h"
#include "Server/Web/HtmlTag.h"
#include "Server/Web/HtmlTagButtonCancel.h"
#include "Server/Web/HtmlTagButtonOK.h"
#include "Server/Web/HtmlTagButtonPopupWide.h"
#include "Server/Web/HtmlTagInputHidden.h"
#include "Server/Web/HtmlTagInputIntegerWithLabel.h"
#include "Server/Web/HtmlTagInputTextWithLabel.h"
#include "Server/Web/HtmlTagTurntable.h"
#include "Server/Web/WebClientReply.h"
#include "Server/Web/WebClientStatic.h"
#include "Server/Web/WebClientTurntable.h"

using namespace DataModel;
using LayoutPosition = DataModel::LayoutItem::LayoutPosition;
using LayoutItemSize = DataModel::LayoutItem::LayoutItemSize;
using std::map;
using std::string;
using std::to_string;

namespace Server { namespace Web
{
	void WebClientTurntable::HandleTurntableEdit(const map<string, string>& arguments)
	{
		HtmlTag content;
		const TurntableID turntableID = Utils::Utils::GetIntegerMapEntry(arguments, "turntable", TurntableNone);
		string name = Languages::GetText(Languages::TextNew);
		ControlID controlId = Utils::Utils::GetIntegerMapEntry(arguments, "control", ControlNone);
		if (controlId == ControlNone)
		{
			controlId = manager.GetPossibleControlForAccessory();
		}
		Protocol protocol = ProtocolNone;
		Address address = Utils::Utils::GetIntegerMapEntry(arguments, "address", AddressDefault);
		unsigned int positions = Utils::Utils::GetIntegerMapEntry(arguments, "positions", Turntable::DefaultPositions);
		unsigned int turnDuration = Utils::Utils::GetIntegerMapEntry(arguments, "turnduration", Turntable::DefaultTurnDuration);
		DataModel::AccessoryPulseDuration duration = manager.GetDefaultAccessoryDuration();
		LayoutItemSize size = Utils::Utils::GetIntegerMapEntry(arguments, "size", 3);
		LayoutPosition posx = Utils::Utils::GetIntegerMapEntry(arguments, "posx", 0);
		LayoutPosition posy = Utils::Utils::GetIntegerMapEntry(arguments, "posy", 0);
		LayoutPosition posz = Utils::Utils::GetIntegerMapEntry(arguments, "posz", LayerUndeletable);

		if (turntableID > TurntableNone)
		{
			const Turntable* turntable = manager.GetTurntable(turntableID);
			if (turntable)
			{
				name = turntable->GetName();
				controlId = turntable->GetControlID();
				protocol = turntable->GetProtocol();
				address = turntable->GetAddress();
				positions = turntable->GetPositions();
				turnDuration = turntable->GetTurnDuration();
				duration = turntable->GetAccessoryPulseDuration();
				size = turntable->GetWidth();
				posx = turntable->GetPosX();
				posy = turntable->GetPosY();
				posz = turntable->GetPosZ();
			}
		}

		content.AddChildTag(HtmlTag("h1").AddContent(name).AddId("popup_title"));
		HtmlTag tabMenu("div");
		tabMenu.AddChildTag(WebClientStatic::HtmlTagTabMenuItem("main", Languages::TextBasic, true));
		tabMenu.AddChildTag(WebClientStatic::HtmlTagTabMenuItem("position", Languages::TextPosition));
		content.AddChildTag(tabMenu);

		HtmlTag formContent;
		formContent.AddChildTag(HtmlTagInputHidden("cmd", "turntablesave"));
		formContent.AddChildTag(HtmlTagInputHidden("turntable", to_string(turntableID)));

		HtmlTag mainContent("div");
		mainContent.AddId("tab_main");
		mainContent.AddClass("tab_content");
		mainContent.AddChildTag(HtmlTagInputTextWithLabel("name", Languages::TextName, name).AddAttribute("onkeyup", "updateName();"));
		mainContent.AddChildTag(html.HtmlTagControlAccessory(controlId, "turntable", turntableID));
		mainContent.AddChildTag(HtmlTag("div").AddId("select_protocol").AddChildTag(html.HtmlTagProtocolAccessory(controlId, protocol)));
		mainContent.AddChildTag(HtmlTagInputIntegerWithLabel("address", Languages::TextBaseAddress, Languages::TextTurntableAddressHint, address, 1, 2044));
		mainContent.AddChildTag(HtmlTagInputIntegerWithLabel("positions", Languages::TextTurntablePositions, positions, 1, Turntable::MaxPositions));
		mainContent.AddChildTag(HtmlTagInputIntegerWithLabel("turnduration", Languages::TextTurnDuration, Languages::TextTurnDurationHint, turnDuration, 0, 600));
		mainContent.AddChildTag(WebClientStatic::HtmlTagDuration(duration));
		mainContent.AddChildTag(HtmlTagInputIntegerWithLabel("size", Languages::TextWidth, size, 1, 10));
		formContent.AddChildTag(mainContent);

		formContent.AddChildTag(html.HtmlTagTabPosition(posx, posy, posz));

		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(HtmlTag("form").AddId("editform").AddChildTag(formContent)));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientTurntable::HandleTurntableSave(const map<string, string>& arguments)
	{
		const TurntableID turntableID = Utils::Utils::GetIntegerMapEntry(arguments, "turntable", TurntableNone);
		const string name = Utils::Utils::GetStringMapEntry(arguments, "name");
		const ControlID controlId = Utils::Utils::GetIntegerMapEntry(arguments, "control", ControlIdNone);
		const Protocol protocol = static_cast<Protocol>(Utils::Utils::GetIntegerMapEntry(arguments, "protocol", ProtocolNone));
		const Address address = Utils::Utils::GetIntegerMapEntry(arguments, "address", AddressDefault);
		const unsigned char positions = static_cast<unsigned char>(Utils::Utils::GetIntegerMapEntry(arguments, "positions", Turntable::DefaultPositions));
		const unsigned short turnDuration = static_cast<unsigned short>(Utils::Utils::GetIntegerMapEntry(arguments, "turnduration", Turntable::DefaultTurnDuration));
		const DataModel::AccessoryPulseDuration duration = Utils::Utils::GetIntegerMapEntry(arguments, "duration", manager.GetDefaultAccessoryDuration());
		const LayoutItemSize size = Utils::Utils::GetIntegerMapEntry(arguments, "size", 3);
		const LayoutPosition posX = Utils::Utils::GetIntegerMapEntry(arguments, "posx", 0);
		const LayoutPosition posY = Utils::Utils::GetIntegerMapEntry(arguments, "posy", 0);
		const LayoutPosition posZ = Utils::Utils::GetIntegerMapEntry(arguments, "posz", 0);
		string result;
		if (!manager.TurntableSave(turntableID, name, posX, posY, posZ, size, controlId, protocol, address, positions,
			turnDuration, duration, result))
		{
			client.ReplyResponse(WebClientReply::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextTurntableSaved, name);
	}

	void WebClientTurntable::HandleTurntableList()
	{
		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(Languages::TextTurntables));
		HtmlTag table("table");
		const map<string,Turntable*> turntableList = manager.TurntableListByName();
		map<string,string> turntableArgument;
		for (auto& turntable : turntableList)
		{
			HtmlTag row("tr");
			row.AddChildTag(HtmlTag("td").AddContent(turntable.first));
			const string idString = to_string(turntable.second->GetID());
			turntableArgument["turntable"] = idString;
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextEdit, "turntableedit_" + idString, turntableArgument, "turntablelist")));
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextDelete, "turntableaskdelete_" + idString, turntableArgument)));
			table.AddChildTag(row);
		}
		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(table));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonPopupWide(Languages::TextNew, "turntableedit_0", "turntablelist"));
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientTurntable::HandleTurntableAskDelete(const map<string, string>& arguments)
	{
		const TurntableID turntableID = Utils::Utils::GetIntegerMapEntry(arguments, "turntable", TurntableNone);
		const Turntable* turntable = manager.GetTurntable(turntableID);
		if (!turntable)
		{
			client.ReplyHtmlWithHeaderAndParagraph(Languages::TextTurntableDoesNotExist);
			return;
		}

		HtmlTag content;
		const string& name = turntable->GetName();
		content.AddContent(HtmlTag("h1").AddContent(Languages::TextDeleteTurntable));
		content.AddContent(HtmlTag("p").AddContent(Languages::TextAreYouSureToDelete, name));
		content.AddContent(HtmlTag("form").AddId("editform")
			.AddContent(HtmlTagInputHidden("cmd", "turntabledelete"))
			.AddContent(HtmlTagInputHidden("turntable", to_string(turntableID))
			));
		content.AddContent(HtmlTagButtonCancel());
		content.AddContent(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientTurntable::HandleTurntableDelete(const map<string, string>& arguments)
	{
		const TurntableID turntableID = Utils::Utils::GetIntegerMapEntry(arguments, "turntable", TurntableNone);
		const Turntable* turntable = manager.GetTurntable(turntableID);
		if (!turntable)
		{
			client.ReplyResponse(WebClientReply::ResponseError, Languages::TextTurntableDoesNotExist);
			return;
		}

		const string name = turntable->GetName();
		string result;
		if (!manager.TurntableDelete(turntableID, result))
		{
			client.ReplyResponse(WebClientReply::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextTurntableDeleted, name);
	}

	void WebClientTurntable::HandleTurntableGet(const map<string, string>& arguments)
	{
		const TurntableID turntableID = Utils::Utils::GetIntegerMapEntry(arguments, "turntable", TurntableNone);
		const Turntable* turntable = manager.GetTurntable(turntableID);
		if (!turntable)
		{
			client.ReplyHtmlWithHeader(HtmlTag());
			return;
		}
		client.ReplyHtmlWithHeader(HtmlTagTurntable(turntable));
	}

	void WebClientTurntable::HandleTurntableState(const map<string, string>& arguments)
	{
		const TurntableID turntableID = Utils::Utils::GetIntegerMapEntry(arguments, "turntable", TurntableNone);
		const AccessoryState position = static_cast<AccessoryState>(Utils::Utils::GetIntegerMapEntry(arguments, "position", 0));
		const Turntable* turntable = manager.GetTurntable(turntableID);
		if (!turntable)
		{
			client.ReplyResponse(WebClientReply::ResponseError, Languages::TextTurntableDoesNotExist);
			return;
		}
		if (!manager.TurntableState(ControlTypeWebServer, turntableID, position))
		{
			client.ReplyResponse(WebClientReply::ResponseWarning, Languages::TextTurntablePositionInvalid, turntable->GetName(), static_cast<unsigned int>(position));
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextTurntableTurns, turntable->GetName(), static_cast<unsigned int>(position));
	}

	void WebClientTurntable::HandleTurntableRelease(const map<string, string>& arguments)
	{
		const TurntableID turntableID = Utils::Utils::GetIntegerMapEntry(arguments, "turntable", TurntableNone);
		manager.TurntableRelease(turntableID);
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextTurntableUpdated, manager.GetTurntable(turntableID) ? manager.GetTurntable(turntableID)->GetName() : "");
	}

	void WebClientTurntable::RegisterCommands(WebClientCommands& commands)
	{
		commands.Add("turntablelist", [this](const Arguments&) { HandleTurntableList(); });
		commands.Add("turntableedit", [this](const Arguments& arguments) { HandleTurntableEdit(arguments); });
		commands.Add("turntablesave", [this](const Arguments& arguments) { HandleTurntableSave(arguments); });
		commands.Add("turntableaskdelete", [this](const Arguments& arguments) { HandleTurntableAskDelete(arguments); });
		commands.Add("turntabledelete", [this](const Arguments& arguments) { HandleTurntableDelete(arguments); });
		commands.Add("turntableget", [this](const Arguments& arguments) { HandleTurntableGet(arguments); });
		commands.Add("turntablestate", [this](const Arguments& arguments) { HandleTurntableState(arguments); });
		commands.Add("turntablerelease", [this](const Arguments& arguments) { HandleTurntableRelease(arguments); });
	}
}} // namespace Server::Web
