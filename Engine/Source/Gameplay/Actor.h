#pragma once

#include "Core/Components.h"
#include "Gameplay/ActorComponent.h"
#include "Gameplay/ComponentRef.h"
#include "Gameplay/Delegate.h"
#include "Gameplay/GameInstance.h"
#include "Gameplay/GameTypes.h"
#include "Gameplay/Object.h"
#include "Gameplay/TimerManager.h"

#include <memory>
#include <string_view>
#include <vector>

#include "Gameplay/Actor.generated.h"

/**
 * An entity of the scene as C++ gameplay code sees it, and the base of the classes that give entities behaviour. An
 * entity gets its class in the editor (its Actor component) or by UWorld::SpawnActor. Entities without one are plain
 * AActors, made when code first asks for them, so whatever an actor touches or finds is an actor.
 *
 * Derive from it with UCLASS, and override what is needed:
 *
 * - BeginPlay when the game starts or the actor appears in it. Constructors only set members and make components: the
 *   actor has no entity yet there, so its position, the world and other actors are not available.
 * - Tick every frame, FixedTick in step with physics.
 * - EndPlay when it goes or the game ends.
 *
 * The scene keeps an actor's data, the components shown in the editor (Transform, MeshRenderer, RigidBody...), which
 * FindComponent and its sisters give access to. UActorComponents, in contrast, are code.
 */
UCLASS()
class AActor : public UObject
{
	GENERATED_BODY()

public:
	AActor();
	~AActor() override;

	// ---- What to override ----

	/** When the game starts, or the actor appears in it. All actors of the scene exist, with their properties set. */
	virtual void BeginPlay() {}

	/** Every frame, unless PrimaryActorTick says otherwise. */
	virtual void Tick(float DeltaSeconds) { (void)DeltaSeconds; }

	/**
	 * Every step of the physics simulation, right after it: 60 times a second on average, whatever the frame rate. For
	 * forces that act over time.
	 */
	virtual void FixedTick(float FixedDeltaSeconds) { (void)FixedDeltaSeconds; }

	/** When the actor or its entity is destroyed, or the game ends. Its entity may be gone already. */
	virtual void EndPlay(EEndPlayReason Reason) { (void)Reason; }

	/**
	 * The actor started to touch another, or stopped, with colliders that are solid for each other. Other is never
	 * null; when it was destroyed while it touched, it is told here one last time.
	 *
	 * NotifyImpact says where they met and how hard as well, for damage, sounds and sparks. Override it or NotifyHit,
	 * which it calls.
	 */
	virtual void NotifyImpact(const FImpact& Impact) { NotifyHit(Impact.Other); }
	virtual void NotifyHit(AActor* Other) { (void)Other; }
	virtual void NotifyEndHit(AActor* Other) { (void)Other; }

	/** The same when one of them is a trigger: Other came into this actor's collider, or left it. */
	virtual void NotifyActorBeginOverlap(AActor* Other) { (void)Other; }
	virtual void NotifyActorEndOverlap(AActor* Other) { (void)Other; }

	/**
	 * A joint broke (FJointComponent::BreakForce) that this actor has, or that held it. Joint is the actor of the
	 * entity with the Joint component.
	 */
	virtual void NotifyJointBroken(AActor* Joint) { (void)Joint; }

	/**
	 * An animation came to one of its events, such as a foot on the ground (FAnimationClip::Events), which are set in
	 * the editor's Animation panel. Model is the actor with the AnimationPlayer or AnimationLayer, this one or one
	 * below it: all actors above hear of it too. It comes in the frame after the one that showed it.
	 */
	virtual void NotifyAnimationEvent(const FString& Event, AActor* Model)
	{
		(void)Event;
		(void)Model;
	}

	// ---- The player on its button, after Unreal's UButton ----

	/**
	 * For an entity of the user interface with a Button component: the left mouse button went down on it and up again,
	 * or it was pressed with a gamepad or the keys (FButtonComponent::bDefaultFocus).
	 * To hear of it: FindActor("Play")->OnClicked.AddDynamic(this, &AMenu::StartGame), in BeginPlay.
	 */
	TMulticastDelegate<> OnClicked;
	/** It went down on it, and then up, wherever the cursor is by then. */
	TMulticastDelegate<> OnPressed;
	TMulticastDelegate<> OnReleased;
	/** The cursor came onto it, or left it; or it is the one that a gamepad or the keys choose, or no longer. */
	TMulticastDelegate<> OnHovered;
	TMulticastDelegate<> OnUnhovered;

	// ---- The actor ----

	/** The world it plays in. Null in its constructor. */
	UWorld* GetWorld() const { return World; }

	/** What lasts while levels come and go (UGameInstance): the game's own class if it is a T, else null. */
	template <typename T = UGameInstance>
	T* GetGameInstance() const
	{
		return Cast<T>(FindGameInstance());
	}

	/** Its entity in the scene. */
	FEntity GetEntity() const { return Entity; }

	/** The entity's name, as the editor shows it. */
	UFUNCTION(BlueprintPure)
	FString GetName() const;
	UFUNCTION(BlueprintCallable)
	void SetName(FString Name);

	/**
	 * Destroys the actor, its entity and the entity's children, which get their EndPlay now. The object stays until the
	 * end of the update, so the function that called this can finish.
	 */
	UFUNCTION(BlueprintCallable)
	void Destroy();

	/**
	 * Destroys the actor after some seconds of game time, or never for 0 (or less); a later call replaces an earlier
	 * one. In the constructor, where there is no world yet, it sets InitialLifeSpan.
	 */
	UFUNCTION(BlueprintCallable)
	void SetLifeSpan(float InLifespan);
	/** Seconds until SetLifeSpan destroys the actor, or 0 if it does not. */
	UFUNCTION(BlueprintPure)
	float GetLifeSpan() const;

	/** Seconds the actor lives once it begins to play, or 0 for ever: set it in the constructor. */
	float InitialLifeSpan = 0.0f;

	/** The actor of its entity's parent, or null. */
	UFUNCTION(BlueprintPure)
	AActor* GetAttachParentActor() const;
	/** The actors of the entities directly below its entity, such as the name over a character. */
	std::vector<AActor*> GetAttachedActors() const;

	/**
	 * Moves the entity below another's, or to the top of the scene (null), keeping its place in the world. False if
	 * Parent is the actor itself or below it.
	 */
	UFUNCTION(BlueprintCallable)
	bool AttachToActor(AActor* Parent);

	// ---- Where it is, in the world ----

	UFUNCTION(BlueprintPure)
	FVector GetActorLocation() const;
	UFUNCTION(BlueprintPure)
	FRotator GetActorRotation() const;
	FQuat GetActorQuat() const;
	UFUNCTION(BlueprintPure)
	FVector GetActorScale3D() const;

	UFUNCTION(BlueprintCallable)
	void SetActorLocation(const FVector& Location);
	UFUNCTION(BlueprintCallable)
	void SetActorRotation(const FRotator& Rotation);
	void SetActorRotation(const FQuat& Rotation);
	void SetActorLocationAndRotation(const FVector& Location, const FQuat& Rotation);
	UFUNCTION(BlueprintCallable)
	void SetActorScale3D(const FVector& Scale);

	UFUNCTION(BlueprintCallable)
	void AddActorWorldOffset(const FVector& Offset);
	/** Moves along its own axes: -Z is forward, +X right, +Y up. */
	UFUNCTION(BlueprintCallable)
	void AddActorLocalOffset(const FVector& Offset);
	/** Turns around the world's axes. */
	UFUNCTION(BlueprintCallable)
	void AddActorWorldRotation(const FRotator& Rotation);
	/** Turns around its own axes. */
	UFUNCTION(BlueprintCallable)
	void AddActorLocalRotation(const FRotator& Rotation);

	UFUNCTION(BlueprintPure)
	FVector GetActorForwardVector() const;
	UFUNCTION(BlueprintPure)
	FVector GetActorRightVector() const;
	UFUNCTION(BlueprintPure)
	FVector GetActorUpVector() const;

	/** Metres between the two. */
	UFUNCTION(BlueprintPure)
	float GetDistanceTo(const AActor* Other) const;

	/** Metres per second: its character's or rigid body's (FCharacterComponent, FRigidBodyComponent), or none. */
	UFUNCTION(BlueprintPure)
	FVector GetVelocity() const;

	/** How far its collider reaches to the sides, in metres: 0 without one, or with one made from a mesh. */
	UFUNCTION(BlueprintPure)
	float GetSimpleCollisionRadius() const;

	// ---- The components the scene keeps (structs, such as FRigidBodyComponent) ----

	/** Finds one; false if the entity has none. */
	template <typename T>
	TComponentRef<T> FindComponent() const
	{
		return Scene != nullptr ? TComponentRef<T>(*Scene, Entity) : TComponentRef<T>();
	}

	/** Finds the first one on the entity or below it, such as the AnimationPlayer of its model; false if there is none.
	 */
	template <typename T>
	TComponentRef<T> FindComponentInChildren() const
	{
		std::vector<FEntity> Remaining;
		if (HasEntity())
		{
			Remaining.push_back(Entity);
		}
		while (!Remaining.empty())
		{
			const FEntity Next = Remaining.back();
			Remaining.pop_back();
			if (Scene->GetRegistry().HasComponent<T>(Next))
			{
				return TComponentRef<T>(*Scene, Next);
			}
			// In the hierarchy's order: the first child is the next to look at.
			const std::vector<FEntity>& Children = Scene->GetChildren(Next);
			Remaining.insert(Remaining.end(), Children.rbegin(), Children.rend());
		}
		return TComponentRef<T>();
	}

	/** Adds one unless the entity has it. */
	template <typename T>
	TComponentRef<T> AddComponent()
	{
		PP_CHECKF(HasEntity(), "The actor has no entity to add a component to (constructors run before it has one)");
		if (!Scene->GetRegistry().HasComponent<T>(Entity))
		{
			Scene->GetRegistry().AddComponent<T>(Entity);
		}
		return TComponentRef<T>(*Scene, Entity);
	}

	template <typename T>
	void RemoveComponent()
	{
		if (HasEntity())
		{
			Scene->GetRegistry().RemoveComponent<T>(Entity);
		}
	}

	// ---- The components that are code (classes deriving from UActorComponent) ----

	/** Makes a component every actor of this class has. Only in constructors. */
	template <typename T>
	T* CreateDefaultSubobject(std::string_view Name)
	{
		static_assert(std::is_base_of_v<UActorComponent, T>, "Only actor components can be part of an actor");
		return static_cast<T*>(AddNewComponent(T::StaticClass(), Name));
	}

	/** Adds a component. Its BeginPlay runs before this returns while the actor plays, or else with the actor's. */
	template <typename T>
	T* AddComponentByClass()
	{
		static_assert(std::is_base_of_v<UActorComponent, T>, "Only actor components can be part of an actor");
		return static_cast<T*>(AddComponentByClass(T::StaticClass()));
	}
	UActorComponent* AddComponentByClass(const UClass* Class);

	/** The first component that is a T, or null. */
	template <typename T>
	T* FindComponentByClass() const
	{
		return static_cast<T*>(FindComponentByClass(T::StaticClass()));
	}
	UActorComponent* FindComponentByClass(const UClass* Class) const;

	// ---- Physics ----

	/**
	 * Newtons, for the next physics step: call it in FixedTick to push steadily. Like AddImpulse it returns false if
	 * the actor has no body that forces move.
	 */
	UFUNCTION(BlueprintCallable)
	bool AddForce(const FVector& Force);
	/** An instant change of momentum, in kg m/s. */
	UFUNCTION(BlueprintCallable)
	bool AddImpulse(const FVector& Impulse);

	FTickFunction PrimaryActorTick;

private:
	friend class UWorld;

	/** False in the constructor, and once the entity is gone: it then is nowhere, and changes do nothing. */
	bool HasEntity() const;
	/** The entity's own transform, relative to its parent, or null. */
	FTransformComponent* FindTransform() const;
	/** Makes a component object, which has not begun to play yet. */
	UActorComponent* AddNewComponent(const UClass* ComponentClass, std::string_view Name);
	void LifeSpanExpired() { Destroy(); }
	UGameInstance* FindGameInstance() const;

	UWorld* World = nullptr;
	FScene* Scene = nullptr;
	FEntity Entity = NullEntity;
	std::vector<std::unique_ptr<UActorComponent>> Components;
	FTimerHandle LifeSpanTimer;
	bool bHasBegunPlay = false;
};
