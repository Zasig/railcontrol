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

#include "Server/Web/HtmlTag.h"
#include "Server/Web/HtmlTagButtonCancel.h"
#include "Server/Web/HtmlTagButtonOK.h"
#include "Server/Web/HtmlTagInputCheckboxWithLabel.h"
#include "Server/Web/HtmlTagInputHidden.h"
#include "Server/Web/HtmlTagInputTextWithLabel.h"
#include "Server/Web/HtmlTagLabel.h"
#include "Server/Web/HtmlTagSelect.h"
#include "Server/Web/WebClientFirmware.h"
#include "Utils/Utils.h"

using std::map;
using std::string;

namespace Server { namespace Web
{
	void WebClientFirmware::RegisterCommands(WebClientCommands& commands)
	{
		commands.Add("firmwareupdate", [this](const Arguments&) { HandleFirmwareUpdate(); });
		commands.Add("firmwareaction", [this](const Arguments& arguments) { HandleFirmwareAction(arguments); });
	}

	void WebClientFirmware::HandleFirmwareUpdate()
	{
		enum FirmwareAction : int
		{
			FirmwareActionModeOff = 0,
			FirmwareActionModeOn = 1,
			FirmwareActionCheck = 2,
			FirmwareActionStart = 3
		};
		const bool updateMode = manager.FirmwareUpdateMode();
		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(Languages::TextFirmwareUpdate).AddId("popup_title"));
		HtmlTag formContent("form");
		formContent.AddId("editform");
		formContent.AddChildTag(HtmlTagInputHidden("cmd", "firmwareaction"));
		formContent.AddChildTag(HtmlTag("p").AddContent(Languages::GetText(updateMode ? Languages::TextFirmwareUpdateModeOn : Languages::TextFirmwareUpdateModeOff)));
		const string lastStatus = manager.FirmwareUpdateLastStatus();
		if (lastStatus.size())
		{
			formContent.AddChildTag(HtmlTag("p").AddContent(lastStatus));
		}
		std::map<int,Languages::TextSelector> actions;
		int defaultAction;
		if (updateMode)
		{
			actions[FirmwareActionCheck] = Languages::TextFirmwareCheck;
			actions[FirmwareActionStart] = Languages::TextFirmwareStart;
			actions[FirmwareActionModeOff] = Languages::TextFirmwareUpdateModeTurnOff;
			defaultAction = FirmwareActionCheck;
		}
		else
		{
			actions[FirmwareActionModeOn] = Languages::TextFirmwareUpdateModeTurnOn;
			defaultAction = FirmwareActionModeOn;
		}
		HtmlTag action("div");
		action.AddChildTag(HtmlTagLabel(Languages::TextFirmwareAction, "s_action"));
		action.AddChildTag(HtmlTagSelect("action", actions, defaultAction));
		formContent.AddChildTag(action);
		if (updateMode)
		{
			string fileName = manager.FirmwareGleisboxFile();
			if (fileName.empty())
			{
				fileName = "016-gb2.bin";
			}
			formContent.AddChildTag(HtmlTagInputTextWithLabel("file", Languages::TextFirmwareGleisboxFile, fileName));
			formContent.AddChildTag(HtmlTagInputCheckboxWithLabel("confirm", Languages::TextFirmwareConfirm, "true", false));
		}
		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(formContent));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientFirmware::HandleFirmwareAction(const map<string, string>& arguments)
	{
		const int action = Utils::Utils::GetIntegerMapEntry(arguments, "action", -1);
		const string fileName = Utils::Utils::GetStringMapEntry(arguments, "file");
		string result;
		switch (action)
		{
			case 0:
			{
				const bool ok = manager.SetFirmwareUpdateMode(false, result);
				client.ReplyResponse(ok ? WebClientReply::ResponseInfo : WebClientReply::ResponseError, result);
				return;
			}

			case 1:
			{
				const bool ok = manager.SetFirmwareUpdateMode(true, result);
				client.ReplyResponse(ok ? WebClientReply::ResponseInfo : WebClientReply::ResponseError, result);
				return;
			}

			case 2:
			{
				const bool ok = manager.FirmwareGleisboxCheck(fileName, result);
				client.ReplyResponse(ok ? WebClientReply::ResponseInfo : WebClientReply::ResponseWarning, result);
				return;
			}

			case 3:
			{
				if (!Utils::Utils::GetBoolMapEntry(arguments, "confirm", false))
				{
					client.ReplyResponse(WebClientReply::ResponseError, Languages::TextFirmwareNotConfirmed);
					return;
				}
				const bool ok = manager.FirmwareGleisboxStart(fileName, result);
				client.ReplyResponse(ok ? WebClientReply::ResponseInfo : WebClientReply::ResponseError, result);
				return;
			}

			default:
				client.ReplyResponse(WebClientReply::ResponseError, Languages::TextFirmwareNeedsUpdateMode);
				return;
		}
	}
}} // namespace Server::Web
