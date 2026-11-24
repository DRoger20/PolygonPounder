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
	static constexpr uint32 CurrentVersion = 1;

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
};

/** Script lifecycle events passed to FScriptManagedApi::CallScript. */
enum class EScriptEvent : int32
{
	Start = 0,
	Update = 1,
	FixedUpdate = 2,
	/** Calls OnDestroy and frees the instance. */
	Destroy = 3,
};

/**
 * Receives one field from FScriptManagedApi::DescribeScript. Type is an EPropertyType (never Enum or ScriptFields) and
 * Value is laid out as for FScriptManagedApi::SetScriptField.
 */
using FScriptAddField = void (*)(
	void* Context, const uint8* Name, int32 NameLength, int32 Type, int32 AssetType, const void* Value, int32 Size);

struct FScriptManagedApi
{
	static constexpr uint32 CurrentVersion = 2;

	uint32 StructSize = sizeof(FScriptManagedApi);
	uint32 Version = CurrentVersion;

	/** 0 on success, negative if the assembly could not be loaded (logged). */
	int32 (*LoadScriptAssembly)(const uint8* Path, int32 Length) = nullptr;
	/** A handle to a new instance of the class, or 0 if it cannot be created (logged). */
	intptr_t (*CreateScript)(uint64 Entity, const uint8* ClassName, int32 Length) = nullptr;
	/** 0 if the event ran, 1 if the script threw (logged), negative for an unknown handle or event. */
	int32 (*CallScript)(intptr_t Script, int32 Event, float DeltaSeconds) = nullptr;
	void (*SetTime)(double TotalSeconds, float DeltaSeconds, float FixedDeltaSeconds, int64 FrameCount) = nullptr;
	int32 (*GetLiveScriptCount)() = nullptr;
	/** Frees every instance without calling OnDestroy and unloads the script assemblies. */
	void (*Shutdown)() = nullptr;
	/**
	 * Copies a saved value into a public field (or settable property) of a script instance. Type is an EPropertyType
	 * other than Enum and ScriptFields; Value holds one byte for Bool, the int32, uint32, float or floats of numbers,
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
};

/** Signature of PolygonPounder.Internal.Bridge.Initialize. */
using FScriptBridgeInitialize = int32 (*)(FScriptNativeApi* Native, FScriptManagedApi* Managed);
