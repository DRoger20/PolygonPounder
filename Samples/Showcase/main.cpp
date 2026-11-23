// Showcase: a small lit scene (floor, spinning box, sphere) rendered by the Polygon Pounder engine.
//
//   Showcase                      opens a window and runs until it is closed
//   Showcase --screenshot out.ppm renders one frame offscreen (no window needed) and writes a PPM image
//   Showcase --frames N           closes the window after N frames (used by smoke tests)

#include "Core/EnvironmentMap.h"
#include "Core/HdrImage.h"
#include "Core/Log.h"
#include "Graphics/RenderDevice.h"
#include "Graphics/RenderSystem.h"
#include "Graphics/Renderer.h"
#include "Platform/Application.h"

#include <glm/gtc/quaternion.hpp>

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <optional>
#include <string>

namespace
{
struct FSpinComponent
{
	float DegreesPerSecond = 45.0f;
};

class FSpinSystem : public FSystem
{
public:
	void OnUpdate(FScene& Scene, double DeltaSeconds) override
	{
		Scene.GetRegistry().ForEach<FSpinComponent, FTransformComponent>(
			[DeltaSeconds](FEntity, FSpinComponent& Spin, FTransformComponent& Transform)
			{
				const float Angle = glm::radians(Spin.DegreesPerSecond * static_cast<float>(DeltaSeconds));
				Transform.Rotation =
					glm::normalize(glm::angleAxis(Angle, glm::vec3(0.0f, 1.0f, 0.0f)) * Transform.Rotation);
			});
	}
};

// Optional Radiance .hdr environment (for example from polyhaven.com); empty selects a procedural sky.
std::string GHdrPath;

FEnvironmentId CreateShowcaseEnvironment(FRenderer& Renderer, const glm::vec3& TowardSun)
{
	if (!GHdrPath.empty())
	{
		if (const std::optional<FHdrImage> Loaded = LoadHdrImageFromFile(GHdrPath))
		{
			return Renderer.CreateEnvironment(*Loaded);
		}
		PP_LOG(Showcase, Warning, "Could not load %s, using the procedural sky", GHdrPath.c_str());
	}
	return Renderer.CreateEnvironment(FHdrImage::CreateGradientSky(256,
																   128,
																   glm::vec3(0.15f, 0.35f, 0.8f),
																   glm::vec3(0.85f, 0.9f, 1.0f),
																   glm::vec3(0.25f, 0.23f, 0.2f),
																   TowardSun,
																   glm::vec3(60.0f, 55.0f, 45.0f),
																   glm::radians(2.5f)));
}

void BuildScene(FScene& Scene, FRenderer& Renderer)
{
	FRegistry& Registry = Scene.GetRegistry();

	const FEntity Camera = Scene.CreateEntity("Camera");
	Registry.AddComponent<FCameraComponent>(Camera);
	FTransformComponent& CameraTransform = Registry.GetComponent<FTransformComponent>(Camera);
	CameraTransform.Position = glm::vec3(0.0f, 2.5f, 6.0f);
	CameraTransform.Rotation = glm::angleAxis(glm::radians(-18.0f), glm::vec3(1.0f, 0.0f, 0.0f));

	const FEntity Sun = Scene.CreateEntity("Sun");
	Registry.AddComponent<FDirectionalLightComponent>(Sun);
	Registry.GetComponent<FTransformComponent>(Sun).Rotation =
		glm::angleAxis(glm::radians(25.0f), glm::vec3(0.0f, 1.0f, 0.0f)) *
		glm::angleAxis(glm::radians(-40.0f), glm::vec3(1.0f, 0.0f, 0.0f));

	const glm::quat SunRotation = Registry.GetComponent<FTransformComponent>(Sun).Rotation;
	const FEntity Sky = Scene.CreateEntity("Sky");
	Registry.AddComponent<FEnvironmentComponent>(
		Sky,
		FEnvironmentComponent{
			CreateShowcaseEnvironment(Renderer, -(SunRotation * glm::vec3(0.0f, 0.0f, -1.0f))), 1.0f, true});
	Renderer.SetAmbientColor(glm::vec3(0.0f));
	Renderer.SetTonemapSettings(FTonemapSettings{ETonemapper::ACES, 0.6f});

	const FEntity Floor = Scene.CreateEntity("Floor");
	Registry.AddComponent<FMeshRendererComponent>(
		Floor,
		FMeshRendererComponent{Renderer.CreateMesh(FMeshPrimitives::CreatePlane(14.0f, 14.0f)),
							   glm::vec4(1.0f),
							   Renderer.CreateTexture(FImageData::CreateCheckerboard(
								   256, 256, 32, FColor8{200, 200, 210, 255}, FColor8{90, 90, 105, 255})),
							   glm::vec2(3.0f)});

	const FEntity Box = Scene.CreateEntity("Box");
	Registry.AddComponent<FMeshRendererComponent>(
		Box,
		FMeshRendererComponent{Renderer.CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.4f))),
							   glm::vec4(0.85f, 0.25f, 0.2f, 1.0f)});
	Registry.AddComponent<FSpinComponent>(Box);
	FTransformComponent& BoxTransform = Registry.GetComponent<FTransformComponent>(Box);
	BoxTransform.Position = glm::vec3(-1.4f, 0.7f, 0.0f);
	BoxTransform.Rotation = glm::angleAxis(glm::radians(30.0f), glm::vec3(0.0f, 1.0f, 0.0f));

	const FEntity Ball = Scene.CreateEntity("Ball");
	Registry.AddComponent<FMeshRendererComponent>(
		Ball,
		FMeshRendererComponent{Renderer.CreateMesh(FMeshPrimitives::CreateSphere(0.9f, 48, 24)),
							   glm::vec4(0.95f, 0.64f, 0.54f, 1.0f),
							   InvalidTextureId,
							   glm::vec2(1.0f),
							   1.0f,
							   0.3f});
	Registry.GetComponent<FTransformComponent>(Ball).Position = glm::vec3(1.5f, 0.9f, 0.3f);
}

int RunScreenshot(const std::string& Path)
{
	constexpr uint32 Width = 960;
	constexpr uint32 Height = 540;

	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(FRenderDeviceDesc{});
	if (!Device)
	{
		return EXIT_FAILURE;
	}
	std::unique_ptr<FRenderer> Renderer = FRenderer::Create(*Device);
	nvrhi::TextureHandle Target = Device->CreateRenderTarget(Width, Height, nvrhi::Format::RGBA8_UNORM, "Screenshot");
	if (!Renderer || !Target)
	{
		return EXIT_FAILURE;
	}

	FScene Scene;
	BuildScene(Scene, *Renderer);
	std::vector<uint8> Pixels;
	if (!Renderer->Render(Scene, Target) || !Device->ReadbackTexture(Target, Pixels))
	{
		return EXIT_FAILURE;
	}

	std::ofstream File(Path, std::ios::binary | std::ios::trunc);
	if (!File)
	{
		PP_LOG(Showcase, Error, "Cannot open %s for writing", Path.c_str());
		return EXIT_FAILURE;
	}
	File << "P6\n" << Width << ' ' << Height << "\n255\n";
	for (size_t Index = 0; Index < Pixels.size(); Index += 4)
	{
		File.write(reinterpret_cast<const char*>(&Pixels[Index]), 3);
	}
	File.close();
	if (!File)
	{
		PP_LOG(Showcase, Error, "Cannot write %s", Path.c_str());
		return EXIT_FAILURE;
	}
	PP_LOG(Showcase, Log, "Wrote %s", Path.c_str());
	return EXIT_SUCCESS;
}

int RunWindowed(uint64 MaxFrames)
{
	FWindowDesc WindowDesc;
	WindowDesc.Title = "Polygon Pounder - Showcase";
	std::unique_ptr<FApplication> Application = FApplication::Create(WindowDesc);
	if (!Application)
	{
		return EXIT_FAILURE;
	}
	std::unique_ptr<FRenderDevice> Device = FRenderDevice::Create(FRenderDeviceDesc{}, &Application->GetWindow());
	if (!Device)
	{
		return EXIT_FAILURE;
	}
	std::unique_ptr<FRenderer> Renderer = FRenderer::Create(*Device);
	if (!Renderer)
	{
		return EXIT_FAILURE;
	}

	BuildScene(Application->GetScene(), *Renderer);
	Application->GetLoop().AddSystem(std::make_unique<FSpinSystem>());
	Application->GetLoop().AddSystem(std::make_unique<FRenderSystem>(*Device, *Renderer));
	Application->Run(MaxFrames);
	return EXIT_SUCCESS;
}
} // namespace

int main(int Argc, char** Argv)
{
	std::string ScreenshotPath;
	uint64 MaxFrames = 0;
	for (int32 Index = 1; Index < Argc; ++Index)
	{
		if (std::strcmp(Argv[Index], "--screenshot") == 0 && Index + 1 < Argc)
		{
			ScreenshotPath = Argv[++Index];
		}
		else if (std::strcmp(Argv[Index], "--hdr") == 0 && Index + 1 < Argc)
		{
			GHdrPath = Argv[++Index];
		}
		else if (std::strcmp(Argv[Index], "--frames") == 0 && Index + 1 < Argc)
		{
			MaxFrames = std::strtoull(Argv[++Index], nullptr, 10);
		}
	}
	return ScreenshotPath.empty() ? RunWindowed(MaxFrames) : RunScreenshot(ScreenshotPath);
}
