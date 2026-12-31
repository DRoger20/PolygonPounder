namespace PolygonPounder;

/// <summary>What scripts do with a <see cref="ParticleSystem"/> besides setting its properties.</summary>
public static class ParticleSystemExtensions
{
	/// <summary>
	/// Plays the effect from its beginning, with its burst and also when it plays already. The particles that are there
	/// stay for the rest of their lives.
	/// </summary>
	public static void Play(this ParticleSystem system)
	{
		system.Playing = true;
		system.Time = 0.0f;
		system.Finished = false;
	}

	/// <summary>
	/// Makes no more particles; those that are there live on. Setting Playing goes on from here, and
	/// <see cref="Play"/> begins anew.
	/// </summary>
	public static void Stop(this ParticleSystem system) => system.Playing = false;
}
