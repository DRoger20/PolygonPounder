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
