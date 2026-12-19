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
}
