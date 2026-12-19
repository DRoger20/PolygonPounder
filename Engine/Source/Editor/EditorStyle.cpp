#include "Editor/EditorStyle.h"

#include "Core/Font.h"

#include <cstdio>

namespace
{
ImVec4 Grey(float Value, float Alpha = 1.0f)
{
	return ImVec4(Value, Value, Value, Alpha);
}

/** The blue of selections and active tools. */
const ImVec4 Accent(0.0f, 0.44f, 0.88f, 1.0f);
const ImVec4 AccentDark(0.0f, 0.33f, 0.66f, 1.0f);
} // namespace

void ApplyEditorStyle(ImGuiStyle& Style)
{
	ImGui::StyleColorsDark(&Style);

	Style.WindowRounding = 0.0f;
	Style.ChildRounding = 0.0f;
	Style.FrameRounding = 2.0f;
	Style.PopupRounding = 2.0f;
	Style.GrabRounding = 2.0f;
	Style.ScrollbarRounding = 2.0f;
	Style.TabRounding = 2.0f;
	Style.WindowBorderSize = 1.0f;
	Style.FrameBorderSize = 0.0f;
	Style.WindowPadding = ImVec2(8.0f, 8.0f);
	Style.FramePadding = ImVec2(6.0f, 4.0f);
	Style.ItemSpacing = ImVec2(8.0f, 5.0f);
	Style.IndentSpacing = 16.0f;
	Style.ScrollbarSize = 12.0f;
	Style.TabBarOverlineSize = 2.0f;
	Style.FontSizeBase = EditorFontSize;

	ImVec4* Colors = Style.Colors;
	// Panels are a dark grey, what frames them darker, and fields darker still.
	Colors[ImGuiCol_Text] = Grey(0.78f);
	Colors[ImGuiCol_TextDisabled] = Grey(0.42f);
	Colors[ImGuiCol_WindowBg] = Grey(0.14f);
	Colors[ImGuiCol_ChildBg] = Grey(0.0f, 0.0f);
	Colors[ImGuiCol_PopupBg] = Grey(0.10f, 0.98f);
	Colors[ImGuiCol_Border] = Grey(0.05f);
	Colors[ImGuiCol_BorderShadow] = Grey(0.0f, 0.0f);
	Colors[ImGuiCol_FrameBg] = Grey(0.06f);
	Colors[ImGuiCol_FrameBgHovered] = Grey(0.09f);
	Colors[ImGuiCol_FrameBgActive] = Grey(0.11f);
	Colors[ImGuiCol_TitleBg] = Grey(0.06f);
	Colors[ImGuiCol_TitleBgActive] = Grey(0.06f);
	Colors[ImGuiCol_TitleBgCollapsed] = Grey(0.06f);
	Colors[ImGuiCol_MenuBarBg] = Grey(0.08f);
	Colors[ImGuiCol_ScrollbarBg] = Grey(0.08f);
	Colors[ImGuiCol_ScrollbarGrab] = Grey(0.26f);
	Colors[ImGuiCol_ScrollbarGrabHovered] = Grey(0.32f);
	Colors[ImGuiCol_ScrollbarGrabActive] = Grey(0.38f);
	Colors[ImGuiCol_CheckMark] = Accent;
	Colors[ImGuiCol_SliderGrab] = Grey(0.38f);
	Colors[ImGuiCol_SliderGrabActive] = Accent;
	Colors[ImGuiCol_Button] = Grey(0.22f);
	Colors[ImGuiCol_ButtonHovered] = Grey(0.29f);
	Colors[ImGuiCol_ButtonActive] = AccentDark;
	// Selected rows are blue, hovered ones lighter grey.
	Colors[ImGuiCol_Header] = Accent;
	Colors[ImGuiCol_HeaderHovered] = Grey(0.24f);
	Colors[ImGuiCol_HeaderActive] = AccentDark;
	Colors[ImGuiCol_Separator] = Grey(0.05f);
	Colors[ImGuiCol_SeparatorHovered] = Grey(0.32f);
	Colors[ImGuiCol_SeparatorActive] = Accent;
	Colors[ImGuiCol_ResizeGrip] = Grey(0.0f, 0.0f);
	Colors[ImGuiCol_ResizeGripHovered] = Grey(0.32f);
	Colors[ImGuiCol_ResizeGripActive] = Accent;
	// A panel's tab has the panel's colour and a blue line on top while it has focus.
	Colors[ImGuiCol_Tab] = Grey(0.08f);
	Colors[ImGuiCol_TabHovered] = Grey(0.24f);
	Colors[ImGuiCol_TabSelected] = Grey(0.14f);
	Colors[ImGuiCol_TabSelectedOverline] = Accent;
	Colors[ImGuiCol_TabDimmed] = Grey(0.08f);
	Colors[ImGuiCol_TabDimmedSelected] = Grey(0.14f);
	Colors[ImGuiCol_TabDimmedSelectedOverline] = Grey(0.0f, 0.0f);
	Colors[ImGuiCol_DockingPreview] = ImVec4(Accent.x, Accent.y, Accent.z, 0.5f);
	Colors[ImGuiCol_DockingEmptyBg] = Grey(0.06f);
	Colors[ImGuiCol_TableHeaderBg] = Grey(0.18f);
	Colors[ImGuiCol_TableBorderStrong] = Grey(0.05f);
	Colors[ImGuiCol_TableBorderLight] = Grey(0.10f);
	Colors[ImGuiCol_TextSelectedBg] = ImVec4(Accent.x, Accent.y, Accent.z, 0.35f);
	Colors[ImGuiCol_DragDropTarget] = Accent;
	Colors[ImGuiCol_NavCursor] = Accent;
	Colors[ImGuiCol_ModalWindowDimBg] = Grey(0.0f, 0.45f);
}

ImFont* AddEditorFont(ImFontAtlas& Atlas)
{
	ImFontConfig Config;
	// The data is the program's: the atlas only reads it.
	Config.FontDataOwnedByAtlas = false;
	std::snprintf(Config.Name, sizeof(Config.Name), "Roboto Medium");
	// Unreal's editor font, Roboto, which is the engine's own.
	const std::span<const uint8> FontData = GetDefaultFontData();
	return Atlas.AddFontFromMemoryTTF(
		const_cast<uint8*>(FontData.data()), static_cast<int>(FontData.size()), EditorFontSize, &Config);
}
