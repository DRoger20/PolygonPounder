#pragma once

#include "Core/CoreTypes.h"

#include <cstdint>

/*
 * The two function tables exchanged between the native script host and the managed engine assembly. Their layouts
 * must match NativeApi (Engine/Managed/PolygonPounder.Scripting/Internal/NativeApi.cs) and ManagedApi
 * (Internal/Bridge.cs) field for field; bump the version constants on both sides whenever one changes. All
 * functions use the C calling convention. Strings are UTF-8 with an explicit length, never NUL terminated.
 *
 * Entities cross the boundary as 64-bit handles: generation in the high 32 bits, index plus one in the low 32 bits,
 * so 0 is the null entity on both sides.
 */

#if defined(_WIN32) && !defined(_WIN64)
#error "C# scripting supports 64-bit targets only"
#endif

/** Status codes returned by the native functions. */
enum class EScriptStatus : int32
{
	Ok = 0,
	InvalidEntity = -1,
	MissingComponent = -2,
	InvalidArgument = -3,
};

struct FScriptNativeApi
{
	static constexpr uint32 CurrentVersion = 16;

	uint32 StructSize = sizeof(FScriptNativeApi);
	uint32 Version = CurrentVersion;

	void (*Log)(int32 Verbosity, const uint8* Message, int32 Length);

	uint64 (*CreateEntity)(const uint8* Name, int32 Length);
	void (*DestroyEntity)(uint64 Entity);
	uint8 (*IsEntityValid)(uint64 Entity);
	uint64 (*FindEntityByName)(const uint8* Name, int32 Length);
	int32 (*GetEntityName)(uint64 Entity, const uint8** OutData, int32* OutLength);
	int32 (*SetEntityName)(uint64 Entity, const uint8* Name, int32 Length);
	uint64 (*GetParent)(uint64 Entity);
	int32 (*SetParent)(uint64 Entity, uint64 Parent);
	int32 (*GetChildCount)(uint64 Entity);
	uint64 (*GetChild)(uint64 Entity, int32 Index);
	int32 (*GetWorldMatrix)(uint64 Entity, float* OutMatrix);

	int32 (*FindComponentType)(const uint8* Name, int32 Length, uint32* OutTypeId);
	int32 (*FindProperty)(uint32 TypeId, const uint8* Name, int32 Length);
	int32 (*HasComponent)(uint64 Entity, uint32 TypeId);
	int32 (*AddComponent)(uint64 Entity, uint32 TypeId);
	int32 (*RemoveComponent)(uint64 Entity, uint32 TypeId);
	int32 (*GetProperty)(uint64 Entity, uint32 TypeId, int32 Property, void* OutValue, int32 Size);
	int32 (*SetProperty)(uint64 Entity, uint32 TypeId, int32 Property, const void* Value, int32 Size);
	int32 (*GetStringProperty)(uint64 Entity, uint32 TypeId, int32 Property, const uint8** OutData, int32* OutLength);
	int32 (*SetStringProperty)(uint64 Entity, uint32 TypeId, int32 Property, const uint8* Data, int32 Length);

	uint32 (*LoadAsset)(int32 AssetType, const uint8* Reference, int32 Length);
	int32 (*GetAssetPath)(int32 AssetType, uint32 Id, const uint8** OutData, int32* OutLength);
	uint64 (*Instantiate)(const uint8* Prefab, int32 Length, uint64 Parent);

	/** Query 0: held, 1: pressed this frame, 2: released this frame. */
	uint8 (*GetKeyState)(int32 Key, int32 Query);
	uint8 (*GetMouseButtonState)(int32 Button, int32 Query);
	/** Writes six doubles: cursor position x, y, cursor delta x, y, scroll x, y. */
	void (*GetMouseState)(double* OutState);
	/** Query as for keys. */
	uint8 (*GetGamepadButtonState)(int32 Button, int32 Query);
	/** Where a stick or trigger is, 0 for an unknown axis. */
	float (*GetGamepadAxis)(int32 Axis);
	/** Query 0: a gamepad is connected, 1: the player used it last, rather than keyboard and mouse. */
	uint8 (*GetGamepadState)(int32 Query);
	/** Whether the game has the mouse to itself: the cursor hidden and held in the window. */
	int32 (*GetMouseCaptured)();
	/** Asks for it, or lets the mouse go. Logs a warning without a session that could. */
	void (*SetMouseCaptured)(int32 bCaptured);

	/*
	 * Physics. Vectors are three floats. Every function returns InvalidArgument when the host has no physics world
	 * or an input is not finite (or a distance or radius is negative).
	 */

	/**
	 * Closest non-trigger hit along a ray from Origin in Direction (any length but zero) within MaxDistance, ignoring
	 * IgnoreEntity (0 for none) and colliders in none of the Layers. Returns 1 and writes two entities (the body's and
	 * the collider's) and seven floats (position, normal, distance) for a hit, 0 for none.
	 */
	int32 (*Raycast)(const float* Origin,
					 const float* Direction,
					 float MaxDistance,
					 uint64 IgnoreEntity,
					 uint32 Layers,
					 uint64* OutEntities,
					 float* OutHit);
	/**
	 * Number of entities whose colliders overlap the sphere and are in one of the Layers; *OutEntities stays valid
	 * until the next call.
	 */
	int32 (*OverlapSphere)(const float* Center, float Radius, uint32 Layers, const uint64** OutEntities);
	/**
	 * Kind 0 adds a force, 1 an impulse, 2 a torque and 3 an angular impulse. MissingComponent if the entity has
	 * no physics body (bodies are created by the next physics step).
	 */
	int32 (*AddForce)(uint64 Entity, int32 Kind, const float* Vector);
	int32 (*GetGravity)(float* OutGravity);
	int32 (*SetGravity)(const float* Gravity);

	/* Audio. Every function returns InvalidArgument when the host has no audio engine. */

	/**
	 * Action 0 plays the entity's AudioSource from the start, 1 stops it, 2 pauses it and 3 resumes it. Returns Ok, 1
	 * if Play could not start (its sound is not loaded, or every voice is busy), InvalidEntity, or MissingComponent if
	 * the entity has no AudioSource.
	 */
	int32 (*ControlAudioSource)(uint64 Entity, int32 Action);
	/** Whether the entity's source is playing and paused, and how many seconds it has played; fails as above. */
	int32 (*GetAudioSourceState)(uint64 Entity, uint8* OutPlaying, uint8* OutPaused, double* OutPosition);
	/**
	 * Plays a sound once, at Position (three floats) or unpanned if Position is null. Returns 1 if it plays and 0 if
	 * it cannot (unknown sound, every voice busy); InvalidArgument also for a negative or non-finite volume or
	 * position. Group is an ESoundGroup.
	 */
	int32 (*PlayOneShot)(uint32 Sound, float Volume, int32 Group, const float* Position);
	/** Seconds at normal pitch; InvalidArgument also for a sound that is not loaded. */
	int32 (*GetSoundDuration)(uint32 Sound, double* OutSeconds);
	int32 (*GetMasterVolume)(float* OutVolume);
	/** InvalidArgument also for a negative or non-finite volume. */
	int32 (*SetMasterVolume)(float Volume);
	/** The same for the sounds of an ESoundGroup. */
	int32 (*GetGroupVolume)(int32 Group, float* OutVolume);
	int32 (*SetGroupVolume)(int32 Group, float Volume);

	/*
	 * The entity's script list (FScriptComponent::Scripts). Changes take effect in the next update, which creates or
	 * destroys the instances.
	 */

	/** Appends a script of the class, adding the Script component if needed. InvalidArgument for an empty name. */
	int32 (*AddScript)(uint64 Entity, const uint8* ClassName, int32 Length);
	/** Removes the first script of the class: returns 1 if there was one, 0 if not, or InvalidEntity. */
	int32 (*RemoveScript)(uint64 Entity, const uint8* ClassName, int32 Length);
	/** Number of scripts in the list (0 without a Script component), or InvalidEntity. */
	int32 (*GetScriptCount)(uint64 Entity);
	/** The class of script Index; InvalidArgument for an index out of range. Valid until the next call. */
	int32 (*GetScriptClass)(uint64 Entity, int32 Index, const uint8** OutData, int32* OutLength);

	/**
	 * Application.Quit: asks whatever runs the session to end it (FScriptHost::SetLoop). Returns 1 if something does,
	 * or 0 (after logging a warning) if nothing does.
	 */
	int32 (*RequestQuit)();

	/** Application.IsPaused: 1 or 0; setting it without anything that runs the session only logs a warning. */
	int32 (*GetPaused)();
	void (*SetPaused)(int32 bPaused);

	/**
	 * Scene.Load and Scene.Restart: asks whatever runs the session to play a scene of the project, or this one anew
	 * (FScriptHost::SetLoop). Return 1, or 0 after logging why.
	 */
	int32 (*LoadScene)(const uint8* Path, int32 Length);
	int32 (*RestartScene)();
	/** The path of the scene that plays; empty if it has none. Valid until the next call. */
	void (*GetScenePath)(const uint8** OutData, int32* OutLength);
	/** Scene.Preload: begins to read a scene or prefab in the background. Returns 1, or 0 after logging why. */
	int32 (*PreloadScene)(const uint8* Path, int32 Length);
	/** Scene.GetPreloadProgress and Scene.LoadingProgress (FLevelLoader), from 0 to 1. */
	float (*GetPreloadProgress)(const uint8* Path, int32 Length);
	float (*GetLoadingProgress)();

	/** Writes a saved game's document into a slot (FSaveGameStore::SaveText). Returns 1, or 0 after logging why. */
	int32 (*SaveGame)(const uint8* Slot, int32 SlotLength, const uint8* Text, int32 TextLength);
	/** The document in a slot: returns 1, or 0 if there is none that can be read. Valid until the next call. */
	int32 (*LoadGame)(const uint8* Slot, int32 SlotLength, const uint8** OutData, int32* OutLength);
	int32 (*HasSavedGame)(const uint8* Slot, int32 SlotLength);
	/** Returns 1 if the slot had a game, or 0. */
	int32 (*DeleteSavedGame)(const uint8* Slot, int32 SlotLength);
	/** The names of the slots that have a game, one per line. Valid until the next call. */
	void (*GetSaveSlots)(const uint8** OutData, int32* OutLength);

	/*
	 * Navigation. Points are three floats. Every function returns InvalidArgument when the host has no navigation
	 * system or an input is not finite (or a radius is negative).
	 */

	/** 1 if the scene has a nav mesh, or 0. */
	int32 (*HasNavMesh)();
	/**
	 * The way from one point to another: the number of its points, three floats each, valid until the next call; 0 if
	 * there is none. *bOutPartial is 1 if it does not lead all the way.
	 */
	int32 (*FindPath)(const float* Start, const float* End, const float** OutPoints, int32* bOutPartial);
	/** Returns 1 and the nearest place on the nav mesh within Extent of a point, or 0. */
	int32 (*ProjectPointToNavigation)(const float* Point, const float* Extent, float* OutLocation);
	/** Returns 1 and where the wall or edge is, or 0 and the end if none is between the points. */
	int32 (*NavigationRaycast)(const float* Start, const float* End, float* OutLocation);
	/** Returns 1 and any place on the nav mesh, reachable from Origin within Radius unless Origin is null; or 0. */
	int32 (*GetRandomNavigationPoint)(const float* Origin, float Radius, float* OutLocation);

	/** Returns 1 and the height of the ground of a landscape at a place, or 0 if there is none. */
	int32 (*GetLandscapeHeight)(const float* Location, float* OutHeight);
};

/** Script lifecycle events passed to FScriptManagedApi::CallScript. */
enum class EScriptEvent : int32
{
	Start = 0,
	Update = 1,
	FixedUpdate = 2,
	/** Calls OnDestroy and frees the instance. */
	Destroy = 3,
	/**
	 * The collision events, passed to FScriptManagedApi::CallScriptWithEntity with the other entity, but for
	 * CollisionEnter, which has CallScriptWithCollision.
	 */
	CollisionEnter = 4,
	CollisionExit = 5,
	TriggerEnter = 6,
	TriggerExit = 7,
	/** Calls OnReloaded on an instance that replaces a started one after a hot reload. */
	Reloaded = 8,
	/** What the mouse does to a button (EButtonEvent), passed to CallScriptWithEntity with the button's entity. */
	ButtonHovered = 9,
	ButtonUnhovered = 10,
	ButtonPressed = 11,
	ButtonReleased = 12,
	ButtonClicked = 13,
	/** In place of Update while the game is paused. */
	PausedUpdate = 14,
	/** A joint broke, passed to CallScriptWithEntity with the joint's entity. */
	JointBroken = 15,
	/** An animation came to one of its events, passed to CallScriptWithText. */
	AnimationEvent = 16,
};

/**
 * Receives one field from FScriptManagedApi::DescribeScript. Type is an EPropertyType (never Enum or Scripts) and
 * Value is laid out as for FScriptManagedApi::SetScriptField.
 */
using FScriptAddField = void (*)(
	void* Context, const uint8* Name, int32 NameLength, int32 Type, int32 AssetType, const void* Value, int32 Size);

/** Receives one name from FScriptManagedApi::ListScriptClasses. */
using FScriptAddName = void (*)(void* Context, const uint8* Name, int32 NameLength);

struct FScriptManagedApi
{
	static constexpr uint32 CurrentVersion = 16;

	uint32 StructSize = sizeof(FScriptManagedApi);
	uint32 Version = CurrentVersion;

	/** 0 on success, negative if the assembly could not be loaded (logged). */
	int32 (*LoadScriptAssembly)(const uint8* Path, int32 Length) = nullptr;
	/** A handle to a new instance of the class, or 0 if it cannot be created (logged). */
	intptr_t (*CreateScript)(uint64 Entity, const uint8* ClassName, int32 Length) = nullptr;
	/** 0 if the event ran, 1 if the script threw (logged), negative for an unknown handle or event. */
	int32 (*CallScript)(intptr_t Script, int32 Event, float DeltaSeconds) = nullptr;
	/** UnpausedSeconds counts those the game was paused, which TotalSeconds does not. */
	void (*SetTime)(double TotalSeconds,
					double UnpausedSeconds,
					float DeltaSeconds,
					float FixedDeltaSeconds,
					int64 FrameCount) = nullptr;
	int32 (*GetLiveScriptCount)() = nullptr;
	/** Frees every instance without calling OnDestroy and unloads the script assemblies. */
	void (*Shutdown)() = nullptr;
	/**
	 * Copies a saved value into a public field (or settable property) of a script instance. Type is an EPropertyType
	 * other than Enum and Scripts; Value holds one byte for Bool, the int32, uint32, float or floats of numbers,
	 * vectors and quaternions, a uint64 handle for Entity, a uint32 asset id of AssetType (an EAssetType) for Asset,
	 * and UTF-8 text for String; Size is its length in bytes. Returns 0 if the field was set, 1 if the value was
	 * skipped (logged: no such field, a field of another type, or a setter that threw), and negative for an unknown
	 * script or a malformed value.
	 */
	int32 (*SetScriptField)(intptr_t Script,
							const uint8* Name,
							int32 NameLength,
							int32 Type,
							int32 AssetType,
							const void* Value,
							int32 Size) = nullptr;
	/**
	 * Calls AddField(Context, ...) for every public field of a script class, with its default value, in the order
	 * scripts receive them. Returns 0 on success, negative if the class is unknown or cannot be created (logged).
	 */
	int32 (*DescribeScript)(const uint8* ClassName, int32 Length, void* Context, FScriptAddField AddField) = nullptr;
	/**
	 * Runs an event that is about another entity (the collision and button events of EScriptEvent) with that entity's
	 * handle. Returns as CallScript does.
	 */
	int32 (*CallScriptWithEntity)(intptr_t Script, int32 Event, uint64 Other) = nullptr;
	/**
	 * Runs CollisionEnter. Entities are the other one, the one with the script's collider and the one with the other
	 * collider; Hit is the position, the normal towards the script's entity, the speed and the impulse. Returns as
	 * CallScript does.
	 */
	int32 (*CallScriptWithCollision)(intptr_t Script, const uint64* Entities, const float* Hit) = nullptr;

	/** Calls an event that comes with a text, in UTF-8, and an entity. */
	int32 (*CallScriptWithText)(intptr_t Script, int32 Event, const char* Text, int32 Length, uint64 Entity) = nullptr;
	/**
	 * Calls AddField for every script field of a live instance with its current value, as DescribeScript does for a
	 * class. Returns 0 on success, negative for an unknown script or a getter that threw (logged).
	 */
	int32 (*CaptureScriptFields)(intptr_t Script, void* Context, FScriptAddField AddField) = nullptr;
	/**
	 * Frees every instance without calling OnDestroy and unloads the script assemblies; the host keeps running and
	 * may load them again. Every script handle becomes invalid.
	 */
	void (*UnloadScripts)() = nullptr;
	/**
	 * Collects garbage a few times, then returns how many unloaded script load contexts are still alive because
	 * something references their types (0 when unloading released everything).
	 */
	int32 (*GetUnloadingContextCount)() = nullptr;
	/**
	 * Calls AddName with the full name of every script class the loaded assemblies define (the classes CreateScript
	 * accepts), in ordinal order. Returns 0 on success, negative if listing failed (logged).
	 */
	int32 (*ListScriptClasses)(void* Context, FScriptAddName AddName) = nullptr;
};

/** Signature of PolygonPounder.Internal.Bridge.Initialize. */
using FScriptBridgeInitialize = int32 (*)(FScriptNativeApi* Native, FScriptManagedApi* Managed);
