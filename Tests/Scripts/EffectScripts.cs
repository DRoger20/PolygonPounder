using System.Numerics;
using PolygonPounder;

namespace TestScripts;

/// <summary>
/// Plays the particle system "Fountain" from its beginning with F, stops it with G, and makes an explosion from the
/// prefab Explosion.json with E.
/// </summary>
public sealed class EffectSwitch : Script
{
	protected override void OnUpdate(float deltaTime)
	{
		ParticleSystem fountain = Scene.FindEntity("Fountain").GetComponent<ParticleSystem>();
		if (Input.WasKeyPressed(Key.F))
		{
			fountain.Play();
		}
		if (Input.WasKeyPressed(Key.G))
		{
			fountain.Stop();
		}
		if (Input.WasKeyPressed(Key.E))
		{
			Scene.Instantiate("Explosion.json").Transform.Position = new Vector3(0, 3, 0);
		}
	}
}
