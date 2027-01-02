#include "Editor/FileChooser.h"

#include "Core/PathUtf8.h"
#include "Core/ProjectFiles.h"
#include "Editor/EditorPanels.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <optional>
#include <system_error>
#include <utility>

namespace
{
bool HasEnding(const std::string& Path, std::initializer_list<std::string_view> Endings)
{
	// The part of a model's file that is an image, such as Models/Ship.fbx#Wood.png, is as good as a file.
	return std::any_of(Endings.begin(),
					   Endings.end(),
					   [&Path](std::string_view Ending)
					   {
						   return Path.size() >= Ending.size() &&
								  ImStrnicmp(
									  Path.data() + (Path.size() - Ending.size()), Ending.data(), Ending.size()) == 0;
					   });
}
} // namespace

bool FFileChooser::Edit(const char* Label,
						std::string& Path,
						const char* NoneLabel,
						std::initializer_list<std::string_view> Endings,
						bool bCanBeNone)
{
	std::optional<std::string> Chosen;
	if (ImGui::BeginCombo(Label, Path.empty() ? NoneLabel : Path.c_str()))
	{
		if (ImGui::IsWindowAppearing())
		{
			Files = ListProjectFiles(ProjectRoot, Endings);
		}
		if (bCanBeNone && ImGui::Selectable(NoneLabel, Path.empty()))
		{
			Chosen.emplace();
		}
		for (const std::string& File : Files)
		{
			ImGui::PushID(File.c_str());
			if (ImGui::Selectable(File.c_str(), File == Path))
			{
				Chosen = File;
			}
			ImGui::PopID();
		}
		ImGui::EndCombo();
	}
	if (ImGui::BeginDragDropTarget())
	{
		const ImGuiPayload* const Payload = ImGui::GetDragDropPayload();
		if (Payload != nullptr && Payload->IsDataType(EditorDragAsset) &&
			HasEnding(ReadAssetPayload(*Payload), Endings) && ImGui::AcceptDragDropPayload(EditorDragAsset) != nullptr)
		{
			Chosen = ReadAssetPayload(*Payload);
		}
		ImGui::EndDragDropTarget();
	}
	const std::string File = Path.substr(0, Path.find('#'));
	std::error_code Error;
	if (!Path.empty() && !Path.starts_with("builtin:") &&
		!std::filesystem::exists(ProjectRoot / PathFromUtf8(File), Error))
	{
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.3f, 1.0f));
		ImGui::TextWrapped("There is no such file.");
		ImGui::PopStyleColor();
	}
	if (!Chosen || *Chosen == Path)
	{
		return false;
	}
	Path = std::move(*Chosen);
	return true;
}
