#include "Gameplay/AIController.h"

#include "Gameplay/CharacterMovementComponent.h"
#include "Gameplay/MathUtility.h"
#include "Gameplay/Pawn.h"
#include "Gameplay/World.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace
{
/** How near to a point its pawn is there, in metres. */
constexpr float PointTolerance = 0.05f;
/** It is off its path when it is this far beside it: something pushed it. */
constexpr float MaxPathDistance = 1.0f;
/** It is blocked when it stays within this distance of a place for this long. */
constexpr float RestingDistance = 0.25f;
constexpr float MaxRestingSeconds = 2.5f;
constexpr float RefreshInterval = 0.2f;
/** It steps around other characters when they are this near, and leaves this much room between them, in metres. */
constexpr float AvoidanceDistance = 2.5f;
constexpr float AvoidanceRoom = 0.1f;
/** Those it would run into later than this do not matter yet. */
constexpr float AvoidanceSeconds = 0.6f;
/** The ways it can take instead: so many to each side, so far from one another. */
constexpr int32 MaxAvoidanceSteps = 5;
constexpr float AvoidanceStepDegrees = 20.0f;

bool IsFinite(const FVector& Vector)
{
	return std::isfinite(Vector.x) && std::isfinite(Vector.y) && std::isfinite(Vector.z);
}

float GetHorizontalLength(const FVector& Vector)
{
	return std::sqrt(Vector.x * Vector.x + Vector.z * Vector.z);
}

/** It walks along the ground, and does not fly. */
bool IsWalker(const APawn& Pawn)
{
	const FCharacterComponent* const Character = Pawn.FindComponent<FCharacterComponent>().Get();
	return Character != nullptr && Character->GravityScale != 0.0f;
}
} // namespace

EPathFollowingRequestResult AAIController::MoveToLocation(
	const FVector& Dest, float AcceptanceRadius, bool bStopOnOverlap, bool bUsePathfinding, bool bAllowPartialPath)
{
	return StartMove(Dest, nullptr, {AcceptanceRadius, bStopOnOverlap, bUsePathfinding, bAllowPartialPath});
}

EPathFollowingRequestResult AAIController::MoveToActor(
	AActor* GoalToFollow, float AcceptanceRadius, bool bStopOnOverlap, bool bUsePathfinding, bool bAllowPartialPath)
{
	if (!IsValid(GoalToFollow) || GoalToFollow == GetPawn())
	{
		bMoving = false;
		return EPathFollowingRequestResult::Failed;
	}
	return StartMove(GoalToFollow->GetActorLocation(),
					 GoalToFollow,
					 {AcceptanceRadius, bStopOnOverlap, bUsePathfinding, bAllowPartialPath});
}

EPathFollowingRequestResult
AAIController::StartMove(const FVector& Dest, AActor* NewGoalActor, const FMoveRequest& NewRequest)
{
	bMoving = false;
	if (!IsValid(GetPawn()) || GetWorld() == nullptr || IsPendingKill() || !IsFinite(Dest))
	{
		return EPathFollowingRequestResult::Failed;
	}
	MovingPawn = GetPawn();
	GoalActor = NewGoalActor;
	bFollowsActor = NewGoalActor != nullptr;
	Goal = Dest;
	Request = NewRequest;
	RestingPlace = MovingPawn->GetActorLocation();
	RestingSeconds = 0.0f;
	if (IsAtGoal())
	{
		Path = FNavigationPath();
		bMoving = true;
		return EPathFollowingRequestResult::AlreadyAtGoal;
	}
	bMoving = FindPath();
	return bMoving ? EPathFollowingRequestResult::RequestSuccessful : EPathFollowingRequestResult::Failed;
}

void AAIController::StopMovement()
{
	if (bMoving)
	{
		FinishMove(EPathFollowingResult::Aborted);
	}
}

void AAIController::FinishMove(EPathFollowingResult Result)
{
	bMoving = false;
	MoveDirection = FVector(0.0f);
	OnMoveCompleted(Result);
	ReceiveMoveCompleted.Broadcast(Result);
	OnMoveEnded(Result == EPathFollowingResult::Success);
}

bool AAIController::StartMoveToLocation(const FVector& Destination, float AcceptanceRadius)
{
	return MoveToLocation(Destination, AcceptanceRadius) != EPathFollowingRequestResult::Failed;
}

bool AAIController::StartMoveToActor(AActor* GoalToFollow, float AcceptanceRadius)
{
	return MoveToActor(GoalToFollow, AcceptanceRadius) != EPathFollowingRequestResult::Failed;
}

void AAIController::SetFocus(AActor* NewFocus)
{
	FocusActor = NewFocus;
	bHasFocus = NewFocus != nullptr;
}

void AAIController::SetFocalPoint(const FVector& NewFocus)
{
	FocusActor = nullptr;
	FocalPoint = NewFocus;
	bHasFocus = IsFinite(NewFocus);
}

void AAIController::ClearFocus()
{
	FocusActor = nullptr;
	bHasFocus = false;
}

void AAIController::TickMovement(float DeltaSeconds)
{
	// A move that is followed by another goes on without a pause.
	if (bMoving && !FollowPath(DeltaSeconds) && bMoving && !IsPendingKill())
	{
		FollowPath(DeltaSeconds);
	}
	if (!IsPendingKill())
	{
		TurnPawn(DeltaSeconds);
	}
}

FVector AAIController::GetWayTo(const FVector& Point) const
{
	FVector Way = Point - MovingPawn->GetActorLocation();
	// The nav mesh is on the ground, and where the pawn's origin is above it is its own business.
	if (Request.bUsePathfinding || IsWalker(*MovingPawn))
	{
		Way.y = 0.0f;
	}
	return Way;
}

bool AAIController::IsAtGoal() const
{
	float Reach = Request.AcceptanceRadius < 0.0f ? PointTolerance : Request.AcceptanceRadius;
	if (Request.bStopOnOverlap)
	{
		Reach += MovingPawn->GetSimpleCollisionRadius();
		Reach += IsValid(GoalActor) ? GoalActor->GetSimpleCollisionRadius() : 0.0f;
	}
	// Not on another floor.
	const INavigationSystem* const Navigation = GetWorld()->GetNavigationSystem();
	const float Height = Navigation != nullptr ? Navigation->GetAgent().Height : FNavAgent().Height;
	const FVector Way = GetWayTo(Goal);
	return glm::length(Way) <= Reach && std::abs(Goal.y - MovingPawn->GetActorLocation().y - Way.y) < Height;
}

bool AAIController::FindPath()
{
	const FVector Start = MovingPawn->GetActorLocation();
	SecondsUntilRefresh = RefreshInterval;
	PathGoal = Goal;
	NextPoint = 1;
	if (!Request.bUsePathfinding)
	{
		Path.Points = {Start, Goal};
		Path.bPartial = false;
		return true;
	}
	const INavigationSystem* const Navigation = GetWorld()->GetNavigationSystem();
	if (Navigation == nullptr || !Navigation->FindPath(Start, Goal, Path) ||
		(Path.bPartial && !Request.bAllowPartialPath))
	{
		return false;
	}
	PathBuild = Navigation->GetBuildCount();
	if (Path.Points.size() == 1)
	{
		Path.Points.push_back(Path.Points.front());
	}
	return true;
}

bool AAIController::RefreshPath(float DeltaSeconds)
{
	SecondsUntilRefresh -= DeltaSeconds;
	if (SecondsUntilRefresh > 0.0f)
	{
		return true;
	}
	const FVector Location = MovingPawn->GetActorLocation();
	// The nearer it is to an actor that moves, the more it matters where that went.
	const float GoalMoved = glm::distance(Goal, PathGoal);
	bool bOutOfDate = GoalMoved > PointTolerance && GoalMoved > 0.1f * glm::distance(Goal, Location);
	if (Request.bUsePathfinding)
	{
		const FVector From = Path.Points[NextPoint - 1];
		const FVector Along = Path.Points[NextPoint] - From;
		const float LengthSquared = Along.x * Along.x + Along.z * Along.z;
		const FVector Offset = Location - From;
		const float T = LengthSquared > 0.0f
							? FMath::Clamp((Offset.x * Along.x + Offset.z * Along.z) / LengthSquared, 0.0f, 1.0f)
							: 0.0f;
		const INavigationSystem* const Navigation = GetWorld()->GetNavigationSystem();
		bOutOfDate = bOutOfDate || GetHorizontalLength(Offset - Along * T) > MaxPathDistance || Navigation == nullptr ||
					 Navigation->GetBuildCount() != PathBuild;
	}
	// In the air it is nowhere on the nav mesh: that has to wait until it lands.
	const FCharacterComponent* const Character = MovingPawn->FindComponent<FCharacterComponent>().Get();
	const bool bInAir = Character != nullptr && Character->GravityScale != 0.0f && !Character->bOnGround;
	return !bOutOfDate || bInAir || FindPath();
}

bool AAIController::IsBlocked(float DeltaSeconds)
{
	const FVector Location = MovingPawn->GetActorLocation();
	if (glm::distance(Location, RestingPlace) > RestingDistance)
	{
		RestingPlace = Location;
		RestingSeconds = 0.0f;
	}
	RestingSeconds += DeltaSeconds;
	return RestingSeconds > MaxRestingSeconds;
}

bool AAIController::FollowPath(float DeltaSeconds)
{
	if (!IsValid(MovingPawn) || MovingPawn != GetPawn() || (bFollowsActor && !IsValid(GoalActor)))
	{
		FinishMove(EPathFollowingResult::Aborted);
		return false;
	}
	if (bFollowsActor)
	{
		Goal = GoalActor->GetActorLocation();
	}
	// Near the goal, there can still be a wall in between: only the last piece of the way ends there.
	if ((Path.Points.empty() || NextPoint + 1 >= Path.Points.size()) && IsAtGoal())
	{
		FinishMove(EPathFollowingResult::Success);
		return false;
	}
	if (Path.Points.empty() ? !FindPath() : !RefreshPath(DeltaSeconds))
	{
		FinishMove(EPathFollowingResult::Blocked);
		return false;
	}

	// On to the next point once it is at this one, or past it.
	FVector Way = GetWayTo(Path.Points[NextPoint]);
	while (NextPoint + 1 < Path.Points.size())
	{
		const FVector Along = Path.Points[NextPoint] - Path.Points[NextPoint - 1];
		if (glm::length(Way) > PointTolerance && Way.x * Along.x + Way.z * Along.z > 0.0f)
		{
			break;
		}
		++NextPoint;
		Way = GetWayTo(Path.Points[NextPoint]);
	}
	const bool bLastPoint = NextPoint + 1 == Path.Points.size();
	const float Distance = glm::length(Way);
	if (bLastPoint && Distance <= PointTolerance)
	{
		// The goal can be beside the nav mesh, or on something on it: this is as near as one can get.
		FinishMove(Path.bPartial ? EPathFollowingResult::Blocked : EPathFollowingResult::Success);
		return false;
	}
	if (IsBlocked(DeltaSeconds))
	{
		FinishMove(EPathFollowingResult::Blocked);
		return false;
	}

	MoveDirection = Distance > 0.0f ? Way / Distance : FVector(0.0f);
	if (Request.bUsePathfinding)
	{
		MoveDirection = AvoidCharacters(MoveDirection, bLastPoint ? Distance : AvoidanceDistance);
	}
	float Strength = 1.0f;
	const UCharacterMovementComponent* const Movement = MovingPawn->FindComponentByClass<UCharacterMovementComponent>();
	const FCharacterComponent* const Character = MovingPawn->FindComponent<FCharacterComponent>().Get();
	if (bLastPoint && Movement != nullptr && Character != nullptr && Movement->MaxWalkSpeed > 0.0f)
	{
		// Slower towards the end, to stop there rather than behind it.
		const float BrakingSpeed = std::sqrt(std::max(Character->Acceleration, 0.0f) * Distance);
		const float FrameSpeed = DeltaSeconds > 0.0f ? 0.5f * Distance / DeltaSeconds : BrakingSpeed;
		Strength = std::min(1.0f, std::min(BrakingSpeed, FrameSpeed) / Movement->MaxWalkSpeed);
	}
	MovingPawn->AddMovementInput(MoveDirection, Strength);
	return true;
}

FVector AAIController::AvoidCharacters(const FVector& Direction, float DistanceToGo) const
{
	const IPhysicsWorld* const Physics = GetWorld()->GetPhysics();
	const INavigationSystem* const Navigation = GetWorld()->GetNavigationSystem();
	const UCharacterMovementComponent* const Movement = MovingPawn->FindComponentByClass<UCharacterMovementComponent>();
	if (Physics == nullptr || Navigation == nullptr || Movement == nullptr || Movement->MaxWalkSpeed <= 0.0f)
	{
		return Direction;
	}
	struct FNeighbour
	{
		glm::vec2 Offset{0.0f};
		glm::vec2 Velocity{0.0f};
		float Room = 0.0f;
	};
	std::vector<FNeighbour> Neighbours;
	const FVector Location = MovingPawn->GetActorLocation();
	const float Radius = MovingPawn->GetSimpleCollisionRadius();
	const FScene& PlayScene = GetWorld()->GetScene();
	for (const FEntity Candidate : Physics->OverlapSphere(Location, AvoidanceDistance))
	{
		const FCharacterComponent* const Character =
			PlayScene.GetRegistry().FindComponent<FCharacterComponent>(Candidate);
		const AActor* const Other = Character != nullptr ? GetWorld()->GetActor(Candidate) : nullptr;
		if (Other == nullptr || Other == MovingPawn || Other == GoalActor)
		{
			continue;
		}
		const FVector Offset = Other->GetActorLocation() - Location;
		if (glm::dot(Offset, Direction) < DistanceToGo + Radius)
		{
			Neighbours.push_back({glm::vec2(Offset.x, Offset.z),
								  glm::vec2(Character->Velocity.x, Character->Velocity.z),
								  Radius + Other->GetSimpleCollisionRadius() + AvoidanceRoom});
		}
	}
	if (Neighbours.empty())
	{
		return Direction;
	}

	// The seconds until it runs into one of them, if it goes this way and they do their part to get around it.
	const FVector OwnVelocity = MovingPawn->GetVelocity();
	const auto GetSecondsToCollision = [&](const FVector& Way)
	{
		float Seconds = AvoidanceSeconds;
		for (const FNeighbour& Neighbour : Neighbours)
		{
			const glm::vec2 Relative = 2.0f * Movement->MaxWalkSpeed * glm::vec2(Way.x, Way.z) -
									   glm::vec2(OwnVelocity.x, OwnVelocity.z) - Neighbour.Velocity;
			const float Nearing = glm::dot(Relative, Neighbour.Offset);
			const float Apart = glm::dot(Neighbour.Offset, Neighbour.Offset) - Neighbour.Room * Neighbour.Room;
			const float SpeedSquared = glm::dot(Relative, Relative);
			const float Discriminant = Nearing * Nearing - SpeedSquared * Apart;
			if (Nearing > 0.0f && Discriminant >= 0.0f)
			{
				const float Contact = Apart > 0.0f ? (Nearing - std::sqrt(Discriminant)) / SpeedSquared : 0.0f;
				Seconds = std::min(Seconds, Contact);
			}
		}
		return Seconds;
	};

	// The way that takes it least aside for the time it gives. Right comes before left, so that two that meet do the
	// same and many go in a circle.
	FVector Best = Direction;
	float BestCost = std::numeric_limits<float>::max();
	for (int32 Step = 0; Step <= 2 * MaxAvoidanceSteps; ++Step)
	{
		const bool bRight = Step % 2 == 1;
		const float Angle = static_cast<float>((Step + 1) / 2) * AvoidanceStepDegrees;
		const FVector Way =
			glm::angleAxis(FMath::DegreesToRadians(bRight ? -Angle : Angle), FVector(0.0f, 1.0f, 0.0f)) * Direction;
		const float Aside = Angle / 90.0f + (bRight || Step == 0 ? 0.0f : 0.2f);
		const float Cost = Aside + 2.0f * (1.0f - GetSecondsToCollision(Way) / AvoidanceSeconds);
		FVector End;
		if (Cost < BestCost && (Step == 0 || !Navigation->NavigationRaycast(Location, Location + Way * Radius, End)))
		{
			BestCost = Cost;
			Best = Way;
		}
	}
	return Best;
}

void AAIController::TurnPawn(float DeltaSeconds)
{
	APawn* const Turned = GetPawn();
	if (!IsValid(Turned))
	{
		return;
	}
	FVector Direction = bMoving ? MoveDirection : FVector(0.0f);
	if (FocusActor == nullptr && bHasFocus)
	{
		Direction = FocalPoint - Turned->GetActorLocation();
	}
	else if (IsValid(FocusActor))
	{
		// What it looks at stays the last place of an actor that goes.
		FocalPoint = FocusActor->GetActorLocation();
		Direction = FocalPoint - Turned->GetActorLocation();
	}
	const float Horizontal = GetHorizontalLength(Direction);
	if (Horizontal > FMath::KindaSmallNumber)
	{
		// Forward is -Z, and yaw grows to the left.
		const float Yaw = FMath::RadiansToDegrees(std::atan2(-Direction.x, -Direction.z));
		const float Pitch = bHasFocus ? FMath::RadiansToDegrees(std::atan2(Direction.y, Horizontal)) : 0.0f;
		const float Step = std::max(RotationRate, 0.0f) * DeltaSeconds;
		FRotator Rotation = GetControlRotation();
		Rotation.Yaw = FMath::UnwindDegrees(Rotation.Yaw +
											FMath::Clamp(FMath::FindDeltaAngleDegrees(Rotation.Yaw, Yaw), -Step, Step));
		Rotation.Pitch += FMath::Clamp(Pitch - Rotation.Pitch, -Step, Step);
		SetControlRotation(Rotation);
	}
	Turned->FaceRotation(GetControlRotation());
}
