#pragma once

#include "Core/CoreTypes.h"
#include "Core/ImageData.h"
#include "Platform/Input.h"

#include <glm/glm.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

struct GLFWwindow;

struct FWindowDesc
{
	std::string Title = "Polygon Pounder";
	int32 Width = 1280;
	int32 Height = 720;
	bool bResizable = true;
	bool bVisible = true;
	/** Fills the primary monitor at its current resolution (Width and Height are then the size to leave it at). */
	bool bFullscreen = false;
	/**
	 * The window's icon in several sizes (MakeIconImages), of which the system takes those that fit. Empty for the
	 * system's own. Windows on macOS and Wayland have none.
	 */
	std::vector<FImageData> Icon;
};

/**
 * A native window created through GLFW without any client graphics API (rendering goes through Vulkan).
 * Must be created, polled and destroyed on the main thread.
 */
class FWindow
{
public:
	/** Returns nullptr (after logging the reason) if the windowing system is unavailable. */
	static std::unique_ptr<FWindow> Create(const FWindowDesc& Desc);

	~FWindow();

	FWindow(const FWindow&) = delete;
	FWindow& operator=(const FWindow&) = delete;

	/** Changes the window's icon, as FWindowDesc::Icon says. */
	void SetIcon(const std::vector<FImageData>& Images);

	/** Starts a new input frame, pumps the OS event queue, and reads the gamepads while the window is focused. */
	void PollEvents();

	bool ShouldClose() const;
	void RequestClose();
	/** Clears a close request (from the user or RequestClose), for example to ask about unsaved changes first. */
	void CancelClose();

	/** Size in screen coordinates. */
	glm::ivec2 GetSize() const;

	/** Size in pixels. Differs from GetSize on high-DPI displays. */
	glm::ivec2 GetFramebufferSize() const;

	/**
	 * Fills the primary monitor at its current resolution, without changing it, or goes back to the window's earlier
	 * position and size. False (after logging why) if there is no monitor to fill.
	 */
	bool SetFullscreen(bool bFullscreen);
	bool IsFullscreen() const;

	/**
	 * Captures the mouse, for a game that turns its view with it: the cursor is hidden and held in the window, so the
	 * mouse moves without end and only its movement counts (FInputState::GetCursorDelta), unaccelerated where the
	 * system can say. Or shows the cursor again where it was. The cursor jumps when this changes, which is not
	 * reported as movement. The system frees the cursor while the window is not focused.
	 */
	void SetCursorCaptured(bool bCaptured);
	bool IsCursorCaptured() const { return bCursorCaptured; }

	const FInputState& GetInput() const { return Input; }

	GLFWwindow* GetNativeHandle() const { return Handle; }

	/** Seconds since the windowing system was initialised. */
	static double GetTimeSeconds();

private:
	FWindow() = default;

	void PollGamepads();

	static void OnKey(GLFWwindow* Window, int Key, int ScanCode, int Action, int Mods);
	static void OnMouseButton(GLFWwindow* Window, int Button, int Action, int Mods);
	static void OnCursorPosition(GLFWwindow* Window, double X, double Y);
	static void OnScroll(GLFWwindow* Window, double OffsetX, double OffsetY);
	static void OnFocus(GLFWwindow* Window, int bFocused);

	GLFWwindow* Handle = nullptr;
	FInputState Input;
	/** Where the window was before it went fullscreen, to go back to. */
	glm::ivec2 WindowedPosition{0, 0};
	glm::ivec2 WindowedSize{0, 0};
	bool bCursorCaptured = false;
	/** Whether the system can say anything about gamepads, once it was asked. */
	std::optional<bool> bCanReadGamepads;
};
