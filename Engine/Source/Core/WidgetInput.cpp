#include "Core/WidgetInput.h"

#include "Core/Components.h"
#include "Core/WidgetLayout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>

namespace
{
/** How many pixels the cursor goes before the mouse takes the buttons from the keys: a bump against the table is none.
 */
constexpr float MinPointerTravel = 8.0f;

/** What holds a button down: the left mouse button, or what presses the chosen one. */
struct FPress
{
	bool bDown = false;
	bool bPressed = false;
	bool bReleased = false;
};

bool IsEnabledButton(const FRegistry& Registry, FEntity Entity)
{
	const FButtonComponent* Button = Registry.FindComponent<FButtonComponent>(Entity);
	return Button != nullptr && Button->bEnabled;
}

/** The button at a point of the screen, enabled or not, or NullEntity. */
FEntity FindButtonAt(const FScene& Scene, std::span<const FWidgetRect> Layout, const glm::vec2& Point)
{
	FEntity Entity = FindWidgetAt(Scene, Layout, Point);
	while (!Entity.IsNull() && !Scene.GetRegistry().HasComponent<FButtonComponent>(Entity))
	{
		Entity = Scene.GetParent(Entity);
	}
	return Entity;
}

glm::vec2 GetMiddle(const FWidgetRect& Rect)
{
	return Rect.Min + Rect.Size * 0.5f;
}

const FWidgetRect* FindChoice(const std::vector<FWidgetRect>& Choices, FEntity Button)
{
	const auto Found = std::find_if(
		Choices.begin(), Choices.end(), [Button](const FWidgetRect& Choice) { return Choice.Entity == Button; });
	return Found != Choices.end() ? &*Found : nullptr;
}

/**
 * The buttons that keys can choose: enabled ones with their middle on the screen and nothing over it. None unless one
 * of those, enabled or not, has bDefaultFocus. OutStart is where choosing begins: there, or as near to it as can be.
 */
std::vector<FWidgetRect>
FindChoices(const FScene& Scene, std::span<const FWidgetRect> Layout, const glm::vec2& ScreenSize, FEntity& OutStart)
{
	const FRegistry& Registry = Scene.GetRegistry();
	const FWidgetRect Screen{NullEntity, glm::vec2(0.0f), ScreenSize};
	std::vector<FWidgetRect> Choices;
	const FWidgetRect* Default = nullptr;
	for (const FWidgetRect& Rect : Layout)
	{
		const FButtonComponent* Button = Registry.FindComponent<FButtonComponent>(Rect.Entity);
		const glm::vec2 Middle = GetMiddle(Rect);
		if (Button == nullptr || !Screen.Contains(Middle) || FindButtonAt(Scene, Layout, Middle) != Rect.Entity)
		{
			continue;
		}
		if (Button->bEnabled)
		{
			Choices.push_back(Rect);
		}
		// The first that can be pressed, or the first of all.
		if (Button->bDefaultFocus &&
			(Default == nullptr || (Button->bEnabled && !IsEnabledButton(Registry, Default->Entity))))
		{
			Default = &Rect;
		}
	}
	if (Default == nullptr || Choices.empty())
	{
		return {};
	}
	OutStart =
		std::min_element(Choices.begin(),
						 Choices.end(),
						 [From = GetMiddle(*Default)](const FWidgetRect& Left, const FWidgetRect& Right)
						 { return glm::distance(GetMiddle(Left), From) < glm::distance(GetMiddle(Right), From); })
			->Entity;
	return Choices;
}

/**
 * The button to go to from another one in a direction (FWidgetKeys), or null if there is none: the nearest of those
 * that are beyond it, where what is beside the way counts as farther than what is on it. They may overlap a little.
 */
const FWidgetRect*
FindNext(const std::vector<FWidgetRect>& Choices, const FWidgetRect& From, const glm::ivec2& Direction)
{
	const int32 Along = Direction.x != 0 ? 0 : 1;
	const int32 Across = 1 - Along;
	const float Sign = static_cast<float>(Direction[Along]);
	// Along the way, everything is measured from the middle of the one that is left.
	const glm::vec2 Start = GetMiddle(From);
	const float FromEnd = From.Size[Along] * 0.5f;
	const FWidgetRect* Next = nullptr;
	float Best = std::numeric_limits<float>::max();
	for (const FWidgetRect& Choice : Choices)
	{
		const glm::vec2 Offset = GetMiddle(Choice) - Start;
		const float Middle = Offset[Along] * Sign;
		const float Begin = Middle - Choice.Size[Along] * 0.5f;
		if (Choice.Entity == From.Entity || Begin < 0.0f || Middle < FromEnd)
		{
			continue;
		}
		const float Gap = std::max(Begin - FromEnd, 0.0f);
		const float Sideways = std::abs(Offset[Across]);
		const float Beside = std::max(Sideways - (From.Size[Across] + Choice.Size[Across]) * 0.5f, 0.0f);
		// The last only decides between those that are as near.
		const float Distance = Gap + 3.0f * Beside + 0.1f * Sideways;
		if (Distance < Best)
		{
			Best = Distance;
			Next = &Choice;
		}
	}
	return Next;
}
} // namespace

const char* LexToString(EButtonEvent Event)
{
	constexpr std::array Names = {"Hovered", "Unhovered", "Pressed", "Released", "Clicked"};
	return Names[static_cast<size_t>(Event)];
}

bool FWidgetInput::Choose(const std::vector<FWidgetRect>& Choices,
						  const FWidgetPointer& Pointer,
						  const FWidgetKeys& Keys,
						  FEntity UnderPointer)
{
	const bool bPointerHolds = !Held.IsNull() && !bHeldByKeys;
	const bool bKeysHold = !Held.IsNull() && bHeldByKeys;
	if (!Pointer.Position)
	{
		// When it comes back, it has not been moved.
		PointerAtRest.reset();
		bUsesPointer = false;
	}
	else
	{
		if (!PointerAtRest)
		{
			PointerAtRest = Pointer.Position;
		}
		const bool bMoved = glm::distance(*Pointer.Position, *PointerAtRest) >= MinPointerTravel;
		bUsesPointer = !bKeysHold && (bUsesPointer || bMoved || Pointer.bPressed);
	}

	const bool bIsOnChoice = bUsesPointer && FindChoice(Choices, UnderPointer) != nullptr;
	if (bIsOnChoice)
	{
		Focused = UnderPointer;
	}
	const bool bShown = !bUsesPointer || bIsOnChoice;
	const bool bKeysUsed = Keys.Direction != glm::ivec2(0) || Keys.bPressed;
	if (!bKeysUsed || bPointerHolds || Pointer.bPressed)
	{
		return false;
	}
	bUsesPointer = false;
	PointerAtRest = Pointer.Position;
	const FWidgetRect* const From = FindChoice(Choices, Focused);
	if (bShown && !bKeysHold && From != nullptr && Keys.Direction != glm::ivec2(0))
	{
		if (const FWidgetRect* Next = FindNext(Choices, *From, Keys.Direction))
		{
			Focused = Next->Entity;
		}
	}
	return bShown;
}

void FWidgetInput::Update(FScene& Scene, const FWidgetPointer& Pointer, const FWidgetKeys& Keys)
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

	bool bHasButtons = false;
	bool bHasDefaultFocus = false;
	Registry.ForEach<FButtonComponent>(
		[&](FEntity, const FButtonComponent& Button)
		{
			bHasButtons = true;
			bHasDefaultFocus |= Button.bDefaultFocus;
		});
	std::vector<FWidgetRect> Layout;
	if (bHasDefaultFocus || (bHasButtons && Pointer.Position))
	{
		// Most scenes have no buttons, so there is nothing to lay out.
		Layout = LayoutWidgets(Scene, Pointer.ScreenSize);
	}
	const FEntity Over = Pointer.Position ? FindButtonAt(Scene, Layout, *Pointer.Position) : NullEntity;
	FEntity Start = NullEntity;
	std::vector<FWidgetRect> Choices;
	if (bHasDefaultFocus)
	{
		Choices = FindChoices(Scene, Layout, Pointer.ScreenSize, Start);
	}
	bHasKeys = !Choices.empty();
	if (FindChoice(Choices, Focused) == nullptr)
	{
		// The menu has just opened, or that button went.
		Focused = Start;
	}
	const bool bKeysMayPress = Choose(Choices, Pointer, Keys, Over);

	const bool bPointerChooses = bUsesPointer || !bHasKeys;
	const FEntity Pointed = IsEnabledButton(Registry, Over) ? Over : NullEntity;
	const FEntity NewHovered = bPointerChooses ? Pointed : Focused;
	if (NewHovered != Hovered)
	{
		Tell(Hovered, EButtonEvent::Unhovered);
		Tell(NewHovered, EButtonEvent::Hovered);
		Hovered = NewHovered;
	}

	const FPress MousePress{Pointer.bDown, Pointer.bPressed, Pointer.bReleased};
	const FPress KeyPress{Keys.bDown, Keys.bPressed, Keys.bReleased};
	const auto Release = [&](const FPress& Press)
	{
		Tell(Held, EButtonEvent::Released);
		if (Press.bReleased && Held == Hovered)
		{
			Tell(Held, EButtonEvent::Clicked);
		}
		Held = NullEntity;
	};
	// One that went, or cannot be pressed any more, is let go of without a click.
	const FPress& Holding = bHeldByKeys ? KeyPress : MousePress;
	if (!Held.IsNull() && (Holding.bReleased || !Holding.bDown || !IsEnabledButton(Registry, Held)))
	{
		Release(Holding);
	}
	const FPress& Pressing = bPointerChooses ? MousePress : KeyPress;
	if (Pressing.bPressed && (bPointerChooses || bKeysMayPress) && Held.IsNull() && !Hovered.IsNull())
	{
		Held = Hovered;
		bHeldByKeys = !bPointerChooses;
		Tell(Held, EButtonEvent::Pressed);
		if (!Pressing.bDown)
		{
			// Down and up again in one frame.
			Release(Pressing);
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
