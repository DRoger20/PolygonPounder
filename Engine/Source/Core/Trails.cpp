#include "Core/Trails.h"

#include <algorithm>
#include <cmath>

namespace
{
/** Of one trail: with more, the oldest go. */
constexpr size_t MaxTrailPoints = 1024;
/** A curve is drawn as straight pieces that turn by no more than this many degrees, if it can be helped. */
constexpr float SmoothTurnDegrees = 4.0f;
constexpr int32 MaxPiecesPerStep = 8;

bool IsFinite(const glm::vec3& Value)
{
	return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z);
}

/** How far the edges of a trail are apart at two of its points. */
float GetStep(const FTrailComponent& Trail, const FTrailPoint& A, const FTrailPoint& B)
{
	const glm::vec3 Way = B.Position - A.Position;
	if (Trail.Facing == ETrailFacing::Camera)
	{
		return glm::length(Way);
	}
	// A blade that turns on the spot leaves a trail too.
	const glm::vec3 Edge = (B.Side - A.Side) * (Trail.Width * 0.5f);
	return std::max(glm::length(Way + Edge), glm::length(Way - Edge));
}

/** Degrees between two ways. 0 if one of them is none. */
float GetTurn(const glm::vec3& A, const glm::vec3& B)
{
	const float Lengths = glm::length(A) * glm::length(B);
	return Lengths > 1e-12f ? glm::degrees(std::acos(glm::clamp(glm::dot(A, B) / Lengths, -1.0f, 1.0f))) : 0.0f;
}

FTrailPoint Mix(const FTrailPoint& A, const FTrailPoint& B, float Part)
{
	FTrailPoint Result = A;
	Result.Position = glm::mix(A.Position, B.Position, Part);
	Result.Side = glm::mix(A.Side, B.Side, Part);
	Result.Age = glm::mix(A.Age, B.Age, Part);
	Result.Distance = glm::mix(A.Distance, B.Distance, Part);
	return Result;
}

/** Between B and C, on a Catmull-Rom curve through all four. */
glm::vec3 CurveThrough(const glm::vec3& A, const glm::vec3& B, const glm::vec3& C, const glm::vec3& D, float Part)
{
	return 0.5f * (2.0f * B + (C - A) * Part + (2.0f * A - 5.0f * B + 4.0f * C - D) * Part * Part +
				   (3.0f * B - A - 3.0f * C + D) * Part * Part * Part);
}

/** The point between B and C on a curve through all four. */
FTrailPoint Curve(const FTrailPoint& A, const FTrailPoint& B, const FTrailPoint& C, const FTrailPoint& D, float Part)
{
	FTrailPoint Result = Mix(B, C, Part);
	Result.Position = CurveThrough(A.Position, B.Position, C.Position, D.Position, Part);
	Result.Side = CurveThrough(A.Side, B.Side, C.Side, D.Side, Part);
	return Result;
}
} // namespace

void UpdateTrail(FTrailComponent& Trail, const glm::mat4& World, float DeltaSeconds)
{
	// Written so that NaN does nothing.
	if (!(DeltaSeconds > 0.0f))
	{
		return;
	}
	std::vector<FTrailPoint>& Points = Trail.Points;
	for (FTrailPoint& Point : Points)
	{
		Point.Age += DeltaSeconds;
	}

	const glm::vec3 Position(World[3]);
	// As long as the entity's scale makes it.
	const glm::vec3 Side(World[1]);
	if (Trail.bEmitting && IsFinite(Position) && IsFinite(Side))
	{
		if (!Trail.bFollows || Points.size() < 2)
		{
			// The place where it begins, and the end that is going to follow the entity from there.
			Points.push_back({Position, Side, 0.0f, 0.0f, true});
			Points.push_back({Position, Side, 0.0f, 0.0f, false});
		}
		else
		{
			const FTrailPoint Last = Points.back();
			FTrailPoint Now{Position, Side, 0.0f, 0.0f, false};
			// An entity that stands still is where it has been for a while, and its trail catches up with it.
			if (GetStep(Trail, Last, Now) > 1e-5f)
			{
				// The end stays behind as a point of its own once it is far enough away from the one before.
				if (GetStep(Trail, Points[Points.size() - 2], Last) >= std::max(Trail.MinDistance, 0.001f) ||
					Last.Age > DeltaSeconds * 1.5f)
				{
					Points.push_back(Last);
				}
				const FTrailPoint& From = Points[Points.size() - 2];
				Now.Distance = From.Distance + glm::distance(Position, From.Position);
				Points.back() = Now;
			}
		}
		Trail.bFollows = true;
	}
	else
	{
		Trail.bFollows = false;
	}

	// The first one that is too old stays for as long as what comes after it is not: the trail ends between the two.
	const auto IsOver = [&](size_t Index)
	{
		return Points[Index].Age >= Trail.Lifetime &&
			   (Index + 1 == Points.size() || Points[Index + 1].bBegins || !(Points[Index + 1].Age < Trail.Lifetime));
	};
	size_t NumOver = Points.size() > MaxTrailPoints ? Points.size() - MaxTrailPoints : 0;
	while (NumOver < Points.size() && (IsOver(NumOver) || !(Trail.Lifetime > 0.0f)))
	{
		++NumOver;
	}
	Points.erase(Points.begin(), Points.begin() + static_cast<std::ptrdiff_t>(NumOver));
	if (!Points.empty())
	{
		Points.front().bBegins = true;
	}
}

void UpdateTrails(FScene& Scene, float DeltaSeconds)
{
	Scene.GetRegistry().ForEach<FTrailComponent>([&](FEntity Entity, FTrailComponent& Trail)
												 { UpdateTrail(Trail, Scene.GetWorldMatrix(Entity), DeltaSeconds); });
}

void ResetTrails(FScene& Scene)
{
	Scene.GetRegistry().ForEach<FTrailComponent>([](FEntity, FTrailComponent& Trail) { Trail.Clear(); });
}

void AddTrailRibbon(const FTrailComponent& Trail, std::vector<FRibbonPoint>& OutPoints)
{
	const std::vector<FTrailPoint>& Points = Trail.Points;
	if (!(Trail.Lifetime > 0.0f))
	{
		return;
	}
	const auto Add = [&](const FTrailPoint& Point, float HeadDistance, bool bBegins)
	{
		const float Part = glm::clamp(Point.Age / Trail.Lifetime, 0.0f, 1.0f);
		FRibbonPoint& Ribbon = OutPoints.emplace_back();
		Ribbon.Position = Point.Position;
		const float SideLength = glm::length(Point.Side);
		Ribbon.Width = std::max(Trail.Width * SideLength * glm::mix(1.0f, Trail.EndScale, Part), 0.0f);
		Ribbon.Color = glm::max(glm::mix(Trail.StartColor, Trail.EndColor, Part), glm::vec4(0.0f));
		Ribbon.Color *= glm::vec4(glm::vec3(std::max(Trail.Intensity, 0.0f)), 1.0f);
		if (Trail.Facing == ETrailFacing::Entity && SideLength > 1e-6f)
		{
			Ribbon.Side = Point.Side / SideLength;
		}
		// Repeated, the texture lies on the way, and does not move with the trail's end.
		Ribbon.Along = Trail.TextureLength > 0.0f ? (HeadDistance - Point.Distance) / Trail.TextureLength + 0.0f : Part;
		Ribbon.bBegins = bBegins;
	};

	for (size_t End = Points.size(); End > 0;)
	{
		size_t Begin = End - 1;
		while (Begin > 0 && !Points[Begin].bBegins)
		{
			--Begin;
		}
		// From the newest point, Last, back to the one that the ribbon begins at.
		const size_t Last = End - 1;
		const float HeadDistance = Trail.TextureLength > 0.0f
									   ? std::ceil(Points[Last].Distance / Trail.TextureLength) * Trail.TextureLength
									   : 0.0f;
		const auto At = [&](size_t Index) -> const FTrailPoint& { return Points[std::clamp(Index, Begin, Last)]; };
		if (Last > Begin && Points[Last].Age < Trail.Lifetime)
		{
			Add(Points[Last], HeadDistance, true);
			for (size_t Index = Last; Index > Begin; --Index)
			{
				const FTrailPoint& Newer = Points[Index];
				const FTrailPoint& Older = Points[Index - 1];
				const FTrailPoint& BeforeOlder = At(Index - 1 > Begin ? Index - 2 : Begin);
				const glm::vec3 Way = Newer.Position - Older.Position;
				const float Turn = std::max({GetTurn(At(Index + 1).Position - Newer.Position, Way),
											 GetTurn(Way, Older.Position - BeforeOlder.Position),
											 GetTurn(Newer.Side, Older.Side)});
				const int32 NumPieces =
					std::clamp(static_cast<int32>(std::ceil(Turn / SmoothTurnDegrees)), 1, MaxPiecesPerStep);
				bool bOver = false;
				for (int32 Piece = 1; Piece <= NumPieces && !bOver; ++Piece)
				{
					float Part = static_cast<float>(Piece) / static_cast<float>(NumPieces);
					if (glm::mix(Newer.Age, Older.Age, Part) >= Trail.Lifetime)
					{
						// The trail ends here, between two points.
						Part = (Trail.Lifetime - Newer.Age) / (Older.Age - Newer.Age);
						bOver = true;
					}
					Add(NumPieces == 1 ? Mix(Newer, Older, Part)
									   : Curve(At(Index + 1), Newer, Older, BeforeOlder, Part),
						HeadDistance,
						false);
				}
				if (bOver)
				{
					break;
				}
			}
		}
		End = Begin;
	}
}

FBounds GetRibbonBounds(const std::vector<FRibbonPoint>& Points, size_t First)
{
	FBounds Bounds;
	for (size_t Index = First; Index < Points.size(); ++Index)
	{
		const glm::vec3 Reach(Points[Index].Width * 0.5f);
		const glm::vec3 Min = Points[Index].Position - Reach;
		const glm::vec3 Max = Points[Index].Position + Reach;
		Bounds.Min = Index == First ? Min : glm::min(Bounds.Min, Min);
		Bounds.Max = Index == First ? Max : glm::max(Bounds.Max, Max);
	}
	return Bounds;
}
