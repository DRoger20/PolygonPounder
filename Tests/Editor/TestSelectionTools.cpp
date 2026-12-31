#include "../Graphics/GraphicsTestUtils.h"
#include "Core/EngineTypes.h"
#include "Editor/SelectionTools.h"
#include "Gameplay/GameTypes.h"
#include "Graphics/Renderer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <memory>
#include <vector>

// What is done with several selected entities at once. TestEditorSession.cpp has what needs no renderer.

namespace
{
using FEntities = std::vector<FEntity>;

glm::mat4 MakeMatrix(const glm::vec3& Position, const FRotator& Angles = {}, const glm::vec3& Scale = glm::vec3(1.0f))
{
	FTransformComponent Transform;
	Transform.Position = Position;
	Transform.Rotation = Angles.Quaternion();
	Transform.Scale = Scale;
	return Transform.GetLocalMatrix();
}

bool AreNear(const glm::mat4& A, const glm::mat4& B)
{
	for (glm::length_t Column = 0; Column < 4; ++Column)
	{
		if (glm::distance(A[Column], B[Column]) > 1e-4f)
		{
			return false;
		}
	}
	return true;
}

struct FToolsFixture
{
	std::unique_ptr<FRenderDevice> Device;
	std::unique_ptr<FRenderer> Renderer;
	FTypeRegistry Types;
	std::unique_ptr<FEditorSession> Session;
	FMeshId Cube = InvalidMeshId;

	bool Init()
	{
		Device = CreateTestDevice();
		if (!Device)
		{
			return false;
		}
		Renderer = FRenderer::Create(*Device);
		REQUIRE(Renderer != nullptr);
		RegisterEngineTypes(Types);
		Session = std::make_unique<FEditorSession>(Types);
		Cube = Renderer->CreateMesh(FMeshPrimitives::CreateBox(glm::vec3(1.0f)));
		return true;
	}

	FEntity AddCube(const char* Name, const glm::vec3& Position, const glm::vec3& Scale = glm::vec3(1.0f))
	{
		const FEntity Entity = Session->CreateEntity(Name);
		FRegistry& Registry = Session->GetScene().GetRegistry();
		Registry.GetComponent<FTransformComponent>(Entity).Position = Position;
		Registry.GetComponent<FTransformComponent>(Entity).Scale = Scale;
		Registry.AddComponent<FMeshRendererComponent>(Entity).MeshId = Cube;
		Session->MarkModified("Add");
		Session->Commit();
		return Entity;
	}

	glm::vec3 GetPlace(FEntity Entity) const { return glm::vec3(Session->GetScene().GetWorldMatrix(Entity)[3]); }
};

#define REQUIRE_TOOLS_FIXTURE(Name)                                                                                    \
	FToolsFixture Name;                                                                                                \
	if (!Name.Init())                                                                                                  \
	{                                                                                                                  \
		MESSAGE("No Vulkan device available - skipped: " << GetTestDeviceFailure());                                   \
		return;                                                                                                        \
	}
} // namespace

TEST_CASE("What is selected with the entity at the gizmo moves, turns and grows with it")
{
	const glm::mat4 Pivot = MakeMatrix({1.0f, 0.0f, 0.0f}, {0.0f, 45.0f, 0.0f}, glm::vec3(2.0f));
	const glm::mat4 Other = MakeMatrix({3.0f, 1.0f, 0.0f}, {10.0f, 0.0f, 0.0f}, {1.0f, 2.0f, 3.0f});

	// The same way.
	const glm::mat4 Moved = MakeMatrix({1.0f, 5.0f, -2.0f}, {0.0f, 45.0f, 0.0f}, glm::vec3(2.0f));
	CHECK(AreNear(FollowGizmo(EGizmoOperation::Translate, Pivot, Moved, Other),
				  MakeMatrix({3.0f, 6.0f, -2.0f}, {10.0f, 0.0f, 0.0f}, {1.0f, 2.0f, 3.0f})));

	// A quarter to the left around the pivot, which is what was 2 m to its right goes to in front of it.
	const glm::mat4 Turned = MakeMatrix({1.0f, 0.0f, 0.0f}, {0.0f, 135.0f, 0.0f}, glm::vec3(2.0f));
	const glm::mat4 Around = FollowGizmo(EGizmoOperation::Rotate, Pivot, Turned, Other);
	CHECK(glm::distance(glm::vec3(Around[3]), glm::vec3(1.0f, 1.0f, -2.0f)) < 1e-4f);
	CHECK(glm::distance(glm::vec3(Around[0]), glm::vec3(0.0f, 0.0f, -1.0f)) < 1e-4f);
	// As large as it was.
	CHECK(glm::length(glm::vec3(Around[1])) == doctest::Approx(2.0f));
	CHECK(glm::length(glm::vec3(Around[2])) == doctest::Approx(3.0f));

	// Twice as large, and twice as far away; along one axis, only along that.
	const glm::mat4 Straight = MakeMatrix({1.0f, 0.0f, 0.0f}, {}, glm::vec3(2.0f));
	const glm::mat4 Larger = MakeMatrix({1.0f, 0.0f, 0.0f}, {}, glm::vec3(4.0f));
	CHECK(AreNear(FollowGizmo(EGizmoOperation::Scale, Straight, Larger, Other),
				  MakeMatrix({5.0f, 2.0f, 0.0f}, {10.0f, 0.0f, 0.0f}, {2.0f, 4.0f, 6.0f})));
	const glm::mat4 Higher = MakeMatrix({1.0f, 0.0f, 0.0f}, {}, {2.0f, 6.0f, 2.0f});
	CHECK(AreNear(FollowGizmo(EGizmoOperation::Scale, Straight, Higher, Other),
				  MakeMatrix({3.0f, 3.0f, 0.0f}, {10.0f, 0.0f, 0.0f}, {1.0f, 6.0f, 3.0f})));

	// Nothing to tell a rotation or a scale from.
	const glm::mat4 Flat = MakeMatrix({1.0f, 0.0f, 0.0f}, {}, {2.0f, 0.0f, 2.0f});
	CHECK(FollowGizmo(EGizmoOperation::Scale, Flat, Larger, Other) == Other);
	CHECK(FollowGizmo(EGizmoOperation::Rotate, Straight, Flat, Other) == Other);
}

TEST_CASE("The selection falls onto what is below it, a pile as one")
{
	REQUIRE_TOOLS_FIXTURE(Fixture);
	FEditorSession& Session = *Fixture.Session;
	Fixture.AddCube("Floor", {0.0f, -0.5f, 0.0f}, {20.0f, 1.0f, 20.0f});
	const FEntity Table = Fixture.AddCube("Table", {5.0f, 0.5f, 0.0f}, {3.0f, 1.0f, 3.0f});
	const FEntity Lower = Fixture.AddCube("Lower", {0.0f, 3.0f, 0.0f});
	const FEntity Upper = Fixture.AddCube("Upper", {0.0f, 6.0f, 0.0f});
	const FEntity Cup = Fixture.AddCube("Cup", {5.0f, 4.0f, 0.0f}, glm::vec3(0.5f));
	const FEntity Sunken = Fixture.AddCube("Sunken", {-4.0f, 0.2f, 0.0f});
	const FEntity Beside = Fixture.AddCube("Beside", {100.0f, 3.0f, 0.0f});
	const FEntity Light = Session.CreateEntity("Light");
	Session.SetWorldMatrix(Light, glm::translate(glm::mat4(1.0f), glm::vec3(5.0f, 7.0f, 0.0f)));
	Session.Commit();

	Session.SetSelection(FEntities{Upper, Cup, Lower, Sunken, Beside, Light});
	CHECK(SnapSelectionToFloor(Session, *Fixture.Renderer) == 5);
	CHECK(glm::distance(Fixture.GetPlace(Lower), glm::vec3(0.0f, 0.5f, 0.0f)) < 1e-4f);
	CHECK(glm::distance(Fixture.GetPlace(Upper), glm::vec3(0.0f, 1.5f, 0.0f)) < 1e-4f);
	CHECK(glm::distance(Fixture.GetPlace(Cup), glm::vec3(5.0f, 1.25f, 0.0f)) < 1e-4f);
	CHECK(glm::distance(Fixture.GetPlace(Sunken), glm::vec3(-4.0f, 0.5f, 0.0f)) < 1e-4f);
	CHECK(Fixture.GetPlace(Beside).y == 3.0f);
	// On the cup, which came to stand first.
	CHECK(glm::distance(Fixture.GetPlace(Light), glm::vec3(5.0f, 1.5f, 0.0f)) < 1e-4f);
	CHECK(Session.GetUndoDescription() == "Snap to Floor");

	// What stands stays, and is no step; nothing below is told.
	Session.SetSelection(FEntities{Table});
	CHECK(SnapSelectionToFloor(Session, *Fixture.Renderer) == 1);
	CHECK(glm::distance(Fixture.GetPlace(Table), glm::vec3(5.0f, 0.5f, 0.0f)) < 1e-4f);
	Session.SetSelection(FEntities{Beside});
	FScopedLogCapture Capture;
	CHECK(SnapSelectionToFloor(Session, *Fixture.Renderer) == 0);
	CHECK(Capture.Count("There is no mesh below") == 1);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("A group stands below the middle of the meshes in it")
{
	REQUIRE_TOOLS_FIXTURE(Fixture);
	FEditorSession& Session = *Fixture.Session;
	const FEntity A = Fixture.AddCube("A", {0.0f, 1.0f, 0.0f});
	const FEntity B = Fixture.AddCube("B", {4.0f, 3.0f, 2.0f}, {1.0f, 2.0f, 1.0f});
	Session.SetSelection(FEntities{A, B});
	const FEntity Group = GroupSelection(Session, Fixture.Renderer.get());
	CHECK(glm::distance(Fixture.GetPlace(Group), glm::vec3(2.0f, 0.5f, 1.0f)) < 1e-4f);
	CHECK(glm::distance(Fixture.GetPlace(B), glm::vec3(4.0f, 3.0f, 2.0f)) < 1e-4f);
	REQUIRE(Session.Undo());

	// Without a renderer, below the middle of the entities themselves.
	const FEntity Other = GroupSelection(Session, nullptr);
	CHECK(glm::distance(Fixture.GetPlace(Other), glm::vec3(2.0f, 1.0f, 1.0f)) < 1e-4f);
	Session.Select(NullEntity);
	CHECK(GroupSelection(Session, Fixture.Renderer.get()).IsNull());
}

TEST_CASE("A box in the view has the meshes and icons whose middle is in it")
{
	REQUIRE_TOOLS_FIXTURE(Fixture);
	FEditorSession& Session = *Fixture.Session;
	const FEntity Left = Fixture.AddCube("Left", {-2.0f, 0.0f, 0.0f});
	const FEntity Right = Fixture.AddCube("Right", {2.0f, 0.0f, 0.0f});
	// Behind the left one, and behind the camera.
	const FEntity Hidden = Fixture.AddCube("Hidden", {-2.2f, 0.0f, -1.0f}, glm::vec3(0.2f));
	Fixture.AddCube("Behind", {0.0f, 0.0f, 20.0f});
	const FEntity Lamp = Session.CreateEntity("Lamp");

	FRenderView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 10.0f));
	View.Camera.FovYDegrees = 90.0f;
	FViewIcon Icon;
	Icon.Entity = Lamp;
	Icon.Position = glm::vec3(2.0f, 3.0f, 0.0f);
	View.Icons = {Icon};
	// 20 m are 200 pixels, so a metre is 10, and the origin is in the middle.
	const glm::vec2 Image(200.0f);
	const auto Find = [&](const glm::vec2& Min, const glm::vec2& Max)
	{ return FindEntitiesInBox(Session.GetScene(), *Fixture.Renderer, View, Image, Min, Max); };

	CHECK(Find({0.0f, 0.0f}, {100.0f, 200.0f}) == FEntities{Left, Hidden});
	CHECK(Find({100.0f, 0.0f}, {200.0f, 200.0f}) == FEntities{Right, Lamp});
	CHECK(Find({100.0f, 60.0f}, {130.0f, 80.0f}) == FEntities{Lamp});
	CHECK(Find({0.0f, 0.0f}, {200.0f, 200.0f}).size() == 4);
	// Half a metre from the middle of the right one is not enough of it.
	CHECK(Find({100.0f, 90.0f}, {117.0f, 110.0f}).empty());
	CHECK(Fixture.Device->GetErrorCount() == 0);
}
