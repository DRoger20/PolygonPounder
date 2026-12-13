#include "PhysicsFixture.h"

#include "Core/Log.h"

#include <doctest/doctest.h>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/quaternion.hpp>

#include <deque>
#include <limits>
#include <optional>
#include <string>

// Colliders that take their shape from a mesh: ConvexHull and Mesh.

namespace
{
/** Boxes, given by their centres and full sizes, as one mesh whose corners are kept apart face by face. */
FMeshGeometry MakeBoxes(const std::vector<std::pair<glm::vec3, glm::vec3>>& Boxes)
{
	FMeshGeometry Geometry;
	for (const auto& [Center, Size] : Boxes)
	{
		const FMeshData Box = FMeshPrimitives::CreateBox(Size);
		const uint32 First = static_cast<uint32>(Geometry.Positions.size());
		for (const FVertex& Vertex : Box.Vertices)
		{
			Geometry.Positions.push_back(Vertex.Position + Center);
		}
		for (const uint32 Index : Box.Indices)
		{
			Geometry.Indices.push_back(First + Index);
		}
	}
	return Geometry;
}

/** An open trough along Z, 4 m wide: its floor is at 0.2 m, the top of its two walls at 2 m. */
FMeshGeometry MakeTrough()
{
	return MakeBoxes({{glm::vec3(0.0f, 0.1f, 0.0f), glm::vec3(4.0f, 0.2f, 4.0f)},
					  {glm::vec3(-1.9f, 1.0f, 0.0f), glm::vec3(0.2f, 2.0f, 4.0f)},
					  {glm::vec3(1.9f, 1.0f, 0.0f), glm::vec3(0.2f, 2.0f, 4.0f)}});
}

/** A wedge 2 m long and wide, rising from the ground at X = -1 to 1 m at X = 1. */
FMeshGeometry MakeRamp()
{
	FMeshGeometry Geometry;
	Geometry.Positions = {{-1, 0, -1}, {1, 0, -1}, {-1, 0, 1}, {1, 0, 1}, {1, 1, -1}, {1, 1, 1}};
	Geometry.Indices = {0, 2, 5, 0, 5, 4, 0, 1, 3, 0, 3, 2, 1, 4, 5, 1, 5, 3, 0, 4, 1, 2, 3, 5};
	return Geometry;
}

/** A flat, level field of square cells around the origin, two loose triangles each: no two share a corner. */
FMeshGeometry MakeField(int32 NumCells, float CellSize)
{
	FMeshGeometry Geometry;
	const float Start = -0.5f * static_cast<float>(NumCells) * CellSize;
	for (int32 Row = 0; Row < NumCells; ++Row)
	{
		for (int32 Column = 0; Column < NumCells; ++Column)
		{
			const glm::vec3 Corner(
				Start + static_cast<float>(Column) * CellSize, 0.0f, Start + static_cast<float>(Row) * CellSize);
			const glm::vec3 X(CellSize, 0.0f, 0.0f);
			const glm::vec3 Z(0.0f, 0.0f, CellSize);
			for (const glm::vec3& Position : {Corner, Corner + Z, Corner + X + Z, Corner, Corner + X + Z, Corner + X})
			{
				Geometry.Indices.push_back(static_cast<uint32>(Geometry.Positions.size()));
				Geometry.Positions.push_back(Position);
			}
		}
	}
	return Geometry;
}

/** A physics scene with meshes, whose ids are their order. */
struct FMeshFixture : FPhysicsFixture
{
	std::deque<FMeshGeometry> Meshes;
	/** How often the world asked for a mesh. */
	int32 NumRequests = 0;

	explicit FMeshFixture(bool bWithFloor = false)
		: FPhysicsFixture(bWithFloor,
						  0,
						  [this](uint32 MeshId)
						  {
							  ++NumRequests;
							  return MeshId < Meshes.size() ? &Meshes[MeshId] : nullptr;
						  })
	{
	}

	FMeshId AddMesh(FMeshGeometry Geometry)
	{
		Meshes.push_back(std::move(Geometry));
		return static_cast<FMeshId>(Meshes.size() - 1);
	}

	FEntity MakeMeshBody(const char* Name,
						 EColliderShape Shape,
						 FMeshId MeshId,
						 EBodyType Type = EBodyType::Static,
						 const glm::vec3& Position = glm::vec3(0.0f))
	{
		const FEntity Entity = MakeBox(Position, Name);
		Body(Entity).Type = Type;
		Collider(Entity).Shape = Shape;
		Collider(Entity).MeshId = MeshId;
		return Entity;
	}

	FEntity MakeBall(const glm::vec3& Position, float Radius = 0.5f)
	{
		const FEntity Entity = MakeBox(Position, "Ball");
		Collider(Entity).Shape = EColliderShape::Sphere;
		Collider(Entity).HalfExtents.x = Radius;
		return Entity;
	}

	/** The height of what is below a point 10 m up, or nullopt if nothing is. */
	std::optional<float> HeightAt(float X, float Z) const
	{
		FRaycastHit Hit;
		if (!World->Raycast(glm::vec3(X, 10.0f, Z), glm::vec3(0.0f, -1.0f, 0.0f), 20.0f, Hit))
		{
			return std::nullopt;
		}
		return Hit.Position.y;
	}
};

/** Collects warnings and errors while it lives. */
struct FWarningCapture
{
	std::vector<std::string> Messages;

	FWarningCapture()
	{
		FLog::SetSink(
			[this](ELogVerbosity Verbosity, const char*, const std::string& Message)
			{
				if (Verbosity <= ELogVerbosity::Warning)
				{
					Messages.push_back(Message);
				}
			});
	}

	~FWarningCapture() { FLog::SetSink(nullptr); }

	FWarningCapture(const FWarningCapture&) = delete;
	FWarningCapture& operator=(const FWarningCapture&) = delete;

	/** True if all that was logged is one message with this text in it; forgets it. */
	bool TakeOnly(const std::string& Text)
	{
		const bool bOnly = Messages.size() == 1 && Messages[0].find(Text) != std::string::npos;
		Messages.clear();
		return bOnly;
	}
};

constexpr EColliderShape BothShapes[] = {EColliderShape::ConvexHull, EColliderShape::Mesh};
} // namespace

TEST_CASE("A mesh collider has the mesh's hollows, and a convex hull closes them")
{
	FMeshFixture Fixture;
	const FMeshId Trough = Fixture.AddMesh(MakeTrough());
	const FEntity Entity = Fixture.MakeMeshBody("Trough", EColliderShape::Mesh, Trough);
	const FEntity Ball = Fixture.MakeBall(glm::vec3(0.0f, 4.0f, 0.0f));
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.HeightAt(1.9f, 0.0f).value_or(-1.0f) == doctest::Approx(2.0f).epsilon(0.001));
	CHECK(Fixture.HeightAt(1.0f, 0.0f).value_or(-1.0f) == doctest::Approx(0.2f).epsilon(0.001));
	CHECK_FALSE(Fixture.HeightAt(2.5f, 0.0f).has_value());
	CHECK(Fixture.Transform(Ball).Position.y == doctest::Approx(0.7f).epsilon(0.03));

	// Changing the shape is enough to get the other one. The ball starts above it again.
	Fixture.Collider(Entity).Shape = EColliderShape::ConvexHull;
	Fixture.Transform(Ball).Position = glm::vec3(0.0f, 4.0f, 0.0f);
	Fixture.StepSeconds(2.0);
	CHECK(Fixture.HeightAt(1.0f, 0.0f).value_or(-1.0f) == doctest::Approx(2.0f).epsilon(0.001));
	CHECK_FALSE(Fixture.HeightAt(2.5f, 0.0f).has_value());
	CHECK(Fixture.Transform(Ball).Position.y == doctest::Approx(2.5f).epsilon(0.03));
}

TEST_CASE("A dynamic convex hull falls, rests on its side and tips over where it is not supported")
{
	FMeshFixture Fixture(true);
	const FMeshId Post = Fixture.AddMesh(MakeBoxes({{glm::vec3(0.0f), glm::vec3(1.0f, 2.0f, 1.0f)}}));
	// Its origin, which the entity stays at, is not where its weight is.
	const FMeshId Offset = Fixture.AddMesh(MakeBoxes({{glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f, 2.0f, 1.0f)}}));
	const FEntity Centred =
		Fixture.MakeMeshBody("Centred", EColliderShape::ConvexHull, Post, EBodyType::Dynamic, {-3.0f, 1.5f, 0.0f});
	const FEntity Footed =
		Fixture.MakeMeshBody("Footed", EColliderShape::ConvexHull, Offset, EBodyType::Dynamic, {3.0f, 0.5f, 0.0f});
	const FEntity Tilted =
		Fixture.MakeMeshBody("Tilted", EColliderShape::ConvexHull, Post, EBodyType::Dynamic, {0.0f, 2.0f, 6.0f});
	Fixture.Transform(Tilted).Rotation = glm::angleAxis(glm::radians(50.0f), glm::vec3(0.0f, 0.0f, 1.0f));
	Fixture.StepSeconds(4.0);
	CHECK(Fixture.Transform(Centred).Position.y == doctest::Approx(1.0f).epsilon(0.03));
	CHECK(std::abs(Fixture.Transform(Footed).Position.y) < 0.03f);
	CHECK(std::abs(Fixture.Transform(Footed).Position.x - 3.0f) < 0.01f);
	CHECK(Fixture.Transform(Tilted).Position.y == doctest::Approx(0.5f).epsilon(0.05));
}

TEST_CASE("Without a mesh of their own, colliders take the one the entity draws")
{
	FMeshFixture Fixture;
	const FMeshId Low = Fixture.AddMesh(MakeBoxes({{glm::vec3(0.0f), glm::vec3(2.0f, 1.0f, 2.0f)}}));
	const FMeshId High = Fixture.AddMesh(MakeBoxes({{glm::vec3(0.0f), glm::vec3(2.0f, 6.0f, 2.0f)}}));
	for (const EColliderShape Shape : BothShapes)
	{
		const FEntity Entity = Fixture.MakeMeshBody("Block", Shape, InvalidMeshId);
		Fixture.Scene.GetRegistry().AddComponent<FMeshRendererComponent>(Entity).MeshId = Low;
		Fixture.Step();
		CHECK(Fixture.HeightAt(0.5f, 0.5f).value_or(-1.0f) == doctest::Approx(0.5f).epsilon(0.001));

		// Drawing another mesh changes the collider too, until it names one itself.
		Fixture.Scene.GetRegistry().GetComponent<FMeshRendererComponent>(Entity).MeshId = High;
		Fixture.Step();
		CHECK(Fixture.HeightAt(0.5f, 0.5f).value_or(-1.0f) == doctest::Approx(3.0f).epsilon(0.001));
		Fixture.Collider(Entity).MeshId = Low;
		Fixture.Step();
		CHECK(Fixture.HeightAt(0.5f, 0.5f).value_or(-1.0f) == doctest::Approx(0.5f).epsilon(0.001));

		// The other shapes do not care what is drawn.
		Fixture.Collider(Entity).Shape = EColliderShape::Box;
		Fixture.Step();
		CHECK(Fixture.HeightAt(0.4f, 0.4f).value_or(-1.0f) == doctest::Approx(0.5f).epsilon(0.001));
		Fixture.Scene.DestroyEntity(Entity);
	}
}

TEST_CASE("Colliders made from meshes are where the mesh is drawn: moved, turned, scaled and mirrored")
{
	FMeshFixture Fixture;
	const FMeshId Ramp = Fixture.AddMesh(MakeRamp());
	const glm::quat Turn = glm::angleAxis(0.8f, glm::normalize(glm::vec3(0.3f, 1.0f, -0.4f)));
	struct FPlacement
	{
		const char* Name;
		glm::vec3 ParentScale;
		glm::quat ParentRotation;
		glm::vec3 Scale;
		glm::quat Rotation;
	};
	const glm::quat None(1.0f, 0.0f, 0.0f, 0.0f);
	const glm::vec3 One(1.0f);
	const FPlacement Placements[] = {
		{"as it is", One, None, One, None},
		{"scaled and turned", One, None, {2.0f, 1.0f, 0.5f}, Turn},
		{"mirrored on X", One, None, {-1.0f, 1.0f, 1.0f}, None},
		{"mirrored on Y and turned", One, None, {1.0f, -1.5f, 2.0f}, Turn},
		{"mirrored on two axes", One, None, {-1.0f, 1.0f, -2.0f}, Turn},
		{"mirrored on all axes", One, None, {-1.0f, -1.0f, -1.0f}, Turn},
		{"in a mirrored parent", {2.0f, 2.0f, -2.0f}, Turn, One, Turn},
		{"mirrored in a mirrored parent", {-1.0f, 1.0f, 1.0f}, Turn, {1.0f, 0.5f, -1.0f}, Turn},
	};
	for (const EColliderShape Shape : BothShapes)
	{
		for (const FPlacement& Placement : Placements)
		{
			CAPTURE(Placement.Name);
			const FEntity Parent = Fixture.Scene.CreateEntity("Parent");
			Fixture.Transform(Parent).Position = glm::vec3(1.0f, 2.0f, 3.0f);
			Fixture.Transform(Parent).Rotation = Placement.ParentRotation;
			Fixture.Transform(Parent).Scale = Placement.ParentScale;
			const FEntity Entity = Fixture.MakeMeshBody("Ramp", Shape, Ramp);
			REQUIRE(Fixture.Scene.SetParent(Entity, Parent));
			Fixture.Transform(Entity).Position = glm::vec3(0.5f, 0.0f, -1.0f);
			Fixture.Transform(Entity).Rotation = Placement.Rotation;
			Fixture.Transform(Entity).Scale = Placement.Scale;
			Fixture.Step();

			// Rays at points on the slope and on the wall at its high end, from outside.
			const glm::mat4 Matrix = Fixture.Scene.GetWorldMatrix(Entity);
			const std::pair<glm::vec3, glm::vec3> Surface[] = {
				{{0.0f, 0.5f, 0.2f}, {-1.0f, 2.0f, 0.0f}},
				{{0.8f, 0.9f, -0.7f}, {-1.0f, 2.0f, 0.0f}},
				{{1.0f, 0.5f, 0.5f}, {1.0f, 0.0f, 0.0f}},
			};
			for (const auto& [Point, Normal] : Surface)
			{
				const glm::vec3 WorldPoint(Matrix * glm::vec4(Point, 1.0f));
				const glm::vec3 WorldNormal = glm::normalize(glm::inverseTranspose(glm::mat3(Matrix)) * Normal);
				FRaycastHit Hit;
				REQUIRE(Fixture.World->Raycast(WorldPoint + WorldNormal, -WorldNormal, 5.0f, Hit));
				CHECK(Hit.Entity == Entity);
				CHECK(glm::length(Hit.Position - WorldPoint) < 0.01f);
				CHECK(glm::dot(Hit.Normal, WorldNormal) > 0.999f);
			}
			Fixture.Scene.DestroyEntity(Parent);
		}
	}
}

TEST_CASE("Mirrored bodies keep their rotation and scale while they move")
{
	FMeshFixture Fixture;
	const FMeshId Ramp = Fixture.AddMesh(MakeRamp());
	const glm::quat Turn = glm::angleAxis(0.8f, glm::normalize(glm::vec3(0.3f, 1.0f, -0.4f)));
	for (const EColliderShape Shape : {EColliderShape::Box, EColliderShape::ConvexHull})
	{
		for (const glm::vec3& ParentScale : {glm::vec3(1.0f), glm::vec3(1.0f, -1.0f, 1.0f)})
		{
			const FEntity Parent = Fixture.Scene.CreateEntity("Parent");
			Fixture.Transform(Parent).Rotation = Turn;
			Fixture.Transform(Parent).Scale = ParentScale;
			const FEntity Entity = Fixture.MakeMeshBody("Ramp", Shape, Ramp, EBodyType::Dynamic);
			REQUIRE(Fixture.Scene.SetParent(Entity, Parent));
			const glm::vec3 Scale(1.0f, 2.0f, -1.0f);
			Fixture.Transform(Entity).Rotation = Turn;
			Fixture.Transform(Entity).Scale = Scale;
			Fixture.Body(Entity).GravityScale = 0.0f;
			Fixture.Body(Entity).LinearVelocity = glm::vec3(1.0f, 0.0f, 0.0f);
			Fixture.StepSeconds(1.0);
			CHECK(Fixture.Scene.GetWorldMatrix(Entity)[3].x == doctest::Approx(1.0f).epsilon(0.01));
			CHECK(std::abs(glm::dot(Fixture.Transform(Entity).Rotation, Turn)) > 0.9999f);
			CHECK(Fixture.Transform(Entity).Scale == Scale);
			Fixture.Scene.DestroyEntity(Parent);
		}
	}
}

TEST_CASE("Mesh colliders are solid from the front only, and hollow")
{
	FMeshFixture Fixture;
	const FMeshId Block = Fixture.AddMesh(MakeBoxes({{glm::vec3(0.0f), glm::vec3(4.0f)}}));
	const FEntity Entity = Fixture.MakeMeshBody("Block", EColliderShape::Mesh, Block);
	Fixture.Step();

	const glm::vec3 Inside(0.5f, 0.0f, 0.5f);
	const glm::vec3 Up(0.0f, 1.0f, 0.0f);
	FRaycastHit Hit;
	CHECK_FALSE(Fixture.World->Raycast(Inside, Up, 10.0f, Hit));
	REQUIRE(Fixture.World->Raycast(Inside - Up * 5.0f, Up, 10.0f, Hit));
	CHECK(Hit.Position.y == doctest::Approx(-2.0f).epsilon(0.001));
	CHECK(Fixture.World->OverlapSphere(Inside, 0.5f).empty());
	CHECK(Fixture.World->OverlapSphere(glm::vec3(0.5f, 2.2f, 0.5f), 0.5f) == std::vector<FEntity>{Entity});
	// Something that starts inside falls out of it.
	const FEntity Ball = Fixture.MakeBall(Inside);
	Fixture.StepSeconds(1.5);
	CHECK(Fixture.Transform(Ball).Position.y < -3.0f);

	// A convex hull is solid all through.
	Fixture.Collider(Entity).Shape = EColliderShape::ConvexHull;
	Fixture.Step();
	CHECK(Fixture.World->Raycast(Inside, Up, 10.0f, Hit));
	CHECK(Fixture.World->OverlapSphere(Inside, 0.5f) == std::vector<FEntity>{Entity});
}

TEST_CASE("A dynamic body with a mesh collider uses the convex hull, with a warning")
{
	FMeshFixture Fixture(true);
	const FMeshId Trough = Fixture.AddMesh(MakeTrough());
	const FEntity Entity =
		Fixture.MakeMeshBody("Skip", EColliderShape::Mesh, Trough, EBodyType::Dynamic, glm::vec3(0.0f, 0.5f, 0.0f));
	{
		FWarningCapture Capture;
		Fixture.StepSeconds(1.5);
		CHECK(Capture.TakeOnly("'Skip' is dynamic"));
	}
	CHECK(std::abs(Fixture.Transform(Entity).Position.y) < 0.03f);
	CHECK(Fixture.HeightAt(0.0f, 0.0f).value_or(-1.0f) == doctest::Approx(2.0f).epsilon(0.02));

	// Made static, it has its hollow.
	Fixture.Body(Entity).Type = EBodyType::Static;
	Fixture.Step();
	CHECK(Fixture.HeightAt(0.0f, 0.0f).value_or(-1.0f) == doctest::Approx(0.2f).epsilon(0.1));
}

TEST_CASE("A kinematic body with a mesh collider carries what lies in it")
{
	FMeshFixture Fixture;
	const FEntity Lift =
		Fixture.MakeMeshBody("Lift", EColliderShape::Mesh, Fixture.AddMesh(MakeTrough()), EBodyType::Kinematic);
	const FEntity Ball = Fixture.MakeBall(glm::vec3(0.0f, 0.75f, 0.0f));
	Fixture.StepSeconds(0.5);
	for (int32 Index = 0; Index < 120; ++Index)
	{
		Fixture.Transform(Lift).Position.y += static_cast<float>(FixedStep);
		Fixture.Step();
	}
	CHECK(Fixture.Transform(Lift).Position.y == doctest::Approx(2.0f).epsilon(0.001));
	CHECK(Fixture.Transform(Ball).Position.y == doctest::Approx(2.7f).epsilon(0.03));
}

TEST_CASE("A body slides over a mesh as over one surface, touching it once")
{
	FMeshFixture Fixture;
	const FEntity Field = Fixture.MakeMeshBody("Field", EColliderShape::Mesh, Fixture.AddMesh(MakeField(40, 0.5f)));
	const FEntity Box = Fixture.MakeBox(glm::vec3(-8.0f, 0.5f, 0.1f));
	Fixture.Collider(Field).Friction = 0.0f;
	Fixture.Collider(Box).Friction = 0.0f;
	Fixture.Body(Box).LinearVelocity = glm::vec3(5.0f, 0.0f, 0.0f);

	std::vector<FCollisionEvent> Events;
	const auto Run = [&](int32 NumSteps)
	{
		for (int32 Index = 0; Index < NumSteps; ++Index)
		{
			Fixture.Step();
			const std::vector<FCollisionEvent>& New = Fixture.World->GetCollisionEvents();
			Events.insert(Events.end(), New.begin(), New.end());
		}
	};
	Run(180);
	// Dozens of triangles later it has not caught on any: as fast as ever, upright and on its course.
	CHECK(Fixture.Transform(Box).Position.x == doctest::Approx(7.0f).epsilon(0.02));
	CHECK(Fixture.Transform(Box).Position.y == doctest::Approx(0.5f).epsilon(0.03));
	CHECK(Fixture.Transform(Box).Position.z == doctest::Approx(0.1f).epsilon(0.05));
	CHECK(std::abs(Fixture.Transform(Box).Rotation.w) > 0.9999f);
	REQUIRE(Events.size() == 1);
	CHECK(HasEvent(Events, ECollisionEventType::Begin, Field, Box));

	// Leaving it is one event as well.
	Events.clear();
	Fixture.Transform(Box).Position.y = 5.0f;
	Run(5);
	REQUIRE(Events.size() == 1);
	CHECK(HasEvent(Events, ECollisionEventType::End, Field, Box));
}

TEST_CASE("Small and thin bodies do not pass through surfaces, however fast they are")
{
	FMeshFixture Fixture;
	const FEntity Field = Fixture.MakeMeshBody("Field", EColliderShape::Mesh, Fixture.AddMesh(MakeField(10, 1.0f)));
	// The same goes for a thin box.
	const FEntity Sheet = Fixture.MakeStaticBox("Sheet", glm::vec3(20.0f, 0.0f, 0.0f), glm::vec3(5.0f, 0.01f, 5.0f));
	for (const FEntity Floor : {Field, Sheet})
	{
		const glm::vec3 Center = Fixture.Transform(Floor).Position;
		const FEntity Ball = Fixture.MakeBall(Center + glm::vec3(-2.0f, 10.0f, 0.3f), 0.05f);
		const FEntity Tile = Fixture.MakeBox(Center + glm::vec3(2.0f, 10.0f, 0.3f), "Tile");
		Fixture.Collider(Tile).HalfExtents = glm::vec3(0.2f, 0.005f, 0.2f);
		for (const FEntity Entity : {Ball, Tile})
		{
			Fixture.Body(Entity).LinearVelocity.y = -80.0f;
		}
		Fixture.StepSeconds(2.0);
		CHECK(std::abs(Fixture.Transform(Ball).Position.y - Center.y) < 0.1f);
		CHECK(std::abs(Fixture.Transform(Tile).Position.y - Center.y) < 0.05f);
	}
}

TEST_CASE("Leaving a trigger is a trigger event, also when the trigger is destroyed")
{
	FMeshFixture Fixture;
	const FEntity Zone = Fixture.MakeMeshBody(
		"Zone", EColliderShape::ConvexHull, Fixture.AddMesh(MakeBoxes({{glm::vec3(0.0f), glm::vec3(4.0f)}})));
	Fixture.Collider(Zone).bIsTrigger = true;
	const FEntity Ball = Fixture.MakeBall(glm::vec3(0.0f));
	Fixture.Body(Ball).GravityScale = 0.0f;
	Fixture.Step();
	REQUIRE(Fixture.World->GetCollisionEvents().size() == 1);
	CHECK(Fixture.World->GetCollisionEvents()[0].bTrigger);

	Fixture.Scene.DestroyEntity(Zone);
	Fixture.Step();
	REQUIRE(Fixture.World->GetCollisionEvents().size() == 1);
	CHECK(HasEvent(Fixture.World->GetCollisionEvents(), ECollisionEventType::End, Zone, Ball));
	CHECK(Fixture.World->GetCollisionEvents()[0].bTrigger);
}

TEST_CASE("Colliders share the shape of their mesh, whatever their size")
{
	FMeshFixture Fixture;
	const FMeshId Ramp = Fixture.AddMesh(MakeRamp());
	for (int32 Index = 0; Index < 20; ++Index)
	{
		const float X = static_cast<float>(Index) * 10.0f;
		const FEntity Entity =
			Fixture.MakeMeshBody("Ramp", EColliderShape::ConvexHull, Ramp, EBodyType::Static, glm::vec3(X, 0.0f, 0.0f));
		Fixture.Transform(Entity).Scale = glm::vec3(1.0f + static_cast<float>(Index) * 0.1f);
	}
	Fixture.Step();
	CHECK(Fixture.World->GetNumBodies() == 20);
	CHECK(Fixture.NumRequests == 1);
	CHECK(Fixture.HeightAt(0.0f, 0.0f).value_or(-1.0f) == doctest::Approx(0.5f).epsilon(0.001));
	CHECK(Fixture.HeightAt(100.0f, 0.0f).value_or(-1.0f) == doctest::Approx(1.0f).epsilon(0.001));
}

TEST_CASE("A collider without a usable mesh gets no body and says why once, until it changes")
{
	FMeshFixture Fixture;
	const float NotANumber = std::numeric_limits<float>::quiet_NaN();
	const FMeshId Ramp = Fixture.AddMesh(MakeRamp());
	const FMeshId Empty = Fixture.AddMesh(FMeshGeometry{});
	const FMeshId OutOfRange = Fixture.AddMesh(FMeshGeometry{{glm::vec3(0.0f), glm::vec3(1.0f)}, {0, 1, 2}});
	const FMeshId Incomplete = Fixture.AddMesh(FMeshGeometry{MakeRamp().Positions, {0, 1, 2, 3}});
	const FMeshId NotFinite = Fixture.AddMesh(
		FMeshGeometry{{glm::vec3(0.0f), glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(NotANumber)}, {0, 1, 2}});
	const FMeshId Point = Fixture.AddMesh(FMeshGeometry{std::vector<glm::vec3>(3, glm::vec3(1.0f)), {0, 1, 2}});

	for (const EColliderShape Shape : BothShapes)
	{
		const FEntity Entity = Fixture.MakeMeshBody("Rock", Shape, InvalidMeshId);
		const auto FailsWith = [&](FMeshId MeshId, const std::string& Reason)
		{
			Fixture.Collider(Entity).MeshId = MeshId;
			FWarningCapture Capture;
			Fixture.Step(5);
			CHECK_FALSE(Fixture.World->HasBody(Entity));
			CAPTURE(Reason);
			CHECK(Capture.TakeOnly("'Rock' has no physics body: " + Reason));
		};
		FailsWith(InvalidMeshId, "its collider needs a mesh");
		FailsWith(1000, "its collider's mesh is not available");
		FailsWith(Empty, "its mesh has no valid triangles");
		FailsWith(OutOfRange, "its mesh has no valid triangles");
		FailsWith(Incomplete, "its mesh has no valid triangles");
		FailsWith(NotFinite, "its mesh has corners at positions that are not finite");
		FailsWith(Point, "");

		// With a good one it works, and losing it again takes the body away.
		Fixture.Collider(Entity).MeshId = Ramp;
		Fixture.Step();
		CHECK(Fixture.World->HasBody(Entity));
		FailsWith(InvalidMeshId, "its collider needs a mesh");
		Fixture.Scene.DestroyEntity(Entity);
		Fixture.Step();
	}

	// A world that was given no meshes.
	FPhysicsFixture Plain(false);
	const FEntity Box = Plain.MakeBox(glm::vec3(0.0f));
	Plain.Collider(Box).Shape = EColliderShape::ConvexHull;
	Plain.Collider(Box).MeshId = 0;
	FWarningCapture Capture;
	Plain.Step(5);
	CHECK_FALSE(Plain.World->HasBody(Box));
	CHECK(Capture.TakeOnly("its collider's mesh is not available"));
}

TEST_CASE("Flat meshes and flattened entities collide too")
{
	FMeshFixture Fixture;
	const FMeshData Plane = FMeshPrimitives::CreatePlane(2.0f, 2.0f);
	FMeshGeometry Geometry;
	Geometry.Indices = Plane.Indices;
	for (const FVertex& Vertex : Plane.Vertices)
	{
		Geometry.Positions.push_back(Vertex.Position);
	}
	const FMeshId PlaneMesh = Fixture.AddMesh(std::move(Geometry));
	const FMeshId Ramp = Fixture.AddMesh(MakeRamp());

	// The floor is a plane, 20 m wide, and a sheet that falls on it stays there.
	const FEntity Floor = Fixture.MakeMeshBody("Floor", EColliderShape::Mesh, PlaneMesh);
	Fixture.Transform(Floor).Scale = glm::vec3(10.0f, 1.0f, 10.0f);
	const FEntity Sheet = Fixture.MakeMeshBody(
		"Sheet", EColliderShape::ConvexHull, PlaneMesh, EBodyType::Dynamic, glm::vec3(0.0f, 1.0f, 0.0f));
	// A flat mesh on edge has a thickness too, whichever way it faces.
	const FEntity Wall = Fixture.MakeMeshBody(
		"Wall", EColliderShape::ConvexHull, PlaneMesh, EBodyType::Static, glm::vec3(0.0f, 5.0f, 5.0f));
	Fixture.Transform(Wall).Rotation = glm::angleAxis(glm::half_pi<float>(), glm::vec3(1.0f, 0.0f, 0.0f));
	// Scaled to nothing on one axis, and on all of them.
	const FEntity Flat =
		Fixture.MakeMeshBody("Flat", EColliderShape::ConvexHull, Ramp, EBodyType::Dynamic, glm::vec3(5.0f, 1.0f, 0.0f));
	Fixture.Transform(Flat).Scale = glm::vec3(1.0f, 0.0f, 1.0f);
	for (const EColliderShape Shape : BothShapes)
	{
		const FEntity Nothing = Fixture.MakeMeshBody("Nothing", Shape, Ramp, EBodyType::Static, {-5.0f, 3.0f, 0.0f});
		Fixture.Transform(Nothing).Scale = glm::vec3(0.0f);
	}
	Fixture.StepSeconds(3.0);
	CHECK(Fixture.World->GetNumBodies() == 6);
	FRaycastHit Hit;
	for (const float Side : {-1.0f, 1.0f})
	{
		const glm::vec3 Away(0.0f, 0.0f, Side);
		REQUIRE(Fixture.World->Raycast(glm::vec3(0.2f, 5.0f, 5.0f) + Away, -Away, 2.0f, Hit));
		CHECK(Hit.Entity == Wall);
		CHECK(Hit.Distance == doctest::Approx(0.995f).epsilon(0.001));
	}
	CHECK(std::abs(Fixture.Transform(Sheet).Position.y) < 0.05f);
	CHECK(std::abs(Fixture.Transform(Flat).Position.y) < 0.05f);
}
