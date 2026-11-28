using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Runtime.Loader;

namespace PolygonPounder.Internal;

/// <summary>
/// Holds the game's script assemblies. It is collectible, so it can be unloaded and the scripts reloaded without
/// restarting the runtime. The engine assembly and the framework always come from the default context, so every
/// script sees the same <see cref="Script"/> and <see cref="Entity"/> types; other dependencies are looked up next
/// to the script assemblies that were loaded. Assemblies are read into memory rather than mapped from their files,
/// so the files stay free to be rebuilt while the game runs.
/// </summary>
internal sealed class ScriptLoadContext : AssemblyLoadContext
{
	private static readonly string EngineAssemblyName = typeof(Script).Assembly.GetName().Name!;

	private readonly List<string> m_ProbeDirectories = new();

	public ScriptLoadContext() : base("PolygonPounder Scripts", isCollectible: true)
	{
	}

	public Assembly LoadScriptAssembly(string path)
	{
		string fullPath = System.IO.Path.GetFullPath(path);
		string? directory = System.IO.Path.GetDirectoryName(fullPath);
		if (directory != null && !m_ProbeDirectories.Contains(directory))
		{
			m_ProbeDirectories.Add(directory);
		}
		return LoadFromFileContents(fullPath);
	}

	/// <summary>
	/// Loads an assembly, and its symbols when a .pdb sits next to it, from copies of the files. An assembly of the
	/// same name already in this context is returned instead: a context holds one assembly per name.
	/// </summary>
	private Assembly LoadFromFileContents(string path)
	{
		string? name = AssemblyName.GetAssemblyName(path).Name;
		foreach (Assembly loaded in Assemblies)
		{
			if (string.Equals(loaded.GetName().Name, name, StringComparison.OrdinalIgnoreCase))
			{
				return loaded;
			}
		}
		using var image = new MemoryStream(File.ReadAllBytes(path));
		string symbolsPath = System.IO.Path.ChangeExtension(path, ".pdb");
		if (!File.Exists(symbolsPath))
		{
			return LoadFromStream(image);
		}
		using var symbols = new MemoryStream(File.ReadAllBytes(symbolsPath));
		return LoadFromStream(image, symbols);
	}

	protected override Assembly? Load(AssemblyName assemblyName)
	{
		if (string.Equals(assemblyName.Name, EngineAssemblyName, StringComparison.OrdinalIgnoreCase))
		{
			return null;
		}
		foreach (string directory in m_ProbeDirectories)
		{
			string candidate = System.IO.Path.Combine(directory, assemblyName.Name + ".dll");
			if (File.Exists(candidate))
			{
				return LoadFromFileContents(candidate);
			}
		}
		// Framework assemblies and anything else resolve through the default context.
		return null;
	}
}
