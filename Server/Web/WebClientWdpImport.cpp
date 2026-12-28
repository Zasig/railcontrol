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

#include "Hardware/HardwareHandler.h"
#include "Import/WinDigipetImport.h"
#include "Server/Web/HtmlTag.h"
#include "Server/Web/HtmlTagButtonCancel.h"
#include "Server/Web/HtmlTagButtonOK.h"
#include "Server/Web/HtmlTagInputCheckboxWithLabel.h"
#include "Server/Web/HtmlTagInputHidden.h"
#include "Server/Web/HtmlTagInputTextWithLabel.h"
#include "Server/Web/HtmlTagLabel.h"
#include "Server/Web/HtmlTagInput.h"
#include "Server/Web/HtmlTagSelectWithLabel.h"
#include "Server/Web/WebClientStatic.h"
#include "Server/Web/WebClientWdpImport.h"
#include "Utils/Utils.h"

using std::map;
using std::string;

namespace Server { namespace Web
{
	void WebClientWdpImport::RegisterCommands(WebClientCommands& commands)
	{
		commands.Add("wdpimport", [this](const Arguments&) { HandleWdpImport(); });
		commands.Add("wdpimportreport", [this](const Arguments&) { HandleWdpImportReport(); });
		commands.AddWithPostFile("wdpimportrun", [this](const Arguments& arguments, const string& postFile) { HandleWdpImportRun(arguments, postFile); });
	}

	void WebClientWdpImport::HandleWdpImport()
	{
		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(Languages::TextWdpImport).AddId("popup_title"));
		HtmlTag formContent("form");
		formContent.AddId("editform");
		formContent.AddAttribute("enctype", "multipart/form-data");
		formContent.AddChildTag(HtmlTagInputHidden("cmd", "wdpimportrun"));
		std::map<ControlID,string> controls = manager.ControlListNames(Hardware::CapabilityLoco);
		for (auto& control : manager.ControlListNames(Hardware::CapabilityAccessory))
		{
			controls[control.first] = control.second;
		}
		ControlID controlId = ControlIdNone;
		formContent.AddChildTag(WebClientStatic::HtmlTagControl(controls, controlId, ""));
		HtmlTag file("div");
		file.AddChildTag(HtmlTagLabel(Languages::TextWdpImportFile, "file"));
		HtmlTagInput fileInput("file", "file", "");
		fileInput.AddAttribute("accept", ".zip,application/zip");
		file.AddChildTag(fileInput);
		formContent.AddChildTag(file);
		formContent.AddChildTag(HtmlTagInputCheckboxWithLabel("locos", Languages::TextWdpImportLocos, "locos", true));
		formContent.AddChildTag(HtmlTagInputCheckboxWithLabel("accessories", Languages::TextWdpImportAccessories, "accessories", true));
		formContent.AddChildTag(HtmlTagInputCheckboxWithLabel("feedbacks", Languages::TextWdpImportFeedbacks, "feedbacks", true));
		formContent.AddChildTag(HtmlTagInputCheckboxWithLabel("tracks", Languages::TextWdpImportTracks, "tracks", true));
		formContent.AddChildTag(HtmlTagInputCheckboxWithLabel("routes", Languages::TextWdpImportRoutes, "routes", true));
		// not "layer": the layer selection of the main page has the element IDs of a select named "layer"
		formContent.AddChildTag(HtmlTagSelectWithLabel("wdplayer", Languages::TextWdpImportLayer, manager.LayerListByName(), LayerUndeletable));
		formContent.AddChildTag(HtmlTagInputTextWithLabel("prefix", Languages::TextWdpImportPrefix, ""));
		formContent.AddChildTag(HtmlTagInputCheckboxWithLabel("share", Languages::TextWdpImportShare, "share", true));
		content.AddChildTag(HtmlTag("div").AddClass("popup_content").AddChildTag(formContent));
		content.AddChildTag(HtmlTagButtonCancel());
		content.AddChildTag(HtmlTagButtonOK());
		client.ReplyHtmlWithHeader(content);
	}

	void WebClientWdpImport::HandleWdpImportRun(const map<string, string>& arguments, const string& postFile)
	{
		if (postFile.empty())
		{
			client.ReplyResponse(WebClientReply::ResponseError, Languages::TextWdpImportNoFile);
			return;
		}
		Import::WinDigipetImport::Options options;
		options.controlId = Utils::Utils::GetIntegerMapEntry(arguments, "control", ControlIdNone);
		// unchecked checkboxes are not sent in multipart forms
		options.locos = Utils::Utils::GetBoolMapEntry(arguments, "locos", false);
		options.accessories = Utils::Utils::GetBoolMapEntry(arguments, "accessories", false);
		options.feedbacks = Utils::Utils::GetBoolMapEntry(arguments, "feedbacks", false);
		options.tracks = Utils::Utils::GetBoolMapEntry(arguments, "tracks", false);
		options.routes = Utils::Utils::GetBoolMapEntry(arguments, "routes", false);
		options.layer = Utils::Utils::GetIntegerMapEntry(arguments, "wdplayer", Utils::Utils::GetIntegerMapEntry(arguments, "layer", LayerUndeletable));
		options.namePrefix = Utils::Utils::GetStringMapEntry(arguments, "prefix");
		options.shareExisting = Utils::Utils::GetBoolMapEntry(arguments, "share", false);
		Import::WinDigipetImport::Result result;
		Import::WinDigipetImport importer(manager);
		const bool ok = importer.Import(postFile, options, result);
		for (auto& message : result.messages)
		{
			logger->Info(Languages::TextWdpImportMessage, message);
		}
		string text;
		if (ok)
		{
			text = Logger::Logger::Format(Languages::GetText(Languages::TextWdpImportFinished),
				result.locosCreated,
				result.switchesCreated,
				result.signalsCreated,
				result.accessoriesCreated,
				result.feedbacksCreated,
				result.skipped,
				result.tracksCreated,
				result.routesCreated);
		}
		else
		{
			text = Logger::Logger::Format(Languages::GetText(Languages::TextWdpImportFailed), result.messages.empty() ? string() : result.messages.back());
		}
		text += "<br><a href=\"/?cmd=wdpimportreport\" target=\"_blank\">"
			+ Logger::Logger::Format(Languages::GetText(Languages::TextWdpImportReportLink), result.checks.size(), result.messages.size())
			+ "</a>";
		client.ReplyResponse(ok ? WebClientReply::ResponseInfo : WebClientReply::ResponseError, text);
	}

	void WebClientWdpImport::HandleWdpImportReport()
	{
		string report;
		for (char c : Import::WinDigipetImport::LastReport())
		{
			switch (c)
			{
				case '&':
					report += "&amp;";
					break;

				case '<':
					report += "&lt;";
					break;

				case '>':
					report += "&gt;";
					break;

				default:
					report += c;
					break;
			}
		}
		HtmlTag content;
		content.AddChildTag(HtmlTag("h1").AddContent(Languages::TextWdpImportReport));
		content.AddChildTag(HtmlTag("pre").AddAttribute("style", "white-space: pre-wrap;").AddContent(report));
		client.ReplyHtmlWithHeader(content);
	}
}} // namespace Server::Web
