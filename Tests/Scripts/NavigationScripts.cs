using System.Numerics;
using PolygonPounder;

namespace TestScripts;

/// <summary>
/// Walks its character to the entity it is given, along a path over the nav mesh, and logs when it is there.
/// </summary>
public sealed class PathWalker : Script
{
	public Entity Goal;
	public float Speed = 5;

	private NavigationPath? m_Path;
	private int m_Next;

	protected override void OnStart()
	{
		m_Path = Navigation.FindPath(Entity.WorldPosition, Goal.WorldPosition);
		Log.Info(m_Path == null ? "No path" : $"A path of {m_Path.Points.Count} points, partial: {m_Path.IsPartial}");
	}

	protected override void OnUpdate(float deltaTime)
	{
		Character character = Entity.GetComponent<Character>();
		if (m_Path == null || m_Next == m_Path.Points.Count)
		{
			character.Move = Vector3.Zero;
			return;
		}
		Vector3 way = m_Path.Points[m_Next] - Entity.WorldPosition;
		way.Y = 0;
		if (way.Length() >= 0.2f)
		{
			character.Move = Vector3.Normalize(way) * Speed;
		}
		else if (++m_Next == m_Path.Points.Count)
		{
			Log.Info($"{Entity.Name} is there");
		}
	}
}
