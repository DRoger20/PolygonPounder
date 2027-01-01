namespace PolygonPounder;

/// <summary>
/// Base class of every script. Attach scripts to an entity with its Script component, which lists classes by their
/// full names (e.g. "MyGame.Player"), or with <see cref="Entity.AddScript{T}"/>; the engine creates one instance per
/// entry, so an entity can run several scripts. The class needs a public parameterless constructor.
/// </summary>
/// <remarks>
/// Order of events: <see cref="OnStart"/> once, before the first update; then every fixed physics step
/// <see cref="OnFixedUpdate"/> and every frame <see cref="OnUpdate"/>; finally <see cref="OnDestroy"/> at the
/// start of the update after the entity, its Script component or the script's entry is gone. An entity's scripts
/// receive each event in the order of their entries; <see cref="Entity.GetScript{T}"/> finds another one. An exception
/// thrown by an event is logged with the script and entity, and the script keeps running.
/// <para>
/// Script fields: public instance fields that are not readonly, and public properties with a public setter, whose
/// type is bool, int, uint, float, Vector2, Vector3, Vector4, Quaternion, string, <see cref="PolygonPounder.Entity"/>
/// or <see cref="Asset"/>. The editor lists them and the Script component saves values for them; the engine copies
/// those values into each new instance after the constructor and before <see cref="OnStart"/>. Fields the component
/// has no value for keep the value the class gives them.
/// </para>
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

	/// <summary>
	/// Called every frame in place of <see cref="OnUpdate"/> while the game is paused
	/// (<see cref="Application.IsPaused"/>), with the frame time in seconds: for what goes on then, such as the key that
	/// closes a pause menu.
	/// </summary>
	protected internal virtual void OnPausedUpdate(float deltaTime)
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

	/// <summary>
	/// Called instead of <see cref="OnStart"/> on the new instance that replaces a started script when the script
	/// assemblies are reloaded (hot reload). The old instance's script fields have been copied in; private fields have
	/// their initial values, so rebuild here whatever OnStart prepared that they held. The old instance gets no
	/// <see cref="OnDestroy"/>, because its entity carries on.
	/// </summary>
	protected internal virtual void OnReloaded()
	{
	}

	/// <summary>
	/// Called when this entity's physics body starts touching another solid body. Collision callbacks run in the
	/// fixed update after the physics step that detected them, before <see cref="OnFixedUpdate"/>.
	/// </summary>
	/// <remarks>Says where and how hard, for damage, sounds and sparks. Override this or the one with the entity only,
	/// which this one calls.</remarks>
	/// <param name="collision">The entity touched, and how they met.</param>
	protected internal virtual void OnCollisionEnter(Collision collision) => OnCollisionEnter(collision.Other);

	/// <summary>Called when this entity's physics body starts touching another solid body.</summary>
	/// <param name="other">The entity touched.</param>
	protected internal virtual void OnCollisionEnter(Entity other)
	{
	}

	/// <summary>Called when this entity's physics body stops touching another solid body.</summary>
	/// <param name="other">The entity no longer touched; it may have been destroyed.</param>
	protected internal virtual void OnCollisionExit(Entity other)
	{
	}

	/// <summary>
	/// Called when a body enters a trigger: on the trigger's script with the body, and on the body's script with the
	/// trigger.
	/// </summary>
	/// <param name="other">The other entity, the trigger or the body.</param>
	protected internal virtual void OnTriggerEnter(Entity other)
	{
	}

	/// <summary>
	/// Called when a body leaves a trigger, on the scripts of both. One that comes to rest inside has not left.
	/// </summary>
	/// <param name="other">The other entity; it may have been destroyed.</param>
	protected internal virtual void OnTriggerExit(Entity other)
	{
	}

	/// <summary>
	/// Called when a joint broke that this entity has, or that held it (<see cref="Joint.BreakForce"/>). Setting its
	/// <see cref="Joint.Broken"/> back to false mends it.
	/// </summary>
	/// <param name="joint">The entity with the Joint component.</param>
	protected internal virtual void OnJointBroken(Entity joint)
	{
	}

	/// <summary>
	/// Called when an animation comes to one of its events, such as a foot on the ground. Events are set in the editor's
	/// Animation panel. They go to the scripts of the entity with the <see cref="AnimationPlayer"/> or
	/// <see cref="AnimationLayer"/> and then to those of the entities above it, in the frame after the one that showed
	/// them, before <see cref="OnUpdate"/>.
	/// </summary>
	/// <param name="name">The event's name.</param>
	/// <param name="model">The entity whose animation it is.</param>
	protected internal virtual void OnAnimationEvent(string name, Entity model)
	{
	}

	/// <summary>
	/// Called when a button of the user interface is clicked: the left mouse button went down on it and up again, or it
	/// was pressed with a gamepad or the keys (<see cref="Button.DefaultFocus"/>).
	/// A button's events go to the scripts of its own entity and then to those of the entities above it, so one script
	/// on a menu hears of every button in it. They run in the frame they happen in, before <see cref="OnUpdate"/>.
	/// </summary>
	/// <param name="button">The entity with the <see cref="Button"/> component.</param>
	protected internal virtual void OnButtonClicked(Entity button)
	{
	}

	/// <summary>Called when a button, here or below this entity, goes down, as <see cref="OnButtonClicked"/> says.</summary>
	/// <param name="button">The entity with the <see cref="Button"/> component.</param>
	protected internal virtual void OnButtonPressed(Entity button)
	{
	}

	/// <summary>
	/// Called when a button that was pressed is let go of, wherever the cursor is by then, before
	/// <see cref="OnButtonClicked"/> if that is still on it.
	/// </summary>
	/// <param name="button">The entity with the <see cref="Button"/> component.</param>
	protected internal virtual void OnButtonReleased(Entity button)
	{
	}

	/// <summary>
	/// Called when the cursor comes onto a button, here or below this entity, or a gamepad or the keys choose it.
	/// </summary>
	/// <param name="button">The entity with the <see cref="Button"/> component.</param>
	protected internal virtual void OnButtonHovered(Entity button)
	{
	}

	/// <summary>Called when the cursor leaves a button.</summary>
	/// <param name="button">The entity with the <see cref="Button"/> component.</param>
	protected internal virtual void OnButtonUnhovered(Entity button)
	{
	}
}
