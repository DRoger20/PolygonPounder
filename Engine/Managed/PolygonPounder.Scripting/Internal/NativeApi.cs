using System;
using System.Runtime.InteropServices;

namespace PolygonPounder.Internal;

/// <summary>
/// Engine functions handed to managed code when the host starts. The layout must match FScriptNativeApi in
/// Engine/Source/Scripting/ScriptNativeApi.h field for field; bump <see cref="CurrentVersion"/> on both sides
/// whenever it changes.
/// </summary>
[StructLayout(LayoutKind.Sequential)]
internal unsafe struct NativeApi
{
	public const uint CurrentVersion = 16;

	public uint StructSize;
	public uint Version;

	public delegate* unmanaged[Cdecl]<int, byte*, int, void> Log;

	public delegate* unmanaged[Cdecl]<byte*, int, ulong> CreateEntity;
	public delegate* unmanaged[Cdecl]<ulong, void> DestroyEntity;
	public delegate* unmanaged[Cdecl]<ulong, byte> IsEntityValid;
	public delegate* unmanaged[Cdecl]<byte*, int, ulong> FindEntityByName;
	public delegate* unmanaged[Cdecl]<ulong, byte**, int*, int> GetEntityName;
	public delegate* unmanaged[Cdecl]<ulong, byte*, int, int> SetEntityName;
	public delegate* unmanaged[Cdecl]<ulong, ulong> GetParent;
	public delegate* unmanaged[Cdecl]<ulong, ulong, int> SetParent;
	public delegate* unmanaged[Cdecl]<ulong, int> GetChildCount;
	public delegate* unmanaged[Cdecl]<ulong, int, ulong> GetChild;
	public delegate* unmanaged[Cdecl]<ulong, float*, int> GetWorldMatrix;

	public delegate* unmanaged[Cdecl]<byte*, int, uint*, int> FindComponentType;
	public delegate* unmanaged[Cdecl]<uint, byte*, int, int> FindProperty;
	public delegate* unmanaged[Cdecl]<ulong, uint, int> HasComponent;
	public delegate* unmanaged[Cdecl]<ulong, uint, int> AddComponent;
	public delegate* unmanaged[Cdecl]<ulong, uint, int> RemoveComponent;
	public delegate* unmanaged[Cdecl]<ulong, uint, int, void*, int, int> GetProperty;
	public delegate* unmanaged[Cdecl]<ulong, uint, int, void*, int, int> SetProperty;
	public delegate* unmanaged[Cdecl]<ulong, uint, int, byte**, int*, int> GetStringProperty;
	public delegate* unmanaged[Cdecl]<ulong, uint, int, byte*, int, int> SetStringProperty;

	public delegate* unmanaged[Cdecl]<int, byte*, int, uint> LoadAsset;
	public delegate* unmanaged[Cdecl]<int, uint, byte**, int*, int> GetAssetPath;
	public delegate* unmanaged[Cdecl]<byte*, int, ulong, ulong> Instantiate;

	public delegate* unmanaged[Cdecl]<int, int, byte> GetKeyState;
	public delegate* unmanaged[Cdecl]<int, int, byte> GetMouseButtonState;
	public delegate* unmanaged[Cdecl]<double*, void> GetMouseState;
	public delegate* unmanaged[Cdecl]<int, int, byte> GetGamepadButtonState;
	public delegate* unmanaged[Cdecl]<int, float> GetGamepadAxis;
	public delegate* unmanaged[Cdecl]<int, byte> GetGamepadState;
	public delegate* unmanaged[Cdecl]<int> GetMouseCaptured;
	public delegate* unmanaged[Cdecl]<int, void> SetMouseCaptured;

	public delegate* unmanaged[Cdecl]<float*, float*, float, ulong, uint, ulong*, float*, int> Raycast;
	public delegate* unmanaged[Cdecl]<float*, float, uint, ulong**, int> OverlapSphere;
	public delegate* unmanaged[Cdecl]<ulong, int, float*, int> AddForce;
	public delegate* unmanaged[Cdecl]<float*, int> GetGravity;
	public delegate* unmanaged[Cdecl]<float*, int> SetGravity;

	public delegate* unmanaged[Cdecl]<ulong, int, int> ControlAudioSource;
	public delegate* unmanaged[Cdecl]<ulong, byte*, byte*, double*, int> GetAudioSourceState;
	public delegate* unmanaged[Cdecl]<uint, float, int, float*, int> PlayOneShot;
	public delegate* unmanaged[Cdecl]<uint, double*, int> GetSoundDuration;
	public delegate* unmanaged[Cdecl]<float*, int> GetMasterVolume;
	public delegate* unmanaged[Cdecl]<float, int> SetMasterVolume;
	public delegate* unmanaged[Cdecl]<int, float*, int> GetGroupVolume;
	public delegate* unmanaged[Cdecl]<int, float, int> SetGroupVolume;

	public delegate* unmanaged[Cdecl]<ulong, byte*, int, int> AddScript;
	public delegate* unmanaged[Cdecl]<ulong, byte*, int, int> RemoveScript;
	public delegate* unmanaged[Cdecl]<ulong, int> GetScriptCount;
	public delegate* unmanaged[Cdecl]<ulong, int, byte**, int*, int> GetScriptClass;

	public delegate* unmanaged[Cdecl]<int> RequestQuit;

	public delegate* unmanaged[Cdecl]<int> GetPaused;
	public delegate* unmanaged[Cdecl]<int, void> SetPaused;

	public delegate* unmanaged[Cdecl]<byte*, int, int> LoadScene;
	public delegate* unmanaged[Cdecl]<int> RestartScene;
	public delegate* unmanaged[Cdecl]<byte**, int*, void> GetScenePath;
	public delegate* unmanaged[Cdecl]<byte*, int, int> PreloadScene;
	public delegate* unmanaged[Cdecl]<byte*, int, float> GetPreloadProgress;
	public delegate* unmanaged[Cdecl]<float> GetLoadingProgress;

	public delegate* unmanaged[Cdecl]<byte*, int, byte*, int, int> SaveGame;
	public delegate* unmanaged[Cdecl]<byte*, int, byte**, int*, int> LoadGame;
	public delegate* unmanaged[Cdecl]<byte*, int, int> HasSavedGame;
	public delegate* unmanaged[Cdecl]<byte*, int, int> DeleteSavedGame;
	public delegate* unmanaged[Cdecl]<byte**, int*, void> GetSaveSlots;

	public delegate* unmanaged[Cdecl]<int> HasNavMesh;
	public delegate* unmanaged[Cdecl]<float*, float*, float**, int*, int> FindPath;
	public delegate* unmanaged[Cdecl]<float*, float*, float*, int> ProjectPointToNavigation;
	public delegate* unmanaged[Cdecl]<float*, float*, float*, int> NavigationRaycast;
	public delegate* unmanaged[Cdecl]<float*, float, float*, int> GetRandomNavigationPoint;
	public delegate* unmanaged[Cdecl]<float*, float*, int> GetLandscapeHeight;
}

/// <summary>Status codes returned by the native functions.</summary>
internal static class NativeStatus
{
	public const int Ok = 0;
	public const int InvalidEntity = -1;
	public const int MissingComponent = -2;
	public const int InvalidArgument = -3;
}

/// <summary>Access to the engine's functions, valid while a script host is running.</summary>
internal static unsafe class Native
{
	private static NativeApi s_Api;
	private static bool s_IsInitialized;

	public static ref readonly NativeApi Api
	{
		get
		{
			if (!s_IsInitialized)
			{
				throw new InvalidOperationException("The Polygon Pounder script host is not running");
			}
			return ref s_Api;
		}
	}

	public static void Initialize(in NativeApi api)
	{
		s_Api = api;
		s_IsInitialized = true;
	}

	public static void Shutdown()
	{
		s_Api = default;
		s_IsInitialized = false;
	}
}
