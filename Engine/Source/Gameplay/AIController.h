#pragma once

#include "Core/NavigationTypes.h"
#include "Gameplay/Controller.h"
#include "Gameplay/Delegate.h"

#include "Gameplay/AIController.generated.h"

/** What became of asking an AI controller to move its pawn. */
enum class EPathFollowingRequestResult : uint8
{
	/** There is no way, or no pawn to go it: it stays where it is, and OnMoveCompleted is not called. */
	Failed,
	/** It is there already. The move is completed in the next frame, with Success. */
	AlreadyAtGoal,
	/** It is on its way. */
	RequestSuccessful,
};

/** How a move ended. */
enum class EPathFollowingResult : uint8
{
	/** The pawn reached the goal. */
	Success,
	/** Something is in the way, or the way ends before the goal. */
	Blocked,
	/** StopMovement was called, or the pawn or the goal is gone. */
	Aborted,
};

/** What an AI controller does about moving. */
enum class EPathFollowingStatus : uint8
{
	Idle,
	Moving,
};

/**
 * A controller that is code, after Unreal's: enemies, animals and crowds. It moves its pawn over the scene's nav mesh
 * (FNavMeshBoundsComponent) with the movement input a player would give it, so it needs a pawn that moves with that,
 * such as ACharacter. It steps around other characters on its way. To give pawns one of their own, name its class as
 * their APawn::AIControllerClass.
 *
 *     void AGuardController::OnPossess(APawn* InPawn) { MoveToLocation(FVector(10.0f, 0.0f, 0.0f)); }
 *     void AGuardController::OnMoveCompleted(EPathFollowingResult Result) { ... where to go next ... }
 *
 * It looks where it goes, or at its focus, and its pawn turns with it (APawn::bUseControllerRotationYaw).
 */
UCLASS(NotPlaceable)
class AAIController : public AController
{
	GENERATED_BODY()

public:
	/** Degrees per second that it turns at. */
	UPROPERTY(EditAnywhere)
	float RotationRate = 540.0f;

	/**
	 * Goes to a place, on the shortest way around what does not move. A move it is on is given up for this one, without
	 * OnMoveCompleted.
	 *
	 * AcceptanceRadius is how near to it the pawn's middle has to get, in metres; below 0, as near as it can without
	 * turning back and forth. With bStopOnOverlap it is enough that its collider does. Without bUsePathfinding it goes
	 * straight there, whatever is in the way. Without bAllowPartialPath it fails if there is no way all the way.
	 */
	EPathFollowingRequestResult MoveToLocation(const FVector& Dest,
											   float AcceptanceRadius = -1.0f,
											   bool bStopOnOverlap = true,
											   bool bUsePathfinding = true,
											   bool bAllowPartialPath = true);

	/** Goes to an actor, following it as it moves. With bStopOnOverlap, until their colliders touch. */
	EPathFollowingRequestResult MoveToActor(AActor* GoalToFollow,
											float AcceptanceRadius = -1.0f,
											bool bStopOnOverlap = true,
											bool bUsePathfinding = true,
											bool bAllowPartialPath = true);

	/**
	 * Goes to a place, on the shortest way around what does not move. False if there is no way, or no pawn to go it;
	 * OnMoveEnded says when it is over. It is MoveToLocation for Blueprints.
	 */
	UFUNCTION(BlueprintCallable)
	bool StartMoveToLocation(const FVector& Destination, float AcceptanceRadius = -1.0f);
	/** Goes to an actor, following it as it moves, in the same way. */
	UFUNCTION(BlueprintCallable)
	bool StartMoveToActor(AActor* GoalToFollow, float AcceptanceRadius = -1.0f);

	/** Gives up the move it is on, if any: OnMoveCompleted is called with Aborted. */
	UFUNCTION(BlueprintCallable)
	void StopMovement();

	UFUNCTION(BlueprintPure)
	bool IsMoving() const { return bMoving; }
	EPathFollowingStatus GetMoveStatus() const
	{
		return bMoving ? EPathFollowingStatus::Moving : EPathFollowingStatus::Idle;
	}
	/** Where the move it is on goes, or the last one went. */
	UFUNCTION(BlueprintPure)
	FVector GetImmediateMoveDestination() const { return Goal; }
	/** The way it goes, from where the pawn was when it was found. */
	const FNavigationPath& GetPath() const { return Path; }

	/** A move ended. The next one can be started here. */
	virtual void OnMoveCompleted(EPathFollowingResult Result) { (void)Result; }
	/** The same for others, such as its pawn. */
	TMulticastDelegate<EPathFollowingResult> ReceiveMoveCompleted;

	/** A move ended, at its goal or not. The next one can be started here. */
	UFUNCTION(BlueprintImplementableEvent)
	void OnMoveEnded(bool bSuccess);

	/** Looks at an actor from now on, also while it moves; null is the same as ClearFocus. */
	UFUNCTION(BlueprintCallable)
	void SetFocus(AActor* NewFocus);
	/** Looks at a point of the world from now on. */
	UFUNCTION(BlueprintCallable)
	void SetFocalPoint(const FVector& NewFocus);
	/** Looks where it goes again. */
	UFUNCTION(BlueprintCallable)
	void ClearFocus();
	/** The actor it looks at, or null. */
	UFUNCTION(BlueprintPure)
	AActor* GetFocusActor() const { return FocusActor; }

	/** For the world, every frame that is not paused, before the actors tick: moves and turns its pawn. */
	void TickMovement(float DeltaSeconds);

private:
	/** What a move was asked to be like, as MoveToLocation has it. */
	struct FMoveRequest
	{
		float AcceptanceRadius = -1.0f;
		bool bStopOnOverlap = true;
		bool bUsePathfinding = true;
		bool bAllowPartialPath = true;
	};

	EPathFollowingRequestResult StartMove(const FVector& Dest, AActor* NewGoalActor, const FMoveRequest& NewRequest);
	/** Finds the way from the pawn to Goal; false if there is none, or none as was asked for. */
	bool FindPath();
	/** Goes on towards the goal; false if that ended the move. */
	bool FollowPath(float DeltaSeconds);
	/** Looks again for the way if it is out of date by now; false if there is none any more. */
	bool RefreshPath(float DeltaSeconds);
	/** The pawn is as near to the goal as was asked for. */
	bool IsAtGoal() const;
	/** It has not got anywhere for a while. */
	bool IsBlocked(float DeltaSeconds);
	void FinishMove(EPathFollowingResult Result);
	void TurnPawn(float DeltaSeconds);
	/**
	 * Which way to go so as not to run into other characters: Direction, unless they are in the way. DistanceToGo is
	 * how far away the end of the path is: those behind it are not in the way.
	 */
	FVector AvoidCharacters(const FVector& Direction, float DistanceToGo) const;
	/** The way from the pawn to a point, along the ground unless it flies. */
	FVector GetWayTo(const FVector& Point) const;

	UPROPERTY()
	AActor* GoalActor = nullptr;
	UPROPERTY()
	AActor* FocusActor = nullptr;
	/** The pawn that the move is for. */
	UPROPERTY()
	APawn* MovingPawn = nullptr;

	FMoveRequest Request;
	FVector Goal{0.0f};
	bool bMoving = false;
	/** The goal is an actor, which can go. */
	bool bFollowsActor = false;

	FNavigationPath Path;
	/** The point of the path that it goes to. */
	size_t NextPoint = 0;
	/** The nav mesh that the path is from (INavigationSystem::GetBuildCount). */
	uint64 PathBuild = 0;
	/** Where the goal was when the path was found. */
	FVector PathGoal{0.0f};
	/** Until it may look for the way again: many controllers doing that every frame would take long. */
	float SecondsUntilRefresh = 0.0f;

	/** A place that it has been near for some seconds. */
	FVector RestingPlace{0.0f};
	float RestingSeconds = 0.0f;

	FVector FocalPoint{0.0f};
	bool bHasFocus = false;
	/** Where it goes, to be looked at; 0 when it does not. */
	FVector MoveDirection{0.0f};
};
