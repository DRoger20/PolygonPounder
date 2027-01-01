namespace PolygonPounder;

/// <summary>What scripts do with an <see cref="AnimationPlayer"/> besides setting its properties.</summary>
public static class AnimationPlayerExtensions
{
	/// <summary>
	/// Plays an animation (an asset of type <see cref="AssetType.Animation"/>) from its beginning, blending over from
	/// another one that plays. One that does not loop stays in its last pose, and the player is Finished.
	/// </summary>
	public static void Play(this AnimationPlayer player, Asset animation, bool loop = true)
	{
		player.Animation = animation;
		player.Loop = loop;
		player.Playing = true;
		player.Position = 0.0f;
		player.Finished = false;
	}

	/// <summary>
	/// Plays an animation from its beginning over what the <see cref="AnimationPlayer"/> plays, on the layer's bones.
	/// It fades in, and out again at its end unless it loops.
	/// </summary>
	public static void Play(this AnimationLayer layer, Asset animation, bool loop = false)
	{
		layer.Animation = animation;
		layer.Loop = loop;
		layer.Playing = true;
		layer.Position = 0.0f;
		layer.Finished = false;
	}

	/// <summary>Fades out what the layer plays.</summary>
	public static void Stop(this AnimationLayer layer)
	{
		layer.Animation = default;
	}
}
