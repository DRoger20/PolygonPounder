#pragma once

#include "Core/System.h"
#include "Graphics/RenderDevice.h"
#include "Graphics/Renderer.h"

/**
 * Draws the scene to the window every frame: acquire the backbuffer, render, present. Add it to an
 * FApplication's engine loop after all gameplay systems so it sees the final transforms.
 */
class FRenderSystem : public FSystem
{
public:
	/** Both references must outlive this system. */
	FRenderSystem(FRenderDevice& InDevice, FRenderer& InRenderer);

	void OnUpdate(FScene& Scene, double DeltaSeconds) override;

	/** Frames actually presented (frames skipped while minimised are not counted). */
	uint64 GetPresentedFrames() const { return PresentedFrames; }

private:
	FRenderDevice& Device;
	FRenderer& Renderer;
	uint64 PresentedFrames = 0;
};
