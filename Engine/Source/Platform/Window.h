#pragma once

#include "Core/CoreTypes.h"
#include "Platform/Input.h"

#include <glm/glm.hpp>

#include <memory>
#include <string>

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

	/** Starts a new input frame and pumps the OS event queue. */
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

	const FInputState& GetInput() const { return Input; }

	GLFWwindow* GetNativeHandle() const { return Handle; }

	/** Seconds since the windowing system was initialised. */
	static double GetTimeSeconds();

private:
	FWindow() = default;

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
};
