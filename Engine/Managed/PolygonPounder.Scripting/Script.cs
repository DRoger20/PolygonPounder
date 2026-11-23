namespace PolygonPounder;

/// <summary>
/// Base class of every script. Attach a script to an entity with a Script component naming the class (its full
/// name, e.g. "MyGame.Player"); the engine creates one instance per entity. The class needs a public
/// parameterless constructor.
/// </summary>
/// <remarks>
/// Order of events: <see cref="OnStart"/> once, before the first update; then every fixed physics step
/// <see cref="OnFixedUpdate"/> and every frame <see cref="OnUpdate"/>; finally <see cref="OnDestroy"/> at the
/// start of the update after the entity or its Script component is gone. An exception thrown by an event is logged
/// with the script and entity, and the script keeps running.
/// </remarks>
public abstract class Script
{
	private Entity m_Entity;
	private Transform? m_Transform;

	/// <summary>
	/// The entity this script is attached to. Returned by reference so its setters work directly
	/// (<c>Entity.Name = "Player"</c>); a property returning the handle by value would not allow that in C#.
	/// </summary>
	public ref readonly Entity Entity => ref m_Entity;

	/// <summary>Shorthand for <c>Entity.Transform</c>, kept so frequent use does not allocate.</summary>
	public Transform Transform => m_Transform ??= Entity.Transform;

	internal void Attach(Entity entity)
	{
		m_Entity = entity;
	}

	/// <summary>Called once before the first update.</summary>
	protected internal virtual void OnStart()
	{
	}

	/// <summary>Called every frame with the frame time in seconds.</summary>
	protected internal virtual void OnUpdate(float deltaTime)
	{
	}

	/// <summary>Called every fixed physics step with the step length in seconds.</summary>
	protected internal virtual void OnFixedUpdate(float deltaTime)
	{
	}

	/// <summary>Called once when the script goes away. The entity may already be destroyed.</summary>
	protected internal virtual void OnDestroy()
	{
	}
}
