#pragma once

#include <imgui.h>

/** The size of the editor's font in pixels, before ImGui's global scale factors. */
inline constexpr float EditorFontSize = 15.0f;

/**
 * Gives the editor Unreal's look: dark grey panels on a darker frame, light grey text, and a blue for what is selected,
 * active or dropped onto. Colours are authored for direct display, as all ImGui colours are.
 */
void ApplyEditorStyle(ImGuiStyle& Style);

/**
 * Adds the editor's font, Roboto (embedded at build time, so nothing has to be found at run time), to an atlas that
 * has no fonts yet, which makes it the default font. Returns it.
 */
ImFont* AddEditorFont(ImFontAtlas& Atlas);
