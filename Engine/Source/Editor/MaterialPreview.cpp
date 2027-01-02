#include "Editor/MaterialPreview.h"

#include "Core/HdrImage.h"
#include "Core/Material.h"
#include "Graphics/RenderDevice.h"
#include "Graphics/Renderer.h"
#include "Graphics/RendererAssets.h"
#include "Ui/ImGuiRenderer.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace
{
/** A bright sky over dark ground, with a few lamps for metals to reflect. */
FHdrImage MakeSky()
{
	constexpr uint32 Height = 64;
	FHdrImage Sky;
	Sky.Width = Height * 2;
	Sky.Height = Height;
	Sky.Pixels.resize(static_cast<size_t>(Sky.Width) * Sky.Height);
	for (uint32 Y = 0; Y < Sky.Height; ++Y)
	{
		// 1 straight up, -1 straight down.
		const float Up = std::cos((static_cast<float>(Y) + 0.5f) / static_cast<float>(Height) * glm::pi<float>());
		const glm::vec3 Color = Up > 0.0f ? glm::mix(glm::vec3(0.55f, 0.62f, 0.7f), glm::vec3(0.2f, 0.32f, 0.55f), Up)
										  : glm::mix(glm::vec3(0.16f, 0.15f, 0.14f), glm::vec3(0.06f), -Up);
		for (uint32 X = 0; X < Sky.Width; ++X)
		{
			const bool bLamp = Up > 0.35f && Up < 0.75f && X % 32 >= 8 && X % 32 < 20;
			Sky.SetPixel(X, Y, bLamp ? glm::vec3(3.0f) : Color);
		}
	}
	return Sky;
}

const char* GetMesh(EMaterialPreviewShape Shape)
{
	switch (Shape)
	{
		case EMaterialPreviewShape::Cube:
			return "builtin:Cube";
		case EMaterialPreviewShape::Plane:
			return "builtin:Plane";
		case EMaterialPreviewShape::Sphere:
		case EMaterialPreviewShape::Count:
			break;
	}
	return "builtin:Sphere";
}
} // namespace

const char* LexToString(EMaterialPreviewShape Shape)
{
	switch (Shape)
	{
		case EMaterialPreviewShape::Sphere:
			return "Sphere";
		case EMaterialPreviewShape::Cube:
			return "Cube";
		case EMaterialPreviewShape::Plane:
			return "Plane";
		case EMaterialPreviewShape::Count:
			break;
	}
	return "Unknown";
}

struct FMaterialPreview::FStage
{
	explicit FStage(const std::filesystem::path& ProjectRoot) : Assets(ProjectRoot) {}

	std::unique_ptr<FRenderer> Renderer;
	FAssetManager Assets;
	FScene Scene;
	FEntity Shape;
};

FMaterialPreview::FMaterialPreview(FRenderDevice& InDevice,
								   std::filesystem::path InProjectRoot,
								   nvrhi::Format TargetFormat)
	: Device(InDevice), ProjectRoot(std::move(InProjectRoot)), Format(FImGuiRenderer::GetImageFormat(TargetFormat))
{
}

FMaterialPreview::~FMaterialPreview() = default;

void FMaterialPreview::Reset()
{
	MaterialId.reset();
	Image = nullptr;
	Stage.reset();
	Seconds = 0.0;
}

void FMaterialPreview::SetMaterial(const FMaterialInstance& Material)
{
	if (!Stage)
	{
		auto NewStage = std::make_unique<FStage>(ProjectRoot);
		NewStage->Renderer = FRenderer::Create(Device);
		if (!NewStage->Renderer)
		{
			return;
		}
		Stage = std::move(NewStage);
		RegisterRendererAssets(Stage->Assets, *Stage->Renderer);
		Stage->Renderer->SetShadowMapSize(1024);
		FRegistry& Registry = Stage->Scene.GetRegistry();
		Stage->Shape = Stage->Scene.CreateEntity("Shape");
		Registry.AddComponent<FMeshRendererComponent>(Stage->Shape);
		const FEntity Sun = Stage->Scene.CreateEntity("Sun");
		Registry.AddComponent<FDirectionalLightComponent>(Sun).Intensity = 2.0f;
		Registry.GetComponent<FTransformComponent>(Sun).Rotation =
			glm::angleAxis(0.9f, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(-0.8f, glm::vec3(1.0f, 0.0f, 0.0f));
		FEnvironmentComponent& Sky = Registry.AddComponent<FEnvironmentComponent>(Stage->Scene.CreateEntity("Sky"));
		Sky.EnvironmentId = Stage->Renderer->CreateEnvironment(MakeSky(), 128);
		Sky.bDrawBackground = false;
	}
	const std::vector<FTextureId> Textures = LoadMaterialTextures(Stage->Assets, Material);
	if (!MaterialId)
	{
		MaterialId = Stage->Renderer->CreateMaterial(Material, Textures);
	}
	else
	{
		Stage->Renderer->ReplaceMaterial(*MaterialId, Material, Textures);
	}
	Stage->Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Stage->Shape).MaterialId = *MaterialId;
}

void FMaterialPreview::HandleMouse()
{
	const ImGuiIO& Io = ImGui::GetIO();
	if (ImGui::IsItemActive())
	{
		constexpr float RadiansPerPixel = 0.01f;
		Yaw -= Io.MouseDelta.x * RadiansPerPixel;
		Pitch = std::clamp(Pitch - Io.MouseDelta.y * RadiansPerPixel, -1.5f, 1.5f);
	}
	if (ImGui::IsItemHovered())
	{
		ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
		Distance = std::clamp(Distance * std::pow(0.9f, Io.MouseWheel), 1.0f, 8.0f);
	}
}

void FMaterialPreview::Draw(float Width, double DeltaSeconds)
{
	const auto Side = static_cast<uint32>(std::max(Width, 1.0f));
	const ImVec2 Min = ImGui::GetCursorScreenPos();
	const ImVec2 Max(Min.x + static_cast<float>(Side), Min.y + static_cast<float>(Side));
	ImGui::InvisibleButton("##Preview", ImVec2(static_cast<float>(Side), static_cast<float>(Side)));
	HandleMouse();
	ImDrawList& DrawList = *ImGui::GetWindowDrawList();
	DrawList.AddRectFilled(Min, Max, IM_COL32(20, 20, 20, 255));
	if (!MaterialId)
	{
		return;
	}
	if (!Image || Image->getDesc().width != Side)
	{
		Image = Device.CreateRenderTarget(Side, Side, Format, "Material Preview");
		if (!Image)
		{
			return;
		}
	}
	FMeshRendererComponent& Mesh = Stage->Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Stage->Shape);
	Mesh.MeshId = Stage->Assets.Load(EAssetType::Mesh, GetMesh(Shape));

	const glm::quat Rotation =
		glm::angleAxis(Yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(Pitch, glm::vec3(1.0f, 0.0f, 0.0f));
	FRenderView View;
	View.CameraToWorld =
		glm::translate(glm::mat4(1.0f), Rotation * glm::vec3(0.0f, 0.0f, Distance)) * glm::mat4_cast(Rotation);
	View.Camera.FovYDegrees = 35.0f;
	View.Camera.NearPlane = 0.05f;
	View.Camera.FarPlane = 20.0f;
	View.Camera.ClearColor = glm::vec4(0.03f, 0.035f, 0.045f, 1.0f);
	View.bDrawWidgets = false;
	Seconds += DeltaSeconds;
	Stage->Renderer->SetTime(Seconds);
	if (Stage->Renderer->Render(Stage->Scene, Image, &View))
	{
		DrawList.AddImage(ImTextureRef(FImGuiRenderer::GetTextureId(Image)), Min, Max);
	}
}
