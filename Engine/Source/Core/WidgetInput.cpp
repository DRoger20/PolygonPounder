#include "Core/WidgetInput.h"

#include "Core/Components.h"
#include "Core/WidgetLayout.h"

namespace
{
bool IsEnabledButton(const FRegistry& Registry, FEntity Entity)
{
	const FButtonComponent* Button = Registry.FindComponent<FButtonComponent>(Entity);
	return Button != nullptr && Button->bEnabled;
}

/** The button at a point of the screen, enabled or not, or NullEntity. */
FEntity FindButtonAt(const FScene& Scene, const glm::vec2& ScreenSize, const glm::vec2& Point)
{
	bool bHasButtons = false;
	Scene.GetRegistry().ForEach<FButtonComponent>([&bHasButtons](FEntity, const FButtonComponent&)
												  { bHasButtons = true; });
	if (!bHasButtons)
	{
		// As in most scenes, so there is nothing to lay out.
		return NullEntity;
	}
	FEntity Entity = FindWidgetAt(Scene, LayoutWidgets(Scene, ScreenSize), Point);
	while (!Entity.IsNull() && !Scene.GetRegistry().HasComponent<FButtonComponent>(Entity))
	{
		Entity = Scene.GetParent(Entity);
	}
	return Entity;
}
} // namespace

void FWidgetInput::Update(FScene& Scene, const FWidgetPointer& Pointer)
{
	Events.clear();
	++UpdateCount;
	FRegistry& Registry = Scene.GetRegistry();
	const auto Tell = [this, &Registry](FEntity Button, EButtonEvent Type)
	{
		if (Registry.IsValid(Button))
		{
			Events.push_back({Button, Type});
		}
	};

	const FEntity Over = Pointer.Position ? FindButtonAt(Scene, Pointer.ScreenSize, *Pointer.Position) : NullEntity;
	const FEntity NewHovered = IsEnabledButton(Registry, Over) ? Over : NullEntity;
	if (NewHovered != Hovered)
	{
		Tell(Hovered, EButtonEvent::Unhovered);
		Tell(NewHovered, EButtonEvent::Hovered);
		Hovered = NewHovered;
	}

	const auto Release = [&]()
	{
		Tell(Held, EButtonEvent::Released);
		if (Pointer.bReleased && Held == Hovered)
		{
			Tell(Held, EButtonEvent::Clicked);
		}
		Held = NullEntity;
	};
	// One that went, or cannot be pressed any more, is let go of without a click.
	if (!Held.IsNull() && (Pointer.bReleased || !Pointer.bDown || !IsEnabledButton(Registry, Held)))
	{
		Release();
	}
	if (Pointer.bPressed && !Hovered.IsNull())
	{
		Held = Hovered;
		Tell(Held, EButtonEvent::Pressed);
		if (!Pointer.bDown)
		{
			// Down and up again in one frame.
			Release();
		}
	}
	bHasPress = Pointer.bPressed ? !Over.IsNull() : bKeepsPress;
	bKeepsPress = bHasPress && Pointer.bDown;

	Registry.ForEach<FButtonComponent>(
		[this](FEntity Entity, FButtonComponent& Button)
		{
			Button.State = EButtonState::Normal;
			if (Entity == Hovered && (Held.IsNull() || Entity == Held))
			{
				Button.State = Entity == Held ? EButtonState::Pressed : EButtonState::Hovered;
			}
		});
}
