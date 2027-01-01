using System;
using System.Collections.Generic;
using System.Numerics;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

namespace PolygonPounder.Internal;

/// <summary>
/// Managed functions handed to the native host. The layout must match FScriptManagedApi in
/// Engine/Source/Scripting/ScriptNativeApi.h field for field.
/// </summary>
[StructLayout(LayoutKind.Sequential)]
internal unsafe struct ManagedApi
{
	public const uint CurrentVersion = 16;

	public uint StructSize;
	public uint Version;
	public delegate* unmanaged[Cdecl]<byte*, int, int> LoadScriptAssembly;
	public delegate* unmanaged[Cdecl]<ulong, byte*, int, nint> CreateScript;
	public delegate* unmanaged[Cdecl]<nint, int, float, int> CallScript;
	public delegate* unmanaged[Cdecl]<double, double, float, float, long, void> SetTime;
	public delegate* unmanaged[Cdecl]<int> GetLiveScriptCount;
	public delegate* unmanaged[Cdecl]<void> Shutdown;
	public delegate* unmanaged[Cdecl]<nint, byte*, int, int, int, void*, int, int> SetScriptField;
	public delegate* unmanaged[Cdecl]<byte*, int, void*, delegate* unmanaged[Cdecl]<void*, byte*, int, int, int, void*, int, void>, int>
		DescribeScript;
	public delegate* unmanaged[Cdecl]<nint, int, ulong, int> CallScriptWithEntity;
	public delegate* unmanaged[Cdecl]<nint, ulong*, float*, int> CallScriptWithCollision;
	public delegate* unmanaged[Cdecl]<nint, int, byte*, int, ulong, int> CallScriptWithText;
	public delegate* unmanaged[Cdecl]<nint, void*, delegate* unmanaged[Cdecl]<void*, byte*, int, int, int, void*, int, void>, int>
		CaptureScriptFields;
	public delegate* unmanaged[Cdecl]<void> UnloadScripts;
	public delegate* unmanaged[Cdecl]<int> GetUnloadingContextCount;
	public delegate* unmanaged[Cdecl]<void*, delegate* unmanaged[Cdecl]<void*, byte*, int, void>, int> ListScriptClasses;
}

/// <summary>
/// Entry points called by the native script host. None of them may let an exception escape into native code, so
/// each one catches everything and reports it through the engine log.
/// </summary>
internal static unsafe class Bridge
{
	private const int EventStart = 0;
	private const int EventUpdate = 1;
	private const int EventFixedUpdate = 2;
	private const int EventDestroy = 3;
	private const int EventCollisionEnter = 4;
	private const int EventCollisionExit = 5;
	private const int EventTriggerEnter = 6;
	private const int EventTriggerExit = 7;
	private const int EventReloaded = 8;
	private const int EventButtonHovered = 9;
	private const int EventButtonUnhovered = 10;
	private const int EventButtonPressed = 11;
	private const int EventButtonReleased = 12;
	private const int EventButtonClicked = 13;
	private const int EventPausedUpdate = 14;
	private const int EventJointBroken = 15;
	private const int EventAnimation = 16;

	private const int StatusOk = 0;
	private const int StatusScriptThrew = 1;
	private const int StatusFailed = -1;

	private static readonly Dictionary<string, Type> s_ScriptTypes = new(StringComparer.Ordinal);
	private static readonly HashSet<nint> s_LiveScripts = new();
	// The live scripts of each entity (by handle), in the order they were created.
	private static readonly Dictionary<ulong, List<Script>> s_ScriptsByEntity = new();
	private static ScriptLoadContext? s_LoadContext;
	// Load contexts that were unloaded, watched until the garbage collector has really freed them.
	private static readonly List<WeakReference> s_UnloadingContexts = new();

	/// <summary>Called once per host start with the engine's functions; fills in the managed ones.</summary>
	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	public static int Initialize(NativeApi* native, ManagedApi* managed)
	{
		try
		{
			if (native == null || managed == null || native->StructSize != (uint)sizeof(NativeApi) ||
				native->Version != NativeApi.CurrentVersion || managed->StructSize != (uint)sizeof(ManagedApi) ||
				managed->Version != ManagedApi.CurrentVersion)
			{
				return StatusFailed;
			}
			ResetState();
			Native.Initialize(*native);
			managed->LoadScriptAssembly = &LoadScriptAssembly;
			managed->CreateScript = &CreateScript;
			managed->CallScript = &CallScript;
			managed->SetTime = &SetTime;
			managed->GetLiveScriptCount = &GetLiveScriptCount;
			managed->Shutdown = &Shutdown;
			managed->SetScriptField = &SetScriptField;
			managed->DescribeScript = &DescribeScript;
			managed->CallScriptWithEntity = &CallScriptWithEntity;
			managed->CallScriptWithCollision = &CallScriptWithCollision;
			managed->CallScriptWithText = &CallScriptWithText;
			managed->CaptureScriptFields = &CaptureScriptFields;
			managed->UnloadScripts = &UnloadScripts;
			managed->GetUnloadingContextCount = &GetUnloadingContextCount;
			managed->ListScriptClasses = &ListScriptClasses;
			return StatusOk;
		}
		catch
		{
			return StatusFailed;
		}
	}

	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static int LoadScriptAssembly(byte* path, int length)
	{
		string assemblyPath = Utf8.Decode(path, length);
		try
		{
			s_LoadContext ??= new ScriptLoadContext();
			Assembly assembly = s_LoadContext.LoadScriptAssembly(assemblyPath);
			int count = 0;
			foreach (Type type in assembly.GetTypes())
			{
				if (!type.IsAbstract && typeof(Script).IsAssignableFrom(type) && type.FullName != null)
				{
					if (s_ScriptTypes.TryGetValue(type.FullName, out Type? existing) && existing != type)
					{
						Log.Warning($"Script class '{type.FullName}' from '{assemblyPath}' replaces the one from " +
									$"assembly '{existing.Assembly.GetName().Name}'");
					}
					s_ScriptTypes[type.FullName] = type;
					++count;
				}
			}
			Log.Info($"Loaded {count} script classes from '{assemblyPath}'");
			return StatusOk;
		}
		catch (ReflectionTypeLoadException exception)
		{
			ReportFailure($"Cannot load script assembly '{assemblyPath}'", exception.LoaderExceptions[0] ?? exception);
			return StatusFailed;
		}
		catch (Exception exception)
		{
			ReportFailure($"Cannot load script assembly '{assemblyPath}'", exception);
			return StatusFailed;
		}
	}

	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static nint CreateScript(ulong entity, byte* className, int length)
	{
		string name = Utf8.Decode(className, length);
		try
		{
			if (!s_ScriptTypes.TryGetValue(name, out Type? type))
			{
				Log.Error($"Unknown script class '{name}' on {new Entity(entity)}: it must be a non-abstract class " +
						  "deriving from PolygonPounder.Script, named by its full name, in a loaded script assembly");
				return 0;
			}
			var script = (Script)Activator.CreateInstance(type)!;
			script.Attach(new Entity(entity));
			nint handle = GCHandle.ToIntPtr(GCHandle.Alloc(script));
			s_LiveScripts.Add(handle);
			if (!s_ScriptsByEntity.TryGetValue(entity, out List<Script>? scripts))
			{
				scripts = new List<Script>();
				s_ScriptsByEntity.Add(entity, scripts);
			}
			scripts.Add(script);
			return handle;
		}
		catch (Exception exception)
		{
			ReportFailure($"Cannot create script '{name}' on {SafeDescribe(entity)}", Unwrap(exception));
			return 0;
		}
	}

	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static int CallScript(nint handle, int scriptEvent, float deltaTime)
	{
		if (!s_LiveScripts.Contains(handle))
		{
			return StatusFailed;
		}
		var script = (Script)GCHandle.FromIntPtr(handle).Target!;
		try
		{
			switch (scriptEvent)
			{
				case EventStart:
					script.OnStart();
					break;
				case EventUpdate:
					script.OnUpdate(deltaTime);
					break;
				case EventPausedUpdate:
					script.OnPausedUpdate(deltaTime);
					break;
				case EventFixedUpdate:
					script.OnFixedUpdate(deltaTime);
					break;
				case EventDestroy:
					script.OnDestroy();
					break;
				case EventReloaded:
					script.OnReloaded();
					break;
				default:
					return StatusFailed;
			}
			return StatusOk;
		}
		catch (Exception exception)
		{
			ReportFailure($"Script '{script.GetType().FullName}' on {SafeDescribe(script.Entity.Handle)} threw in " +
						  EventName(scriptEvent), exception);
			return StatusScriptThrew;
		}
		finally
		{
			if (scriptEvent == EventDestroy)
			{
				Free(handle);
			}
		}
	}

	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static int CaptureScriptFields(nint handle, void* context,
		delegate* unmanaged[Cdecl]<void*, byte*, int, int, int, void*, int, void> addField)
	{
		if (!s_LiveScripts.Contains(handle))
		{
			return StatusFailed;
		}
		var script = (Script)GCHandle.FromIntPtr(handle).Target!;
		try
		{
			ScriptFields.Describe(script, context, addField);
			return StatusOk;
		}
		catch (Exception exception)
		{
			ReportFailure($"Cannot read the fields of script '{script.GetType().FullName}' on " +
						  SafeDescribe(script.Entity.Handle), Unwrap(exception));
			return StatusFailed;
		}
	}

	/// <summary>
	/// Frees every script without calling OnDestroy and unloads the script assemblies, keeping the host running so
	/// they can be loaded again (hot reload).
	/// </summary>
	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static void UnloadScripts()
	{
		try
		{
			UnloadScriptAssemblies();
		}
		catch (Exception exception)
		{
			ReportFailure("Cannot unload the script assemblies", exception);
		}
	}

	/// <summary>Reports the full name of every script class the loaded assemblies define, in ordinal order.</summary>
	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static int ListScriptClasses(void* context, delegate* unmanaged[Cdecl]<void*, byte*, int, void> addName)
	{
		try
		{
			var names = new List<string>(s_ScriptTypes.Keys);
			names.Sort(StringComparer.Ordinal);
			foreach (string name in names)
			{
				byte[] bytes = Utf8.Encode(name);
				fixed (byte* data = bytes)
				{
					addName(context, data, bytes.Length);
				}
			}
			return StatusOk;
		}
		catch (Exception exception)
		{
			ReportFailure("Cannot list the script classes", exception);
			return StatusFailed;
		}
	}

	/// <summary>
	/// How many unloaded load contexts the garbage collector has not freed yet, after collecting a few times: more
	/// than zero means something still references a type of an old script assembly.
	/// </summary>
	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static int GetUnloadingContextCount()
	{
		try
		{
			for (int attempt = 0; attempt < 10 && s_UnloadingContexts.Exists(context => context.IsAlive); ++attempt)
			{
				GC.Collect();
				GC.WaitForPendingFinalizers();
			}
			s_UnloadingContexts.RemoveAll(context => !context.IsAlive);
			return s_UnloadingContexts.Count;
		}
		catch
		{
			return StatusFailed;
		}
	}

	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static int CallScriptWithCollision(nint handle, ulong* entities, float* hit)
	{
		if (!s_LiveScripts.Contains(handle))
		{
			return StatusFailed;
		}
		var script = (Script)GCHandle.FromIntPtr(handle).Target!;
		try
		{
			script.OnCollisionEnter(new Collision(new Entity(entities[0]), new Entity(entities[1]),
				new Entity(entities[2]), new Vector3(hit[0], hit[1], hit[2]), new Vector3(hit[3], hit[4], hit[5]),
				hit[6], hit[7]));
			return StatusOk;
		}
		catch (Exception exception)
		{
			ReportFailure($"Script '{script.GetType().FullName}' on {SafeDescribe(script.Entity.Handle)} threw in " +
						  EventName(EventCollisionEnter), exception);
			return StatusScriptThrew;
		}
	}

	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static int CallScriptWithText(nint handle, int scriptEvent, byte* text, int length, ulong entity)
	{
		if (!s_LiveScripts.Contains(handle) || scriptEvent != EventAnimation)
		{
			return StatusFailed;
		}
		var script = (Script)GCHandle.FromIntPtr(handle).Target!;
		try
		{
			script.OnAnimationEvent(Encoding.UTF8.GetString(text, length), new Entity(entity));
			return StatusOk;
		}
		catch (Exception exception)
		{
			ReportFailure($"Script '{script.GetType().FullName}' on {SafeDescribe(script.Entity.Handle)} threw in " +
						  EventName(scriptEvent), exception);
			return StatusScriptThrew;
		}
	}

	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static int CallScriptWithEntity(nint handle, int scriptEvent, ulong other)
	{
		if (!s_LiveScripts.Contains(handle))
		{
			return StatusFailed;
		}
		var script = (Script)GCHandle.FromIntPtr(handle).Target!;
		var otherEntity = new Entity(other);
		try
		{
			switch (scriptEvent)
			{
				case EventCollisionExit:
					script.OnCollisionExit(otherEntity);
					break;
				case EventTriggerEnter:
					script.OnTriggerEnter(otherEntity);
					break;
				case EventTriggerExit:
					script.OnTriggerExit(otherEntity);
					break;
				case EventJointBroken:
					script.OnJointBroken(otherEntity);
					break;
				case EventButtonHovered:
					script.OnButtonHovered(otherEntity);
					break;
				case EventButtonUnhovered:
					script.OnButtonUnhovered(otherEntity);
					break;
				case EventButtonPressed:
					script.OnButtonPressed(otherEntity);
					break;
				case EventButtonReleased:
					script.OnButtonReleased(otherEntity);
					break;
				case EventButtonClicked:
					script.OnButtonClicked(otherEntity);
					break;
				default:
					return StatusFailed;
			}
			return StatusOk;
		}
		catch (Exception exception)
		{
			ReportFailure($"Script '{script.GetType().FullName}' on {SafeDescribe(script.Entity.Handle)} threw in " +
						  EventName(scriptEvent), exception);
			return StatusScriptThrew;
		}
	}

	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static void SetTime(
		double totalTime, double unpausedTime, float deltaTime, float fixedDeltaTime, long frameCount)
	{
		Time.TotalTime = totalTime;
		Time.UnpausedTime = unpausedTime;
		Time.DeltaTime = deltaTime;
		Time.FixedDeltaTime = fixedDeltaTime;
		Time.FrameCount = frameCount;
	}

	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static int GetLiveScriptCount() => s_LiveScripts.Count;

	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static int SetScriptField(nint handle, byte* name, int nameLength, int type, int assetType, void* value,
		int size)
	{
		if (!s_LiveScripts.Contains(handle))
		{
			return StatusFailed;
		}
		var script = (Script)GCHandle.FromIntPtr(handle).Target!;
		try
		{
			return ScriptFields.Apply(script, Utf8.Decode(name, nameLength), type, assetType, value, size);
		}
		catch (Exception exception)
		{
			ReportFailure($"Cannot set a field of script '{script.GetType().FullName}' on " +
						  SafeDescribe(script.Entity.Handle), exception);
			return StatusScriptThrew;
		}
	}

	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static int DescribeScript(byte* className, int length, void* context,
		delegate* unmanaged[Cdecl]<void*, byte*, int, int, int, void*, int, void> addField)
	{
		string name = Utf8.Decode(className, length);
		try
		{
			if (!s_ScriptTypes.TryGetValue(name, out Type? type))
			{
				Log.Error($"Cannot describe unknown script class '{name}'");
				return StatusFailed;
			}
			ScriptFields.Describe(Activator.CreateInstance(type)!, context, addField);
			return StatusOk;
		}
		catch (Exception exception)
		{
			ReportFailure($"Cannot describe script '{name}'", Unwrap(exception));
			return StatusFailed;
		}
	}

	/// <summary>Frees every script without calling OnDestroy, unloads the script assemblies and detaches.</summary>
	[UnmanagedCallersOnly(CallConvs = new[] { typeof(CallConvCdecl) })]
	private static void Shutdown()
	{
		try
		{
			ResetState();
		}
		catch
		{
			// Nothing can be reported here: the native side is going away.
		}
		Native.Shutdown();
	}

	private static void ResetState()
	{
		UnloadScriptAssemblies();
		s_UnloadingContexts.Clear();
		Time.TotalTime = 0;
		Time.UnpausedTime = 0;
		Time.DeltaTime = 0;
		Time.FixedDeltaTime = 0;
		Time.FrameCount = 0;
	}

	/// <summary>
	/// Frees every script and forgets every script type, then unloads the load context. Whatever still referenced a
	/// script type (instances, the type table, the field cache) is released first, or the context could never go away.
	/// </summary>
	private static void UnloadScriptAssemblies()
	{
		foreach (nint handle in s_LiveScripts)
		{
			GCHandle.FromIntPtr(handle).Free();
		}
		s_LiveScripts.Clear();
		s_ScriptsByEntity.Clear();
		s_ScriptTypes.Clear();
		ScriptFields.Clear();
		if (s_LoadContext != null)
		{
			s_LoadContext.Unload();
			s_UnloadingContexts.Add(new WeakReference(s_LoadContext));
			s_LoadContext = null;
		}
	}

	private static void Free(nint handle)
	{
		if (!s_LiveScripts.Remove(handle))
		{
			return;
		}
		GCHandle gcHandle = GCHandle.FromIntPtr(handle);
		var script = (Script)gcHandle.Target!;
		ulong entity = script.Entity.Handle;
		if (s_ScriptsByEntity.TryGetValue(entity, out List<Script>? scripts) && scripts.Remove(script) &&
			scripts.Count == 0)
		{
			s_ScriptsByEntity.Remove(entity);
		}
		gcHandle.Free();
	}

	/// <summary>The first live script of the entity that is a <typeparamref name="T"/>, in creation order.</summary>
	internal static T? FindScript<T>(Entity entity) where T : Script
	{
		if (s_ScriptsByEntity.TryGetValue(entity.Handle, out List<Script>? scripts))
		{
			foreach (Script script in scripts)
			{
				if (script is T match)
				{
					return match;
				}
			}
		}
		return null;
	}

	private static string EventName(int scriptEvent) => scriptEvent switch
	{
		EventStart => "OnStart",
		EventUpdate => "OnUpdate",
		EventFixedUpdate => "OnFixedUpdate",
		EventCollisionEnter => "OnCollisionEnter",
		EventCollisionExit => "OnCollisionExit",
		EventTriggerEnter => "OnTriggerEnter",
		EventTriggerExit => "OnTriggerExit",
		EventJointBroken => "OnJointBroken",
		EventAnimation => "OnAnimationEvent",
		EventReloaded => "OnReloaded",
		EventButtonHovered => "OnButtonHovered",
		EventButtonUnhovered => "OnButtonUnhovered",
		EventButtonPressed => "OnButtonPressed",
		EventButtonReleased => "OnButtonReleased",
		EventButtonClicked => "OnButtonClicked",
		EventPausedUpdate => "OnPausedUpdate",
		_ => "OnDestroy",
	};

	private static Exception Unwrap(Exception exception)
	{
		return exception is TargetInvocationException { InnerException: { } inner } ? inner : exception;
	}

	/// <summary>Describes an entity without letting a failure here hide the original error.</summary>
	private static string SafeDescribe(ulong entity)
	{
		try
		{
			return new Entity(entity).ToString();
		}
		catch
		{
			return "an entity";
		}
	}

	private static void ReportFailure(string what, Exception exception)
	{
		try
		{
			Log.Error($"{what}: {exception}");
		}
		catch
		{
			// The log itself failed; there is nowhere left to report to.
		}
	}
}
