#include "Scripting/ScriptHost.h"

#include "Core/Assert.h"
#include "Core/Components.h"
#include "Core/LevelLoader.h"
#include "Core/Log.h"
#include "Core/PrefabSpawner.h"
#include "Core/ProjectScene.h"
#include "Core/SaveGameStore.h"
#include "Core/WidgetInput.h"
#include "Platform/DynamicLibrary.h"
#include "Platform/Input.h"
#include "Scripting/ScriptNativeApi.h"

#include <coreclr_delegates.h>
#include <hostfxr.h>
#include <nethost.h>

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#define PP_DOTNET_TEXT(Text) L##Text
#else
#define PP_DOTNET_TEXT(Text) Text
#endif

static_assert(sizeof(glm::quat) == 4 * sizeof(float), "Quaternions cross into C# as four floats");
static_assert(sizeof(intptr_t) == 8, "C# scripting supports 64-bit targets only");

namespace
{
using FDotNetString = std::basic_string<char_t>;

EScriptEvent ToScriptEvent(EButtonEvent Event)
{
	switch (Event)
	{
		case EButtonEvent::Hovered:
			return EScriptEvent::ButtonHovered;
		case EButtonEvent::Unhovered:
			return EScriptEvent::ButtonUnhovered;
		case EButtonEvent::Pressed:
			return EScriptEvent::ButtonPressed;
		case EButtonEvent::Released:
			return EScriptEvent::ButtonReleased;
		case EButtonEvent::Clicked:
			break;
	}
	return EScriptEvent::ButtonClicked;
}

std::string ToUtf8(const std::filesystem::path& Path)
{
	const std::u8string Utf8 = Path.u8string();
	return std::string(Utf8.begin(), Utf8.end());
}

std::string_view ToView(const uint8* Data, int32 Length)
{
	return Data != nullptr && Length > 0 ? std::string_view(reinterpret_cast<const char*>(Data), size_t(Length))
										 : std::string_view();
}

int32 ToStatus(EScriptStatus Status)
{
	return static_cast<int32>(Status);
}

// ---- The .NET runtime: started once per process, never unloaded ----

/** hostfxr and the runtime delegates. The library is deliberately never unloaded: the runtime cannot be. */
struct FDotNetRuntime
{
	FDynamicLibrary* HostFxr = nullptr;
	hostfxr_initialize_for_runtime_config_fn InitializeForRuntimeConfig = nullptr;
	hostfxr_get_runtime_delegate_fn GetRuntimeDelegate = nullptr;
	hostfxr_close_fn Close = nullptr;
	hostfxr_set_error_writer_fn SetErrorWriter = nullptr;
	load_assembly_fn LoadAssembly = nullptr;
	get_function_pointer_fn GetFunctionPointer = nullptr;
};

FDotNetRuntime GRuntime;

void HOSTFXR_CALLTYPE WriteHostError(const char_t* Message)
{
	PP_LOG(Script, Error, ".NET host: %s", ToUtf8(std::filesystem::path(Message)).c_str());
}

/**
 * Where hostfxr is, which starts the .NET that it is a part of: in the folder DotNetRoot, or if that is empty in the
 * installed one (DOTNET_ROOT, the registered install location, or the default install folder). An empty path, with
 * nethost's error code, if it is not found.
 */
std::filesystem::path FindHostFxr(const std::filesystem::path& DotNetRoot, int32& OutResult)
{
	const FDotNetString Root = DotNetRoot.native();
	const get_hostfxr_parameters Parameters{
		sizeof(get_hostfxr_parameters), nullptr, Root.empty() ? nullptr : Root.c_str()};
	std::vector<char_t> Buffer(1024);
	size_t BufferSize = Buffer.size();
	int32 Result = get_hostfxr_path(Buffer.data(), &BufferSize, &Parameters);
	if (Result != 0 && BufferSize > Buffer.size())
	{
		Buffer.resize(BufferSize);
		Result = get_hostfxr_path(Buffer.data(), &BufferSize, &Parameters);
	}
	OutResult = Result;
	return Result == 0 ? std::filesystem::path(FDotNetString(Buffer.data())) : std::filesystem::path();
}

bool LoadHostFxr(const std::filesystem::path& DotNetRoot)
{
	if (GRuntime.HostFxr != nullptr)
	{
		return true;
	}

	int32 FindResult = 0;
	const std::filesystem::path HostFxrPath = FindHostFxr(DotNetRoot, FindResult);
	if (HostFxrPath.empty())
	{
		PP_LOG(Script,
			   Error,
			   "Cannot find the .NET runtime (hostfxr, error 0x%08x). Install .NET 10 or set DOTNET_ROOT",
			   static_cast<uint32>(FindResult));
		return false;
	}

	std::string Error;
	std::unique_ptr<FDynamicLibrary> Library = FDynamicLibrary::Load(HostFxrPath, &Error);
	if (!Library)
	{
		PP_LOG(Script, Error, "Cannot load %s: %s", ToUtf8(HostFxrPath).c_str(), Error.c_str());
		return false;
	}
	FDotNetRuntime Runtime;
	Runtime.InitializeForRuntimeConfig =
		Library->FindFunction<hostfxr_initialize_for_runtime_config_fn>("hostfxr_initialize_for_runtime_config");
	Runtime.GetRuntimeDelegate = Library->FindFunction<hostfxr_get_runtime_delegate_fn>("hostfxr_get_runtime_delegate");
	Runtime.Close = Library->FindFunction<hostfxr_close_fn>("hostfxr_close");
	Runtime.SetErrorWriter = Library->FindFunction<hostfxr_set_error_writer_fn>("hostfxr_set_error_writer");
	if (Runtime.InitializeForRuntimeConfig == nullptr || Runtime.GetRuntimeDelegate == nullptr ||
		Runtime.Close == nullptr || Runtime.SetErrorWriter == nullptr)
	{
		PP_LOG(Script,
			   Error,
			   "%s is missing hosting functions (.NET 10 or newer is required)",
			   ToUtf8(HostFxrPath).c_str());
		return false;
	}
	Runtime.HostFxr = Library.release();
	GRuntime = Runtime;
	return true;
}

bool StartRuntime(const std::filesystem::path& RuntimeConfig)
{
	if (GRuntime.LoadAssembly != nullptr)
	{
		return true;
	}
	GRuntime.SetErrorWriter(&WriteHostError);
	hostfxr_handle Context = nullptr;
	const FDotNetString ConfigPath = RuntimeConfig.native();
	const int32 Result = GRuntime.InitializeForRuntimeConfig(ConfigPath.c_str(), nullptr, &Context);
	// 0 started the runtime; 1 and 2 mean it was already running in this process.
	bool bStarted = Result >= 0 && Context != nullptr;
	if (bStarted)
	{
		bStarted = GRuntime.GetRuntimeDelegate(
					   Context, hdt_load_assembly, reinterpret_cast<void**>(&GRuntime.LoadAssembly)) == 0 &&
				   GRuntime.GetRuntimeDelegate(
					   Context, hdt_get_function_pointer, reinterpret_cast<void**>(&GRuntime.GetFunctionPointer)) == 0;
	}
	else
	{
		PP_LOG(Script,
			   Error,
			   "Cannot start .NET with %s (error 0x%08x)",
			   ToUtf8(RuntimeConfig).c_str(),
			   static_cast<uint32>(Result));
	}
	if (Context != nullptr)
	{
		GRuntime.Close(Context);
	}
	GRuntime.SetErrorWriter(nullptr);
	if (!bStarted)
	{
		GRuntime.LoadAssembly = nullptr;
		GRuntime.GetFunctionPointer = nullptr;
	}
	return bStarted;
}

// ---- What the native API functions operate on ----

/** The state the functions handed to C# work with. Set while the host runs scripts. */
struct FScriptContext
{
	FScene* Scene = nullptr;
	const FTypeRegistry* Types = nullptr;
	FAssetManager* Assets = nullptr;
	const FInputState* Input = nullptr;
	IPhysicsWorld* Physics = nullptr;
	INavigationSystem* Navigation = nullptr;
	const FLandscapeLibrary* Landscapes = nullptr;
	IAudioEngine* Audio = nullptr;
	/** The loop of the session, which Application ends and pauses; null when nothing would. */
	FEngineLoop* Loop = nullptr;
	FLevelLoader* Levels = nullptr;
	/** Whether scripts want the mouse, once one has said so in this session. */
	std::optional<bool> MouseCaptured;
	/** Null when there is nowhere to save a game. */
	const FSaveGameStore* SaveGames = nullptr;
	/** Keeps strings returned to C# alive until the next call that returns one. */
	std::string Scratch;
	/** Keeps entity lists returned to C# alive until the next call that returns one. */
	std::vector<uint64> ScratchHandles;
	/** Keeps the path returned to C# alive until the next one is. */
	FNavigationPath ScratchPath;
	/** Instantiates prefabs, when there is an asset manager. */
	std::unique_ptr<FPrefabSpawner> Prefabs;
};

FScriptContext* GContext = nullptr;

bool ResolveEntity(uint64 Handle, FEntity& OutEntity)
{
	if (GContext == nullptr || GContext->Scene == nullptr)
	{
		return false;
	}
	OutEntity = FScriptHost::FromHandle(Handle);
	return !OutEntity.IsNull() && GContext->Scene->GetRegistry().IsValid(OutEntity);
}

const FComponentTypeInfo* ResolveType(uint32 TypeId)
{
	return GContext != nullptr ? GContext->Types->FindComponentTypeById(TypeId) : nullptr;
}

int32 GetPropertySize(EPropertyType Type)
{
	switch (Type)
	{
		case EPropertyType::Bool:
			return 1;
		case EPropertyType::Int32:
		case EPropertyType::UInt32:
		case EPropertyType::Float:
		case EPropertyType::Asset:
			return 4;
		case EPropertyType::Vec2:
		case EPropertyType::Entity:
		case EPropertyType::Enum:
			return 8;
		case EPropertyType::Vec3:
			return 12;
		case EPropertyType::Vec4:
		case EPropertyType::Quat:
			return 16;
		case EPropertyType::String:
		case EPropertyType::Scripts:
			// Strings have their own calls; script field lists are not reachable from C# property calls.
			return 0;
	}
	return 0;
}

/** Finds the component and property a property call refers to, or the status that explains why not. */
EScriptStatus ResolveProperty(
	uint64 Handle, uint32 TypeId, int32 PropertyIndex, void*& OutComponent, const FPropertyInfo*& OutProperty)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return EScriptStatus::InvalidEntity;
	}
	const FComponentTypeInfo* Type = ResolveType(TypeId);
	if (Type == nullptr || PropertyIndex < 0 || size_t(PropertyIndex) >= Type->Properties.size())
	{
		return EScriptStatus::InvalidArgument;
	}
	OutComponent = Type->Find(GContext->Scene->GetRegistry(), Entity);
	if (OutComponent == nullptr)
	{
		return EScriptStatus::MissingComponent;
	}
	OutProperty = &Type->Properties[size_t(PropertyIndex)];
	return EScriptStatus::Ok;
}

// ---- The native API ----

void NativeLog(int32 Verbosity, const uint8* Message, int32 Length)
{
	const int32 Clamped =
		Verbosity < static_cast<int32>(ELogVerbosity::Error)	 ? static_cast<int32>(ELogVerbosity::Error)
		: Verbosity > static_cast<int32>(ELogVerbosity::Verbose) ? static_cast<int32>(ELogVerbosity::Verbose)
																 : Verbosity;
	const std::string_view Text = ToView(Message, Length);
	FLog::Logf(static_cast<ELogVerbosity>(Clamped), "Script", "%.*s", static_cast<int>(Text.size()), Text.data());
}

uint64 NativeCreateEntity(const uint8* Name, int32 Length)
{
	if (GContext == nullptr || GContext->Scene == nullptr)
	{
		return 0;
	}
	return FScriptHost::ToHandle(GContext->Scene->CreateEntity(std::string(ToView(Name, Length))));
}

void NativeDestroyEntity(uint64 Handle)
{
	FEntity Entity;
	if (ResolveEntity(Handle, Entity))
	{
		GContext->Scene->DestroyEntity(Entity);
	}
}

uint8 NativeIsEntityValid(uint64 Handle)
{
	FEntity Entity;
	return ResolveEntity(Handle, Entity) ? 1 : 0;
}

uint64 NativeFindEntityByName(const uint8* Name, int32 Length)
{
	if (GContext == nullptr || GContext->Scene == nullptr)
	{
		return 0;
	}
	return FScriptHost::ToHandle(GContext->Scene->FindEntityByName(ToView(Name, Length)));
}

int32 NativeGetEntityName(uint64 Handle, const uint8** OutData, int32* OutLength)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	const FNameComponent* Name = GContext->Scene->GetRegistry().FindComponent<FNameComponent>(Entity);
	*OutData = Name != nullptr ? reinterpret_cast<const uint8*>(Name->Name.data()) : nullptr;
	*OutLength = Name != nullptr ? static_cast<int32>(Name->Name.size()) : 0;
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeSetEntityName(uint64 Handle, const uint8* Name, int32 Length)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	FRegistry& Registry = GContext->Scene->GetRegistry();
	FNameComponent* Component = Registry.FindComponent<FNameComponent>(Entity);
	if (Component == nullptr)
	{
		Component = &Registry.AddComponent<FNameComponent>(Entity);
	}
	Component->Name = std::string(ToView(Name, Length));
	return ToStatus(EScriptStatus::Ok);
}

uint64 NativeGetParent(uint64 Handle)
{
	FEntity Entity;
	return ResolveEntity(Handle, Entity) ? FScriptHost::ToHandle(GContext->Scene->GetParent(Entity)) : 0;
}

int32 NativeSetParent(uint64 Handle, uint64 ParentHandle)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	FEntity Parent = NullEntity;
	if (ParentHandle != 0 && !ResolveEntity(ParentHandle, Parent))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	return GContext->Scene->SetParent(Entity, Parent) ? ToStatus(EScriptStatus::Ok)
													  : ToStatus(EScriptStatus::InvalidArgument);
}

int32 NativeGetChildCount(uint64 Handle)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	return static_cast<int32>(GContext->Scene->GetChildren(Entity).size());
}

uint64 NativeGetChild(uint64 Handle, int32 Index)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return 0;
	}
	const std::vector<FEntity>& Children = GContext->Scene->GetChildren(Entity);
	return Index >= 0 && size_t(Index) < Children.size() ? FScriptHost::ToHandle(Children[size_t(Index)]) : 0;
}

int32 NativeGetWorldMatrix(uint64 Handle, float* OutMatrix)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	const glm::mat4 World = GContext->Scene->GetWorldMatrix(Entity);
	std::memcpy(OutMatrix, glm::value_ptr(World), sizeof(World));
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeFindComponentType(const uint8* Name, int32 Length, uint32* OutTypeId)
{
	if (GContext == nullptr)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	const FComponentTypeInfo* Type = GContext->Types->FindComponentType(ToView(Name, Length));
	if (Type == nullptr)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	*OutTypeId = Type->ComponentTypeId;
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeFindProperty(uint32 TypeId, const uint8* Name, int32 Length)
{
	const FComponentTypeInfo* Type = ResolveType(TypeId);
	if (Type == nullptr)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	const std::string_view PropertyName = ToView(Name, Length);
	for (size_t Index = 0; Index < Type->Properties.size(); ++Index)
	{
		if (Type->Properties[Index].Name == PropertyName)
		{
			return static_cast<int32>(Index);
		}
	}
	return ToStatus(EScriptStatus::InvalidArgument);
}

int32 NativeHasComponent(uint64 Handle, uint32 TypeId)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	const FComponentTypeInfo* Type = ResolveType(TypeId);
	if (Type == nullptr)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	return Type->Has(GContext->Scene->GetRegistry(), Entity) ? 1 : 0;
}

int32 NativeAddComponent(uint64 Handle, uint32 TypeId)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	const FComponentTypeInfo* Type = ResolveType(TypeId);
	if (Type == nullptr)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	Type->FindOrAdd(GContext->Scene->GetRegistry(), Entity);
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeRemoveComponent(uint64 Handle, uint32 TypeId)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	const FComponentTypeInfo* Type = ResolveType(TypeId);
	if (Type == nullptr || TypeId == GetComponentTypeId<FTransformComponent>())
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	Type->Remove(GContext->Scene->GetRegistry(), Entity);
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeGetProperty(uint64 Handle, uint32 TypeId, int32 PropertyIndex, void* OutValue, int32 Size)
{
	void* Component = nullptr;
	const FPropertyInfo* Property = nullptr;
	const EScriptStatus Status = ResolveProperty(Handle, TypeId, PropertyIndex, Component, Property);
	if (Status != EScriptStatus::Ok)
	{
		return ToStatus(Status);
	}
	if (Size != GetPropertySize(Property->Type) || Size == 0)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	switch (Property->Type)
	{
		case EPropertyType::Bool:
		{
			const uint8 Value = Property->GetRef<bool>(Component) ? 1 : 0;
			std::memcpy(OutValue, &Value, 1);
			break;
		}
		case EPropertyType::Entity:
		{
			const uint64 Value = FScriptHost::ToHandle(Property->GetRef<FEntity>(Component));
			std::memcpy(OutValue, &Value, 8);
			break;
		}
		case EPropertyType::Enum:
		{
			const int64 Value = Property->GetEnumValue(Component);
			std::memcpy(OutValue, &Value, 8);
			break;
		}
		default:
			// Numbers, vectors, quaternions and asset ids are stored exactly as C# lays them out.
			std::memcpy(OutValue, Property->Access(Component), size_t(Size));
			break;
	}
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeSetProperty(uint64 Handle, uint32 TypeId, int32 PropertyIndex, const void* Value, int32 Size)
{
	void* Component = nullptr;
	const FPropertyInfo* Property = nullptr;
	const EScriptStatus Status = ResolveProperty(Handle, TypeId, PropertyIndex, Component, Property);
	if (Status != EScriptStatus::Ok)
	{
		return ToStatus(Status);
	}
	if (Size != GetPropertySize(Property->Type) || Size == 0)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	switch (Property->Type)
	{
		case EPropertyType::Bool:
		{
			uint8 Raw = 0;
			std::memcpy(&Raw, Value, 1);
			Property->GetRef<bool>(Component) = Raw != 0;
			break;
		}
		case EPropertyType::Entity:
		{
			uint64 Raw = 0;
			std::memcpy(&Raw, Value, 8);
			Property->GetRef<FEntity>(Component) = FScriptHost::FromHandle(Raw);
			break;
		}
		case EPropertyType::Enum:
		{
			int64 Raw = 0;
			std::memcpy(&Raw, Value, 8);
			if (Property->Enum->FindByValue(Raw) == nullptr)
			{
				return ToStatus(EScriptStatus::InvalidArgument);
			}
			Property->SetEnumValue(Component, Raw);
			break;
		}
		default:
			std::memcpy(Property->Access(Component), Value, size_t(Size));
			break;
	}
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeGetStringProperty(
	uint64 Handle, uint32 TypeId, int32 PropertyIndex, const uint8** OutData, int32* OutLength)
{
	void* Component = nullptr;
	const FPropertyInfo* Property = nullptr;
	const EScriptStatus Status = ResolveProperty(Handle, TypeId, PropertyIndex, Component, Property);
	if (Status != EScriptStatus::Ok)
	{
		return ToStatus(Status);
	}
	if (Property->Type != EPropertyType::String)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	const std::string& Value = Property->GetRef<std::string>(Component);
	*OutData = reinterpret_cast<const uint8*>(Value.data());
	*OutLength = static_cast<int32>(Value.size());
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeSetStringProperty(uint64 Handle, uint32 TypeId, int32 PropertyIndex, const uint8* Data, int32 Length)
{
	void* Component = nullptr;
	const FPropertyInfo* Property = nullptr;
	const EScriptStatus Status = ResolveProperty(Handle, TypeId, PropertyIndex, Component, Property);
	if (Status != EScriptStatus::Ok)
	{
		return ToStatus(Status);
	}
	if (Property->Type != EPropertyType::String)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	Property->GetRef<std::string>(Component) = std::string(ToView(Data, Length));
	return ToStatus(EScriptStatus::Ok);
}

// ---- Script lists ----

int32 NativeAddScript(uint64 Handle, const uint8* ClassName, int32 Length)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	const std::string_view Name = ToView(ClassName, Length);
	if (Name.empty())
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	FRegistry& Registry = GContext->Scene->GetRegistry();
	FScriptComponent* Script = Registry.FindComponent<FScriptComponent>(Entity);
	if (Script == nullptr)
	{
		Script = &Registry.AddComponent<FScriptComponent>(Entity);
	}
	Script->Scripts.push_back(FScriptEntry{std::string(Name), {}});
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeRemoveScript(uint64 Handle, const uint8* ClassName, int32 Length)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	FScriptComponent* Script = GContext->Scene->GetRegistry().FindComponent<FScriptComponent>(Entity);
	if (Script == nullptr)
	{
		return 0;
	}
	const std::string_view Name = ToView(ClassName, Length);
	const auto Found = std::find_if(Script->Scripts.begin(),
									Script->Scripts.end(),
									[Name](const FScriptEntry& Entry) { return Entry.ClassName == Name; });
	if (Found == Script->Scripts.end())
	{
		return 0;
	}
	Script->Scripts.erase(Found);
	return 1;
}

int32 NativeGetScriptCount(uint64 Handle)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	const FScriptComponent* Script = GContext->Scene->GetRegistry().FindComponent<FScriptComponent>(Entity);
	return Script != nullptr ? static_cast<int32>(Script->Scripts.size()) : 0;
}

int32 NativeGetScriptClass(uint64 Handle, int32 Index, const uint8** OutData, int32* OutLength)
{
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	const FScriptComponent* Script = GContext->Scene->GetRegistry().FindComponent<FScriptComponent>(Entity);
	if (Script == nullptr || Index < 0 || static_cast<size_t>(Index) >= Script->Scripts.size())
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	GContext->Scratch = Script->Scripts[static_cast<size_t>(Index)].ClassName;
	*OutData = reinterpret_cast<const uint8*>(GContext->Scratch.data());
	*OutLength = static_cast<int32>(GContext->Scratch.size());
	return ToStatus(EScriptStatus::Ok);
}

bool IsAssetType(int32 Type)
{
	return Type >= 0 && Type < static_cast<int32>(NumAssetTypes);
}

uint32 NativeLoadAsset(int32 Type, const uint8* Reference, int32 Length)
{
	if (GContext == nullptr || !IsAssetType(Type))
	{
		return InvalidAssetId;
	}
	if (GContext->Assets == nullptr)
	{
		PP_LOG(Script, Warning, "Assets.Load: the game runs without an asset manager");
		return InvalidAssetId;
	}
	return GContext->Assets->Load(static_cast<EAssetType>(Type), ToView(Reference, Length));
}

int32 NativeGetAssetPath(int32 Type, uint32 Id, const uint8** OutData, int32* OutLength)
{
	if (GContext == nullptr || GContext->Assets == nullptr || !IsAssetType(Type))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	GContext->Scratch = GContext->Assets->GetAssetPath(static_cast<EAssetType>(Type), Id);
	if (GContext->Scratch.empty())
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	*OutData = reinterpret_cast<const uint8*>(GContext->Scratch.data());
	*OutLength = static_cast<int32>(GContext->Scratch.size());
	return ToStatus(EScriptStatus::Ok);
}

uint64 NativeInstantiate(const uint8* Prefab, int32 Length, uint64 ParentHandle)
{
	if (GContext == nullptr || GContext->Scene == nullptr)
	{
		return 0;
	}
	const std::string Reference(ToView(Prefab, Length));
	if (!GContext->Prefabs)
	{
		PP_LOG(Script, Error, "Cannot instantiate '%s': the game runs without an asset manager", Reference.c_str());
		return 0;
	}
	FEntity Parent = NullEntity;
	if (ParentHandle != 0 && !ResolveEntity(ParentHandle, Parent))
	{
		PP_LOG(Script, Error, "Cannot instantiate '%s' under a destroyed entity", Reference.c_str());
		return 0;
	}
	const std::vector<FEntity> Entities = GContext->Prefabs->Spawn(*GContext->Scene, Reference, Parent);
	return Entities.empty() ? 0 : FScriptHost::ToHandle(Entities.front());
}

uint8 NativeGetKeyState(int32 Key, int32 Query)
{
	if (GContext == nullptr || GContext->Input == nullptr || Key < 0 || Key >= static_cast<int32>(EKey::Count))
	{
		return 0;
	}
	const EKey TypedKey = static_cast<EKey>(Key);
	switch (Query)
	{
		case 0:
			return GContext->Input->IsKeyDown(TypedKey) ? 1 : 0;
		case 1:
			return GContext->Input->WasKeyPressed(TypedKey) ? 1 : 0;
		case 2:
			return GContext->Input->WasKeyReleased(TypedKey) ? 1 : 0;
		default:
			return 0;
	}
}

uint8 NativeGetMouseButtonState(int32 Button, int32 Query)
{
	if (GContext == nullptr || GContext->Input == nullptr || Button < 0 ||
		Button >= static_cast<int32>(EMouseButton::Count))
	{
		return 0;
	}
	const EMouseButton TypedButton = static_cast<EMouseButton>(Button);
	switch (Query)
	{
		case 0:
			return GContext->Input->IsMouseButtonDown(TypedButton) ? 1 : 0;
		case 1:
			return GContext->Input->WasMouseButtonPressed(TypedButton) ? 1 : 0;
		case 2:
			return GContext->Input->WasMouseButtonReleased(TypedButton) ? 1 : 0;
		default:
			return 0;
	}
}

void NativeGetMouseState(double* OutState)
{
	if (GContext == nullptr || GContext->Input == nullptr)
	{
		std::fill(OutState, OutState + 6, 0.0);
		return;
	}
	const FInputState& Input = *GContext->Input;
	const glm::dvec2 Values[3] = {Input.GetCursorPosition(), Input.GetCursorDelta(), Input.GetScroll()};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		OutState[Index * 2] = Values[Index].x;
		OutState[Index * 2 + 1] = Values[Index].y;
	}
}

uint8 NativeGetGamepadButtonState(int32 Button, int32 Query)
{
	if (GContext == nullptr || GContext->Input == nullptr || Button < 0 ||
		Button >= static_cast<int32>(EGamepadButton::Count))
	{
		return 0;
	}
	const EGamepadButton TypedButton = static_cast<EGamepadButton>(Button);
	switch (Query)
	{
		case 0:
			return GContext->Input->IsGamepadButtonDown(TypedButton) ? 1 : 0;
		case 1:
			return GContext->Input->WasGamepadButtonPressed(TypedButton) ? 1 : 0;
		case 2:
			return GContext->Input->WasGamepadButtonReleased(TypedButton) ? 1 : 0;
		default:
			return 0;
	}
}

float NativeGetGamepadAxis(int32 Axis)
{
	if (GContext == nullptr || GContext->Input == nullptr || Axis < 0 ||
		Axis >= static_cast<int32>(EGamepadAxis::Count))
	{
		return 0.0f;
	}
	return GContext->Input->GetGamepadAxis(static_cast<EGamepadAxis>(Axis));
}

uint8 NativeGetGamepadState(int32 Query)
{
	if (GContext == nullptr || GContext->Input == nullptr)
	{
		return 0;
	}
	return (Query == 0 ? GContext->Input->IsGamepadConnected() : GContext->Input->IsUsingGamepad()) ? 1 : 0;
}

int32 NativeGetMouseCaptured()
{
	if (GContext == nullptr || GContext->Loop == nullptr)
	{
		return 0;
	}
	return GContext->MouseCaptured.value_or(GContext->Loop->WantsMouseCapture()) ? 1 : 0;
}

void NativeSetMouseCaptured(int32 bCaptured)
{
	if (GContext == nullptr || GContext->Loop == nullptr)
	{
		PP_LOG(Script, Warning, "Input.IsMouseCaptured was set, but nothing runs this session to capture the mouse");
		return;
	}
	GContext->MouseCaptured = bCaptured != 0;
	GContext->Loop->SetWantsMouseCapture(bCaptured != 0);
}

// ---- Physics ----

/** Reads three floats into Out; false if any is not finite. */
bool ReadVector(const float* Values, glm::vec3& Out)
{
	Out = glm::vec3(Values[0], Values[1], Values[2]);
	return std::isfinite(Out.x) && std::isfinite(Out.y) && std::isfinite(Out.z);
}

IPhysicsWorld* GetPhysics()
{
	return GContext != nullptr ? GContext->Physics : nullptr;
}

int32 NativeRaycast(const float* Origin,
					const float* Direction,
					float MaxDistance,
					uint64 IgnoreHandle,
					uint32 Layers,
					uint64* OutEntities,
					float* OutHit)
{
	IPhysicsWorld* Physics = GetPhysics();
	glm::vec3 From;
	glm::vec3 Along;
	if (Physics == nullptr || !ReadVector(Origin, From) || !ReadVector(Direction, Along) || Along == glm::vec3(0.0f) ||
		!std::isfinite(MaxDistance) || MaxDistance < 0.0f)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	FRaycastHit Hit;
	if (!Physics->Raycast(From, Along, MaxDistance, Hit, FScriptHost::FromHandle(IgnoreHandle), Layers))
	{
		return 0;
	}
	OutEntities[0] = FScriptHost::ToHandle(Hit.Entity);
	OutEntities[1] = FScriptHost::ToHandle(Hit.Collider);
	const float Values[7] = {
		Hit.Position.x, Hit.Position.y, Hit.Position.z, Hit.Normal.x, Hit.Normal.y, Hit.Normal.z, Hit.Distance};
	std::copy(std::begin(Values), std::end(Values), OutHit);
	return 1;
}

int32 NativeOverlapSphere(const float* Center, float Radius, uint32 Layers, const uint64** OutEntities)
{
	IPhysicsWorld* Physics = GetPhysics();
	glm::vec3 Position;
	if (Physics == nullptr || !ReadVector(Center, Position) || !std::isfinite(Radius) || Radius < 0.0f)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	GContext->ScratchHandles.clear();
	for (FEntity Entity : Physics->OverlapSphere(Position, Radius, Layers))
	{
		GContext->ScratchHandles.push_back(FScriptHost::ToHandle(Entity));
	}
	*OutEntities = GContext->ScratchHandles.data();
	return static_cast<int32>(GContext->ScratchHandles.size());
}

int32 NativeAddForce(uint64 Handle, int32 Kind, const float* Vector)
{
	IPhysicsWorld* Physics = GetPhysics();
	glm::vec3 Value;
	if (Physics == nullptr || Kind < 0 || Kind > 3 || !ReadVector(Vector, Value))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	FEntity Entity;
	if (!ResolveEntity(Handle, Entity))
	{
		return ToStatus(EScriptStatus::InvalidEntity);
	}
	bool bApplied = false;
	switch (Kind)
	{
		case 0:
			bApplied = Physics->AddForce(Entity, Value);
			break;
		case 1:
			bApplied = Physics->AddImpulse(Entity, Value);
			break;
		case 2:
			bApplied = Physics->AddTorque(Entity, Value);
			break;
		default:
			bApplied = Physics->AddAngularImpulse(Entity, Value);
			break;
	}
	return bApplied ? ToStatus(EScriptStatus::Ok) : ToStatus(EScriptStatus::MissingComponent);
}

int32 NativeGetGravity(float* OutGravity)
{
	IPhysicsWorld* Physics = GetPhysics();
	if (Physics == nullptr)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	const glm::vec3 Gravity = Physics->GetGravity();
	std::copy(&Gravity.x, &Gravity.x + 3, OutGravity);
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeSetGravity(const float* Gravity)
{
	IPhysicsWorld* Physics = GetPhysics();
	glm::vec3 Value;
	if (Physics == nullptr || !ReadVector(Gravity, Value))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	Physics->SetGravity(Value);
	return ToStatus(EScriptStatus::Ok);
}

// ---- Landscapes ----

int32 NativeGetLandscapeHeight(const float* Location, float* OutHeight)
{
	glm::vec3 Place;
	if (GContext == nullptr || GContext->Scene == nullptr || !ReadVector(Location, Place))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	const std::optional<float> Height = GContext->Landscapes != nullptr
											? FindLandscapeHeight(*GContext->Scene, *GContext->Landscapes, Place)
											: std::nullopt;
	*OutHeight = Height.value_or(0.0f);
	return Height ? 1 : 0;
}

// ---- Navigation ----

INavigationSystem* GetNavigation()
{
	return GContext != nullptr ? GContext->Navigation : nullptr;
}

/** What a function returns that finds a place, which it writes to OutLocation. */
int32 ReturnLocation(bool bFound, const glm::vec3& Location, float* OutLocation)
{
	std::copy(&Location.x, &Location.x + 3, OutLocation);
	return bFound ? 1 : 0;
}

int32 NativeHasNavMesh()
{
	const INavigationSystem* Navigation = GetNavigation();
	if (Navigation == nullptr)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	return Navigation->HasNavMesh() ? 1 : 0;
}

int32 NativeFindPath(const float* Start, const float* End, const float** OutPoints, int32* bOutPartial)
{
	const INavigationSystem* Navigation = GetNavigation();
	glm::vec3 From;
	glm::vec3 To;
	if (Navigation == nullptr || !ReadVector(Start, From) || !ReadVector(End, To))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	FNavigationPath& Path = GContext->ScratchPath;
	if (!Navigation->FindPath(From, To, Path) || Path.Points.empty())
	{
		return 0;
	}
	*OutPoints = &Path.Points.front().x;
	*bOutPartial = Path.bPartial ? 1 : 0;
	return static_cast<int32>(Path.Points.size());
}

int32 NativeProjectPointToNavigation(const float* Point, const float* Extent, float* OutLocation)
{
	const INavigationSystem* Navigation = GetNavigation();
	glm::vec3 Center;
	glm::vec3 HalfSize;
	if (Navigation == nullptr || !ReadVector(Point, Center) || !ReadVector(Extent, HalfSize))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	glm::vec3 Location(0.0f);
	const bool bFound = Navigation->ProjectPointToNavigation(Center, Location, HalfSize);
	return ReturnLocation(bFound, Location, OutLocation);
}

int32 NativeNavigationRaycast(const float* Start, const float* End, float* OutLocation)
{
	const INavigationSystem* Navigation = GetNavigation();
	glm::vec3 From;
	glm::vec3 To;
	if (Navigation == nullptr || !ReadVector(Start, From) || !ReadVector(End, To))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	glm::vec3 Location(0.0f);
	const bool bHit = Navigation->NavigationRaycast(From, To, Location);
	return ReturnLocation(bHit, Location, OutLocation);
}

int32 NativeGetRandomNavigationPoint(const float* Origin, float Radius, float* OutLocation)
{
	INavigationSystem* Navigation = GetNavigation();
	glm::vec3 Center(0.0f);
	if (Navigation == nullptr || (Origin != nullptr && !ReadVector(Origin, Center)) || !std::isfinite(Radius) ||
		Radius < 0.0f)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	glm::vec3 Location(0.0f);
	const bool bFound = Origin != nullptr ? Navigation->GetRandomReachablePointInRadius(Center, Radius, Location)
										  : Navigation->GetRandomPoint(Location);
	return ReturnLocation(bFound, Location, OutLocation);
}

// ---- Audio ----

IAudioEngine* GetAudio()
{
	return GContext != nullptr ? GContext->Audio : nullptr;
}

/** Finds the entity an audio source call refers to, or the status that explains why it cannot be used. */
EScriptStatus ResolveAudioSource(uint64 Handle, FEntity& OutEntity)
{
	if (GetAudio() == nullptr || GContext->Scene == nullptr)
	{
		return EScriptStatus::InvalidArgument;
	}
	if (!ResolveEntity(Handle, OutEntity))
	{
		return EScriptStatus::InvalidEntity;
	}
	return GContext->Scene->GetRegistry().HasComponent<FAudioSourceComponent>(OutEntity)
			   ? EScriptStatus::Ok
			   : EScriptStatus::MissingComponent;
}

int32 NativeControlAudioSource(uint64 Handle, int32 Action)
{
	FEntity Entity;
	const EScriptStatus Status = ResolveAudioSource(Handle, Entity);
	if (Status != EScriptStatus::Ok)
	{
		return ToStatus(Status);
	}
	IAudioEngine& Audio = *GContext->Audio;
	switch (Action)
	{
		case 0:
			return Audio.Play(*GContext->Scene, Entity) ? ToStatus(EScriptStatus::Ok) : 1;
		case 1:
			Audio.Stop(Entity);
			return ToStatus(EScriptStatus::Ok);
		case 2:
		case 3:
			Audio.SetPaused(Entity, Action == 2);
			return ToStatus(EScriptStatus::Ok);
		default:
			return ToStatus(EScriptStatus::InvalidArgument);
	}
}

int32 NativeGetAudioSourceState(uint64 Handle, uint8* OutPlaying, uint8* OutPaused, double* OutPosition)
{
	FEntity Entity;
	const EScriptStatus Status = ResolveAudioSource(Handle, Entity);
	if (Status != EScriptStatus::Ok)
	{
		return ToStatus(Status);
	}
	const IAudioEngine& Audio = *GContext->Audio;
	*OutPlaying = Audio.IsPlaying(Entity) ? 1 : 0;
	*OutPaused = Audio.IsPaused(Entity) ? 1 : 0;
	*OutPosition = Audio.GetPlaybackPosition(Entity);
	return ToStatus(EScriptStatus::Ok);
}

bool IsVolume(float Volume)
{
	return std::isfinite(Volume) && Volume >= 0.0f;
}

bool IsSoundGroup(int32 Group)
{
	return Group >= 0 && Group < static_cast<int32>(NumSoundGroups);
}

int32 NativePlayOneShot(uint32 Sound, float Volume, int32 Group, const float* Position)
{
	IAudioEngine* Audio = GetAudio();
	glm::vec3 At(0.0f);
	if (Audio == nullptr || !IsVolume(Volume) || !IsSoundGroup(Group) ||
		(Position != nullptr && !ReadVector(Position, At)))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	const ESoundGroup SoundGroup = static_cast<ESoundGroup>(Group);
	const bool bPlaying = Position != nullptr ? Audio->PlayOneShotAt(Sound, At, Volume, SoundGroup)
											  : Audio->PlayOneShot(Sound, Volume, SoundGroup);
	return bPlaying ? 1 : 0;
}

int32 NativeGetSoundDuration(uint32 Sound, double* OutSeconds)
{
	IAudioEngine* Audio = GetAudio();
	if (Audio == nullptr || !Audio->IsSoundLoaded(Sound))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	*OutSeconds = Audio->GetSoundDuration(Sound);
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeGetMasterVolume(float* OutVolume)
{
	IAudioEngine* Audio = GetAudio();
	if (Audio == nullptr)
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	*OutVolume = Audio->GetMasterVolume();
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeSetMasterVolume(float Volume)
{
	IAudioEngine* Audio = GetAudio();
	if (Audio == nullptr || !IsVolume(Volume))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	Audio->SetMasterVolume(Volume);
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeGetGroupVolume(int32 Group, float* OutVolume)
{
	IAudioEngine* Audio = GetAudio();
	if (Audio == nullptr || !IsSoundGroup(Group))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	*OutVolume = Audio->GetGroupVolume(static_cast<ESoundGroup>(Group));
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeSetGroupVolume(int32 Group, float Volume)
{
	IAudioEngine* Audio = GetAudio();
	if (Audio == nullptr || !IsSoundGroup(Group) || !IsVolume(Volume))
	{
		return ToStatus(EScriptStatus::InvalidArgument);
	}
	Audio->SetGroupVolume(static_cast<ESoundGroup>(Group), Volume);
	return ToStatus(EScriptStatus::Ok);
}

int32 NativeRequestQuit()
{
	if (GContext == nullptr || GContext->Loop == nullptr)
	{
		PP_LOG(Script, Warning, "Application.Quit was called, but nothing runs this session to end it");
		return 0;
	}
	GContext->Loop->RequestQuit();
	return 1;
}

int32 NativeGetPaused()
{
	return GContext != nullptr && GContext->Loop != nullptr && GContext->Loop->IsPaused() ? 1 : 0;
}

void NativeSetPaused(int32 bPaused)
{
	if (GContext == nullptr || GContext->Loop == nullptr)
	{
		PP_LOG(Script, Warning, "Application.IsPaused was set, but nothing runs this session to pause it");
		return;
	}
	GContext->Loop->SetPaused(bPaused != 0);
}

int32 NativeLoadScene(const uint8* Path, int32 Length)
{
	if (GContext == nullptr || GContext->Loop == nullptr || GContext->Assets == nullptr)
	{
		PP_LOG(Script, Warning, "Scene.Load was called, but nothing runs this session to play another scene");
		return 0;
	}
	return RequestProjectScene(*GContext->Loop, *GContext->Assets, ToView(Path, Length), "Script") ? 1 : 0;
}

int32 NativeRestartScene()
{
	if (GContext == nullptr || GContext->Loop == nullptr)
	{
		PP_LOG(Script, Warning, "Scene.Restart was called, but nothing runs this session to start it anew");
		return 0;
	}
	return RequestSceneRestart(*GContext->Loop, "Script") ? 1 : 0;
}

int32 NativePreloadScene(const uint8* Path, int32 Length)
{
	if (GContext == nullptr || GContext->Levels == nullptr)
	{
		PP_LOG(Script, Warning, "Scene.Preload was called, but nothing runs this session to read a scene meanwhile");
		return 0;
	}
	return GContext->Levels->Preload(ToView(Path, Length), "Script") ? 1 : 0;
}

float NativeGetPreloadProgress(const uint8* Path, int32 Length)
{
	return GContext != nullptr && GContext->Levels != nullptr ? GContext->Levels->GetProgress(ToView(Path, Length))
															  : 0.0f;
}

float NativeGetLoadingProgress()
{
	return GContext != nullptr && GContext->Levels != nullptr ? GContext->Levels->GetOpeningProgress() : 1.0f;
}

/** Hands a text to C# that stays valid until the next call that returns one. */
void ReturnText(std::string Text, const uint8** OutData, int32* OutLength)
{
	GContext->Scratch = std::move(Text);
	*OutData = reinterpret_cast<const uint8*>(GContext->Scratch.data());
	*OutLength = static_cast<int32>(GContext->Scratch.size());
}

void NativeGetScenePath(const uint8** OutData, int32* OutLength)
{
	*OutData = nullptr;
	*OutLength = 0;
	if (GContext != nullptr && GContext->Loop != nullptr)
	{
		ReturnText(GContext->Loop->GetScenePath(), OutData, OutLength);
	}
}

int32 NativeSaveGame(const uint8* Slot, int32 SlotLength, const uint8* Text, int32 TextLength)
{
	if (GContext == nullptr || GContext->SaveGames == nullptr)
	{
		PP_LOG(Script, Error, "SaveGame.Save was called, but this session has no place for saved games");
		return 0;
	}
	return GContext->SaveGames->SaveText(ToView(Slot, SlotLength), ToView(Text, TextLength)) ? 1 : 0;
}

int32 NativeLoadGame(const uint8* Slot, int32 SlotLength, const uint8** OutData, int32* OutLength)
{
	std::optional<std::string> Text = GContext != nullptr && GContext->SaveGames != nullptr
										  ? GContext->SaveGames->LoadText(ToView(Slot, SlotLength))
										  : std::nullopt;
	if (!Text)
	{
		return 0;
	}
	ReturnText(std::move(*Text), OutData, OutLength);
	return 1;
}

int32 NativeHasSavedGame(const uint8* Slot, int32 SlotLength)
{
	return GContext != nullptr && GContext->SaveGames != nullptr &&
				   GContext->SaveGames->Exists(ToView(Slot, SlotLength))
			   ? 1
			   : 0;
}

int32 NativeDeleteSavedGame(const uint8* Slot, int32 SlotLength)
{
	return GContext != nullptr && GContext->SaveGames != nullptr &&
				   GContext->SaveGames->Delete(ToView(Slot, SlotLength))
			   ? 1
			   : 0;
}

void NativeGetSaveSlots(const uint8** OutData, int32* OutLength)
{
	*OutData = nullptr;
	*OutLength = 0;
	if (GContext == nullptr || GContext->SaveGames == nullptr)
	{
		return;
	}
	std::string Lines;
	for (const std::string& Slot : GContext->SaveGames->GetSlots())
	{
		Lines += (Lines.empty() ? "" : "\n") + Slot;
	}
	ReturnText(std::move(Lines), OutData, OutLength);
}

FScriptNativeApi MakeNativeApi()
{
	FScriptNativeApi Api;
	Api.Log = &NativeLog;
	Api.CreateEntity = &NativeCreateEntity;
	Api.DestroyEntity = &NativeDestroyEntity;
	Api.IsEntityValid = &NativeIsEntityValid;
	Api.FindEntityByName = &NativeFindEntityByName;
	Api.GetEntityName = &NativeGetEntityName;
	Api.SetEntityName = &NativeSetEntityName;
	Api.GetParent = &NativeGetParent;
	Api.SetParent = &NativeSetParent;
	Api.GetChildCount = &NativeGetChildCount;
	Api.GetChild = &NativeGetChild;
	Api.GetWorldMatrix = &NativeGetWorldMatrix;
	Api.FindComponentType = &NativeFindComponentType;
	Api.FindProperty = &NativeFindProperty;
	Api.HasComponent = &NativeHasComponent;
	Api.AddComponent = &NativeAddComponent;
	Api.RemoveComponent = &NativeRemoveComponent;
	Api.GetProperty = &NativeGetProperty;
	Api.SetProperty = &NativeSetProperty;
	Api.GetStringProperty = &NativeGetStringProperty;
	Api.SetStringProperty = &NativeSetStringProperty;
	Api.LoadAsset = &NativeLoadAsset;
	Api.GetAssetPath = &NativeGetAssetPath;
	Api.Instantiate = &NativeInstantiate;
	Api.GetKeyState = &NativeGetKeyState;
	Api.GetMouseButtonState = &NativeGetMouseButtonState;
	Api.GetMouseState = &NativeGetMouseState;
	Api.GetGamepadButtonState = &NativeGetGamepadButtonState;
	Api.GetGamepadAxis = &NativeGetGamepadAxis;
	Api.GetGamepadState = &NativeGetGamepadState;
	Api.GetMouseCaptured = &NativeGetMouseCaptured;
	Api.SetMouseCaptured = &NativeSetMouseCaptured;
	Api.Raycast = &NativeRaycast;
	Api.OverlapSphere = &NativeOverlapSphere;
	Api.AddForce = &NativeAddForce;
	Api.GetGravity = &NativeGetGravity;
	Api.SetGravity = &NativeSetGravity;
	Api.ControlAudioSource = &NativeControlAudioSource;
	Api.GetAudioSourceState = &NativeGetAudioSourceState;
	Api.PlayOneShot = &NativePlayOneShot;
	Api.GetSoundDuration = &NativeGetSoundDuration;
	Api.GetMasterVolume = &NativeGetMasterVolume;
	Api.SetMasterVolume = &NativeSetMasterVolume;
	Api.GetGroupVolume = &NativeGetGroupVolume;
	Api.SetGroupVolume = &NativeSetGroupVolume;
	Api.AddScript = &NativeAddScript;
	Api.RemoveScript = &NativeRemoveScript;
	Api.GetScriptCount = &NativeGetScriptCount;
	Api.GetScriptClass = &NativeGetScriptClass;
	Api.RequestQuit = &NativeRequestQuit;
	Api.GetPaused = &NativeGetPaused;
	Api.SetPaused = &NativeSetPaused;
	Api.LoadScene = &NativeLoadScene;
	Api.RestartScene = &NativeRestartScene;
	Api.GetScenePath = &NativeGetScenePath;
	Api.PreloadScene = &NativePreloadScene;
	Api.GetPreloadProgress = &NativeGetPreloadProgress;
	Api.GetLoadingProgress = &NativeGetLoadingProgress;
	Api.SaveGame = &NativeSaveGame;
	Api.LoadGame = &NativeLoadGame;
	Api.HasSavedGame = &NativeHasSavedGame;
	Api.DeleteSavedGame = &NativeDeleteSavedGame;
	Api.GetSaveSlots = &NativeGetSaveSlots;
	Api.HasNavMesh = &NativeHasNavMesh;
	Api.FindPath = &NativeFindPath;
	Api.ProjectPointToNavigation = &NativeProjectPointToNavigation;
	Api.NavigationRaycast = &NativeNavigationRaycast;
	Api.GetRandomNavigationPoint = &NativeGetRandomNavigationPoint;
	Api.GetLandscapeHeight = &NativeGetLandscapeHeight;
	return Api;
}

// ---- Script field values, laid out as FScriptManagedApi::SetScriptField describes ----

/** A dynamic value in the layout C# reads, with storage for the values that need converting. */
struct FMarshalledValue
{
	int32 Type = 0;
	int32 AssetType = 0;
	const void* Data = nullptr;
	int32 Size = 0;
	uint8 Bool = 0;
	uint64 Handle = 0;
};

/** Fills Out from Value. Out must not be copied afterwards: Data may point into it or into Value. */
void MarshalValue(const FDynamicValue& Value, FMarshalledValue& Out)
{
	Out.Type = static_cast<int32>(GetDynamicValueType(Value));
	std::visit(
		[&Out](const auto& Stored)
		{
			using FStored = std::decay_t<decltype(Stored)>;
			if constexpr (std::is_same_v<FStored, bool>)
			{
				Out.Bool = Stored ? 1 : 0;
				Out.Data = &Out.Bool;
				Out.Size = 1;
			}
			else if constexpr (std::is_same_v<FStored, std::string>)
			{
				Out.Data = Stored.data();
				Out.Size = static_cast<int32>(Stored.size());
			}
			else if constexpr (std::is_same_v<FStored, FEntity>)
			{
				Out.Handle = FScriptHost::ToHandle(Stored);
				Out.Data = &Out.Handle;
				Out.Size = sizeof(Out.Handle);
			}
			else if constexpr (std::is_same_v<FStored, FAssetRef>)
			{
				Out.AssetType = static_cast<int32>(Stored.Type);
				Out.Data = &Stored.Id;
				Out.Size = sizeof(Stored.Id);
			}
			else
			{
				// Numbers, vectors and quaternions are laid out exactly as C# reads them.
				Out.Data = &Stored;
				Out.Size = static_cast<int32>(sizeof(Stored));
			}
		},
		Value);
}

/** The dynamic value C# described, or nothing if the type, asset type or size is not one SetScriptField accepts. */
std::optional<FDynamicValue> UnmarshalValue(int32 Type, int32 AssetType, const void* Data, int32 Size)
{
	if (Type < 0 || Type > static_cast<int32>(EPropertyType::Scripts) || !IsAssetType(AssetType) || Size < 0 ||
		(Data == nullptr && Size > 0))
	{
		return std::nullopt;
	}
	std::optional<FDynamicValue> Value =
		MakeDynamicValue(static_cast<EPropertyType>(Type), static_cast<EAssetType>(AssetType));
	if (!Value)
	{
		return std::nullopt;
	}
	const bool bRead = std::visit(
		[Data, Size](auto& Stored) -> bool
		{
			using FStored = std::decay_t<decltype(Stored)>;
			if constexpr (std::is_same_v<FStored, bool>)
			{
				if (Size != 1)
				{
					return false;
				}
				uint8 Raw = 0;
				std::memcpy(&Raw, Data, 1);
				Stored = Raw != 0;
			}
			else if constexpr (std::is_same_v<FStored, std::string>)
			{
				Stored = std::string(ToView(static_cast<const uint8*>(Data), Size));
			}
			else if constexpr (std::is_same_v<FStored, FEntity>)
			{
				uint64 Handle = 0;
				if (Size != sizeof(Handle))
				{
					return false;
				}
				std::memcpy(&Handle, Data, sizeof(Handle));
				Stored = FScriptHost::FromHandle(Handle);
			}
			else if constexpr (std::is_same_v<FStored, FAssetRef>)
			{
				if (Size != sizeof(Stored.Id))
				{
					return false;
				}
				std::memcpy(&Stored.Id, Data, sizeof(Stored.Id));
			}
			else
			{
				if (Size != static_cast<int32>(sizeof(Stored)))
				{
					return false;
				}
				std::memcpy(&Stored, Data, sizeof(Stored));
			}
			return true;
		},
		*Value);
	return bRead ? Value : std::nullopt;
}

/** Collects the fields FScriptManagedApi::DescribeScript reports. */
struct FDescribedFields
{
	std::vector<FScriptField> Fields;
	bool bValid = true;
};

void AddDescribedField(
	void* Context, const uint8* Name, int32 NameLength, int32 Type, int32 AssetType, const void* Value, int32 Size)
{
	FDescribedFields& Described = *static_cast<FDescribedFields*>(Context);
	std::optional<FDynamicValue> Unmarshalled = UnmarshalValue(Type, AssetType, Value, Size);
	if (!Unmarshalled)
	{
		Described.bValid = false;
		return;
	}
	Described.Fields.push_back({std::string(ToView(Name, NameLength)), std::move(*Unmarshalled)});
}

struct FScriptInstance
{
	/** 0 when the class could not be instantiated; creation is retried when the class or the assemblies change. */
	intptr_t Handle = 0;
	std::string ClassName;
	bool bStarted = false;
};
} // namespace

struct FScriptHost::FImpl
{
	FScriptContext Context;
	FScriptNativeApi NativeApi = MakeNativeApi();
	FScriptManagedApi ManagedApi;

	/** The instances of each entity's scripts, in the order of its FScriptComponent::Scripts. */
	std::unordered_map<FEntity, std::vector<FScriptInstance>> Instances;
	/** Entities with instances, in the order they got them, so scripts run in a stable order. */
	std::vector<FEntity> Order;

	double TotalSeconds = 0.0;
	/** The same with the time the game was paused. */
	double UnpausedSeconds = 0.0;
	float FixedDeltaSeconds = 0.0f;
	int64 FrameCount = 0;
	/** The physics step whose collision events were delivered last, so each step's events go out exactly once. */
	uint64 DeliveredStep = 0;
	const FWidgetInput* WidgetInput = nullptr;
	/** The same for its updates. */
	uint64 DeliveredWidgetInput = 0;
	/** Every assembly LoadAssembly loaded (UTF-8 absolute paths, each once), in order, for ReloadAssemblies. */
	std::vector<std::string> AssemblyPaths;

	~FImpl()
	{
		if (ManagedApi.Shutdown != nullptr)
		{
			ManagedApi.Shutdown();
		}
		if (GContext == &Context)
		{
			GContext = nullptr;
		}
	}

	/** Makes the scene current for native calls from C#, until the returned guard goes away. */
	struct FSceneScope
	{
		FScriptContext& Context;
		FSceneScope(FScriptContext& InContext, FScene& Scene) : Context(InContext) { Context.Scene = &Scene; }
		~FSceneScope() { Context.Scene = nullptr; }
		FSceneScope(const FSceneScope&) = delete;
		FSceneScope& operator=(const FSceneScope&) = delete;
	};

	void DestroyHandle(intptr_t Handle)
	{
		if (Handle != 0)
		{
			ManagedApi.CallScript(Handle, static_cast<int32>(EScriptEvent::Destroy), 0.0f);
		}
	}

	/** Runs OnDestroy for every instance of the entity's scripts, in order, and forgets them. */
	void DestroyInstances(FEntity Entity)
	{
		const auto Found = Instances.find(Entity);
		if (Found == Instances.end())
		{
			return;
		}
		const std::vector<FScriptInstance> Doomed = std::move(Found->second);
		Instances.erase(Found);
		std::erase(Order, Entity);
		for (const FScriptInstance& Instance : Doomed)
		{
			DestroyHandle(Instance.Handle);
		}
	}

	/** Copies saved field values (the caller's own copy: setters run script code) into a new instance. */
	void ApplyFields(intptr_t Handle, const std::vector<FScriptField>& Fields)
	{
		for (const FScriptField& Field : Fields)
		{
			FMarshalledValue Value;
			MarshalValue(Field.Value, Value);
			// Problems are logged by the managed side, naming the script, entity and field.
			ManagedApi.SetScriptField(Handle,
									  reinterpret_cast<const uint8*>(Field.Name.data()),
									  static_cast<int32>(Field.Name.size()),
									  Value.Type,
									  Value.AssetType,
									  Value.Data,
									  Value.Size);
		}
	}

	/** True if the instances already run exactly the entries' classes, in order (the case of almost every update). */
	static bool MatchesEntries(const std::vector<FScriptInstance>& Current, const std::vector<FScriptEntry>& Entries)
	{
		return Current.size() == Entries.size() &&
			   std::equal(Current.begin(),
						  Current.end(),
						  Entries.begin(),
						  [](const FScriptInstance& Instance, const FScriptEntry& Entry)
						  { return Instance.ClassName == Entry.ClassName; });
	}

	/**
	 * Makes the entity's instances follow its script entries (a copy, since script code runs in between): each entry
	 * keeps the first unclaimed instance of its class, in order, so removing or reordering scripts leaves the others
	 * running. Instances no entry claims are destroyed first; then entries without one get a new instance.
	 */
	void Reconcile(FEntity Entity, const std::vector<FScriptEntry>& Entries)
	{
		std::vector<FScriptInstance> Old = std::move(Instances[Entity]);
		std::vector<FScriptInstance> Kept(Entries.size());
		std::vector<bool> bClaimed(Old.size(), false);
		std::vector<size_t> Missing;
		for (size_t Index = 0; Index < Entries.size(); ++Index)
		{
			size_t Match = 0;
			while (Match < Old.size() && (bClaimed[Match] || Old[Match].ClassName != Entries[Index].ClassName))
			{
				++Match;
			}
			if (Match < Old.size())
			{
				bClaimed[Match] = true;
				Kept[Index] = std::move(Old[Match]);
			}
			else
			{
				Kept[Index].ClassName = Entries[Index].ClassName;
				Missing.push_back(Index);
			}
		}
		Instances[Entity] = std::move(Kept);
		for (size_t Index = 0; Index < Old.size(); ++Index)
		{
			if (!bClaimed[Index])
			{
				DestroyHandle(Old[Index].Handle);
			}
		}
		for (size_t Index : Missing)
		{
			const std::string& ClassName = Entries[Index].ClassName;
			if (ClassName.empty())
			{
				continue;
			}
			const intptr_t Handle = ManagedApi.CreateScript(ToHandle(Entity),
															reinterpret_cast<const uint8*>(ClassName.data()),
															static_cast<int32>(ClassName.size()));
			if (Handle != 0)
			{
				ApplyFields(Handle, Entries[Index].Fields);
			}
			Instances[Entity][Index].Handle = Handle;
		}
	}

	/** Destroys instances whose entity, component or entry went away, creates new ones, and starts them. */
	void Sync(FScene& Scene)
	{
		FRegistry& Registry = Scene.GetRegistry();

		const std::vector<FEntity> Existing = Order;
		for (FEntity Entity : Existing)
		{
			const FScriptComponent* Script = Registry.FindComponent<FScriptComponent>(Entity);
			if (Script == nullptr)
			{
				DestroyInstances(Entity);
			}
			else if (!MatchesEntries(Instances[Entity], Script->Scripts))
			{
				Reconcile(Entity, std::vector<FScriptEntry>(Script->Scripts));
			}
		}

		std::vector<std::pair<FEntity, std::vector<FScriptEntry>>> Created;
		Registry.ForEach<FScriptComponent>(
			[this, &Created](FEntity Entity, const FScriptComponent& Script)
			{
				if (!Instances.contains(Entity))
				{
					Created.emplace_back(Entity, Script.Scripts);
				}
			});
		for (const auto& [Entity, Entries] : Created)
		{
			Order.push_back(Entity);
			Reconcile(Entity, Entries);
		}

		const std::vector<FEntity> Snapshot = Order;
		for (FEntity Entity : Snapshot)
		{
			// Indices, not references: an OnStart may change what the map holds for other entities.
			for (size_t Index = 0;; ++Index)
			{
				const auto Found = Instances.find(Entity);
				if (Found == Instances.end() || Index >= Found->second.size() || !Registry.IsValid(Entity))
				{
					break;
				}
				FScriptInstance& Instance = Found->second[Index];
				if (Instance.Handle != 0 && !Instance.bStarted)
				{
					Instance.bStarted = true;
					ManagedApi.CallScript(Instance.Handle, static_cast<int32>(EScriptEvent::Start), 0.0f);
				}
			}
		}
	}

	/** The started instances of an entity's scripts, in order, as handles (stable while script code runs). */
	std::vector<intptr_t> GetStartedHandles(FEntity Entity) const
	{
		std::vector<intptr_t> Handles;
		if (const auto Found = Instances.find(Entity); Found != Instances.end())
		{
			for (const FScriptInstance& Instance : Found->second)
			{
				if (Instance.Handle != 0 && Instance.bStarted)
				{
					Handles.push_back(Instance.Handle);
				}
			}
		}
		return Handles;
	}

	/** Runs an event on every started script whose entity is still alive and still runs the same instance. */
	void Broadcast(FScene& Scene, EScriptEvent Event, float DeltaSeconds)
	{
		FRegistry& Registry = Scene.GetRegistry();
		std::vector<std::pair<FEntity, intptr_t>> Targets;
		Targets.reserve(Order.size());
		for (FEntity Entity : Order)
		{
			for (intptr_t Handle : GetStartedHandles(Entity))
			{
				Targets.emplace_back(Entity, Handle);
			}
		}
		for (const auto& [Entity, Handle] : Targets)
		{
			// An earlier script may have destroyed this entity or removed its script; it is cleaned up next Sync.
			if (Registry.IsValid(Entity) && Registry.HasComponent<FScriptComponent>(Entity))
			{
				ManagedApi.CallScript(Handle, static_cast<int32>(Event), DeltaSeconds);
			}
		}
	}

	/** Passes the collision events of a physics step not delivered yet to the scripts of the entities involved. */
	void DeliverPhysicsEvents(FScene& Scene)
	{
		IPhysicsWorld* Physics = Context.Physics;
		if (Physics == nullptr || Physics->GetStepCount() == DeliveredStep)
		{
			return;
		}
		DeliveredStep = Physics->GetStepCount();
		// A copy, so nothing a script does while handling one event can change the list being walked.
		const std::vector<FCollisionEvent> Events = Physics->GetCollisionEvents();
		const std::vector<FJointBreakEvent> JointBreaks = Physics->GetJointBreakEvents();
		for (const FCollisionEvent& Event : Events)
		{
			const bool bBegin = Event.Type == ECollisionEventType::Begin;
			if (bBegin && !Event.bTrigger)
			{
				const FEntity ColliderA = Event.ColliderA.IsNull() ? Event.EntityA : Event.ColliderA;
				const FEntity ColliderB = Event.ColliderB.IsNull() ? Event.EntityB : Event.ColliderB;
				CallWithCollision(Scene, Event.EntityA, {Event.EntityB, ColliderA, ColliderB}, Event, Event.Normal);
				CallWithCollision(Scene, Event.EntityB, {Event.EntityA, ColliderB, ColliderA}, Event, -Event.Normal);
				continue;
			}
			const EScriptEvent ScriptEvent = !Event.bTrigger ? EScriptEvent::CollisionExit
											 : bBegin		 ? EScriptEvent::TriggerEnter
															 : EScriptEvent::TriggerExit;
			CallWithEntity(Scene, Event.EntityA, ScriptEvent, Event.EntityB);
			CallWithEntity(Scene, Event.EntityB, ScriptEvent, Event.EntityA);
		}
		for (const FJointBreakEvent& Break : JointBreaks)
		{
			CallWithEntity(Scene, Break.Joint, EScriptEvent::JointBroken, Break.Joint);
			if (Break.EntityA != Break.Joint)
			{
				CallWithEntity(Scene, Break.EntityA, EScriptEvent::JointBroken, Break.Joint);
			}
			if (Break.EntityB != Break.Joint)
			{
				CallWithEntity(Scene, Break.EntityB, EScriptEvent::JointBroken, Break.Joint);
			}
		}
	}

	/** Passes what the mouse did to buttons in this frame to the scripts of each and of the entities above it. */
	void DeliverButtonEvents(FScene& Scene)
	{
		if (WidgetInput == nullptr || WidgetInput->GetUpdateCount() == DeliveredWidgetInput)
		{
			return;
		}
		DeliveredWidgetInput = WidgetInput->GetUpdateCount();
		for (const FButtonEvent& Event : WidgetInput->GetEvents())
		{
			const EScriptEvent ScriptEvent = ToScriptEvent(Event.Type);
			// Found first: what hears of the event may take the button or what is above it away.
			std::vector<FEntity> Entities;
			for (FEntity Entity = Scene.GetRegistry().IsValid(Event.Button) ? Event.Button : NullEntity;
				 !Entity.IsNull();
				 Entity = Scene.GetParent(Entity))
			{
				Entities.push_back(Entity);
			}
			for (const FEntity Entity : Entities)
			{
				CallWithEntity(Scene, Entity, ScriptEvent, Event.Button);
			}
		}
	}

	/** The scripts of an animation's entity hear of its events, and then those of every entity above it. */
	void DeliverAnimationEvents(FScene& Scene)
	{
		const FRegistry& Registry = Scene.GetRegistry();
		std::vector<std::pair<FEntity, std::string>> Events;
		const auto Gather = [&Events](FEntity Entity, const FAnimationPlayback& Playback)
		{
			for (const std::string& Event : Playback.Events)
			{
				Events.emplace_back(Entity, Event);
			}
		};
		Registry.ForEach<FAnimationPlayerComponent>(Gather);
		Registry.ForEach<FAnimationLayerComponent>(Gather);
		for (const auto& [Model, Event] : Events)
		{
			std::vector<FEntity> Entities;
			for (FEntity Entity = Registry.IsValid(Model) ? Model : NullEntity; !Entity.IsNull();
				 Entity = Scene.GetParent(Entity))
			{
				Entities.push_back(Entity);
			}
			for (const FEntity Entity : Entities)
			{
				ForEachStarted(Scene,
							   Entity,
							   [&, &Event = Event, &Model = Model](intptr_t Handle)
							   {
								   ManagedApi.CallScriptWithText(Handle,
																 static_cast<int32>(EScriptEvent::AnimationEvent),
																 Event.data(),
																 static_cast<int32>(Event.size()),
																 ToHandle(Model));
							   });
			}
		}
	}

	/**
	 * Tells an entity's started scripts that it touches another one. Entities are as in
	 * FScriptManagedApi::CallScriptWithCollision.
	 */
	void CallWithCollision(FScene& Scene,
						   FEntity Entity,
						   const std::array<FEntity, 3>& Entities,
						   const FCollisionEvent& Event,
						   const glm::vec3& Normal)
	{
		const std::array<uint64, 3> Handles = {ToHandle(Entities[0]), ToHandle(Entities[1]), ToHandle(Entities[2])};
		const std::array<float, 8> Hit = {Event.Position.x,
										  Event.Position.y,
										  Event.Position.z,
										  Normal.x,
										  Normal.y,
										  Normal.z,
										  Event.Speed,
										  Event.Impulse};
		ForEachStarted(Scene,
					   Entity,
					   [&](intptr_t Handle)
					   { ManagedApi.CallScriptWithCollision(Handle, Handles.data(), Hit.data()); });
	}

	/** Runs an event about another entity on an entity's started scripts. */
	void CallWithEntity(FScene& Scene, FEntity Entity, EScriptEvent Event, FEntity Other)
	{
		ForEachStarted(Scene,
					   Entity,
					   [&](intptr_t Handle)
					   { ManagedApi.CallScriptWithEntity(Handle, static_cast<int32>(Event), ToHandle(Other)); });
	}

	/** Calls a function with the handle of each of an entity's started scripts. */
	void ForEachStarted(FScene& Scene, FEntity Entity, const std::function<void(intptr_t Handle)>& Function)
	{
		const FRegistry& Registry = Scene.GetRegistry();
		for (intptr_t Handle : GetStartedHandles(Entity))
		{
			// An earlier handler may have destroyed the entity or removed its scripts; they are cleaned up next Sync.
			if (Registry.IsValid(Entity) && Registry.HasComponent<FScriptComponent>(Entity))
			{
				Function(Handle);
			}
		}
	}

	/** Drops instances whose class could not be created, so the next Sync tries to create them again. */
	void ForgetFailedInstances()
	{
		for (auto& [Entity, EntityInstances] : Instances)
		{
			std::erase_if(EntityInstances,
						  [](const FScriptInstance& Instance)
						  { return Instance.Handle == 0 && !Instance.ClassName.empty(); });
		}
	}

	bool LoadAssemblyPath(const std::string& Utf8Path)
	{
		return ManagedApi.LoadScriptAssembly(reinterpret_cast<const uint8*>(Utf8Path.data()),
											 static_cast<int32>(Utf8Path.size())) == 0;
	}

	/** The live field values of an instance; empty if they cannot be read (the managed side logs why). */
	std::vector<FScriptField> CaptureFields(intptr_t Handle)
	{
		FDescribedFields Captured;
		if (ManagedApi.CaptureScriptFields(Handle, &Captured, &AddDescribedField) != 0 || !Captured.bValid)
		{
			return {};
		}
		return std::move(Captured.Fields);
	}

	/** See FScriptHost::ReloadAssemblies. */
	bool Reload(FScene& Scene)
	{
		// Scripts the scene removed get OnDestroy and new ones OnStart first, so every instance is started (or failed).
		Sync(Scene);
		// Classes that failed before may exist in the reloaded assemblies: the next update tries them again. Those
		// that fail during the reload keep their place and are reported once.
		ForgetFailedInstances();

		struct FOldInstance
		{
			FEntity Entity;
			size_t Index = 0;
			bool bStarted = false;
			std::vector<FScriptField> Fields;
		};
		std::vector<FOldInstance> Old;
		for (FEntity Entity : Order)
		{
			const std::vector<FScriptInstance>& EntityInstances = Instances.at(Entity);
			for (size_t Index = 0; Index < EntityInstances.size(); ++Index)
			{
				const FScriptInstance& Instance = EntityInstances[Index];
				if (Instance.Handle != 0)
				{
					Old.push_back({Entity, Index, Instance.bStarted, CaptureFields(Instance.Handle)});
				}
			}
		}

		ManagedApi.UnloadScripts();
		bool bLoadedAll = true;
		for (const std::string& Path : AssemblyPaths)
		{
			bLoadedAll = LoadAssemblyPath(Path) && bLoadedAll;
		}

		// Every new instance exists before any OnReloaded runs, so they can find each other.
		FRegistry& Registry = Scene.GetRegistry();
		std::vector<intptr_t> Reloaded;
		for (FOldInstance& Previous : Old)
		{
			FScriptInstance& Instance = Instances.at(Previous.Entity)[Previous.Index];
			Instance.Handle = ManagedApi.CreateScript(ToHandle(Previous.Entity),
													  reinterpret_cast<const uint8*>(Instance.ClassName.data()),
													  static_cast<int32>(Instance.ClassName.size()));
			Instance.bStarted = Instance.Handle != 0 && Previous.bStarted;
			if (Instance.Handle == 0)
			{
				continue;
			}
			// Saved values for fields the old class did not have, then everything the old instance held.
			std::vector<FScriptField> Fields;
			const FScriptComponent* Script = Registry.FindComponent<FScriptComponent>(Previous.Entity);
			if (Script != nullptr && Previous.Index < Script->Scripts.size() &&
				Script->Scripts[Previous.Index].ClassName == Instance.ClassName)
			{
				for (const FScriptField& Saved : Script->Scripts[Previous.Index].Fields)
				{
					const bool bCaptured =
						std::any_of(Previous.Fields.begin(),
									Previous.Fields.end(),
									[&Saved](const FScriptField& Live) { return Live.Name == Saved.Name; });
					if (!bCaptured)
					{
						Fields.push_back(Saved);
					}
				}
			}
			Fields.insert(Fields.end(), Previous.Fields.begin(), Previous.Fields.end());
			const intptr_t Handle = Instance.Handle;
			ApplyFields(Handle, Fields);
			if (Previous.bStarted)
			{
				Reloaded.push_back(Handle);
			}
		}
		for (intptr_t Handle : Reloaded)
		{
			ManagedApi.CallScript(Handle, static_cast<int32>(EScriptEvent::Reloaded), 0.0f);
		}
		return bLoadedAll;
	}

	void UsePhysics(IPhysicsWorld* Physics)
	{
		Context.Physics = Physics;
		DeliveredStep = Physics != nullptr ? Physics->GetStepCount() : 0;
	}

	void UseWidgetInput(const FWidgetInput* Input)
	{
		WidgetInput = Input;
		DeliveredWidgetInput = Input != nullptr ? Input->GetUpdateCount() : 0;
	}

	void RunFrame(FScene& Scene, EScriptEvent UpdateEvent, double DeltaSeconds)
	{
		const FSceneScope Scope(Context, Scene);
		PublishTime(static_cast<float>(DeltaSeconds));
		Sync(Scene);
		DeliverButtonEvents(Scene);
		DeliverAnimationEvents(Scene);
		Broadcast(Scene, UpdateEvent, static_cast<float>(DeltaSeconds));
		if (Context.Loop != nullptr && Context.MouseCaptured)
		{
			// The world of C++ gameplay asks every frame, also when it has no player who would want the mouse.
			Context.Loop->SetWantsMouseCapture(*Context.MouseCaptured);
		}
		UnpausedSeconds += DeltaSeconds;
		++FrameCount;
	}

	void PublishTime(float DeltaSeconds)
	{
		ManagedApi.SetTime(TotalSeconds, UnpausedSeconds, DeltaSeconds, FixedDeltaSeconds, FrameCount);
	}
};

FScriptHost::FScriptHost() : Impl(std::make_unique<FImpl>()) {}

FScriptHost::~FScriptHost() = default;

uint64 FScriptHost::ToHandle(FEntity Entity)
{
	if (Entity.IsNull())
	{
		return 0;
	}
	return (static_cast<uint64>(Entity.Generation) << 32) | static_cast<uint64>(Entity.Index + 1u);
}

FEntity FScriptHost::FromHandle(uint64 Handle)
{
	const uint32 IndexPlusOne = static_cast<uint32>(Handle & 0xFFFFFFFFu);
	if (IndexPlusOne == 0)
	{
		return NullEntity;
	}
	return FEntity{IndexPlusOne - 1u, static_cast<uint32>(Handle >> 32)};
}

std::filesystem::path FindDotNetRoot()
{
	int32 Result = 0;
	const std::filesystem::path HostFxr = FindHostFxr(std::filesystem::path(), Result);
	// <root>/host/fxr/<version>/hostfxr.dll
	return HostFxr.empty() ? HostFxr : HostFxr.parent_path().parent_path().parent_path().parent_path();
}

std::unique_ptr<FScriptHost> FScriptHost::Create(const FScriptHostDesc& Desc)
{
	PP_CHECKF(Desc.Types != nullptr, "The script host needs the reflected types");
	PP_CHECKF(GContext == nullptr, "Only one script host may exist at a time");

	const std::filesystem::path EngineAssembly = Desc.EngineAssemblyDirectory / "PolygonPounder.Scripting.dll";
	const std::filesystem::path RuntimeConfig =
		Desc.EngineAssemblyDirectory / "PolygonPounder.Scripting.runtimeconfig.json";
	std::error_code Error;
	if (!std::filesystem::exists(EngineAssembly, Error) || !std::filesystem::exists(RuntimeConfig, Error))
	{
		PP_LOG(Script,
			   Error,
			   "The engine's managed assembly is missing from %s (build the PolygonPounderManaged target)",
			   ToUtf8(Desc.EngineAssemblyDirectory).c_str());
		return nullptr;
	}
	if (!LoadHostFxr(Desc.DotNetRoot) || !StartRuntime(RuntimeConfig))
	{
		return nullptr;
	}

	const FDotNetString AssemblyPath = EngineAssembly.native();
	int32 Result = GRuntime.LoadAssembly(AssemblyPath.c_str(), nullptr, nullptr);
	if (Result != 0)
	{
		PP_LOG(Script,
			   Error,
			   "Cannot load %s (error 0x%08x)",
			   ToUtf8(EngineAssembly).c_str(),
			   static_cast<uint32>(Result));
		return nullptr;
	}
	FScriptBridgeInitialize Initialize = nullptr;
	Result = GRuntime.GetFunctionPointer(PP_DOTNET_TEXT("PolygonPounder.Internal.Bridge, PolygonPounder.Scripting"),
										 PP_DOTNET_TEXT("Initialize"),
										 UNMANAGEDCALLERSONLY_METHOD,
										 nullptr,
										 nullptr,
										 reinterpret_cast<void**>(&Initialize));
	if (Result != 0 || Initialize == nullptr)
	{
		PP_LOG(
			Script, Error, "The engine's managed assembly has no bridge (error 0x%08x)", static_cast<uint32>(Result));
		return nullptr;
	}

	std::unique_ptr<FScriptHost> Host(new FScriptHost());
	FImpl& Impl = *Host->Impl;
	Impl.Context.Types = Desc.Types;
	Impl.Context.Assets = Desc.Assets;
	if (Desc.Assets != nullptr)
	{
		Impl.Context.Prefabs = std::make_unique<FPrefabSpawner>(*Desc.Types, *Desc.Assets, "Script");
	}
	Impl.Context.Input = Desc.Input;
	Impl.UsePhysics(Desc.Physics);
	Impl.Context.Navigation = Desc.Navigation;
	Impl.Context.Audio = Desc.Audio;
	GContext = &Impl.Context;
	if (Initialize(&Impl.NativeApi, &Impl.ManagedApi) != 0)
	{
		PP_LOG(Script,
			   Error,
			   "The engine's managed assembly does not match this engine build (rebuild PolygonPounderManaged)");
		Impl.ManagedApi.Shutdown = nullptr;
		return nullptr;
	}
	return Host;
}

bool FScriptHost::LoadAssembly(const std::filesystem::path& Path)
{
	const std::string Utf8 = ToUtf8(std::filesystem::absolute(Path));
	const bool bLoaded = Impl->LoadAssemblyPath(Utf8);
	if (bLoaded)
	{
		if (std::find(Impl->AssemblyPaths.begin(), Impl->AssemblyPaths.end(), Utf8) == Impl->AssemblyPaths.end())
		{
			Impl->AssemblyPaths.push_back(Utf8);
		}
		// Classes that were missing may exist now: forget failed instances so the next update tries again. The
		// entity's other instances stay, and the next Sync creates instances for the entries that lost theirs.
		Impl->ForgetFailedInstances();
	}
	return bLoaded;
}

bool FScriptHost::IsAssemblyLoaded(const std::filesystem::path& Path) const
{
	const std::string Utf8 = ToUtf8(std::filesystem::absolute(Path));
	return std::find(Impl->AssemblyPaths.begin(), Impl->AssemblyPaths.end(), Utf8) != Impl->AssemblyPaths.end();
}

bool FScriptHost::ReloadAssemblies(FScene& Scene)
{
	const FImpl::FSceneScope Scope(Impl->Context, Scene);
	return Impl->Reload(Scene);
}

uint32 FScriptHost::GetNumUnloadingScriptContexts()
{
	return static_cast<uint32>(std::max(Impl->ManagedApi.GetUnloadingContextCount(), 0));
}

void FScriptHost::FixedUpdate(FScene& Scene, double FixedDeltaSeconds)
{
	const FImpl::FSceneScope Scope(Impl->Context, Scene);
	Impl->FixedDeltaSeconds = static_cast<float>(FixedDeltaSeconds);
	Impl->PublishTime(static_cast<float>(FixedDeltaSeconds));
	Impl->Sync(Scene);
	Impl->DeliverPhysicsEvents(Scene);
	Impl->Broadcast(Scene, EScriptEvent::FixedUpdate, static_cast<float>(FixedDeltaSeconds));
}

void FScriptHost::Update(FScene& Scene, double DeltaSeconds)
{
	Impl->RunFrame(Scene, EScriptEvent::Update, DeltaSeconds);
	Impl->TotalSeconds += DeltaSeconds;
}

void FScriptHost::UpdatePaused(FScene& Scene, double DeltaSeconds)
{
	Impl->RunFrame(Scene, EScriptEvent::PausedUpdate, DeltaSeconds);
}

void FScriptHost::DestroyAllScripts(FScene& Scene)
{
	const FImpl::FSceneScope Scope(Impl->Context, Scene);
	const std::vector<FEntity> Entities = Impl->Order;
	for (FEntity Entity : Entities)
	{
		Impl->DestroyInstances(Entity);
	}
	// The next session reads prefabs again: they may have been edited meanwhile.
	if (Impl->Context.Prefabs)
	{
		Impl->Context.Prefabs->Clear();
	}
}

void FScriptHost::SetInput(const FInputState* Input)
{
	Impl->Context.Input = Input;
}

void FScriptHost::SetPhysics(IPhysicsWorld* Physics)
{
	Impl->UsePhysics(Physics);
}

void FScriptHost::SetNavigation(INavigationSystem* Navigation)
{
	Impl->Context.Navigation = Navigation;
}

void FScriptHost::SetLandscapes(const FLandscapeLibrary* Landscapes)
{
	Impl->Context.Landscapes = Landscapes;
}

void FScriptHost::SetWidgetInput(const FWidgetInput* WidgetInput)
{
	Impl->UseWidgetInput(WidgetInput);
}

void FScriptHost::SetAudio(IAudioEngine* Audio)
{
	Impl->Context.Audio = Audio;
}

void FScriptHost::SetSaveGames(const FSaveGameStore* SaveGames)
{
	Impl->Context.SaveGames = SaveGames;
}

void FScriptHost::SetLoop(FEngineLoop* Loop)
{
	Impl->Context.Loop = Loop;
	Impl->Context.MouseCaptured.reset();
}

void FScriptHost::SetLevels(FLevelLoader* Levels)
{
	Impl->Context.Levels = Levels;
}

uint32 FScriptHost::GetNumScripts() const
{
	return static_cast<uint32>(Impl->ManagedApi.GetLiveScriptCount());
}

bool FScriptHost::HasScript(FEntity Entity) const
{
	return GetNumScripts(Entity) > 0;
}

uint32 FScriptHost::GetNumScripts(FEntity Entity) const
{
	const auto Found = Impl->Instances.find(Entity);
	if (Found == Impl->Instances.end())
	{
		return 0;
	}
	return static_cast<uint32>(std::count_if(Found->second.begin(),
											 Found->second.end(),
											 [](const FScriptInstance& Instance) { return Instance.Handle != 0; }));
}

std::vector<FScriptEntry> FScriptHost::GetLiveScripts(FScene& Scene, FEntity Entity)
{
	std::vector<FScriptEntry> Live;
	const auto Found = Impl->Instances.find(Entity);
	if (Found == Impl->Instances.end())
	{
		return Live;
	}
	const FImpl::FSceneScope Scope(Impl->Context, Scene);
	// A copy of the handles: a getter may change the scene, and the next Sync the instances.
	const std::vector<FScriptInstance> Instances = Found->second;
	for (const FScriptInstance& Instance : Instances)
	{
		if (Instance.Handle != 0)
		{
			Live.push_back(FScriptEntry{Instance.ClassName, Impl->CaptureFields(Instance.Handle)});
		}
	}
	return Live;
}

std::vector<std::string> FScriptHost::GetScriptClasses() const
{
	std::vector<std::string> Names;
	const FScriptAddName AddName = [](void* Context, const uint8* Name, int32 NameLength)
	{ static_cast<std::vector<std::string>*>(Context)->emplace_back(ToView(Name, NameLength)); };
	if (Impl->ManagedApi.ListScriptClasses(&Names, AddName) != 0)
	{
		Names.clear();
	}
	return Names;
}

std::optional<std::vector<FScriptField>> FScriptHost::DescribeScript(std::string_view ClassName)
{
	FDescribedFields Described;
	if (Impl->ManagedApi.DescribeScript(reinterpret_cast<const uint8*>(ClassName.data()),
										static_cast<int32>(ClassName.size()),
										&Described,
										&AddDescribedField) != 0)
	{
		return std::nullopt;
	}
	if (!Described.bValid)
	{
		PP_LOG(Script,
			   Error,
			   "Script '%.*s' described a field the engine cannot store",
			   static_cast<int>(ClassName.size()),
			   ClassName.data());
		return std::nullopt;
	}
	return std::move(Described.Fields);
}

FScriptSessionSystem::FScriptSessionSystem(FScriptHost& InHost, FScene& InScene, const FScriptSessionDesc& Desc)
	: FScriptSystem(InHost), SessionHost(InHost), Scene(InScene)
{
	SessionHost.SetPhysics(Desc.Physics);
	SessionHost.SetNavigation(Desc.Navigation);
	SessionHost.SetLandscapes(Desc.Landscapes);
	SessionHost.SetAudio(Desc.Audio);
	SessionHost.SetInput(Desc.Input);
	SessionHost.SetWidgetInput(Desc.WidgetInput);
	SessionHost.SetSaveGames(Desc.SaveGames);
	SessionHost.SetLoop(Desc.Loop);
	SessionHost.SetLevels(Desc.Levels);
}

FScriptSessionSystem::~FScriptSessionSystem()
{
	// OnDestroy may still use what the session has, so it is disconnected only afterwards.
	SessionHost.DestroyAllScripts(Scene);
	SessionHost.SetPhysics(nullptr);
	SessionHost.SetNavigation(nullptr);
	SessionHost.SetLandscapes(nullptr);
	SessionHost.SetAudio(nullptr);
	SessionHost.SetInput(nullptr);
	SessionHost.SetWidgetInput(nullptr);
	SessionHost.SetSaveGames(nullptr);
	SessionHost.SetLoop(nullptr);
	SessionHost.SetLevels(nullptr);
}