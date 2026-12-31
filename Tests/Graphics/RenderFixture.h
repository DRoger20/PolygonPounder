#pragma once

#include "GraphicsTestUtils.h"

#include "Core/Scene.h"
#include "Graphics/Renderer.h"

#include <glm/gtc/quaternion.hpp>

#include <memory>
#include <vector>

/** The width and height of the fixture's image. */
inline constexpr uint32 Size = 64;

// Clear colour of a default camera (0.05, 0.06, 0.08) in 8 bit.
inline constexpr int32 ClearR = 13;
inline constexpr int32 ClearG = 15;
inline constexpr int32 ClearB = 20;

/** A scene and a renderer that draws it, without tone mapping. */
struct FRenderFixture
{
	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FRenderer> Renderer;
	FScene Scene;
	nvrhi::TextureHandle Target;
	FMeshId BoxMesh = InvalidMeshId;
	std::vector<uint8> Pixels;

	bool Init()
	{
		Device = CreateTestDevice();
		if (!Device)
		{
			return false;
		}
		Renderer = FRenderer::Create(*Device);
		if (Renderer)
		{
			// Existing tests assert exact linear values; tone mapping is covered by its own tests.
			Renderer->SetTonemapSettings(FTonemapSettings{ETonemapper::Linear, 1.0f});
		}
		Target = Device->CreateRenderTarget(Size, Size, nvrhi::Format::RGBA8_UNORM, "RendererTest");
		BoxMesh = Renderer->CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f)));
		return Renderer && Target && BoxMesh != InvalidMeshId;
	}

	FEntity AddCamera(const glm::vec3& Position)
	{
		const FEntity Camera = Scene.CreateEntity("Camera");
		Scene.GetRegistry().AddComponent<FCameraComponent>(Camera);
		Scene.GetRegistry().GetComponent<FTransformComponent>(Camera).Position = Position;
		return Camera;
	}

	/** Light travelling along -Z (lighting +Z faces) unless flipped to travel along +Z. */
	FEntity AddLight(bool bFlipped = false)
	{
		const FEntity Light = Scene.CreateEntity("Light");
		Scene.GetRegistry().AddComponent<FDirectionalLightComponent>(Light);
		if (bFlipped)
		{
			Scene.GetRegistry().GetComponent<FTransformComponent>(Light).Rotation =
				glm::angleAxis(glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		}
		return Light;
	}

	FEntity AddBox(const glm::vec3& Position, const glm::vec3& Scale, const glm::vec4& Color)
	{
		const FEntity Box = Scene.CreateEntity("Box");
		FTransformComponent& Transform = Scene.GetRegistry().GetComponent<FTransformComponent>(Box);
		Transform.Position = Position;
		Transform.Scale = Scale;
		Scene.GetRegistry().AddComponent<FMeshRendererComponent>(Box, FMeshRendererComponent{BoxMesh, Color});
		return Box;
	}

	bool RenderAndRead() { return Renderer->Render(Scene, Target) && Device->ReadbackTexture(Target, Pixels); }

	FPixel At(uint32 X, uint32 Y) const { return GetPixel(Pixels, Size, X, Y); }
};

#define REQUIRE_RENDER_FIXTURE(Name)                                                                                   \
	FRenderFixture Name;                                                                                               \
	if (!Name.Init())                                                                                                  \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}
