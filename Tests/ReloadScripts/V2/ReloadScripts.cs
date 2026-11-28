using PolygonPounder;

namespace ReloadScripts;

/// <summary>
/// Version 2, after the hot reload: Speed became an int, Added is new, the private field starts at 8, Doomed is gone,
/// and updates no longer change Value. Every update names the entity
/// "V2 value V speed S added A private P reloaded R".
/// </summary>
public sealed class Reloadable : Script
{
	public int Value = 1;
	public int Speed = 2;
	public string Added = "new";
	private int m_Private = 8;
	private bool m_Reloaded;

	protected override void OnStart() => Log.Info("Reloadable V2 OnStart");

	protected override void OnReloaded()
	{
		m_Reloaded = true;
		Log.Info("Reloadable V2 OnReloaded");
	}

	protected override void OnUpdate(float deltaTime)
	{
		Entity.Name = $"V2 value {Value} speed {Speed} added {Added} private {m_Private} reloaded {m_Reloaded}";
	}
}
