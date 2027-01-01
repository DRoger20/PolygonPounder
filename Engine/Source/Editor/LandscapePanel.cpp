#include "Editor/LandscapePanel.h"

#include "Core/ImageIO.h"
#include "Core/LandscapeLibrary.h"
#include "Core/PathUtf8.h"
#include "Editor/EditorPanels.h"

#include <imgui.h>

#include <array>
#include <cfloat>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

namespace
{
struct FToolInfo
{
	ELandscapeTool Tool;
	const char* Name;
	const char* Tooltip;
};

constexpr std::array<FToolInfo, 6> Tools = {{
	{ELandscapeTool::Raise, "Raise", "Lifts the ground under the mouse while the left button is held. Shift lowers it"},
	{ELandscapeTool::Lower, "Lower", "Lowers the ground. Shift lifts it"},
	{ELandscapeTool::Smooth, "Smooth", "Takes bumps and sharp edges away"},
	{ELandscapeTool::Flatten, "Flatten", "Brings the ground to the height that it has where you begin"},
	{ELandscapeTool::Noise, "Noise", "Hills and bumps, as if by chance"},
	{ELandscapeTool::Paint, "Paint", "Paints what the ground is made of: one of the layers below"},
}};

/** A slider over the width of the panel with its name above. */
bool Slider(const char* Label, float& Value, float Min, float Max, const char* Format, ImGuiSliderFlags Flags = 0)
{
	ImGui::TextUnformatted(Label);
	ImGui::SetNextItemWidth(-FLT_MIN);
	return ImGui::SliderFloat(
		(std::string("##") + Label).c_str(), &Value, Min, Max, Format, Flags | ImGuiSliderFlags_AlwaysClamp);
}

/** A button as wide as its column, which stays down while it is chosen. */
bool ToolButton(const char* Name, const char* Tooltip, bool bChosen)
{
	if (bChosen)
	{
		ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
	}
	const bool bPressed = ImGui::Button(Name, ImVec2(-FLT_MIN, 0.0f));
	if (bChosen)
	{
		ImGui::PopStyleColor();
	}
	ImGui::SetItemTooltip("%s", Tooltip);
	return bPressed;
}
} // namespace

std::shared_ptr<const FLandscape> ReadHeightmap(const FLandscape& Ground,
												const std::filesystem::path& File,
												float MinHeight,
												float MaxHeight,
												std::string& OutError)
{
	std::ifstream Stream(File, std::ios::binary);
	const std::vector<char> Bytes{std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>()};
	if (Bytes.empty())
	{
		OutError = "\"" + PathToUtf8(File) + "\" cannot be read";
		return nullptr;
	}
	const std::optional<FHeightImage> Image =
		LoadHeightImageFromMemory(reinterpret_cast<const uint8*>(Bytes.data()), Bytes.size());
	if (!Image)
	{
		OutError =
			"\"" + PathToUtf8(File) + "\" has no heights: it must be a PNG, or 16 bit numbers of a square (.r16)";
		return nullptr;
	}
	return ImportLandscapeHeights(Ground, *Image, MinHeight, MaxHeight);
}

void FLandscapePanel::Draw(FEditorSession& Session, FAssetManager& Assets, FLandscapeSculptor& Sculptor)
{
	if (!ImGui::Begin(LandscapePanelName))
	{
		// Its tools are out of sight, so a click is meant to select again.
		Sculptor.bActive = false;
		ImGui::End();
		return;
	}
	if (Session.IsPlaying())
	{
		ImGui::TextWrapped("The ground cannot be changed while the scene plays.");
		ImGui::End();
		return;
	}
	const FEntity Ground = FindLandscapeEntity(Session);
	if (GetLandscapeOf(Session, Ground) == nullptr)
	{
		Sculptor.bActive = false;
		ImGui::TextWrapped("The scene has no landscape yet.");
		ImGui::Spacing();
		DrawNew(Session, Assets);
	}
	else
	{
		DrawTools(Session, Ground, Sculptor);
		ImGui::Spacing();
		if (ImGui::CollapsingHeader("Heights from a Picture"))
		{
			DrawImport(Session, Assets, Ground);
		}
		if (ImGui::CollapsingHeader("New Landscape"))
		{
			DrawNew(Session, Assets);
		}
	}
	if (!Error.empty())
	{
		ImGui::Spacing();
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.4f, 1.0f));
		ImGui::TextWrapped("%s", Error.c_str());
		ImGui::PopStyleColor();
	}
	ImGui::End();
}

void FLandscapePanel::DrawTools(const FEditorSession& Session, FEntity Ground, FLandscapeSculptor& Sculptor)
{
	ImGui::TextWrapped("%s", Session.GetScene().GetRegistry().GetComponent<FNameComponent>(Ground).Name.c_str());
	if (ToolButton("Select", "The mouse selects and moves things, as always (Escape)", !Sculptor.bActive))
	{
		Sculptor.bActive = false;
	}
	if (ImGui::BeginTable("Tools", 2, ImGuiTableFlags_SizingStretchSame))
	{
		for (const FToolInfo& Tool : Tools)
		{
			ImGui::TableNextColumn();
			if (ToolButton(Tool.Name, Tool.Tooltip, Sculptor.bActive && Sculptor.Brush.Tool == Tool.Tool))
			{
				Sculptor.bActive = true;
				Sculptor.Brush.Tool = Tool.Tool;
			}
		}
		ImGui::EndTable();
	}
	if (!Sculptor.bActive)
	{
		return;
	}
	ImGui::SeparatorText("Brush");
	float Radius = Sculptor.Brush.Radius;
	if (Slider("Radius", Radius, 0.5f, 500.0f, "%.1f m", ImGuiSliderFlags_Logarithmic))
	{
		Sculptor.SetRadius(Radius);
	}
	ImGui::SetItemTooltip("[ and ] make it smaller and larger");
	Slider("Falloff", Sculptor.Brush.Falloff, 0.0f, 1.0f, "%.2f");
	ImGui::SetItemTooltip("How much of the radius the brush gets weaker over, to its edge");
	switch (Sculptor.Brush.Tool)
	{
		case ELandscapeTool::Raise:
		case ELandscapeTool::Lower:
			Slider("Speed", Sculptor.Speed, 0.1f, 100.0f, "%.1f m/s", ImGuiSliderFlags_Logarithmic);
			break;
		case ELandscapeTool::Noise:
			Slider("Speed", Sculptor.Speed, 0.1f, 100.0f, "%.1f m/s", ImGuiSliderFlags_Logarithmic);
			Slider("Size of Hills", Sculptor.Brush.NoiseSize, 1.0f, 500.0f, "%.1f m", ImGuiSliderFlags_Logarithmic);
			if (ImGui::Button("Other Hills", ImVec2(-FLT_MIN, 0.0f)))
			{
				++Sculptor.Brush.Seed;
			}
			break;
		case ELandscapeTool::Smooth:
		case ELandscapeTool::Flatten:
		case ELandscapeTool::Paint:
			Slider("Strength", Sculptor.Strength, 0.01f, 1.0f, "%.2f");
			break;
	}
	if (Sculptor.Brush.Tool == ELandscapeTool::Paint)
	{
		DrawLayers(Session, Ground, Sculptor);
	}
}

void FLandscapePanel::DrawLayers(const FEditorSession& Session, FEntity Ground, FLandscapeSculptor& Sculptor)
{
	ImGui::SeparatorText("Layer");
	const FLandscapeComponent& Component = Session.GetScene().GetRegistry().GetComponent<FLandscapeComponent>(Ground);
	for (uint32 Layer = 0; Layer < NumLandscapeLayers; ++Layer)
	{
		ImGui::PushID(static_cast<int>(Layer));
		const glm::vec3 Color = glm::pow(Component.Layers[Layer].Color, glm::vec3(1.0f / 2.2f));
		ImGui::ColorButton("##Color", ImVec4(Color.r, Color.g, Color.b, 1.0f), ImGuiColorEditFlags_NoTooltip);
		ImGui::SameLine();
		const std::string Name = "Layer " + std::to_string(Layer + 1);
		if (ImGui::Selectable(Name.c_str(), Sculptor.Brush.Layer == Layer))
		{
			Sculptor.Brush.Layer = Layer;
		}
		ImGui::SetItemTooltip("Its colour and textures are in the Details panel of the landscape");
		ImGui::PopID();
	}
	Slider("Only Slopes From", Sculptor.Brush.MinSlope, 0.0f, 90.0f, "%.0f degrees");
	ImGui::SetItemTooltip("Leaves ground that is less steep as it is, to put rock on cliffs only");
	Slider("Only Slopes To", Sculptor.Brush.MaxSlope, 0.0f, 90.0f, "%.0f degrees");
}

void FLandscapePanel::DrawImport(FEditorSession& Session, FAssetManager& Assets, FEntity Ground)
{
	ImGui::TextUnformatted("Picture");
	ImGui::SetNextItemWidth(-FLT_MIN);
	EditorInputText("##Heightmap", Heightmap, ImGuiInputTextFlags_None, "Drop a PNG or .r16 file here");
	if (ImGui::BeginDragDropTarget())
	{
		if (const ImGuiPayload* const Payload = ImGui::AcceptDragDropPayload(EditorDragAsset))
		{
			Heightmap = ReadAssetPayload(*Payload);
		}
		ImGui::EndDragDropTarget();
	}
	ImGui::SetItemTooltip("A file of the project whose brightness is the height, over all of the landscape");
	ImGui::TextUnformatted("Heights of Black and White");
	std::array<float, 2> Heights = {MinHeight, MaxHeight};
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (ImGui::DragFloat2("##Heights", Heights.data(), 0.5f, -10000.0f, 10000.0f, "%.1f m"))
	{
		MinHeight = Heights[0];
		MaxHeight = Heights[1];
	}
	ImGui::BeginDisabled(Heightmap.empty());
	if (ImGui::Button("Set Heights", ImVec2(-FLT_MIN, 0.0f)))
	{
		Error.clear();
		std::shared_ptr<const FLandscape> Changed = ReadHeightmap(*GetLandscapeOf(Session, Ground),
																  Assets.GetProjectRoot() / PathFromUtf8(Heightmap),
																  MinHeight,
																  MaxHeight,
																  Error);
		if (Changed != nullptr &&
			ChangeLandscapeOf(Session, Assets, Ground, std::move(Changed), "Import Heights", Error))
		{
			Session.Commit();
		}
	}
	ImGui::EndDisabled();
}

void FLandscapePanel::DrawNew(FEditorSession& Session, FAssetManager& Assets)
{
	ImGui::TextUnformatted("Tiles Along X and Z");
	std::array<int, 2> Tiles = {static_cast<int>(NewSize.TilesX), static_cast<int>(NewSize.TilesZ)};
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (ImGui::SliderInt2(
			"##Tiles", Tiles.data(), 1, static_cast<int>(MaxLandscapeTiles), "%d", ImGuiSliderFlags_AlwaysClamp))
	{
		NewSize.TilesX = static_cast<uint32>(Tiles[0]);
		NewSize.TilesZ = static_cast<uint32>(Tiles[1]);
	}
	ImGui::SetItemTooltip("Each has 64 x 64 squares");
	Slider("Size of a Square", NewSize.Spacing, 0.25f, 10.0f, "%.2f m");
	const glm::vec2 Extent =
		glm::vec2(NewSize.TilesX, NewSize.TilesZ) * static_cast<float>(LandscapeTileQuads) * NewSize.Spacing;
	ImGui::TextDisabled("%.0f x %.0f m", static_cast<double>(Extent.x), static_cast<double>(Extent.y));
	if (ImGui::Button("Create", ImVec2(-FLT_MIN, 0.0f)))
	{
		Error.clear();
		CreateLandscape(Session, Assets, "Landscape", FLandscape::MakeFlat(NewSize), glm::vec3(0.0f), Error);
	}
	ImGui::SetItemTooltip("Flat ground around the middle of the world, in a file in the folder Landscapes");
}
