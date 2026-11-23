#include "Graphics/RenderSystem.h"

FRenderSystem::FRenderSystem(FRenderDevice& InDevice, FRenderer& InRenderer) : Device(InDevice), Renderer(InRenderer) {}

void FRenderSystem::OnUpdate(FScene& Scene, double)
{
	if (!Device.BeginFrame())
	{
		return; // Minimised or the swapchain could not be rebuilt; try again next frame.
	}
	Renderer.Render(Scene, Device.GetBackBuffer());
	if (Device.Present())
	{
		++PresentedFrames;
	}
}
