#include "../AnimatedFbx.h"
#include "GraphicsTestUtils.h"

#include "Core/Animation.h"
#include "Core/AnimationImport.h"
#include "Core/MeshImport.h"
#include "Core/Scene.h"
#include "Graphics/Renderer.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>

namespace
{
constexpr uint32 Size = 128;

/** The pole of MakePoleFbx, unlit and white, seen from the front, with the meshes' pixels read back. */
struct FSkinFixture
{
	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FRenderer> Renderer;
	nvrhi::TextureHandle Target;
	FAnimationLibrary Library;
	FScene Scene;
	FRenderView View;
	std::vector<uint8> Pixels;
	FMeshId PoleMesh = InvalidMeshId;
	FSkeletonId Skeleton = InvalidSkeletonId;
	FAnimationId Bend = InvalidAnimationId;
	FAnimationId Slide = InvalidAnimationId;

	bool Init()
	{
		Device = CreateTestDevice();
		if (!Device)
		{
			return false;
		}
		Renderer = FRenderer::Create(*Device);
		REQUIRE(Renderer != nullptr);
		Renderer->SetTonemapSettings(FTonemapSettings{ETonemapper::Linear, 1.0f});
		Renderer->SetAmbientColor(glm::vec3(0.0f));
		Target = Device->CreateRenderTarget(Size, Size, nvrhi::Format::RGBA8_UNORM, "Skinned Meshes");
		const std::string Fbx = MakePoleFbx();
		const uint8* Bytes = reinterpret_cast<const uint8*>(Fbx.data());
		const FModelImportResult Model = ImportModelFromMemory(Bytes, Fbx.size(), "Pole.fbx");
		const FAnimationImportResult Animations = ImportAnimationsFromMemory(Bytes, Fbx.size(), "Pole.fbx");
		REQUIRE(Model.Model.has_value());
		REQUIRE(Animations.Data.has_value());
		PoleMesh = Renderer->CreateMesh(Model.Model->FindPart("Pole")->Mesh);
		REQUIRE(PoleMesh != InvalidMeshId);
		Skeleton = Library.AddSkeleton(Animations.Data->Skeleton);
		Bend = Library.AddAnimation(*Animations.Data->FindAnimation("Bend"));
		Slide = Library.AddAnimation(*Animations.Data->FindAnimation("Slide"));
		View.Camera.ClearColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		LookFrom(glm::vec3(0.0f, 1.0f, 6.0f));
		return true;
	}

	void LookFrom(const glm::vec3& Position)
	{
		View.CameraToWorld =
			glm::inverse(glm::lookAtRH(Position, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f)));
	}

	/** A model's entity with an AnimationPlayer, and one below it that draws the pole. Returns the first. */
	FEntity AddPole(FAnimationId Animation, float Position)
	{
		FRegistry& Registry = Scene.GetRegistry();
		const FEntity Root = Scene.CreateEntity("Root");
		FAnimationPlayerComponent& Player = Registry.AddComponent<FAnimationPlayerComponent>(Root);
		Player.SkeletonId = Skeleton;
		Player.AnimationId = Animation;
		Player.Position = Position;
		const FEntity Mesh = Scene.CreateEntity("Mesh");
		REQUIRE(Scene.SetParent(Mesh, Root));
		FMeshRendererComponent& Material = Registry.AddComponent<FMeshRendererComponent>(Mesh);
		Material.MeshId = PoleMesh;
		Material.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		Material.EmissiveColor = glm::vec3(1.0f);
		return Root;
	}

	void Render()
	{
		REQUIRE(Renderer->Render(Scene, Target, &View));
		REQUIRE(Device->ReadbackTexture(Target, Pixels));
		Device->EndOffscreenFrame();
	}

	glm::vec2 Project(const glm::vec3& World) const
	{
		const glm::vec4 Clip = View.GetViewProjectionMatrix(1.0f) * glm::vec4(World, 1.0f);
		return glm::vec2(0.5f + 0.5f * Clip.x / Clip.w, 0.5f - 0.5f * Clip.y / Clip.w) * static_cast<float>(Size);
	}

	FPixel At(const glm::vec3& World) const
	{
		const glm::uvec2 Pixel(Project(World));
		return GetPixel(Pixels, Size, Pixel.x, Pixel.y);
	}

	bool IsWhite(const glm::vec3& World) const { return PixelNear(At(World), 255, 255, 255); }
	bool IsBlack(const glm::vec3& World) const { return PixelNear(At(World), 0, 0, 0); }

	FEntity Pick(const glm::vec3& World) { return Renderer->Pick(Scene, View, glm::uvec2(Size), Project(World)); }
};

#define REQUIRE_SKIN_FIXTURE(Name)                                                                                     \
	FSkinFixture Name;                                                                                                 \
	if (!Name.Init())                                                                                                  \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}

// On the pole as its file has it, and on it when it is bent to +X at its middle.
const glm::vec3 OnStraight(0.0f, 1.8f, 0.0f);
const glm::vec3 OnBent(0.8f, 1.0f, 0.0f);
const glm::vec3 OnFoot(0.0f, 0.2f, 0.0f);
} // namespace

TEST_CASE("A skinned mesh is drawn in its skeleton's pose")
{
	REQUIRE_SKIN_FIXTURE(Fixture);
	const FEntity Root = Fixture.AddPole(Fixture.Bend, 0.0f);
	// Nothing has posed the skeleton yet: it is drawn as it is in its file.
	Fixture.Render();
	CHECK(Fixture.IsWhite(OnStraight));
	CHECK(Fixture.IsWhite(OnFoot));
	CHECK(Fixture.IsBlack(OnBent));

	Fixture.Library.UpdatePoses(Fixture.Scene);
	Fixture.Render();
	CHECK(Fixture.IsWhite(OnStraight));
	CHECK(Fixture.IsBlack(OnBent));

	FAnimationPlayerComponent& Player = Fixture.Scene.GetRegistry().GetComponent<FAnimationPlayerComponent>(Root);
	Player.Position = 1.0f;
	Fixture.Library.UpdatePoses(Fixture.Scene);
	Fixture.Render();
	CHECK(Fixture.IsBlack(OnStraight));
	CHECK(Fixture.IsWhite(OnBent));
	CHECK(Fixture.IsWhite(OnFoot));

	// The pose is in the space of the entity that has it.
	Fixture.Scene.GetRegistry().GetComponent<FTransformComponent>(Root).Position = glm::vec3(-1.0f, 0.0f, 0.0f);
	Fixture.Render();
	CHECK(Fixture.IsWhite(OnBent - glm::vec3(1.0f, 0.0f, 0.0f)));
	CHECK(Fixture.IsBlack(OnBent));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Every entity with a skinned mesh has a pose of its own, however many there are")
{
	REQUIRE_SKIN_FIXTURE(Fixture);
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	Fixture.AddPole(Fixture.Bend, 1.0f);
	const FEntity Other = Fixture.AddPole(InvalidAnimationId, 0.0f);
	Registry.GetComponent<FTransformComponent>(Other).Position = glm::vec3(-1.0f, 0.0f, 0.0f);
	Fixture.Library.UpdatePoses(Fixture.Scene);
	Fixture.Render();
	CHECK(Fixture.IsWhite(OnBent));
	CHECK(Fixture.IsBlack(OnStraight));
	CHECK(Fixture.IsWhite(OnStraight - glm::vec3(1.0f, 0.0f, 0.0f)));

	// More than the first frame's buffers hold: the last one is still drawn right.
	for (int32 Index = 0; Index < 200; ++Index)
	{
		const FEntity Far = Fixture.AddPole(Fixture.Slide, 0.5f);
		Registry.GetComponent<FTransformComponent>(Far).Position = glm::vec3(100.0f, 0.0f, 0.0f);
	}
	const FEntity Last = Fixture.AddPole(Fixture.Slide, 0.5f);
	Registry.GetComponent<FTransformComponent>(Last).Position = glm::vec3(0.8f, 0.0f, 0.0f);
	Fixture.Library.UpdatePoses(Fixture.Scene);
	Fixture.Render();
	CHECK(Fixture.IsWhite(OnBent));
	CHECK(Fixture.IsWhite(OnStraight + glm::vec3(1.8f, 0.0f, 0.0f)));
	CHECK(Fixture.IsBlack(OnStraight + glm::vec3(0.8f, 0.0f, 0.0f)));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("What a skinned mesh follows that its skeleton does not have stays as in the file")
{
	REQUIRE_SKIN_FIXTURE(Fixture);
	std::vector<FSkeletonBone> Bones(1);
	Bones[0].Name = "Base";
	Bones[0].Rest.Position = glm::vec3(-1.0f, 0.0f, 0.0f);
	const FEntity Root = Fixture.AddPole(InvalidAnimationId, 0.0f);
	Fixture.Scene.GetRegistry().GetComponent<FAnimationPlayerComponent>(Root).SkeletonId =
		Fixture.Library.AddSkeleton(FSkeleton(std::move(Bones)));
	Fixture.Library.UpdatePoses(Fixture.Scene);
	Fixture.Render();
	CHECK(Fixture.IsWhite(OnStraight));
	CHECK(Fixture.IsWhite(glm::vec3(-1.0f, 0.05f, 0.0f)));
	CHECK(Fixture.IsBlack(glm::vec3(0.0f, 0.05f, 0.0f)));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("Clicks, outlines and bounds follow a skinned mesh's pose")
{
	REQUIRE_SKIN_FIXTURE(Fixture);
	const FEntity Root = Fixture.AddPole(Fixture.Bend, 1.0f);
	const FEntity Mesh = Fixture.Scene.GetChildren(Root).front();
	const FEntity Listed[] = {Mesh};
	const std::optional<FBounds> Straight = Fixture.Renderer->GetWorldBounds(Fixture.Scene, Listed);
	REQUIRE(Straight.has_value());
	CHECK(Straight->Max.x == doctest::Approx(0.2f));
	CHECK(Straight->Max.y == doctest::Approx(2.0f));
	CHECK(Fixture.Pick(OnStraight) == Mesh);
	CHECK(Fixture.Pick(OnBent).IsNull());

	Fixture.Library.UpdatePoses(Fixture.Scene);
	const std::optional<FBounds> Bent = Fixture.Renderer->GetWorldBounds(Fixture.Scene, Listed);
	REQUIRE(Bent.has_value());
	CHECK(Bent->Max.x == doctest::Approx(1.0f).epsilon(0.001));
	CHECK(Bent->Max.y == doctest::Approx(1.2f).epsilon(0.001));
	CHECK(Bent->Min.y == doctest::Approx(0.0f));
	CHECK(Fixture.Pick(OnStraight).IsNull());
	CHECK(Fixture.Pick(OnBent) == Mesh);

	Fixture.View.Outlined = {Mesh};
	Fixture.View.OutlineColor = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
	Fixture.Render();
	// Just beyond the end of the bent half.
	CHECK(PixelNear(Fixture.At(glm::vec3(1.04f, 1.0f, 0.0f)), 0, 255, 0));
	CHECK(Fixture.IsBlack(glm::vec3(0.0f, 2.04f, 0.0f)));
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A skinned mesh casts the shadow of its pose")
{
	REQUIRE_SKIN_FIXTURE(Fixture);
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	const FEntity Root = Fixture.AddPole(Fixture.Bend, 0.0f);
	const FEntity Floor = Fixture.Scene.CreateEntity("Floor");
	FMeshRendererComponent& Material = Registry.AddComponent<FMeshRendererComponent>(Floor);
	Material.MeshId = Fixture.Renderer->CreateMesh(FMeshPrimitives::CreatePlane(6.0f, 6.0f));
	// Down and away from the camera, so that what is at a height falls that far behind the pole.
	const FEntity Light = Fixture.Scene.CreateEntity("Light");
	Registry.AddComponent<FDirectionalLightComponent>(Light);
	Registry.GetComponent<FTransformComponent>(Light).Rotation =
		glm::angleAxis(glm::radians(-45.0f), glm::vec3(1.0f, 0.0f, 0.0f));
	Fixture.LookFrom(glm::vec3(0.0f, 6.0f, 3.0f));
	const glm::vec3 BehindStraight(0.0f, 0.0f, -1.7f);
	const glm::vec3 BehindBent(0.7f, 0.0f, -1.0f);

	Fixture.Library.UpdatePoses(Fixture.Scene);
	Fixture.Render();
	const int32 Lit = Fixture.At(BehindBent).R;
	CHECK(Lit > 60);
	CHECK(Fixture.At(BehindStraight).R < Lit / 3);

	Registry.GetComponent<FAnimationPlayerComponent>(Root).Position = 1.0f;
	Fixture.Library.UpdatePoses(Fixture.Scene);
	Fixture.Render();
	CHECK(Fixture.At(BehindBent).R < Lit / 3);
	CHECK(Fixture.At(BehindStraight).R > Lit - 10);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A skinned mesh is left out of the image by where its pose is, not by where it is in its file")
{
	REQUIRE_SKIN_FIXTURE(Fixture);
	Fixture.AddPole(Fixture.Bend, 1.0f);
	// So near at the end of the bent pole that the straight one would be beside the image.
	const glm::vec3 Eye(OnBent.x, OnBent.y, 6.0f);
	Fixture.View.CameraToWorld = glm::translate(glm::mat4(1.0f), Eye);
	Fixture.View.Camera.FovYDegrees = 4.0f;
	Fixture.Render();
	CHECK(Fixture.Renderer->GetStats().NumMeshes == 1);
	CHECK(Fixture.Renderer->GetStats().NumVisibleMeshes == 0);
	CHECK(Fixture.IsBlack(OnBent));
	CHECK(Fixture.Pick(OnBent) == NullEntity);

	Fixture.Library.UpdatePoses(Fixture.Scene);
	Fixture.Render();
	CHECK(Fixture.Renderer->GetStats().NumVisibleMeshes == 1);
	CHECK(Fixture.IsWhite(OnBent));
	CHECK(Fixture.Pick(OnBent) != NullEntity);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The normals of a skinned mesh turn with its bones")
{
	REQUIRE_SKIN_FIXTURE(Fixture);
	// Square, facing +X: only its bone turns it to the camera, where the light comes from.
	FMeshData Square;
	for (const glm::vec2& Corner :
		 {glm::vec2(-0.5f, 0.5f), glm::vec2(-0.5f, -0.5f), glm::vec2(0.5f, -0.5f), glm::vec2(0.5f, 0.5f)})
	{
		FVertex& Vertex = Square.Vertices.emplace_back();
		Vertex.Position = glm::vec3(0.0f, Corner.y, -Corner.x);
		Vertex.Normal = glm::vec3(1.0f, 0.0f, 0.0f);
		Square.SkinWeights.emplace_back().Weights[0] = 1.0f;
	}
	Square.Indices = {0, 1, 2, 0, 2, 3};
	Square.ComputeTangents();
	Square.SkinBones = {{"Bone", glm::mat4(1.0f)}};
	REQUIRE(Square.IsSkinned());

	const glm::quat ToCamera = glm::angleAxis(glm::radians(-90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	// The last is as a bone that is hidden by scaling it to nothing in one direction.
	const glm::vec3 Scales[] = {glm::vec3(1.0f), glm::vec3(1.0f, 2.0f, 1.0f), glm::vec3(0.0f, 1.0f, 1.0f)};
	for (const glm::vec3& Scale : Scales)
	{
		CAPTURE(Scale.x);
		CAPTURE(Scale.y);
		std::vector<FSkeletonBone> Bones(1);
		Bones[0].Name = "Bone";
		Bones[0].Rest.Rotation = ToCamera;
		Bones[0].Rest.Scale = Scale;
		Fixture.Scene = FScene();
		FRegistry& Registry = Fixture.Scene.GetRegistry();
		const FEntity Entity = Fixture.Scene.CreateEntity("Square");
		Registry.GetComponent<FTransformComponent>(Entity).Position = glm::vec3(0.0f, 1.0f, 0.0f);
		// The player can be on the mesh's own entity.
		Registry.AddComponent<FAnimationPlayerComponent>(Entity).SkeletonId =
			Fixture.Library.AddSkeleton(FSkeleton(std::move(Bones)));
		FMeshRendererComponent& Material = Registry.AddComponent<FMeshRendererComponent>(Entity);
		Material.MeshId = Fixture.Renderer->CreateMesh(Square);
		Material.BaseColor = glm::vec4(0.5f, 0.5f, 0.5f, 1.0f);
		Material.Roughness = 1.0f;
		Registry.AddComponent<FDirectionalLightComponent>(Fixture.Scene.CreateEntity("Light"));
		const FEntity Straight = Fixture.Scene.CreateEntity("Straight");
		Registry.GetComponent<FTransformComponent>(Straight).Position = glm::vec3(1.5f, 1.0f, 0.0f);
		Registry.AddComponent<FMeshRendererComponent>(Straight, Material).MeshId =
			Fixture.Renderer->CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f, 1.0f, 0.01f)));

		Fixture.Library.UpdatePoses(Fixture.Scene);
		Fixture.Render();
		const FPixel Expected = Fixture.At(glm::vec3(1.5f, 1.0f, 0.0f));
		CHECK(Expected.R > 60);
		CHECK(PixelNear(Fixture.At(glm::vec3(0.0f, 1.0f, 0.0f)), Expected.R, Expected.G, Expected.B, 6));
	}
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
