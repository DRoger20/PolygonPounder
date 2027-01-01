#include "Editor/LandscapeEditing.h"

#include "Core/Assert.h"
#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/LandscapeLibrary.h"
#include "Core/PathUtf8.h"
#include "Editor/PlaceActors.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <system_error>
#include <utility>

namespace
{
constexpr const char* LandscapesFolder = "Landscapes";

/** A name as a file can have it on every system. */
std::string MakeFileName(const std::string& Name)
{
	std::string Result;
	for (const char Character : Name)
	{
		const bool bPlain = (Character >= 'a' && Character <= 'z') || (Character >= 'A' && Character <= 'Z') ||
							(Character >= '0' && Character <= '9') || Character == '_' || Character == '-';
		if (bPlain)
		{
			Result += Character;
		}
	}
	return Result.empty() ? "Landscape" : Result;
}

/** Writes ground to a file that was not there, and loads it. InvalidLandscapeId with OutError set if it cannot be. */
FLandscapeId
MakeLandscapeFile(FAssetManager& Assets, const std::string& Name, const FLandscape& Ground, std::string& OutError)
{
	const std::string Start = std::string(LandscapesFolder) + "/" + MakeFileName(Name);
	std::string Reference = Start + ".landscape";
	std::error_code Error;
	for (int32 Number = 2; std::filesystem::exists(Assets.GetProjectRoot() / PathFromUtf8(Reference), Error) ||
						   Assets.Find(EAssetType::Landscape, Reference) != InvalidAssetId;
		 ++Number)
	{
		Reference = Start + std::to_string(Number) + ".landscape";
	}
	if (Assets.GetProjectRoot().empty() ||
		!SaveLandscapeToFile(Ground, Assets.GetProjectRoot() / PathFromUtf8(Reference)))
	{
		OutError = "The file \"" + Reference + "\" cannot be written";
		return InvalidLandscapeId;
	}
	const FLandscapeId Id = Assets.Load(EAssetType::Landscape, Reference);
	if (Id == InvalidLandscapeId)
	{
		OutError = "The file \"" + Reference + "\" cannot be read";
	}
	return Id;
}

/** How much longer things are in the world than in the space of a matrix, along the ground and up. */
glm::vec2 GetGroundScale(const glm::mat4& World)
{
	const float Along = std::sqrt(glm::length(glm::vec3(World[0])) * glm::length(glm::vec3(World[2])));
	const float Up = glm::length(glm::vec3(World[1]));
	return glm::max(glm::vec2(Along, Up), glm::vec2(1e-6f));
}
} // namespace

FEntity FindLandscapeEntity(const FEditorSession& Session)
{
	const FRegistry& Registry = Session.GetScene().GetRegistry();
	if (const FEntity Selected = Session.GetSelection(); Registry.HasComponent<FLandscapeComponent>(Selected))
	{
		return Selected;
	}
	FEntity First;
	Registry.ForEach<FLandscapeComponent>([&First](FEntity Entity, const FLandscapeComponent&)
										  { First = First.IsNull() ? Entity : First; });
	return First;
}

std::shared_ptr<const FLandscape> GetLandscapeOf(const FEditorSession& Session, FEntity Entity)
{
	const FLandscapeComponent* const Landscape =
		Session.GetScene().GetRegistry().FindComponent<FLandscapeComponent>(Entity);
	return Landscape != nullptr && Session.GetLandscapes() != nullptr
			   ? Session.GetLandscapes()->Find(Landscape->LandscapeId)
			   : nullptr;
}

FEntity CreateLandscape(FEditorSession& Session,
						FAssetManager& Assets,
						const std::string& Name,
						const std::shared_ptr<const FLandscape>& Ground,
						const glm::vec3& Position,
						std::string& OutError)
{
	PP_CHECKF(Ground != nullptr, "A landscape without ground");
	if (Session.IsPlaying())
	{
		OutError = "Landscapes cannot be made while the scene plays";
		return NullEntity;
	}
	const FLandscapeId Id = MakeLandscapeFile(Assets, Name, *Ground, OutError);
	if (Id == InvalidLandscapeId)
	{
		return NullEntity;
	}
	FPlaceableActor Actor;
	Actor.Name = Name.empty() ? "Landscape" : Name;
	Actor.Components = MakeLandscapeComponents(Assets.GetAssetPath(EAssetType::Landscape, Id));
	std::vector<std::string> Warnings;
	return PlaceDocument(Session, MakePlaceableDocument(Actor), {Position, glm::vec2(0.0f)}, OutError, Warnings);
}

bool ChangeLandscapeOf(FEditorSession& Session,
					   FAssetManager& Assets,
					   FEntity Entity,
					   std::shared_ptr<const FLandscape> Ground,
					   std::string_view Description,
					   std::string& OutError)
{
	FRegistry& Registry = Session.GetScene().GetRegistry();
	FLandscapeComponent* const Component = Registry.FindComponent<FLandscapeComponent>(Entity);
	if (Session.IsPlaying() || Component == nullptr || GetLandscapeOf(Session, Entity) == nullptr)
	{
		OutError = Session.IsPlaying() ? "Landscapes cannot be changed while the scene plays"
									   : "The entity has no landscape with ground";
		return false;
	}
	const std::string Reference = Assets.GetAssetPath(EAssetType::Landscape, Component->LandscapeId);
	if (Reference.empty() || Reference.starts_with("builtin:"))
	{
		const FLandscapeId Id =
			MakeLandscapeFile(Assets, Registry.GetComponent<FNameComponent>(Entity).Name, *Ground, OutError);
		if (Id == InvalidLandscapeId)
		{
			return false;
		}
		Session.MarkModified(Description);
		Component->LandscapeId = Id;
		return true;
	}
	return Session.ChangeLandscape(Component->LandscapeId, std::move(Ground), Description);
}

glm::vec2 ToLandscapeSpace(const glm::mat4& World, const glm::vec2& Place)
{
	// At the height of the landscape's middle; for one that is not tilted, the height does not matter.
	const glm::vec4 Local = glm::inverse(World) * glm::vec4(Place.x, World[3].y, Place.y, 1.0f);
	return glm::vec2(Local.x, Local.z);
}

FLandscapeBrush ToLandscapeSpace(const glm::mat4& World, const FLandscapeBrush& Brush)
{
	const glm::vec2 Scale = GetGroundScale(World);
	FLandscapeBrush Local = Brush;
	Local.Radius /= Scale.x;
	Local.NoiseSize /= Scale.x;
	Local.Height = (Brush.Height - World[3].y) / Scale.y;
	if (Brush.EndHeight)
	{
		Local.EndHeight = (*Brush.EndHeight - World[3].y) / Scale.y;
	}
	if (Brush.Tool == ELandscapeTool::Raise || Brush.Tool == ELandscapeTool::Lower ||
		Brush.Tool == ELandscapeTool::Noise)
	{
		Local.Amount /= Scale.y;
	}
	return Local;
}

// ---- FLandscapeSculptor ----

bool FLandscapeSculptor::IsUsable(const FEditorSession& Session) const
{
	return bActive && !Session.IsPlaying() && GetLandscapeOf(Session, FindLandscapeEntity(Session)) != nullptr;
}

void FLandscapeSculptor::SetRadius(float Radius)
{
	constexpr float SmallestRadius = 0.5f;
	constexpr float LargestRadius = 500.0f;
	Brush.Radius = glm::clamp(Radius, SmallestRadius, LargestRadius);
}

void FLandscapeSculptor::PointAt(const FEditorSession& Session, const glm::vec3& Origin, const glm::vec3& Direction)
{
	Place.reset();
	const FEntity Entity = FindLandscapeEntity(Session);
	const std::shared_ptr<const FLandscape> Ground = GetLandscapeOf(Session, Entity);
	if (Ground == nullptr)
	{
		return;
	}
	constexpr float Reach = 100000.0f;
	const glm::mat4 ToLocal = glm::inverse(Session.GetScene().GetWorldMatrix(Entity));
	const glm::vec3 LocalOrigin(ToLocal * glm::vec4(Origin, 1.0f));
	const glm::vec3 LocalDirection(ToLocal * glm::vec4(Direction, 0.0f));
	if (const std::optional<FLandscapeHit> Hit = Ground->Raycast(LocalOrigin, LocalDirection, Reach))
	{
		Place = Hit->Position;
	}
}

bool FLandscapeSculptor::Stroke(
	FEditorSession& Session, FAssetManager& Assets, float DeltaSeconds, bool bOpposite, std::string& OutError)
{
	const FEntity Entity = FindLandscapeEntity(Session);
	const std::shared_ptr<const FLandscape> Ground = GetLandscapeOf(Session, Entity);
	if (!Place || Ground == nullptr)
	{
		// The stroke goes on where it is over the ground again.
		LastPlace.reset();
		return true;
	}
	FLandscapeBrush Used = Brush;
	switch (Brush.Tool)
	{
		case ELandscapeTool::Raise:
		case ELandscapeTool::Lower:
			Used.Tool =
				bOpposite == (Brush.Tool == ELandscapeTool::Raise) ? ELandscapeTool::Lower : ELandscapeTool::Raise;
			Used.Amount = Speed * DeltaSeconds;
			break;
		case ELandscapeTool::Noise:
			Used.Amount = Speed * DeltaSeconds;
			break;
		case ELandscapeTool::Smooth:
		case ELandscapeTool::Flatten:
		case ELandscapeTool::Paint:
		{
			// The same part of what is left in the same time, whatever the frame rate.
			constexpr float StepsPerSecond = 10.0f;
			Used.Amount = 1.0f - std::pow(1.0f - glm::clamp(Strength, 0.0f, 1.0f), DeltaSeconds * StepsPerSecond);
			break;
		}
	}
	Used = ToLandscapeSpace(Session.GetScene().GetWorldMatrix(Entity), Used);
	FlattenHeight = FlattenHeight.value_or(Place->y);
	Used.Height = *FlattenHeight;
	Used.EndHeight.reset();

	const glm::vec2 Here(Place->x, Place->z);
	const std::array<glm::vec2, 2> Way = {LastPlace.value_or(Here), Here};
	LastPlace = Here;
	std::shared_ptr<const FLandscape> Changed = ApplyLandscapeBrush(*Ground, Used, Way);
	return Changed == nullptr ||
		   ChangeLandscapeOf(Session,
							 Assets,
							 Entity,
							 std::move(Changed),
							 Brush.Tool == ELandscapeTool::Paint ? "Paint Landscape" : "Sculpt Landscape",
							 OutError);
}

void FLandscapeSculptor::EndStroke()
{
	LastPlace.reset();
	FlattenHeight.reset();
}

std::vector<FWorldLine> FLandscapeSculptor::GetOutline(const FEditorSession& Session) const
{
	std::vector<FWorldLine> Lines;
	const FEntity Entity = FindLandscapeEntity(Session);
	const std::shared_ptr<const FLandscape> Ground = GetLandscapeOf(Session, Entity);
	if (!Place || Ground == nullptr)
	{
		return Lines;
	}
	const glm::mat4 World = Session.GetScene().GetWorldMatrix(Entity);
	const float Radius = ToLandscapeSpace(World, Brush).Radius;
	const auto AddRing = [&](float RingRadius, bool bFaint)
	{
		constexpr int32 NumSides = 64;
		std::optional<glm::vec3> Before;
		for (int32 Index = 0; Index <= NumSides; ++Index)
		{
			const float Angle = glm::two_pi<float>() * static_cast<float>(Index) / static_cast<float>(NumSides);
			const glm::vec2 Point =
				glm::vec2(Place->x, Place->z) + glm::vec2(std::cos(Angle), std::sin(Angle)) * RingRadius;
			const std::optional<float> Height = Ground->GetHeight(Point);
			const std::optional<glm::vec3> Here =
				Height ? std::optional(glm::vec3(World * glm::vec4(Point.x, *Height, Point.y, 1.0f))) : std::nullopt;
			if (Before && Here)
			{
				Lines.push_back({*Before, *Here, bFaint});
			}
			Before = Here;
		}
	};
	AddRing(Radius, false);
	if (const float Inner = Radius * (1.0f - glm::clamp(Brush.Falloff, 0.0f, 1.0f)); Inner > 0.0f && Inner < Radius)
	{
		AddRing(Inner, true);
	}
	return Lines;
}
