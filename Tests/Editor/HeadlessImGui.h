#pragma once

#include <imgui.h>

#include <functional>

/**
 * An ImGui context without a renderer or window, for driving editor UI headless: frames are built and ended, but
 * nothing is drawn. Input is queued on the IO before a frame; ImGui applies one button change per frame, so tests
 * send one event per frame.
 */
struct FHeadlessImGui
{
	explicit FHeadlessImGui(const ImVec2& DisplaySize = ImVec2(1280.0f, 720.0f))
	{
		Context = ImGui::CreateContext();
		ImGuiIO& Io = ImGui::GetIO();
		Io.IniFilename = nullptr;
		Io.DisplaySize = DisplaySize;
		// Claims texture support so the font atlas waits for a renderer that never comes, instead of asserting.
		Io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
	}

	~FHeadlessImGui() { ImGui::DestroyContext(Context); }

	FHeadlessImGui(const FHeadlessImGui&) = delete;
	FHeadlessImGui& operator=(const FHeadlessImGui&) = delete;

	void Frame(const std::function<void()>& Draw)
	{
		ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
		ImGui::NewFrame();
		Draw();
		ImGui::Render();
	}

	ImGuiContext* Context = nullptr;
};
