using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using PolygonPounder;
using TestGame;

namespace TestScripts;

/// <summary>
/// Exercises the whole scripting API from C#. The native test (Tests/Scripting) prepares the scene, assets and input
/// described below, runs one update, and expects the log to contain "API coverage: PASS" and no "API coverage FAIL".
/// </summary>
/// <remarks>
/// Expected setup: this entity is named "ApiCoverage" and has a RigidBody, a Collider and a MeshRenderer, plus two
/// children "Child A" and "Child B"; a root entity "Target" and a root entity "Config" whose Transform.Scale holds the
/// engine's numbers of keys, gamepad buttons and gamepad axes; the asset manager knows "builtin:Cube"; key A is held and
/// was pressed this frame, the left mouse button is held, the cursor is at (100, 50), moved by (3, 4), and the wheel
/// scrolled (0, 1); then a gamepad was used, with the button DPadLeft held and pressed this frame, the left stick at
/// (0.5, -0.25), the right one at (-1, 0) and the right trigger at 0.75. With a physics
/// world, a static "Ground" box covers x and z from -5 to 5 with its top at y = 0, gravity is the default, and the
/// world has stepped once so the bodies exist; without one there is no "Ground" entity. With navigation, an entity
/// "NavMesh" has a box around the ground; without it there is none. With an audio engine (mixed
/// manually, master volume 1), a root entity "Speaker" has a looping AudioSource playing nothing yet, and the asset
/// manager loads sounds, among them "Audio/Sine440Stereo.flac"; without one there is no "Speaker" entity. The asset
/// manager loads animations, and a root entity "Dancer" has a child "Legs" with one of its own, "Feet", that has an
/// AnimationPlayer, and another child "Hat". A landscape of 64 m is 12 m above 1000, 0, 0. The host has a loop, whose
/// scene is "Scenes/Coverage.scene.json", which the test expects to be asked to quit and to play
/// "Prefabs/Crate.prefab.json", and an empty folder for saved games.
/// </remarks>
public sealed class ApiCoverage : Script
{
	private int m_Checks;
	private int m_Failures;

	protected override void OnStart()
	{
		Run("entities", CheckEntities);
		Run("hierarchy", CheckHierarchy);
		Run("components", CheckComponents);
		Run("physics", CheckPhysics);
		Run("navigation", CheckNavigation);
		Run("audio", CheckAudio);
		Run("animation", CheckAnimation);
		Run("particles", CheckParticles);
		Run("property types", CheckPropertyTypes);
		Run("scripts", CheckScripts);
		Run("game components", CheckGameComponents);
		Run("assets", CheckAssets);
		Run("destroyed entities", CheckDestroyedEntities);
		Run("scene", CheckScene);
		Run("input", CheckInput);
		Run("gamepad", CheckGamepad);
		Run("time and log", CheckTimeAndLog);
		Run("application", CheckApplication);
		Run("levels", CheckLevels);
		Run("saved games", CheckSavedGames);
		Run("what cannot be saved", CheckUnsavable);

		if (m_Failures == 0)
		{
			Log.Info($"API coverage: PASS ({m_Checks} checks)");
		}
	}

	private void CheckEntities()
	{
		Check(Entity.IsValid && !Entity.IsNull, "the script's entity is valid");
		Check(Entity.Name == "ApiCoverage", "Name reads the entity's name");
		Entity.Name = "Renamed ✓";
		Check(Entity.Name == "Renamed ✓", "Name round trips non-ASCII text");
		Entity.Name = "ApiCoverage";
		Check(Entity.ToString() == "Entity 'ApiCoverage'", "ToString names the entity");
		Check(Entity.Null.IsNull && !Entity.Null.IsValid, "Entity.Null is null and invalid");
		Check(default(Entity) == Entity.Null, "default(Entity) is the null entity");
		Check(Entity.Null.ToString() == "Entity (null)", "the null entity describes itself");
		Check(Entity != Entity.Null && Entity.Equals((object)Entity), "entities compare by handle");
		Check(Entity.GetHashCode() == Scene.FindEntity("ApiCoverage").GetHashCode(), "equal entities hash alike");
		Throws<InvalidOperationException>(() => _ = Entity.Null.Name, "the null entity has no name");
	}

	private void CheckHierarchy()
	{
		Check(Entity.ChildCount == 2, "ChildCount counts direct children");
		Check(Entity.GetChild(0).Name == "Child A" && Entity.Children[1].Name == "Child B", "children keep order");
		Throws<ArgumentOutOfRangeException>(() => Entity.GetChild(2), "GetChild checks its index");
		Entity childA = Entity.GetChild(0);
		Check(childA.Parent == Entity, "Parent reads the parent");
		Check(Entity.Parent.IsNull, "a root has a null parent");
		Throws<InvalidOperationException>(() => Entity.Parent = childA, "a parent cycle is rejected");

		Entity target = Scene.FindEntity("Target");
		Entity childB = Entity.GetChild(1);
		childB.Parent = target;
		Check(Entity.ChildCount == 1 && target.Children[0] == childB, "Parent moves an entity");
		childB.Parent = Entity.Null;
		Check(childB.Parent.IsNull, "a null parent detaches");
		childB.Parent = Entity;
		Check(Entity.ChildCount == 2, "an entity can be attached again");

		Transform.Position = new Vector3(1, 2, 3);
		childA.Transform.Position = new Vector3(0, 1, 0);
		Check(Entity.WorldPosition == new Vector3(1, 2, 3), "WorldPosition of a root is its position");
		Check(childA.WorldPosition == new Vector3(1, 3, 3), "WorldPosition of a child includes its parent");
		Check(Entity.WorldMatrix.Translation == new Vector3(1, 2, 3), "WorldMatrix holds the translation");
	}

	private void CheckComponents()
	{
		Check(Entity.HasComponent<RigidBody>() && !Entity.HasComponent<Camera>(), "HasComponent");
		Throws<InvalidOperationException>(() => Entity.GetComponent<Camera>(), "GetComponent of a missing type");
		Check(!Entity.TryGetComponent(out Camera? missing) && missing == null, "TryGetComponent of a missing type");
		Check(Entity.TryGetComponent(out RigidBody? found) && found != null, "TryGetComponent of a present type");
		RigidBody body = Entity.GetComponent<RigidBody>();
		Check(body.Equals(found) && body.Entity == Entity, "views of a component are equal");
		Check(body.ToString() == "Entity 'ApiCoverage' RigidBody", "a component describes itself");

		Camera camera = Entity.AddComponent<Camera>();
		camera.FovYDegrees = 70;
		Check(Entity.AddComponent<Camera>().FovYDegrees == 70, "AddComponent returns an existing component");
		Entity.RemoveComponent<Camera>();
		Check(!Entity.HasComponent<Camera>(), "RemoveComponent removes");
		Entity.RemoveComponent<Camera>();
		Throws<InvalidOperationException>(() => _ = camera.FovYDegrees, "a removed component cannot be used");
		Throws<InvalidOperationException>(() => Entity.RemoveComponent<Transform>(), "the transform stays");
		Check(RigidBody.ComponentType.Name == "RigidBody", "component types know their engine name");

		Joint joint = Entity.AddComponent<Joint>();
		Check(joint.Type == JointType.Fixed && joint.Connected.IsNull, "a new joint is glued to the world");
		joint.Type = JointType.Hinge;
		joint.Connected = Entity.GetChild(0);
		Check(joint.Type == JointType.Hinge && joint.Connected == Entity.GetChild(0), "a joint's connected entity");
		Entity.RemoveComponent<Joint>();

		PointLight lamp = Entity.AddComponent<PointLight>();
		Check(lamp.Intensity == 10 && lamp.AttenuationRadius == 10 && lamp.CastShadows, "a new point light");
		lamp.Intensity = 3;
		lamp.Color = new Vector3(1, 0.5f, 0);
		Check(lamp.Intensity == 3 && lamp.Color == new Vector3(1, 0.5f, 0), "a point light's settings");
		Entity.RemoveComponent<PointLight>();

		SpotLight torch = Entity.AddComponent<SpotLight>();
		torch.InnerConeAngle = 10;
		torch.OuterConeAngle = 15;
		torch.CastShadows = false;
		Check(torch.InnerConeAngle == 10 && torch.OuterConeAngle == 15 && !torch.CastShadows, "a spot light's settings");
		Entity.RemoveComponent<SpotLight>();

		Character character = Entity.AddComponent<Character>();
		Check(character.Move == Vector3.Zero && !character.OnGround && character.Ground.IsNull,
			"a new character stands still and on nothing");
		character.Move = new Vector3(0, 0, 2);
		character.StepHeight = 0.5f;
		Check(character.Move.Z == 2 && character.StepHeight == 0.5f, "a character's settings");
		Entity.RemoveComponent<Character>();

		Widget widget = Entity.AddComponent<Widget>();
		Check(widget.Visible && widget.Size == new Vector2(200, 50), "a new widget is visible");
		widget.AnchorMin = widget.AnchorMax = widget.Alignment = new Vector2(1, 0);
		widget.Position = new Vector2(-20, 20);
		Check(widget.AnchorMax.X == 1 && widget.Position == new Vector2(-20, 20), "a widget's place");
		Check(widget.Space == WidgetSpace.Screen && widget.HideBehindObjects && widget.MaxDrawDistance == 0,
			"a new widget is on the screen");
		widget.Space = WidgetSpace.World;
		widget.HideBehindObjects = false;
		widget.MaxDrawDistance = 30;
		Check(widget.Space == WidgetSpace.World && !widget.HideBehindObjects && widget.MaxDrawDistance == 30,
			"a widget in the world");
		TextBlock text = Entity.AddComponent<TextBlock>();
		Check(text.Text == "" && !text.Font.IsValid && text.Font.Type == AssetType.Font, "a new text is empty");
		text.Text = "Score: 10\nÜber";
		text.Justification = TextJustify.Right;
		text.VerticalAlignment = VerticalAlignment.Bottom;
		Check(text.Text == "Score: 10\nÜber" && text.Justification == TextJustify.Right, "a text's settings");
		Image image = Entity.AddComponent<Image>();
		image.Color = new Vector4(0, 0, 0, 0.5f);
		Check(image.Color.W == 0.5f && !image.Texture.IsValid, "an image's settings");
		ProgressBar bar = Entity.AddComponent<ProgressBar>();
		Check(bar.Percent == 0 && bar.BarFillType == ProgressBarFillType.LeftToRight, "a new progress bar is empty");
		bar.Percent = 0.75f;
		bar.BarFillType = ProgressBarFillType.BottomToTop;
		bar.BorderPadding = new Vector2(4, 2);
		Check(bar.Percent == 0.75f && bar.BarFillType == ProgressBarFillType.BottomToTop && bar.BorderPadding.Y == 2 &&
			!bar.FillTexture.IsValid, "a progress bar's settings");
		Entity.RemoveComponent<ProgressBar>();
		Button button = Entity.AddComponent<Button>();
		Check(button.Enabled && button.State == ButtonState.Normal, "a new button is enabled, and nothing is on it");
		button.HoveredColor = new Vector4(1, 1, 0, 1);
		button.Enabled = false;
		Check(button.HoveredColor.Z == 0 && !button.Enabled, "a button's settings");
		Entity.RemoveComponent<Button>();
		Entity.RemoveComponent<Image>();
		Entity.RemoveComponent<TextBlock>();
		Entity.RemoveComponent<Widget>();
		Check(Entity.HasComponent<ScriptComponent>(), "the Script component");
	}

	private void CheckNavigation()
	{
		if (Scene.FindEntity("NavMesh").IsNull)
		{
			Throws<InvalidOperationException>(() => _ = Navigation.HasNavMesh, "HasNavMesh without navigation");
			Throws<InvalidOperationException>(() => Navigation.FindPath(Vector3.Zero, Vector3.UnitX), "FindPath too");
			Throws<InvalidOperationException>(() => Navigation.TryGetRandomPoint(out _), "TryGetRandomPoint too");
			return;
		}
		Check(Navigation.HasNavMesh, "HasNavMesh");
		NavigationPath? path = Navigation.FindPath(new Vector3(-4, 0, 0), new Vector3(4, 0, 0));
		Check(path != null && !path.IsPartial && path.Points.Count >= 2, "FindPath over the ground");
		Check(path != null && Vector3.Distance(path.Points[0], new Vector3(-4, 0, 0)) < 0.1f, "paths start at the start");
		Check(path != null && Math.Abs(path.Length - 8) < 0.1f, "the length of a path");
		Check(Navigation.FindPath(Vector3.Zero, new Vector3(100, 0, 0)) == null, "no path to nowhere");
		Throws<ArgumentException>(() => Navigation.FindPath(Vector3.Zero, new Vector3(float.NaN)), "a NaN goal");

		Check(Navigation.ProjectPoint(new Vector3(1, 1, 2), out Vector3 place) &&
			Vector3.Distance(place, new Vector3(1, 0, 2)) < 0.1f, "ProjectPoint finds the ground below");
		Check(!Navigation.ProjectPoint(new Vector3(1, 1, 2), new Vector3(0.5f), out _), "but not farther than asked");
		Throws<ArgumentException>(() => Navigation.ProjectPoint(new Vector3(float.NaN), out _), "a NaN point");
		Check(!Navigation.Raycast(Vector3.Zero, new Vector3(2, 0, 0), out Vector3 end) &&
			Vector3.Distance(end, new Vector3(2, 0, 0)) < 0.1f, "nothing in the way on the ground");
		Check(Navigation.Raycast(Vector3.Zero, new Vector3(20, 0, 0), out end) && Math.Abs(end.X - 4.65f) < 0.2f,
			"the edge of the ground is in the way");
		Throws<ArgumentException>(() => Navigation.Raycast(Vector3.Zero, new Vector3(float.NaN), out _), "a NaN end");

		Check(Navigation.TryGetRandomPoint(out place) && Math.Abs(place.X) < 5 && Math.Abs(place.Z) < 5, "a random point");
		Check(Navigation.TryGetRandomReachablePoint(new Vector3(1, 0, 1), 2, out place) &&
			Vector3.Distance(place, new Vector3(1, 0, 1)) < 2.1f, "a random point near another");
		Check(!Navigation.TryGetRandomReachablePoint(new Vector3(100, 0, 1), 2, out _), "but not near nowhere");
		Throws<ArgumentException>(() => Navigation.TryGetRandomReachablePoint(Vector3.Zero, -1, out _), "a radius below 0");
	}

	private void CheckPhysics()
	{
		Entity ground = Scene.FindEntity("Ground");
		Entity target = Scene.FindEntity("Target");
		if (ground.IsNull)
		{
			Throws<InvalidOperationException>(() => _ = Physics.Gravity, "Gravity without a physics world");
			Throws<InvalidOperationException>(() => Physics.Gravity = Vector3.Zero, "setting it without a world");
			Throws<InvalidOperationException>(() => Physics.Raycast(Vector3.Zero, Vector3.UnitY, 1, out _),
				"Raycast without a physics world");
			Throws<InvalidOperationException>(() => Physics.OverlapSphere(Vector3.Zero, 1), "OverlapSphere too");
			Throws<InvalidOperationException>(() => Physics.AddForce(Entity, Vector3.UnitY), "AddForce too");
			return;
		}

		Check(Physics.Raycast(new Vector3(3, 10, 3), -Vector3.UnitY, 100, out RaycastHit hit), "Raycast hits");
		Check(hit.ColliderEntity == ground, "the ground has one collider, its own");
		Check(hit.Entity == ground && Near(hit.Distance, 10) && Near(hit.Position.Y, 0) && hit.Position.X == 3 &&
			Near(hit.Normal.Y, 1), "RaycastHit holds the entity, distance, position and normal");
		Check(Physics.Raycast(new Vector3(3, 10, 3), new Vector3(0, -7, 0), 100, out _), "directions need no length");
		Check(!Physics.Raycast(new Vector3(3, 10, 3), -Vector3.UnitY, 5, out hit) && hit.Entity.IsNull,
			"a ray stops at its distance and a miss is the default hit");
		Check(!Physics.Raycast(new Vector3(3, 10, 3), -Vector3.UnitY, 100, out _, ground), "a ray ignores an entity");
		Check(!Physics.Raycast(new Vector3(100, 10, 100), -Vector3.UnitY, 100, out _), "a ray past everything");
		Throws<ArgumentException>(() => Physics.Raycast(Vector3.Zero, Vector3.Zero, 1, out _), "a ray needs a direction");
		Throws<ArgumentException>(() => Physics.Raycast(new Vector3(float.NaN), Vector3.UnitY, 1, out _), "NaN origin");
		Throws<ArgumentException>(() => Physics.Raycast(Vector3.Zero, Vector3.UnitY, -1, out _), "negative distance");

		Entity[] near = Physics.OverlapSphere(new Vector3(3, 0, 3), 0.5f);
		Check(near.Length == 1 && near[0] == ground, "OverlapSphere finds the colliders it touches");
		Check(Physics.OverlapSphere(new Vector3(100, 0, 100), 1).Length == 0, "OverlapSphere far away");
		Throws<ArgumentException>(() => Physics.OverlapSphere(Vector3.Zero, -1), "a negative radius is rejected");

		Collider floor = ground.GetComponent<Collider>();
		Check(floor.Layers == 1 && floor.CollidesWith == Physics.AllLayers, "colliders are in layer 0 and hit all");
		Check(Physics.Raycast(new Vector3(3, 10, 3), -Vector3.UnitY, 100, out _, default, 0b11), "a ray in its layer");
		Check(!Physics.Raycast(new Vector3(3, 10, 3), -Vector3.UnitY, 100, out _, default, 0b10), "and in another");
		Check(Physics.OverlapSphere(new Vector3(3, 0, 3), 0.5f, 0b01).Length == 1, "an overlap in its layer");
		Check(Physics.OverlapSphere(new Vector3(3, 0, 3), 0.5f, 0b10).Length == 0, "and in another");
		Throws<ArgumentException>(() => Physics.OverlapSphere(new Vector3(float.PositiveInfinity), 1), "infinity");

		Check(Physics.Gravity == new Vector3(0, -9.81f, 0), "Gravity reads the world's gravity");
		Physics.Gravity = new Vector3(0, -1, 0);
		Check(Physics.Gravity == new Vector3(0, -1, 0), "Gravity sets the world's gravity");
		Physics.Gravity = new Vector3(0, -9.81f, 0);
		Throws<ArgumentException>(() => Physics.Gravity = new Vector3(float.NaN), "gravity must be finite");

		Physics.AddForce(Entity, new Vector3(0, 1, 0));
		Physics.AddImpulse(Entity, new Vector3(0, 1, 0));
		Physics.AddTorque(Entity, new Vector3(0, 1, 0));
		Physics.AddAngularImpulse(Entity, new Vector3(0, 1, 0));
		Throws<InvalidOperationException>(() => Physics.AddForce(target, Vector3.UnitY), "an entity without a body");
		Throws<InvalidOperationException>(() => Physics.AddImpulse(Entity.Null, Vector3.UnitY), "the null entity");
		Throws<ArgumentException>(() => Physics.AddTorque(Entity, new Vector3(float.NaN)), "a NaN torque");
	}

	private void CheckAudio()
	{
		Entity speaker = Scene.FindEntity("Speaker");
		Entity target = Scene.FindEntity("Target");
		Asset cube = Assets.Load(AssetType.Mesh, "builtin:Cube");
		if (speaker.IsNull)
		{
			Throws<InvalidOperationException>(() => _ = Audio.MasterVolume, "MasterVolume without audio");
			Throws<InvalidOperationException>(() => Audio.Play(Entity), "Play without audio");
			Throws<InvalidOperationException>(() => Audio.PlayOneShot(default), "PlayOneShot without audio");
			Throws<InvalidOperationException>(() => Audio.SetGroupVolume(SoundGroup.Music, 1),
				"SetGroupVolume without audio");
			Throws<InvalidOperationException>(() => Audio.GetDuration(default), "GetDuration without audio");
			return;
		}

		Asset sound = Assets.Load(AssetType.Sound, "Audio/Sine440Stereo.flac");
		Check(sound.IsValid && sound.Type == AssetType.Sound, "sounds load as assets");
		Check(Math.Abs(Audio.GetDuration(sound) - 5512.0 / 22050.0) < 1e-6, "GetDuration");
		Throws<ArgumentException>(() => Audio.GetDuration(default), "GetDuration of no sound");
		Throws<ArgumentException>(() => Audio.GetDuration(cube), "GetDuration of a mesh");

		Check(!Audio.Play(speaker) && !Audio.IsPlaying(speaker), "Play fails while the source has no sound");
		speaker.GetComponent<AudioSource>().Sound = sound;
		speaker.GetComponent<AudioSource>().PlayWhenPaused = true;
		Check(speaker.GetComponent<AudioSource>().PlayWhenPaused, "PlayWhenPaused");
		speaker.GetComponent<AudioSource>().PlayWhenPaused = false;
		Check(Audio.Play(speaker) && Audio.IsPlaying(speaker) && !Audio.IsPaused(speaker), "Play");
		Check(Audio.GetPlaybackPosition(speaker) == 0, "a source that has not mixed yet is at the start");
		Audio.Pause(speaker);
		Check(!Audio.IsPlaying(speaker) && Audio.IsPaused(speaker), "Pause");
		Audio.Resume(speaker);
		Check(Audio.IsPlaying(speaker) && !Audio.IsPaused(speaker), "Resume");
		Audio.Stop(speaker);
		Check(!Audio.IsPlaying(speaker) && !Audio.IsPaused(speaker), "Stop");
		Audio.Stop(speaker);
		Audio.Resume(speaker);
		Check(!Audio.IsPlaying(speaker), "stopping or resuming a stopped source does nothing");
		Throws<InvalidOperationException>(() => Audio.Play(target), "Play of an entity without an AudioSource");
		Throws<InvalidOperationException>(() => Audio.IsPlaying(target), "IsPlaying of one without an AudioSource");
		Throws<InvalidOperationException>(() => Audio.Stop(Entity.Null), "Stop of the null entity");

		Check(Audio.PlayOneShot(sound) && Audio.PlayOneShot(sound, 0.25f), "PlayOneShot");
		Check(Audio.PlayOneShotAt(sound, new Vector3(1, 2, 3), 0.5f), "PlayOneShotAt");
		Check(Audio.PlayOneShot(sound, 1, SoundGroup.Interface) &&
			Audio.PlayOneShotAt(sound, default, 1, SoundGroup.Voice), "one-shots of a group");
		Throws<ArgumentException>(() => Audio.PlayOneShot(sound, 1, (SoundGroup)9), "a one-shot of no group");
		Check(!Audio.PlayOneShot(default), "a one-shot of no sound does not play");
		Throws<ArgumentException>(() => Audio.PlayOneShot(cube), "a one-shot of a mesh");
		Throws<ArgumentException>(() => Audio.PlayOneShot(sound, -1), "a negative volume");
		Throws<ArgumentException>(() => Audio.PlayOneShot(sound, float.NaN), "a NaN volume");
		Throws<ArgumentException>(() => Audio.PlayOneShotAt(sound, new Vector3(float.NaN)), "a NaN position");

		Check(Audio.MasterVolume == 1, "MasterVolume reads the mix gain");
		Audio.MasterVolume = 0.25f;
		Check(Audio.MasterVolume == 0.25f, "MasterVolume sets the mix gain");
		Audio.MasterVolume = 1;
		Throws<ArgumentException>(() => Audio.MasterVolume = -0.5f, "a negative master volume");
		Throws<ArgumentException>(() => Audio.MasterVolume = float.PositiveInfinity, "an infinite master volume");
		Audio.SetGroupVolume(SoundGroup.Music, 0.5f);
		Check(Audio.GetGroupVolume(SoundGroup.Music) == 0.5f && Audio.GetGroupVolume(SoundGroup.Effects) == 1,
			"SetGroupVolume");
		Audio.SetGroupVolume(SoundGroup.Music, 1);
		Throws<ArgumentException>(() => Audio.SetGroupVolume(SoundGroup.Music, float.NaN), "a NaN group volume");
		Throws<ArgumentException>(() => Audio.SetGroupVolume((SoundGroup)4, 1), "the volume of no group");
		Throws<ArgumentException>(() => _ = Audio.GetGroupVolume((SoundGroup)(-1)), "reading the volume of no group");
	}

	private void CheckAnimation()
	{
		Entity dancer = Scene.FindEntity("Dancer");
		if (dancer.IsNull)
		{
			return;
		}
		AnimationPlayer? player = dancer.FindComponentInChildren<AnimationPlayer>();
		Check(player != null && player.Entity == Scene.FindEntity("Feet"),
			"FindComponentInChildren looks below the children too");
		Check(dancer.FindComponentInChildren<Transform>()!.Entity == dancer, "and at the entity itself first");
		Check(dancer.FindComponentInChildren<BoneAttachment>() == null, "FindComponentInChildren finds nothing");
		if (player == null)
		{
			return;
		}

		Asset walk = Assets.Load(AssetType.Animation, "Dancer.fbx#Walk");
		Check(walk.IsValid && walk.Type == AssetType.Animation, "animations load as assets");
		Check(!player.Animation.IsValid && !player.Skeleton.IsValid && player.Playing, "a new AnimationPlayer");
		player.Position = 0.5f;
		player.Playing = false;
		player.Play(walk);
		Check(player.Animation == walk && player.Loop && player.Playing && player.Position == 0, "Play");
		player.Play(walk, loop: false);
		Check(!player.Loop && !player.Finished, "Play once");
		player.PlayRate = 2;
		player.BlendTime = 0.5f;
		Check(player.PlayRate == 2 && player.BlendTime == 0.5f && player.Duration == 0, "animation properties");
		Throws<ArgumentException>(() => player.Play(Assets.Load(AssetType.Mesh, "builtin:Cube")), "Play of a mesh");

		AnimationLayer layer = player.Entity.AddComponent<AnimationLayer>();
		Check(layer.Bone == "" && layer.Weight == 1 && !layer.Additive && !layer.Animation.IsValid, "a new layer");
		layer.Bone = "Spine";
		layer.Position = 2;
		layer.Play(walk);
		Check(layer.Animation == walk && !layer.Loop && layer.Playing && layer.Position == 0, "Play on a layer");
		layer.Play(walk, loop: true);
		layer.Weight = 0.5f;
		layer.Additive = true;
		Check(layer.Loop && layer.Weight == 0.5f && layer.Additive && layer.Bone == "Spine", "layer properties");
		layer.Stop();
		Check(!layer.Animation.IsValid, "Stop of a layer");

		Scene.FindEntity("Hat").AddComponent<BoneAttachment>().Bone = "Head";
		Check(Scene.FindEntity("Hat").GetComponent<BoneAttachment>().Bone == "Head", "attaching to a bone");
	}

	private void CheckParticles()
	{
		ParticleSystem effect = Scene.CreateEntity("Effect").AddComponent<ParticleSystem>();
		Check(effect.Playing && effect.Loop && effect.NumParticles == 0 && !effect.Finished, "a new ParticleSystem");
		effect.SpawnRate = 5;
		effect.BurstCount = 7;
		effect.Lifetime = new Vector2(1, 2);
		effect.StartColor = new Vector4(1, 0.5f, 0, 1);
		effect.Shape = ParticleShape.Sphere;
		effect.Blend = ParticleBlend.Additive;
		effect.Images = ParticleImages.OverLife;
		Check(effect.SpawnRate == 5 && effect.BurstCount == 7 && effect.Lifetime == new Vector2(1, 2)
			&& effect.StartColor == new Vector4(1, 0.5f, 0, 1) && effect.Shape == ParticleShape.Sphere
			&& effect.Blend == ParticleBlend.Additive && effect.Images == ParticleImages.OverLife,
			"particle system properties");
		effect.Time = 3;
		effect.Stop();
		Check(!effect.Playing && effect.Time == 3, "Stop");
		effect.Play();
		Check(effect.Playing && effect.Time == 0 && !effect.Finished, "Play of particles");
		effect.Entity.Destroy();
	}

	private static bool Near(float value, float expected) => MathF.Abs(value - expected) < 1e-3f;

	private void CheckPropertyTypes()
	{
		RigidBody body = Entity.GetComponent<RigidBody>();
		body.Mass = 42;
		Check(body.Mass == 42, "float properties");
		body.LockRotation = true;
		Check(body.LockRotation, "bool properties");
		body.LinearVelocity = new Vector3(1, -2, 3);
		Check(body.LinearVelocity == new Vector3(1, -2, 3), "Vector3 properties");
		body.Type = BodyType.Kinematic;
		Check(body.Type == BodyType.Kinematic, "enum properties");
		Throws<ArgumentException>(() => body.Type = (BodyType)99, "enum values outside the enum are rejected");
		Check(body.Type == BodyType.Kinematic, "a rejected enum value changes nothing");

		MeshRenderer mesh = Entity.GetComponent<MeshRenderer>();
		mesh.UVScale = new Vector2(4, 0.5f);
		Check(mesh.UVScale == new Vector2(4, 0.5f), "Vector2 properties");
		mesh.BaseColor = new Vector4(0.1f, 0.2f, 0.3f, 0.4f);
		Check(mesh.BaseColor == new Vector4(0.1f, 0.2f, 0.3f, 0.4f), "Vector4 properties");
		Check(mesh.EmissiveColor == Vector3.Zero && mesh.EmissiveIntensity == 1, "materials do not glow by default");
		mesh.EmissiveColor = new Vector3(1, 0.5f, 0);
		mesh.EmissiveIntensity = 3;
		Check(mesh.EmissiveColor == new Vector3(1, 0.5f, 0) && mesh.EmissiveIntensity == 3, "emissive light");
		mesh.EmissiveColor = Vector3.Zero;

		Quaternion rotation = Quaternion.CreateFromAxisAngle(Vector3.UnitY, 1.0f);
		Transform.Rotation = rotation;
		Check(Transform.Rotation == rotation, "Quaternion properties keep X, Y, Z, W in order");
	}

	/// <summary>The test game's own component, through the bindings its generator wrote (namespace TestGame).</summary>
	private void CheckGameComponents()
	{
		Entity target = Scene.FindEntity("Target");
		Check(TestPlayer.ComponentType.Name == "TestPlayer", "game components know their engine name");
		Check(ComponentType.Find("TestPlayer").Name == "TestPlayer", "ComponentType.Find finds game types");
		Throws<InvalidOperationException>(() => ComponentType.Find("NoSuchComponent"), "Find of an unknown type");
		Throws<InvalidOperationException>(() => TestPlayer.ComponentType.FindProperty("Nope"), "an unknown property");

		TestPlayer player = target.AddComponent<TestPlayer>();
		Check(player.ToString() == "Entity 'Target' TestPlayer" && target.HasComponent<TestPlayer>(), "AddComponent");
		Check(player.Title == "Rookie" && player.Score == 0 && !player.Ready, "game components start with defaults");
		player.Title = "Captain é";
		Check(player.Title == "Captain é", "string properties round trip UTF-8");
		player.Title = "";
		Check(player.Title == "", "string properties hold empty text");
		Throws<ArgumentNullException>(() => player.Title = null!, "string properties reject null");
		player.Score = -7;
		player.Ready = true;
		player.Home = new Vector3(1, 2, 3);
		player.Buddy = Entity;
		Check(player.Score == -7 && player.Ready && player.Home == new Vector3(1, 2, 3) && player.Buddy == Entity,
			"int, bool, vector and entity properties of game components");
		player.Team = TestTeam.Blue;
		Check(player.Team == TestTeam.Blue, "game enums");
		Throws<ArgumentException>(() => player.Team = (TestTeam)9, "values outside a game enum are rejected");
		player.PreferredBody = BodyType.Kinematic;
		Check(player.PreferredBody == BodyType.Kinematic, "engine enums in game components");
		Asset cube = Assets.Load(AssetType.Mesh, "builtin:Cube");
		Check(!player.Badge.IsValid, "an unset game asset property is no asset");
		Throws<ArgumentException>(() => player.Badge = cube, "game asset properties check the asset type");
		target.RemoveComponent<TestPlayer>();
		Throws<InvalidOperationException>(() => _ = player.Title, "a removed game component cannot be used");
	}

	private void CheckScripts()
	{
		string self = typeof(ApiCoverage).FullName!;
		string counter = typeof(Counter).FullName!;
		string mover = typeof(Mover).FullName!;
		Check(Entity.ScriptClasses.Count == 1 && Entity.ScriptClasses[0] == self, "ScriptClasses lists the scripts");
		Check(Entity.GetScript<ApiCoverage>() == this, "GetScript finds a running script");
		Check(Entity.GetScript<Script>() == this, "GetScript matches base classes");
		Check(Entity.GetScript<Counter>() == null, "GetScript of a class the entity does not run");

		Entity target = Scene.FindEntity("Target");
		Check(target.ScriptClasses.Count == 0, "an entity without a Script component has no scripts");
		target.AddScript<Counter>();
		target.AddScript(mover);
		target.AddScript<Counter>();
		Check(target.HasComponent<ScriptComponent>(), "AddScript adds the Script component");
		Check(string.Join(",", target.ScriptClasses) == $"{counter},{mover},{counter}", "scripts keep their order");
		Check(target.GetScript<Counter>() == null, "a script added this frame runs from the next update");
		Check(target.RemoveScript<Counter>(), "RemoveScript removes a script");
		Check(string.Join(",", target.ScriptClasses) == $"{mover},{counter}", "RemoveScript removes the first one");
		Check(!target.RemoveScript("TestScripts.Nope"), "RemoveScript of a class the entity does not have");
		Throws<ArgumentException>(() => target.AddScript(""), "AddScript rejects an empty name");
		Throws<ArgumentNullException>(() => target.AddScript(null!), "AddScript rejects null");
		Throws<ArgumentNullException>(() => target.RemoveScript(null!), "RemoveScript rejects null");
		Throws<InvalidOperationException>(() => Entity.Null.AddScript<Counter>(), "the null entity takes no scripts");
		Throws<InvalidOperationException>(() => _ = Entity.Null.ScriptClasses, "the null entity has no scripts");
		Throws<InvalidOperationException>(() => Entity.Null.GetScript<Counter>(), "nor running ones");
		target.RemoveComponent<ScriptComponent>();
	}

	private void CheckAssets()
	{
		Asset cube = Assets.Load(AssetType.Mesh, "builtin:Cube");
		Check(cube.IsValid && cube.Type == AssetType.Mesh && cube.Path == "builtin:Cube", "Assets.Load");
		Check(cube == Assets.Load(AssetType.Mesh, "builtin:Cube"), "assets compare by type and id");
		Check(cube.ToString() == "Mesh 'builtin:Cube'", "assets describe themselves");
		Check(!Assets.Load(AssetType.Mesh, "../Outside.mesh").IsValid, "references leaving the project fail");
		Check(!default(Asset).IsValid && default(Asset).Path == null, "default(Asset) is no asset");

		MeshRenderer mesh = Entity.GetComponent<MeshRenderer>();
		mesh.Mesh = cube;
		Check(mesh.Mesh == cube, "asset properties");
		Check(!mesh.Texture.IsValid, "an unset asset property is no asset");
		Throws<ArgumentException>(() => mesh.Texture = cube, "an asset of the wrong type is rejected");
		Throws<ArgumentException>(() => mesh.NormalTexture = cube, "material maps are textures");
		Asset brick = Assets.Load(AssetType.Material, "builtin:Brick");
		Check(brick.IsValid && !mesh.Material.IsValid, "a mesh has no material at first");
		mesh.Material = brick;
		mesh.CustomData = new Vector4(1, 2, 3, 4);
		Check(mesh.Material == brick && mesh.CustomData.W == 4, "a mesh has a material, and numbers for it");
		mesh.Material = default;
		Check(!mesh.Material.IsValid, "a mesh can do without a material again");
		Check(!mesh.NormalTexture.IsValid && mesh.NormalScale == 1, "no normal map by default, at full strength");
		mesh.RoughnessChannel = TextureChannel.Green;
		Check(mesh.RoughnessChannel == TextureChannel.Green && mesh.MetallicChannel == TextureChannel.Red,
			"the channels of material maps");
		Check(mesh.AlphaMode == AlphaMode.Opaque && mesh.AlphaCutoff == 0.5f && !mesh.DoubleSided,
			"surfaces are solid and single sided by default");
		mesh.AlphaMode = AlphaMode.Blend;
		mesh.DoubleSided = true;
		Check(mesh.AlphaMode == AlphaMode.Blend && mesh.DoubleSided, "see-through, double sided surfaces");
		mesh.Mesh = default;
		Check(!mesh.Mesh.IsValid, "assigning no asset clears the property");

		Collider collider = Entity.GetComponent<Collider>();
		ColliderShape shape = collider.Shape;
		Check(!collider.Mesh.IsValid, "colliders name no mesh by default");
		collider.Shape = ColliderShape.ConvexHull;
		collider.Mesh = cube;
		Check(collider.Shape == ColliderShape.ConvexHull && collider.Mesh == cube, "colliders made from a mesh");
		collider.Shape = shape;
		collider.Mesh = default;
	}

	private void CheckDestroyedEntities()
	{
		Entity doomed = Scene.CreateEntity("Doomed");
		Transform transform = doomed.Transform;
		doomed.Destroy();
		Check(!doomed.IsValid && !doomed.IsNull, "a destroyed entity is invalid but not null");
		Check(doomed.ToString() == "Entity (destroyed)", "a destroyed entity describes itself");
		Check(!doomed.HasComponent<Transform>(), "a destroyed entity has no components");
		Throws<InvalidOperationException>(() => _ = doomed.Name, "a destroyed entity has no name");
		Throws<InvalidOperationException>(() => _ = transform.Position, "its components cannot be used");
		Throws<InvalidOperationException>(() => doomed.AddComponent<Camera>(), "nothing can be added to it");
		doomed.Destroy();
		Entity.Null.Destroy();
	}

	private void CheckScene()
	{
		Entity made = Scene.CreateEntity("Made Here");
		Check(Scene.FindEntity("Made Here") == made, "CreateEntity and FindEntity");
		Check(Scene.FindEntity("Nobody").IsNull, "FindEntity of an unknown name");
		Check(Scene.CreateEntity().Name == "Entity", "CreateEntity has a default name");

		Entity crate = Scene.Instantiate("Prefabs/Crate.prefab.json");
		Check(crate.IsValid && crate.Name == "Crate" && crate.Parent.IsNull, "Instantiate a prefab");
		Check(crate.ChildCount == 1 && crate.GetChild(0).Name == "Lid", "prefab hierarchy");
		Check(crate.GetComponent<RigidBody>().Mass == 10, "prefab component values");
		Check(crate.GetComponent<MeshRenderer>().Mesh.Path == "builtin:Cube", "prefab asset references");
		Entity second = Scene.Instantiate("Prefabs\\Crate.prefab.json", made);
		Check(second.IsValid && second != crate && second.Parent == made, "Instantiate under a parent, again");
		Check(Scene.Instantiate("../Crate.prefab.json").IsNull, "prefabs outside the project fail");
		Check(Scene.Instantiate("Prefabs/Missing.prefab.json").IsNull, "missing prefabs fail");
		Entity gone = Scene.CreateEntity("Gone");
		gone.Destroy();
		Check(Scene.Instantiate("Prefabs/Crate.prefab.json", gone).IsNull, "a destroyed parent fails");

		Entity sign = Scene.Instantiate("Models/Sign.obj");
		Check(sign.IsValid && sign.Name == "Sign" && sign.ChildCount == 2, "Instantiate a model");
		Entity board = sign.GetChild(0);
		Check(board.Name == "Board" && board.ChildCount == 2 && board.GetChild(1).Name == "Blue", "model nodes and parts");
		MeshRenderer blue = board.GetChild(1).GetComponent<MeshRenderer>();
		Check(blue.Mesh.Path == "Models/Sign.obj#Board/1" && blue.BaseColor == new Vector4(0, 0, 1, 1),
			"model meshes and materials");
		Check(Scene.Instantiate("Models/Missing.obj").IsNull, "missing models fail");
	}

	private void CheckInput()
	{
		Check(Enum.GetValues<Key>().Length == (int)Scene.FindEntity("Config").Transform.Scale.X, "Key matches EKey");
		Check(Input.IsKeyDown(Key.A) && Input.WasKeyPressed(Key.A) && !Input.WasKeyReleased(Key.A), "key A");
		Check(!Input.IsKeyDown(Key.B) && !Input.WasKeyPressed(Key.RightAlt), "other keys");
		Check(!Input.IsKeyDown((Key)1000), "keys outside the enum read as released");
		Check(Input.IsMouseButtonDown(MouseButton.Left) && !Input.IsMouseButtonDown(MouseButton.Right), "buttons");
		Check(Input.WasMouseButtonPressed(MouseButton.Left) && !Input.WasMouseButtonReleased(MouseButton.Left),
			"button edges");
		Check(Input.MousePosition == new Vector2(100, 50), "MousePosition");
		Check(Input.MouseDelta == new Vector2(3, 4), "MouseDelta");
		Check(Input.Scroll == new Vector2(0, 1), "Scroll");
	}

	private void CheckGamepad()
	{
		Vector3 counts = Scene.FindEntity("Config").Transform.Scale;
		Check(Enum.GetValues<GamepadButton>().Length == (int)counts.Y, "GamepadButton matches EGamepadButton");
		Check(Enum.GetValues<GamepadAxis>().Length == (int)counts.Z, "GamepadAxis matches EGamepadAxis");
		Check(Input.IsGamepadConnected && Input.IsUsingGamepad, "a gamepad is in use");
		Check(Input.IsGamepadButtonDown(GamepadButton.DPadLeft) && Input.WasGamepadButtonPressed(GamepadButton.DPadLeft) &&
			!Input.WasGamepadButtonReleased(GamepadButton.DPadLeft), "DPadLeft");
		Check(!Input.IsGamepadButtonDown(GamepadButton.DPadRight) && !Input.IsGamepadButtonDown(GamepadButton.LeftTrigger),
			"other gamepad buttons");
		Check(Input.IsGamepadButtonDown(GamepadButton.RightTrigger), "a trigger that is pulled is down");
		Check(!Input.IsGamepadButtonDown((GamepadButton)1000) && !Input.IsGamepadButtonDown((GamepadButton)(-1)),
			"gamepad buttons outside the enum read as released");
		Check(Input.LeftStick == new Vector2(0.5f, -0.25f) && Input.RightStick == new Vector2(-1, 0), "sticks");
		Check(Input.GetGamepadAxis(GamepadAxis.RightTrigger) == 0.75f &&
			Input.GetGamepadAxis(GamepadAxis.LeftTrigger) == 0, "triggers");
		Check(Input.GetGamepadAxis((GamepadAxis)6) == 0 && Input.GetGamepadAxis((GamepadAxis)(-1)) == 0,
			"axes outside the enum are 0");
	}

	private void CheckTimeAndLog()
	{
		Check(Time.DeltaTime == 0.25f && Time.FrameCount == 0 && Time.TotalTime == 0 && Time.UnpausedTime == 0,
			"Time in the first update");
		Log.Info("API coverage info");
		Log.Warning("API coverage warning");
		Log.Error("API coverage error");
	}

	private void CheckApplication()
	{
		Check(Application.Quit(), "Application.Quit reaches what runs the game");
		Check(!Application.IsPaused, "Application.IsPaused of a game that plays");
		Application.IsPaused = true;
		Check(Application.IsPaused, "Application.IsPaused once it is set");
		Application.IsPaused = false;
		Check(!Application.IsPaused, "Application.IsPaused once it plays on");
		Check(!Input.IsMouseCaptured, "Input.IsMouseCaptured of a game that did not ask");
		Input.IsMouseCaptured = true;
		Check(Input.IsMouseCaptured, "Input.IsMouseCaptured once it is set");
	}

	private void CheckLevels()
	{
		Check(Scene.Path == "Scenes/Coverage.scene.json", "Scene.Path");
		Check(Scene.TryGetLandscapeHeight(new Vector3(1010, 0, 5), out float ground) && ground == 12, "the ground");
		Check(!Scene.TryGetLandscapeHeight(new Vector3(500, 0, 0), out _), "no ground beside the island");
		Throws<ArgumentException>(() => Scene.TryGetLandscapeHeight(new Vector3(float.NaN), out _), "ground at NaN");
		Check(!Scene.Load("Scenes/Missing.scene.json"), "Scene.Load of a missing scene");
		Check(!Scene.Load("../Scene.json"), "Scene.Load outside the project");
		Check(!Scene.Preload("Scenes/Missing.scene.json"), "Scene.Preload of a missing scene");
		Check(Scene.GetPreloadProgress("Prefabs/Crate.prefab.json") == 0.0f, "nothing is preloaded at first");
		Check(Scene.LoadingProgress == 1.0f, "no scene is being opened");
		Check(Scene.Preload("Prefabs/Crate.prefab.json"), "Scene.Preload");
		Check(Scene.GetPreloadProgress("Prefabs/Crate.prefab.json") is >= 0.0f and <= 1.0f, "Scene.GetPreloadProgress");
		Throws<ArgumentNullException>(() => Scene.Preload(null!), "Scene.Preload needs a path");
		Throws<ArgumentNullException>(() => Scene.GetPreloadProgress(null!), "Scene.GetPreloadProgress needs a path");
		Check(Scene.Restart(), "Scene.Restart");
		Check(Scene.Load("Prefabs\\Crate.prefab.json"), "Scene.Load");
		Check(Entity.IsValid, "the scene plays on for the rest of the frame");
		Throws<ArgumentNullException>(() => Scene.Load(null!), "Scene.Load needs a path");
	}

	private void CheckSavedGames()
	{
		Check(SaveGame.GetSlots().Length == 0 && !SaveGame.Exists("Slot 1"), "no games are saved at first");
		Check(SaveGame.Load<Progress>("Slot 1") == null, "an empty slot has nothing to load");
		Check(!SaveGame.Delete("Slot 1"), "an empty slot cannot be deleted");
		var saved = new Progress
		{
			Level = "Höhle \"1\"\n",
			Coins = -12,
			Won = true,
			Small = -8,
			Tiny = 200,
			Short = -30000,
			UShort = 60000,
			UInt = 4000000000,
			Long = long.MinValue,
			ULong = ulong.MaxValue,
			Health = 0.1f,
			Precise = 1.0 / 3.0,
			Money = 12.34m,
			Best = 7,
			Record = null,
			Mode = Progress.Difficulty.Hard,
			Map = new Vector2(1, 2),
			Place = new Vector3(1.5f, -2, 3),
			Color = new Vector4(1, 2, 3, 4),
			Facing = new Quaternion(0, 1, 0, 0),
			Hat = Assets.Load(AssetType.Mesh, "builtin:Cube"),
			Times = new[] { 3, 1, 2 },
			Names = { "Ann", "Bö" },
			Doors = { new Progress.Door { Name = "Red", Open = true }, new Progress.Door { Name = "Blue" } },
			Bag = { ["key"] = new Progress.Item { Name = "Key", Count = 2 }, ["ünit"] = new Progress.Item() },
			Grid = { new List<int> { 1, 2 }, new List<int>() },
			Hand = new Progress.Item { Name = "Lamp" },
			Front = new Progress.Door { Name = "Front", Open = true },
		};
		saved.Hide(9);
		Check(SaveGame.Save("Slot 1", saved), "SaveGame.Save");
		Check(SaveGame.Exists("Slot 1"), "SaveGame.Exists");
		Progress? loaded = SaveGame.Load<Progress>("Slot 1");
		if (loaded == null)
		{
			Fail("SaveGame.Load");
			return;
		}
		Check(loaded.Level == saved.Level && loaded.Note == null, "strings");
		Check(loaded.Coins == saved.Coins && loaded.Won && loaded.Small == saved.Small && loaded.Tiny == saved.Tiny &&
			  loaded.Short == saved.Short && loaded.UShort == saved.UShort && loaded.UInt == saved.UInt &&
			  loaded.Long == saved.Long && loaded.ULong == saved.ULong, "whole numbers and bool");
		Check(loaded.Health == saved.Health && loaded.Precise == saved.Precise && loaded.Money == saved.Money,
			  "numbers with fractions");
		Check(loaded.Best == 7 && loaded.Record == null, "numbers that may be missing");
		Check(loaded.Mode == saved.Mode, "enums");
		Check(loaded.Map == saved.Map && loaded.Place == saved.Place && loaded.Color == saved.Color &&
			  loaded.Facing == saved.Facing, "vectors");
		Check(loaded.Hat == saved.Hat && loaded.Hat.Path == "builtin:Cube" && !loaded.NoHat.IsValid, "assets");
		Check(loaded.Times.SequenceEqual(saved.Times) && loaded.Names.SequenceEqual(saved.Names), "lists");
		Check(loaded.Doors.SequenceEqual(saved.Doors) && loaded.Front.Name == "Front", "structs");
		Check(loaded.Bag.Count == 2 && loaded.Bag["key"].Name == "Key" && loaded.Bag["key"].Count == 2 &&
			  loaded.Bag["ünit"].Name == "Thing" && loaded.Hand is { Name: "Lamp", Count: 1 }, "classes");
		Check(loaded.Grid.Count == 2 && loaded.Grid[0].SequenceEqual(new[] { 1, 2 }) && loaded.Grid[1].Count == 0,
			  "lists of lists");
		Check(loaded.Hidden == 6 && loaded.Fixed == 5, "what cannot be set from outside is not saved");

		// Numbers that JSON cannot write leave the member as its class makes it.
		Check(SaveGame.Save("Slot 1", new Progress { Health = float.NaN, Precise = double.PositiveInfinity }) &&
			  SaveGame.Load<Progress>("Slot 1") is { Health: 100, Precise: 0, Coins: 1 }, "NaN and infinity");

		Check(SaveGame.Save("Another", new Progress.Item()), "a second slot");
		Check(SaveGame.GetSlots().SequenceEqual(new[] { "Another", "Slot 1" }), "SaveGame.GetSlots");
		Check(!SaveGame.Save("../Out", saved), "SaveGame.Save in a slot that cannot be");
		Check(SaveGame.Delete("Another") && !SaveGame.Exists("Another"), "SaveGame.Delete");
	}

	private sealed class HoldsEntity
	{
		public List<Entity> Friends = new();
		public Entity Friend = Entity.Null;
	}

	private sealed class HoldsItself
	{
		public HoldsItself? Self;
	}

	private sealed class HoldsAnything
	{
		public object Something = new Progress.Item();
	}

	private class Animal
	{
	}

	private sealed class Dog : Animal
	{
	}

	private sealed class HoldsAnimal
	{
		public Animal Pet = new Dog();
	}

	private sealed class HoldsDate
	{
		public DateTime When = DateTime.UnixEpoch;
	}

	private void CheckUnsavable()
	{
		Throws<NotSupportedException>(() => SaveGame.Save("Bad", new HoldsEntity()), "entities");
		var circle = new HoldsItself();
		circle.Self = circle;
		Throws<NotSupportedException>(() => SaveGame.Save("Bad", circle), "an object inside itself");
		Throws<NotSupportedException>(() => SaveGame.Save("Bad", new HoldsAnything()), "a member of any type");
		Throws<NotSupportedException>(() => SaveGame.Save("Bad", new HoldsAnimal()), "a class in place of its base");
		Throws<NotSupportedException>(() => SaveGame.Save("Bad", new HoldsDate()), "a type of the framework's");
		Throws<NotSupportedException>(() => SaveGame.Save("Bad", 5), "a number by itself");
		Throws<NotSupportedException>(() => SaveGame.Save("Bad", this), "a script");
		Check(!SaveGame.Exists("Bad"), "what cannot be saved leaves no file");
		Throws<ArgumentNullException>(() => SaveGame.Save("Bad", null!), "SaveGame.Save needs an object");
	}

	private void Run(string area, Action checks)
	{
		try
		{
			checks();
		}
		catch (Exception exception)
		{
			Fail($"{area} threw {exception}");
		}
	}

	private void Check(bool condition, string what)
	{
		++m_Checks;
		if (!condition)
		{
			Fail(what);
		}
	}

	private void Throws<TException>(Action action, string what) where TException : Exception
	{
		++m_Checks;
		try
		{
			action();
			Fail($"{what}: no {typeof(TException).Name} was thrown");
		}
		catch (TException)
		{
		}
		catch (Exception exception)
		{
			Fail($"{what}: threw {exception.GetType().Name} instead of {typeof(TException).Name}");
		}
	}

	private void Fail(string what)
	{
		++m_Failures;
		Log.Error($"API coverage FAIL: {what}");
	}
}
