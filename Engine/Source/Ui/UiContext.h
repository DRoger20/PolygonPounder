#pragma once

#include "Core/CoreTypes.h"
#include "Graphics/RenderDevice.h"
#include "Ui/ImGuiRenderer.h"

#include <glm/glm.hpp>
#include <imgui.h>

#include <memory>
#include <string>

class FWindow;

struct FUiContextDesc
{
	/** Lets windows dock into each other and into a dock space (the editor's layout). */
	bool bDocking = false;
	/** Where ImGui saves window positions and docking between runs; empty saves nothing. */
	std::string IniPath;
};

/**
 * A Dear ImGui context together with its renderer and, when given a window, the GLFW platform backend that feeds it
 * mouse, keyboard and gamepad input. The context is current while the FUiContext exists; ImGui's GLFW backend supports
 * one window, so only one FUiContext may exist at a time.
 *
 * A frame: BeginFrame, then ImGui calls, then Render into the target (which is not cleared first).
 */
class FUiContext
{
public:
	/** Returns nullptr (after logging why) if another FUiContext exists or the renderer cannot be created. */
	static std::unique_ptr<FUiContext> Create(FRenderDevice& Device, FWindow* Window, const FUiContextDesc& Desc = {});

	~FUiContext();

	FUiContext(const FUiContext&) = delete;
	FUiContext& operator=(const FUiContext&) = delete;

	/**
	 * Starts a UI frame. With a window, the display size, time and input come from it. Without one (offscreen
	 * rendering and tests) the display is DisplaySize pixels, time advances by DeltaSeconds, and input is whatever the
	 * caller queued on ImGui::GetIO().
	 */
	void BeginFrame(double DeltaSeconds, const glm::ivec2& DisplaySize = glm::ivec2(0));

	/** Ends the frame and draws it into Target, whose size should match the display. */
	void Render(nvrhi::ITexture* Target);

	FImGuiRenderer& GetRenderer() { return *Renderer; }

	ImGuiContext* GetImGuiContext() const { return Context; }

	bool HasWindow() const { return bPlatformInitialized; }

private:
	FUiContext() = default;

	ImGuiContext* Context = nullptr;
	std::unique_ptr<FImGuiRenderer> Renderer;
	std::string IniPath;
	bool bPlatformInitialized = false;
};
