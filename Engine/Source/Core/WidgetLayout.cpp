#include "Core/WidgetLayout.h"

#include "Core/Components.h"

#include <algorithm>

namespace
{
/** Pixels of the reference screen's shortest side, where a widget unit is a pixel. */
constexpr float ReferenceShortestSide = 1080.0f;

void LayoutEntity(const FScene& Scene,
				  FEntity Entity,
				  const glm::vec2& ParentMin,
				  const glm::vec2& ParentSize,
				  float Scale,
				  std::vector<FWidgetRect>& OutRects)
{
	glm::vec2 Min = ParentMin;
	glm::vec2 Size = ParentSize;
	if (const FWidgetComponent* Widget = Scene.GetRegistry().FindComponent<FWidgetComponent>(Entity))
	{
		if (!Widget->bVisible)
		{
			return;
		}
		const glm::vec2 AnchorLow = ParentMin + Widget->AnchorMin * ParentSize;
		const glm::vec2 AnchorHigh = ParentMin + Widget->AnchorMax * ParentSize;
		Size = glm::max(AnchorHigh - AnchorLow + Widget->Size * Scale, glm::vec2(0.0f));
		const glm::vec2 Pivot = glm::mix(AnchorLow, AnchorHigh, Widget->Alignment) + Widget->Position * Scale;
		Min = Pivot - Widget->Alignment * Size;
		OutRects.push_back(FWidgetRect{Entity, Min, Size});
	}
	for (const FEntity Child : Scene.GetChildren(Entity))
	{
		LayoutEntity(Scene, Child, Min, Size, Scale, OutRects);
	}
}

bool TakesMouse(const FRegistry& Registry, FEntity Entity)
{
	const FImageComponent* Image = Registry.FindComponent<FImageComponent>(Entity);
	const FProgressBarComponent* Bar = Registry.FindComponent<FProgressBarComponent>(Entity);
	const FTextBlockComponent* Text = Registry.FindComponent<FTextBlockComponent>(Entity);
	return Registry.HasComponent<FButtonComponent>(Entity) || (Image != nullptr && Image->Color.a > 0.0f) ||
		   (Bar != nullptr && Bar->FillColor.a > 0.0f) ||
		   (Text != nullptr && !Text->Text.empty() && Text->Color.a > 0.0f);
}
} // namespace

float GetWidgetScale(const glm::vec2& ScreenSize)
{
	return std::max(std::min(ScreenSize.x, ScreenSize.y), 0.0f) / ReferenceShortestSide;
}

bool HasWidgets(const FScene& Scene)
{
	bool bFound = false;
	Scene.GetRegistry().ForEach<FWidgetComponent>([&bFound](FEntity, const FWidgetComponent&) { bFound = true; });
	return bFound;
}

std::vector<FWidgetRect> LayoutWidgets(const FScene& Scene, const glm::vec2& ScreenSize)
{
	// The top entities with widgets somewhere below them: most of a scene has none.
	std::vector<FEntity> Roots;
	Scene.GetRegistry().ForEach<FWidgetComponent>(
		[&Scene, &Roots](FEntity Entity, const FWidgetComponent&)
		{
			FEntity Root = Entity;
			for (FEntity Parent = Scene.GetParent(Root); !Parent.IsNull(); Parent = Scene.GetParent(Root))
			{
				Root = Parent;
			}
			Roots.push_back(Root);
		});
	std::sort(Roots.begin(), Roots.end(), [](FEntity A, FEntity B) { return A.Index < B.Index; });
	Roots.erase(std::unique(Roots.begin(), Roots.end()), Roots.end());
	std::vector<FWidgetRect> Rects;
	const float Scale = GetWidgetScale(ScreenSize);
	for (const FEntity Root : Roots)
	{
		LayoutEntity(Scene, Root, glm::vec2(0.0f), ScreenSize, Scale, Rects);
	}
	return Rects;
}

FProgressBarFill GetProgressBarFill(const FProgressBarComponent& Bar, const FWidgetRect& Rect, float Scale)
{
	// Written so that NaN is nothing too.
	const float Filled = Bar.Percent > 0.0f ? std::min(Bar.Percent, 1.0f) : 0.0f;
	glm::vec2 Low(0.0f);
	glm::vec2 High(1.0f);
	const auto FillFromMiddle = [Filled, &Low, &High](int32 Axis)
	{
		Low[Axis] = 0.5f - Filled / 2.0f;
		High[Axis] = 0.5f + Filled / 2.0f;
	};
	switch (Bar.BarFillType)
	{
		case EProgressBarFillType::LeftToRight:
			High.x = Filled;
			break;
		case EProgressBarFillType::RightToLeft:
			Low.x = 1.0f - Filled;
			break;
		case EProgressBarFillType::TopToBottom:
			High.y = Filled;
			break;
		case EProgressBarFillType::BottomToTop:
			Low.y = 1.0f - Filled;
			break;
		case EProgressBarFillType::FillFromCenter:
			FillFromMiddle(0);
			FillFromMiddle(1);
			break;
		case EProgressBarFillType::FillFromCenterHorizontal:
			FillFromMiddle(0);
			break;
		case EProgressBarFillType::FillFromCenterVertical:
			FillFromMiddle(1);
			break;
	}
	// In whole pixels, so that the border is as wide on one side as on the other.
	const glm::vec2 Padding = glm::round(glm::max(Bar.BorderPadding, glm::vec2(0.0f)) * Scale);
	const glm::vec2 Inner = glm::max(Rect.Size - 2.0f * Padding, glm::vec2(0.0f));
	return FProgressBarFill{Rect.Min + Padding + Low * Inner, (High - Low) * Inner, Low, High};
}

FEntity FindWidgetAt(const FScene& Scene, std::span<const FWidgetRect> Layout, const glm::vec2& Point)
{
	for (auto Rect = Layout.rbegin(); Rect != Layout.rend(); ++Rect)
	{
		if (Rect->Contains(Point) && TakesMouse(Scene.GetRegistry(), Rect->Entity))
		{
			return Rect->Entity;
		}
	}
	return NullEntity;
}
