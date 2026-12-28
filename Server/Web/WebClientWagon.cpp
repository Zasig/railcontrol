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

#include "DataModel/Wagon.h"
#include "Utils/Image.h"
#include "Utils/Utils.h"
#include "Server/Web/HtmlTag.h"
#include "Server/Web/HtmlTagButtonCancel.h"
#include "Server/Web/HtmlTagButtonOK.h"
#include "Server/Web/HtmlTagButtonPopupWide.h"
#include "Server/Web/HtmlTagImage.h"
#include "Server/Web/HtmlTagInputHidden.h"
#include "Server/Web/HtmlTagInputImageWithLabel.h"
#include "Server/Web/HtmlTagInputIntegerWithLabel.h"
#include "Server/Web/HtmlTagInputTextWithLabel.h"
#include "Server/Web/WebClientReply.h"
#include "Server/Web/WebClientStatic.h"
#include "Server/Web/WebClientWagon.h"

using namespace DataModel;
using std::map;
using std::string;
using std::to_string;

namespace Server { namespace Web
{
	void WebClientWagon::HandleWagonEdit(const map<string, string>& arguments)
	{
		const WagonID wagonID = Utils::Utils::GetIntegerMapEntry(arguments, "wagon", WagonNone);
		string name = Languages::GetText(Languages::TextNew);
		Length length = 0;
		TrainType trainType = TrainTypeUnknown;
		bool hasImage = false;
		const Wagon* wagon = manager.GetWagon(wagonID);
		if (wagon)
		{
			hasImage = !wagon->GetImage().empty();
			name = wagon->GetName();
			length = wagon->GetLength();
			trainType = wagon->GetTrainType();
		}

		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(name).AddId("popup_title"));

		HtmlTag formContent("form");
		formContent.AddId("editform");
		formContent.AddAttribute("enctype", "multipart/form-data");
		formContent.AddChildTag(HtmlTagInputHidden("cmd", "wagonsave"));
		formContent.AddChildTag(HtmlTagInputHidden("wagon", to_string(wagonID)));
		formContent.AddChildTag(HtmlTagInputTextWithLabel("name", Languages::TextName, name).AddAttribute("onkeyup", "updateName();"));
		formContent.AddChildTag(HtmlTagInputIntegerWithLabel("length", Languages::TextLength, length, 0, 99999));
		formContent.AddChildTag(WebClientStatic::HtmlTagSelectTrainType(trainType));
		formContent.AddChildTag(HtmlTagInputImageWithLabel("image", Languages::TextImage));
		if (hasImage)
		{
			formContent.AddChildTag(HtmlTagImage("/images/wagons/" + to_string(wagonID) + "/", name));
		}

		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(formContent));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientWagon::HandleWagonSave(const map<string, string>& arguments, const string& postFile)
	{
		WagonID wagonID = Utils::Utils::GetIntegerMapEntry(arguments, "wagon", WagonNone);
		const string name = Utils::Utils::GetStringMapEntry(arguments, "name");
		const Length length = Utils::Utils::GetIntegerMapEntry(arguments, "length", 0);
		const TrainType trainType = static_cast<TrainType>(Utils::Utils::GetIntegerMapEntry(arguments, "type", TrainTypeUnknown));
		bool imageScaled = true;
		const string image = Utils::Image::Scale(postFile, Utils::Image::VehicleWidth, Utils::Image::VehicleHeight, imageScaled);
		string result;
		if (!manager.WagonSave(wagonID, name, length, trainType, image, result))
		{
			client.ReplyResponse(WebClientReply::ResponseError, result);
			return;
		}
		if (!imageScaled)
		{
			client.ReplyResponse(WebClientReply::ResponseWarning, Languages::TextWagonSavedImageNotScaled, name);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextWagonSaved, name);
	}

	void WebClientWagon::HandleWagonList()
	{
		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(Languages::TextWagons));
		HtmlTag table("table");
		const map<string,Wagon*> wagonList = manager.WagonListByName();
		map<string,string> wagonArgument;
		for (auto& wagon : wagonList)
		{
			HtmlTag row("tr");
			row.AddChildTag(HtmlTag("td").AddContent(wagon.first));
			row.AddChildTag(HtmlTag("td").AddContent(to_string(wagon.second->GetLength())));
			const string idString = to_string(wagon.second->GetID());
			wagonArgument["wagon"] = idString;
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextEdit, "wagonedit_" + idString, wagonArgument, "wagonlist")));
			row.AddChildTag(HtmlTag("td").AddChildTag(HtmlTagButtonPopupWide(Languages::TextDelete, "wagonaskdelete_" + idString, wagonArgument)));
			table.AddChildTag(row);
		}
		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(table));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonPopupWide(Languages::TextNew, "wagonedit_0", "wagonlist"));
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientWagon::HandleWagonAskDelete(const map<string, string>& arguments)
	{
		const WagonID wagonID = Utils::Utils::GetIntegerMapEntry(arguments, "wagon", WagonNone);
		const Wagon* wagon = manager.GetWagon(wagonID);
		if (!wagon)
		{
			client.ReplyHtmlWithHeaderAndParagraph(Languages::TextWagonDoesNotExist);
			return;
		}

		HtmlTag content;
		content.AddContent(HtmlTag("h1").AddContent(Languages::TextDeleteWagon));
		content.AddContent(HtmlTag("p").AddContent(Languages::TextAreYouSureToDelete, wagon->GetName()));
		content.AddContent(HtmlTag("form").AddId("editform")
			.AddContent(HtmlTagInputHidden("cmd", "wagondelete"))
			.AddContent(HtmlTagInputHidden("wagon", to_string(wagonID))
			));
		content.AddContent(HtmlTagButtonCancel());
		content.AddContent(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientWagon::HandleWagonDelete(const map<string, string>& arguments)
	{
		const WagonID wagonID = Utils::Utils::GetIntegerMapEntry(arguments, "wagon", WagonNone);
		const Wagon* wagon = manager.GetWagon(wagonID);
		if (!wagon)
		{
			client.ReplyResponse(WebClientReply::ResponseError, Languages::TextWagonDoesNotExist);
			return;
		}
		const string name = wagon->GetName();
		string result;
		if (!manager.WagonDelete(wagonID, result))
		{
			client.ReplyResponse(WebClientReply::ResponseError, result);
			return;
		}
		client.ReplyResponse(WebClientReply::ResponseInfo, Languages::TextWagonDeleted, name);
	}

	void WebClientWagon::RegisterCommands(WebClientCommands& commands)
	{
		commands.Add("wagonlist", [this](const Arguments&) { HandleWagonList(); });
		commands.Add("wagonedit", [this](const Arguments& arguments) { HandleWagonEdit(arguments); });
		commands.AddWithPostFile("wagonsave", [this](const Arguments& arguments, const string& postFile) { HandleWagonSave(arguments, postFile); });
		commands.Add("wagonaskdelete", [this](const Arguments& arguments) { HandleWagonAskDelete(arguments); });
		commands.Add("wagondelete", [this](const Arguments& arguments) { HandleWagonDelete(arguments); });
	}
}} // namespace Server::Web
