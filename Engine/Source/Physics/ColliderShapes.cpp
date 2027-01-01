#include "Physics/ColliderShapes.h"

#include "Core/Assert.h"
#include "Core/Log.h"
#include "Core/Scene.h"
#include "Physics/ColliderSurfaces.h"
#include "Physics/JoltConversions.h"

#include <Jolt/Core/Factory.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <iterator>
#include <memory>
#include <mutex>

namespace
{
// ---- Jolt's globals ----

std::mutex GJoltMutex;
int32 GJoltRefCount = 0;

void JoltTrace(const char* Format, ...)
{
	char Buffer[1024];
	va_list Args;
	va_start(Args, Format);
	std::vsnprintf(Buffer, sizeof(Buffer), Format, Args);
	va_end(Args);
	PP_LOG(Physics, Log, "Jolt: %s", Buffer);
}

#ifdef JPH_ENABLE_ASSERTS
bool JoltAssertFailed(const char* Expression, const char* Message, const char* File, JPH::uint Line)
{
	ReportAssertFailure(Expression, File, static_cast<int32>(Line), Message);
}
#endif

// ---- Shapes from meshes ----

/** Why a mesh is no good for collision, or nullptr if it is. Model files may hold anything. */
const char* FindGeometryProblem(const FMeshGeometry& Geometry)
{
	if (Geometry.Indices.empty() || Geometry.Indices.size() % 3 != 0 ||
		std::any_of(Geometry.Indices.begin(),
					Geometry.Indices.end(),
					[&](uint32 Index) { return Index >= Geometry.Positions.size(); }))
	{
		return "its mesh has no valid triangles";
	}
	if (std::any_of(Geometry.Positions.begin(),
					Geometry.Positions.end(),
					[](const glm::vec3& Position)
					{ return glm::any(glm::isnan(Position)) || glm::any(glm::isinf(Position)); }))
	{
		return "its mesh has corners at positions that are not finite";
	}
	return nullptr;
}

/** The least half size of a shape along any axis, in metres: thinner bodies do not collide reliably. */
constexpr float MinHalfSize = 0.005f;

JPH::ShapeSettings::ShapeResult MakeConvexHull(const FMeshGeometry& Geometry)
{
	JPH::Array<JPH::Vec3> Points;
	Points.reserve(Geometry.Positions.size());
	glm::vec3 Min(Geometry.Positions.front());
	glm::vec3 Max(Min);
	for (const glm::vec3& Position : Geometry.Positions)
	{
		Points.push_back(ToJolt(Position));
		Min = glm::min(Min, Position);
		Max = glm::max(Max, Position);
	}
	const glm::vec3 Size = Max - Min;
	const float LargestSize = std::max({Size.x, Size.y, Size.z});
	const auto Wrap = [LargestSize](const JPH::Array<JPH::Vec3>& Corners)
	{
		JPH::ConvexHullShapeSettings Settings(Corners);
		// How far corners may stick out of the hull: a millimetre, less for small things such as dice.
		Settings.mHullTolerance = std::min(Settings.mHullTolerance, 1e-3f * LargestSize);
		return Settings.Create();
	};
	const JPH::ShapeSettings::ShapeResult Result = Wrap(Points);
	if (Result.HasError())
	{
		return Result;
	}

	// The hull of a flat mesh, such as a plane, has no inside, which a solid body needs. It gets a little thickness.
	const JPH::ConvexHullShape* Hull = static_cast<const JPH::ConvexHullShape*>(Result.Get().GetPtr());
	if (Hull->GetInnerRadius() > 1e-4f * LargestSize)
	{
		return Result;
	}
	// The big faces of something thin are the ones nearest its middle.
	const JPH::Array<JPH::Plane>& Planes = Hull->GetPlanes();
	const JPH::Plane& Face =
		*std::max_element(Planes.begin(),
						  Planes.end(),
						  [](const JPH::Plane& A, const JPH::Plane& B) { return A.GetConstant() < B.GetConstant(); });
	const JPH::Vec3 Thickness = Face.GetNormal() * std::min(MinHalfSize, 0.01f * LargestSize);
	JPH::Array<JPH::Vec3> BothSides;
	BothSides.reserve(Points.size() * 2);
	for (const JPH::Vec3& Point : Points)
	{
		BothSides.push_back(Point - Thickness);
		BothSides.push_back(Point + Thickness);
	}
	return Wrap(BothSides);
}

JPH::ShapeSettings::ShapeResult MakeTriangleMesh(const FMeshGeometry& Geometry)
{
	// Given loose triangles, Jolt joins their corners. The mesh repeats corners where normals or texture coordinates
	// differ, and bodies that slide over it would catch on edges whose triangles do not know of each other.
	JPH::TriangleList Triangles;
	Triangles.reserve(Geometry.Indices.size() / 3);
	for (size_t Index = 0; Index < Geometry.Indices.size(); Index += 3)
	{
		Triangles.push_back(JPH::Triangle(ToJolt(Geometry.Positions[Geometry.Indices[Index]]),
										  ToJolt(Geometry.Positions[Geometry.Indices[Index + 1]]),
										  ToJolt(Geometry.Positions[Geometry.Indices[Index + 2]])));
	}
	return JPH::MeshShapeSettings(Triangles).Create();
}
} // namespace

FJoltLease::FJoltLease()
{
	std::lock_guard<std::mutex> Lock(GJoltMutex);
	if (GJoltRefCount++ == 0)
	{
		JPH::RegisterDefaultAllocator();
		JPH::Trace = JoltTrace;
#ifdef JPH_ENABLE_ASSERTS
		JPH::AssertFailed = JoltAssertFailed;
#endif
		JPH::Factory::sInstance = new JPH::Factory();
		JPH::RegisterTypes();
	}
}

FJoltLease::~FJoltLease()
{
	std::lock_guard<std::mutex> Lock(GJoltMutex);
	if (--GJoltRefCount == 0)
	{
		JPH::UnregisterTypes();
		delete JPH::Factory::sInstance;
		JPH::Factory::sInstance = nullptr;
	}
}

void DecomposeMatrix(const glm::mat4& M,
					 const glm::vec3& EntityScale,
					 glm::vec3& OutPosition,
					 glm::quat& OutRotation,
					 glm::vec3& OutScale)
{
	OutPosition = glm::vec3(M[3]);
	glm::mat3 Axes(M);
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const float Length = glm::length(Axes[Axis]);
		OutScale[Axis] = EntityScale[Axis] < 0.0f ? -Length : Length;
	}
	if ((glm::determinant(Axes) < 0.0f) != (OutScale.x * OutScale.y * OutScale.z < 0.0f))
	{
		OutScale.x = -OutScale.x;
	}
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const float Length = std::max(std::abs(OutScale[Axis]), 1e-6f);
		Axes[Axis] /= OutScale[Axis] < 0.0f ? -Length : Length;
	}
	OutRotation = glm::normalize(glm::quat_cast(Axes));
}

FColliderSettings FColliderShapes::Read(const FRegistry& Registry, FEntity Entity) const
{
	FColliderSettings Collider{Registry.GetComponent<FColliderComponent>(Entity), nullptr};
	if (const FLandscapeId Landscape = GetColliderLandscape(Registry, Entity); Landscape != InvalidLandscapeId)
	{
		Collider.Landscape = Landscapes ? Landscapes(Landscape) : nullptr;
	}
	if (Collider.Shape != EColliderShape::ConvexHull && Collider.Shape != EColliderShape::Mesh)
	{
		Collider.MeshId = InvalidMeshId;
	}
	else if (Collider.MeshId == InvalidMeshId)
	{
		const FMeshRendererComponent* MeshRenderer = Registry.FindComponent<FMeshRendererComponent>(Entity);
		Collider.MeshId = MeshRenderer != nullptr ? MeshRenderer->MeshId : InvalidMeshId;
	}
	return Collider;
}

JPH::ShapeRefC
FColliderShapes::GetMeshShape(EColliderShape Kind, uint32 MeshId, const glm::vec3& Scale, std::string& OutError)
{
	if (MeshId == InvalidMeshId)
	{
		OutError = "its collider needs a mesh, and neither the Collider nor a MeshRenderer names one";
		return nullptr;
	}
	const glm::bvec3 Mirrored = glm::lessThan(Scale, glm::vec3(0.0f));
	const uint32 MirroredAxes = (Mirrored.x ? 1u : 0u) | (Mirrored.y ? 2u : 0u) | (Mirrored.z ? 4u : 0u);
	const std::tuple<EColliderShape, uint32, uint32> Key(Kind, MeshId, MirroredAxes);
	if (const auto Found = MeshShapes.find(Key); Found != MeshShapes.end())
	{
		return Found->second;
	}
	const FMeshGeometry* Geometry = Meshes ? Meshes(MeshId) : nullptr;
	if (Geometry == nullptr)
	{
		OutError = "its collider's mesh is not available";
		return nullptr;
	}
	if (const char* Problem = FindGeometryProblem(*Geometry))
	{
		OutError = Problem;
		return nullptr;
	}
	// Jolt could mirror the shape with a negative scale, but then reports a negative inner radius for it, which is
	// wrong for bodies that are swept.
	FMeshGeometry MirroredGeometry;
	if (MirroredAxes != 0)
	{
		MirroredGeometry = *Geometry;
		for (glm::vec3& Position : MirroredGeometry.Positions)
		{
			Position *= glm::mix(glm::vec3(1.0f), glm::vec3(-1.0f), Mirrored);
		}
		if (Mirrored.x != (Mirrored.y != Mirrored.z))
		{
			// An odd number of mirrored axes turns triangles inside out.
			for (size_t Index = 0; Index < MirroredGeometry.Indices.size(); Index += 3)
			{
				std::swap(MirroredGeometry.Indices[Index + 1], MirroredGeometry.Indices[Index + 2]);
			}
		}
		Geometry = &MirroredGeometry;
	}
	const JPH::ShapeSettings::ShapeResult Result =
		Kind == EColliderShape::ConvexHull ? MakeConvexHull(*Geometry) : MakeTriangleMesh(*Geometry);
	if (Result.HasError())
	{
		OutError = Result.GetError().c_str();
		return nullptr;
	}
	return MeshShapes.emplace(Key, Result.Get()).first->second;
}

JPH::ShapeRefC FColliderShapes::GetLandscapeShape(const std::shared_ptr<const FLandscape>& Landscape,
												  const glm::vec3& Scale,
												  std::string& OutError)
{
	if (glm::any(glm::lessThan(Scale, glm::vec3(0.0f))))
	{
		OutError = "its landscape is mirrored, which ground that collides cannot be";
		return nullptr;
	}
	if (const auto Found = LandscapeShapes.find(Landscape); Found != LandscapeShapes.end())
	{
		return Found->second;
	}
	// Those of landscapes that are no more, or are another one since they were changed.
	std::erase_if(LandscapeShapes, [](const auto& Entry) { return Entry.second->GetRefCount() == 1; });

	// As many samples along both sides. Where there is no ground, nothing collides.
	const glm::ivec2 Count = Landscape->GetNumSamples();
	const int32 Side = std::max(Count.x, Count.y);
	const glm::vec2 First = Landscape->GetPlace(0, 0);
	const float Spacing = Landscape->GetSize().Spacing;
	const FLandscapePatch Ground = Landscape->Read(glm::ivec2(0), Count);
	JPH::HeightFieldShapeSettings Settings;
	Settings.mOffset = JPH::Vec3(First.x, 0.0f, First.y);
	Settings.mScale = JPH::Vec3(Spacing, 1.0f, Spacing);
	Settings.mSampleCount = static_cast<uint32>(Side);
	Settings.mHeightSamples.resize(static_cast<size_t>(Side) * static_cast<size_t>(Side),
								   JPH::HeightFieldShapeConstants::cNoCollisionValue);
	for (int32 Z = 0; Z < Count.y; ++Z)
	{
		const auto Row = Ground.Heights.begin() + static_cast<std::ptrdiff_t>(Z) * Count.x;
		std::copy(Row, Row + Count.x, Settings.mHeightSamples.begin() + static_cast<size_t>(Z) * Side);
	}
	const JPH::ShapeSettings::ShapeResult Result = Settings.Create();
	if (Result.HasError())
	{
		OutError = Result.GetError().c_str();
		return nullptr;
	}
	return LandscapeShapes.emplace(Landscape, Result.Get()).first->second;
}

JPH::ShapeRefC FColliderShapes::Create(const FColliderSettings& Collider, const glm::vec3& Scale, std::string& OutError)
{
	const glm::vec3 AbsScale = glm::abs(Scale);
	JPH::ShapeRefC Shape;

	switch (Collider.Shape)
	{
		case EColliderShape::Box:
		{
			const glm::vec3 Half = glm::max(glm::abs(Collider.HalfExtents) * AbsScale, glm::vec3(MinHalfSize));
			const float MinHalf = std::min({Half.x, Half.y, Half.z});
			const float Convex = std::min(JPH::cDefaultConvexRadius, MinHalf * 0.5f);
			Shape = JPH::BoxShapeSettings(ToJolt(Half), Convex).Create().Get();
			break;
		}
		case EColliderShape::Sphere:
		{
			const float Radius = std::max(
				std::abs(Collider.HalfExtents.x) * std::max({AbsScale.x, AbsScale.y, AbsScale.z}), MinHalfSize);
			Shape = JPH::SphereShapeSettings(Radius).Create().Get();
			break;
		}
		case EColliderShape::Capsule:
		{
			const float Radius =
				std::max(std::abs(Collider.HalfExtents.x) * std::max(AbsScale.x, AbsScale.z), MinHalfSize);
			const float HalfHeight = std::max(std::abs(Collider.HalfExtents.y) * AbsScale.y, MinHalfSize);
			Shape = JPH::CapsuleShapeSettings(HalfHeight, Radius).Create().Get();
			break;
		}
		case EColliderShape::ConvexHull:
		case EColliderShape::Mesh:
		{
			Shape = Collider.Landscape != nullptr && Collider.Shape == EColliderShape::Mesh
						? GetLandscapeShape(Collider.Landscape, Scale, OutError)
						: GetMeshShape(Collider.Shape, Collider.MeshId, Scale, OutError);
			if (Shape != nullptr && AbsScale != glm::vec3(1.0f))
			{
				// The scale goes around the shape, so copies of all sizes share it. It cannot be 0.
				Shape = JPH::ScaledShapeSettings(Shape, ToJolt(glm::max(AbsScale, glm::vec3(1e-3f)))).Create().Get();
			}
			break;
		}
	}

	if (Shape != nullptr && Collider.Offset != glm::vec3(0.0f))
	{
		Shape = JPH::RotatedTranslatedShapeSettings(ToJolt(Collider.Offset * Scale), JPH::Quat::sIdentity(), Shape)
					.Create()
					.Get();
	}
	return Shape;
}

FColliderSurfaceSource MakeColliderSurfaceSource(FMeshGeometrySource Meshes)
{
	struct FState
	{
		explicit FState(FMeshGeometrySource InMeshes) : Shapes(std::move(InMeshes), {}) {}

		const FJoltLease Jolt;
		FColliderShapes Shapes;
	};
	return [State =
				std::make_shared<FState>(std::move(Meshes))](const FScene& Scene, FEntity Entity, FColliderSurface& Out)
	{
		Out.Corners.clear();
		const FRegistry& Registry = Scene.GetRegistry();
		const FColliderSettings Collider = State->Shapes.Read(Registry, Entity);
		Out.bConvex = Collider.Shape != EColliderShape::Mesh;
		glm::vec3 Position;
		glm::quat Rotation;
		glm::vec3 Scale;
		DecomposeMatrix(Scene.GetWorldMatrix(Entity),
						Registry.GetComponent<FTransformComponent>(Entity).Scale,
						Position,
						Rotation,
						Scale);
		std::string Error;
		const JPH::ShapeRefC Shape = State->Shapes.Create(Collider, Scale, Error);
		if (Shape == nullptr)
		{
			return false;
		}
		// A shape that is scaled or moved has none itself, but the one inside it has. Places are those of centres of
		// mass, and triangles come a few at a time.
		const JPH::Quat Turn = ToJolt(Rotation);
		JPH::AllHitCollisionCollector<JPH::TransformedShapeCollector> Leaves;
		Shape->CollectTransformedShapes(JPH::AABox::sBiggest(),
										ToJolt(Position) + Turn * Shape->GetCenterOfMass(),
										Turn,
										JPH::Vec3::sReplicate(1.0f),
										JPH::SubShapeIDCreator(),
										Leaves,
										JPH::ShapeFilter());
		for (const JPH::TransformedShape& Leaf : Leaves.mHits)
		{
			JPH::TransformedShape::GetTrianglesContext Context;
			Leaf.GetTrianglesStart(Context, JPH::AABox::sBiggest(), JPH::RVec3::sZero());
			JPH::Float3 Corners[3 * JPH::Shape::cGetTrianglesMinTrianglesRequested];
			while (const int NumTriangles =
					   Leaf.GetTrianglesNext(Context, JPH::Shape::cGetTrianglesMinTrianglesRequested, Corners))
			{
				std::transform(Corners,
							   Corners + 3 * NumTriangles,
							   std::back_inserter(Out.Corners),
							   [](const JPH::Float3& Corner) { return glm::vec3(Corner.x, Corner.y, Corner.z); });
			}
		}
		return !Out.Corners.empty();
	};
}
