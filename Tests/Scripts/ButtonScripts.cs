using System;
using PolygonPounder;

namespace TestScripts;

/// <summary>Logs every button event as "Name: Event Button" for the native test to read.</summary>
public sealed class ButtonLogger : Script
{
	protected override void OnButtonHovered(Entity button) => Report("Hovered", button);

	protected override void OnButtonUnhovered(Entity button) => Report("Unhovered", button);

	protected override void OnButtonPressed(Entity button) => Report("Pressed", button);

	protected override void OnButtonReleased(Entity button) => Report("Released", button);

	protected override void OnButtonClicked(Entity button) => Report("Clicked", button);

	private void Report(string what, Entity button)
	{
		Log.Info($"{Entity.Name}: {what} {(button.IsValid ? button.Name : "(gone)")}");
	}
}

/// <summary>Destroys the button that is clicked.</summary>
public sealed class DestroyClicked : Script
{
	protected override void OnButtonClicked(Entity button) => button.Destroy();
}

/// <summary>Logs "Bang" when the left mouse button goes down for the game's code.</summary>
public sealed class Gun : Script
{
	protected override void OnUpdate(float deltaTime)
	{
		if (Input.WasMouseButtonPressed(MouseButton.Left))
		{
			Log.Info("Bang");
		}
	}
}

/// <summary>Pauses the game with P and shows its entity's widget meanwhile; P again or any button plays on.</summary>
public sealed class PauseMenu : Script
{
	protected override void OnUpdate(float deltaTime)
	{
		if (Input.WasKeyPressed(Key.P))
		{
			Pause(true);
		}
	}

	protected override void OnPausedUpdate(float deltaTime)
	{
		if (Input.WasKeyPressed(Key.P))
		{
			Pause(false);
		}
	}

	protected override void OnButtonClicked(Entity button) => Pause(false);

	private void Pause(bool paused)
	{
		Application.IsPaused = paused;
		Entity.GetComponent<Widget>().Visible = paused;
	}
}

/// <summary>Logs each frame and fixed step with the time it has.</summary>
public sealed class TimeLogger : Script
{
	protected override void OnUpdate(float deltaTime) => Report("Update", deltaTime);

	protected override void OnPausedUpdate(float deltaTime) => Report("Paused", deltaTime);

	protected override void OnFixedUpdate(float deltaTime) => Log.Info("Fixed");

	private static void Report(string what, float deltaTime) => Log.Info(FormattableString.Invariant(
		$"{what} {deltaTime} at {Time.TotalTime} of {Time.UnpausedTime}, frame {Time.FrameCount}"));
}

/// <summary>Pauses the game in its first update, and throws once it is paused.</summary>
public sealed class Pauser : Script
{
	protected override void OnUpdate(float deltaTime)
	{
		Application.IsPaused = true;
		Entity.Name = Application.IsPaused ? "Paused" : "Nobody to pause";
	}

	protected override void OnPausedUpdate(float deltaTime)
	{
		Application.IsPaused = false;
		throw new InvalidOperationException("Paused went wrong");
	}
}

/// <summary>Captures the mouse when C is pressed, frees it when F is, and is named after who has it.</summary>
public sealed class MouseCapturer : Script
{
	protected override void OnUpdate(float deltaTime)
	{
		if (Input.WasKeyPressed(Key.C) || Input.WasKeyPressed(Key.F))
		{
			Input.IsMouseCaptured = Input.WasKeyPressed(Key.C);
		}
		Entity.Name = Input.IsMouseCaptured ? "Captured" : "Free";
	}
}
