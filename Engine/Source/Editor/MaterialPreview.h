#pragma once

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/Scene.h"

#include <nvrhi/nvrhi.h>

#include <filesystem>
#include <memory>
#include <optional>

class FRenderDevice;
class FRenderer;
struct FMaterialInstance;

enum class EMaterialPreviewShape : uint8
{
	Sphere,
	Cube,
	Plane,
	Count,
};

const char* LexToString(EMaterialPreviewShape Shape);

/**
 * A material on a simple shape, in a sunny place of its own, drawn into an ImGui window. Dragging turns it, and the
 * wheel comes closer.
 */
class FMaterialPreview
{
public:
	FMaterialPreview(FRenderDevice& InDevice, std::filesystem::path InProjectRoot, nvrhi::Format TargetFormat);
	~FMaterialPreview();

	FMaterialPreview(const FMaterialPreview&) = delete;
	FMaterialPreview& operator=(const FMaterialPreview&) = delete;

	/** Shows a material in place of the last one. Its textures are loaded from the project. */
	void SetMaterial(const FMaterialInstance& Material);
	bool HasMaterial() const { return MaterialId.has_value(); }

	/** Lets go of all graphics memory; the next material is as the first. */
	void Reset();

	EMaterialPreviewShape Shape = EMaterialPreviewShape::Sphere;

	/** Draws it into the window's next Width pixels, as high as it is wide. */
	void Draw(float Width, double DeltaSeconds);

	/** What was drawn last, for tests; null before. */
	nvrhi::ITexture* GetImage() const { return Image; }

private:
	/** All that is made for the first material, and let go of by Reset. */
	struct FStage;

	void HandleMouse();

	FRenderDevice& Device;
	std::filesystem::path ProjectRoot;
	nvrhi::Format Format;
	std::unique_ptr<FStage> Stage;
	std::optional<FMaterialId> MaterialId;
	nvrhi::TextureHandle Image;
	double Seconds = 0.0;
	/** Where the camera is, seen from the shape: in radians, and in metres. */
	float Yaw = 0.5f;
	float Pitch = -0.35f;
	float Distance = 2.2f;
};
