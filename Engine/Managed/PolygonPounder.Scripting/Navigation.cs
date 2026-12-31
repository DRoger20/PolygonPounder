using System;
using System.Collections.Generic;
using System.Numerics;
using PolygonPounder.Internal;

namespace PolygonPounder;

/// <summary>A way through a scene, see <see cref="Navigation.FindPath"/>.</summary>
public sealed class NavigationPath
{
	private readonly Vector3[] m_Points;

	internal NavigationPath(Vector3[] points, bool isPartial)
	{
		m_Points = points;
		IsPartial = isPartial;
	}

	/// <summary>
	/// Where to go, one after the other in straight lines over the ground: the start first, and the goal last.
	/// </summary>
	public IReadOnlyList<Vector3> Points => m_Points;

	/// <summary>There is no way to the goal: this one ends where it gets closest to it.</summary>
	public bool IsPartial { get; }

	/// <summary>Metres from the first point to the last.</summary>
	public float Length
	{
		get
		{
			float length = 0;
			for (int index = 1; index < m_Points.Length; ++index)
			{
				length += Vector3.Distance(m_Points[index - 1], m_Points[index]);
			}
			return length;
		}
	}
}

/// <summary>
/// Finds ways for characters over the scene's nav mesh: the ground they can walk on in the boxes of its NavMeshBounds
/// components, made of the solid colliders that do not move. It exists from the first OnStart on and follows the scene as
/// it changes. Points that are given need not be on it: the nearest place on it stands for them, up to 2 m to the sides
/// and 2.5 m up and down. Every member throws <see cref="InvalidOperationException"/> if the game runs without
/// navigation, and <see cref="ArgumentException"/> for values that are not finite.
/// </summary>
/// <example>
/// To walk a character along a path, give its Character component a velocity towards the next point each frame:
/// <code>
/// Vector3 way = m_Path.Points[m_Next] - Entity.WorldPosition;
/// way.Y = 0;
/// if (way.Length() &lt; 0.2f) { ++m_Next; }
/// else { Entity.GetComponent&lt;Character&gt;().Move = Vector3.Normalize(way) * Speed; }
/// </code>
/// After the last point, set Move to zero.
/// </example>
public static unsafe class Navigation
{
	/// <summary>The scene has ground to walk on in a NavMeshBounds box.</summary>
	public static bool HasNavMesh
	{
		get
		{
			int result = Native.Api.HasNavMesh();
			ThrowIfFailed(result, "look for a nav mesh");
			return result == 1;
		}
	}

	/// <summary>
	/// Finds the shortest way from one point to another, or as close to it as there is one
	/// (<see cref="NavigationPath.IsPartial"/>). Null if either is not near the nav mesh.
	/// </summary>
	public static NavigationPath? FindPath(Vector3 start, Vector3 end)
	{
		float* values = null;
		int isPartial = 0;
		int count = Native.Api.FindPath((float*)&start, (float*)&end, &values, &isPartial);
		ThrowIfFailed(count, $"find a path from {start} to {end}");
		return count > 0
			? new NavigationPath(new ReadOnlySpan<Vector3>(values, count).ToArray(), isPartial != 0)
			: null;
	}

	/// <summary>Finds the nearest place on the nav mesh to a point. False if there is none near it.</summary>
	public static bool ProjectPoint(Vector3 point, out Vector3 location) =>
		ProjectPoint(point, new Vector3(2, 2.5f, 2), out location);

	/// <summary>
	/// Finds the nearest place on the nav mesh to a point, no farther away than <paramref name="extent"/> along any axis.
	/// </summary>
	public static bool ProjectPoint(Vector3 point, Vector3 extent, out Vector3 location)
	{
		Vector3 found = default;
		int result = Native.Api.ProjectPointToNavigation((float*)&point, (float*)&extent, (float*)&found);
		ThrowIfFailed(result, $"find the nav mesh within {extent} of {point}");
		location = found;
		return result == 1;
	}

	/// <summary>
	/// Walks straight from one point towards another. True if a wall or an edge is in the way, with the place where it is;
	/// otherwise <paramref name="hit"/> is where the walk ends.
	/// </summary>
	public static bool Raycast(Vector3 start, Vector3 end, out Vector3 hit)
	{
		Vector3 found = default;
		int result = Native.Api.NavigationRaycast((float*)&start, (float*)&end, (float*)&found);
		ThrowIfFailed(result, $"walk from {start} to {end}");
		hit = found;
		return result == 1;
	}

	/// <summary>Picks any place on the nav mesh. False if there is none.</summary>
	public static bool TryGetRandomPoint(out Vector3 location)
	{
		Vector3 found = default;
		int result = Native.Api.GetRandomNavigationPoint(null, 0, (float*)&found);
		ThrowIfFailed(result, "pick a point");
		location = found;
		return result == 1;
	}

	/// <summary>
	/// Picks any place no farther than <paramref name="radius"/> metres from a point, in a horizontal line, that can be
	/// walked to from there. False if the point is not near the nav mesh.
	/// </summary>
	public static bool TryGetRandomReachablePoint(Vector3 origin, float radius, out Vector3 location)
	{
		Vector3 found = default;
		int result = Native.Api.GetRandomNavigationPoint((float*)&origin, radius, (float*)&found);
		ThrowIfFailed(result, $"pick a point within {radius} m of {origin}");
		location = found;
		return result == 1;
	}

	private static void ThrowIfFailed(int status, string what)
	{
		if (status != NativeStatus.InvalidArgument)
		{
			return;
		}
		if (Native.Api.HasNavMesh() == NativeStatus.InvalidArgument)
		{
			throw new InvalidOperationException($"Cannot {what}: the game runs without navigation");
		}
		throw new ArgumentException($"Cannot {what}: every value must be finite, and radii not negative");
	}
}
