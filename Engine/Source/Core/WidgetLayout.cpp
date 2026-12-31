#include "Core/WidgetLayout.h"

#include "Core/Components.h"

#include <algorithm>
#include <optional>

namespace
{
/** Pixels of the reference screen's shortest side, where a widget unit is a pixel. */
constexpr float ReferenceShortestSide = 1080.0f;

void LayoutBelow(const FScene& Scene, const FWidgetRect& Parent, float Scale, std::vector<FWidgetRect>& OutRects);

/** Lays out a visible widget, and those below it, in what is above it. */
void LayoutWidget(const FScene& Scene,
				  FEntity Entity,
				  const FWidgetComponent& Widget,
				  const FWidgetRect& Parent,
				  float Scale,
				  std::vector<FWidgetRect>& OutRects)
{
	const glm::vec2 AnchorLow = Parent.Min + Widget.AnchorMin * Parent.Size;
	const glm::vec2 AnchorHigh = Parent.Min + Widget.AnchorMax * Parent.Size;
	FWidgetRect Rect{Entity};
	Rect.Size = glm::max(AnchorHigh - AnchorLow + Widget.Size * Scale, glm::vec2(0.0f));
	const glm::vec2 Pivot = glm::mix(AnchorLow, AnchorHigh, Widget.Alignment) + Widget.Position * Scale;
	Rect.Min = Pivot - Widget.Alignment * Rect.Size;
	Rect.Depth = Parent.Depth;
	OutRects.push_back(Rect);
	LayoutBelow(Scene, Rect, Scale, OutRects);
}

/**
 * Lays out the widgets of an entity and of those below it in Parent, the rectangle of the closest widget above. Those
 * in the world are not among them, whatever they are below.
 */
void LayoutEntity(
	const FScene& Scene, FEntity Entity, const FWidgetRect& Parent, float Scale, std::vector<FWidgetRect>& OutRects)
{
	if (const FWidgetComponent* Widget = Scene.GetRegistry().FindComponent<FWidgetComponent>(Entity))
	{
		if (Widget->bVisible && Widget->Space == EWidgetSpace::Screen)
		{
			LayoutWidget(Scene, Entity, *Widget, Parent, Scale, OutRects);
		}
		return;
	}
	FWidgetRect Rect = Parent;
	Rect.Entity = Entity;
	LayoutBelow(Scene, Rect, Scale, OutRects);
}

/** Lays out the entities below Parent's. */
void LayoutBelow(const FScene& Scene, const FWidgetRect& Parent, float Scale, std::vector<FWidgetRect>& OutRects)
{
	for (const FEntity Child : Scene.GetChildren(Parent.Entity))
	{
		LayoutEntity(Scene, Child, Parent, Scale, OutRects);
	}
}

/** Whether a widget, or one above it, is hidden. */
bool IsHidden(const FScene& Scene, FEntity Entity)
{
	for (; !Entity.IsNull(); Entity = Scene.GetParent(Entity))
	{
		const FWidgetComponent* Widget = Scene.GetRegistry().FindComponent<FWidgetComponent>(Entity);
		if (Widget != nullptr && !Widget->bVisible)
		{
			return true;
		}
	}
	return false;
}

/** A widget in the world, and the point of the screen its entity is at. */
struct FWorldWidget
{
	const FWidgetComponent* Widget = nullptr;
	FWidgetRect Point;
	/** From the camera, along the way it looks. */
	float ViewDepth = 0.0f;
};

void LayoutWorldWidgets(const FScene& Scene,
						const glm::vec2& ScreenSize,
						const FCameraView& View,
						float Scale,
						std::vector<FWidgetRect>& OutRects)
{
	const glm::mat4 ViewProjection = View.GetViewProjectionMatrix(ScreenSize.x / ScreenSize.y);
	std::vector<FWorldWidget> Widgets;
	Scene.GetRegistry().ForEach<FWidgetComponent>(
		[&](FEntity Entity, const FWidgetComponent& Widget)
		{
			if (Widget.Space != EWidgetSpace::World || IsHidden(Scene, Entity))
			{
				return;
			}
			const glm::vec3 Position(Scene.GetWorldMatrix(Entity)[3]);
			const glm::vec4 Clip = ViewProjection * glm::vec4(Position, 1.0f);
			const float Distance = glm::distance(Position, glm::vec3(View.CameraToWorld[3]));
			// Between the near and the far plane, as all the camera sees. Written so that NaN fails.
			if (!(Clip.w > 0.0f && Clip.z >= 0.0f && Clip.z <= Clip.w) ||
				(Widget.MaxDrawDistance > 0.0f && Distance > Widget.MaxDrawDistance))
			{
				return;
			}
			const glm::vec3 Ndc = glm::vec3(Clip) / Clip.w;
			FWorldWidget Found{&Widget, FWidgetRect{Entity}, Clip.w};
			// On a whole pixel, so that its parts keep their places to each other while it moves.
			Found.Point.Min = glm::round(glm::vec2(0.5f + 0.5f * Ndc.x, 0.5f - 0.5f * Ndc.y) * ScreenSize);
			Found.Point.Depth = Widget.bHideBehindObjects ? Ndc.z : 0.0f;
			Widgets.push_back(Found);
		});
	std::sort(Widgets.begin(),
			  Widgets.end(),
			  [](const FWorldWidget& A, const FWorldWidget& B)
			  {
				  return A.ViewDepth != B.ViewDepth ? A.ViewDepth > B.ViewDepth
													: A.Point.Entity.Index < B.Point.Entity.Index;
			  });
	for (const FWorldWidget& Found : Widgets)
	{
		LayoutWidget(Scene, Found.Point.Entity, *Found.Widget, Found.Point, Scale, OutRects);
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

bool HasScreenWidgets(const FScene& Scene)
{
	const FRegistry& Registry = Scene.GetRegistry();
	bool bFound = false;
	Registry.ForEach<FWidgetComponent>(
		[&](FEntity Entity, const FWidgetComponent&)
		{
			bool bInWorld = false;
			for (; !bFound && !bInWorld && !Entity.IsNull(); Entity = Scene.GetParent(Entity))
			{
				const FWidgetComponent* Widget = Registry.FindComponent<FWidgetComponent>(Entity);
				bInWorld = Widget != nullptr && Widget->Space == EWidgetSpace::World;
			}
			bFound = bFound || !bInWorld;
		});
	return bFound;
}

std::vector<FWidgetRect> LayoutWidgets(const FScene& Scene, const glm::vec2& ScreenSize, const FCameraView* View)
{
	// The top entities with widgets somewhere below them: most of a scene has none.
	std::vector<FEntity> Roots;
	bool bHasWorldWidgets = false;
	Scene.GetRegistry().ForEach<FWidgetComponent>(
		[&](FEntity Entity, const FWidgetComponent& Widget)
		{
			if (Widget.Space == EWidgetSpace::World)
			{
				bHasWorldWidgets = true;
				return;
			}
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
	if (bHasWorldWidgets && ScreenSize.x > 0.0f && ScreenSize.y > 0.0f)
	{
		const std::optional<FCameraView> Seen = View != nullptr ? *View : Scene.GetCameraView();
		if (Seen)
		{
			LayoutWorldWidgets(Scene, ScreenSize, *Seen, Scale, Rects);
		}
	}
	for (const FEntity Root : Roots)
	{
		LayoutEntity(Scene, Root, FWidgetRect{NullEntity, glm::vec2(0.0f), ScreenSize}, Scale, Rects);
	}
	return Rects;
}

std::vector<FViewIconRect>
LayoutIcons(std::span<const FViewIcon> Icons, const glm::vec2& ScreenSize, const FCameraView& View)
{
	constexpr float WorldSize = 0.5f;
	constexpr float MaxPixels = 40.0f;
	constexpr float MinPixels = 8.0f;
	std::vector<FViewIconRect> Rects;
	if (Icons.empty() || !(ScreenSize.x > 0.0f && ScreenSize.y > 0.0f))
	{
		return Rects;
	}
	const float Aspect = ScreenSize.x / ScreenSize.y;
	const glm::mat4 ViewProjection = View.GetViewProjectionMatrix(Aspect);
	const float PixelsPerTangent = View.Camera.GetProjectionMatrix(Aspect)[1][1] * 0.5f * ScreenSize.y;
	for (const FViewIcon& Icon : Icons)
	{
		const glm::vec4 Clip = ViewProjection * glm::vec4(Icon.Position, 1.0f);
		// Written so that NaN fails.
		if (!(Clip.w > 0.0f && Clip.z >= 0.0f && Clip.z <= Clip.w))
		{
			continue;
		}
		const float Pixels = std::min(WorldSize / Clip.w * PixelsPerTangent, MaxPixels);
		if (Pixels < MinPixels)
		{
			continue;
		}
		const glm::vec3 Ndc = glm::vec3(Clip) / Clip.w;
		const glm::vec2 Middle = glm::vec2(0.5f + 0.5f * Ndc.x, 0.5f - 0.5f * Ndc.y) * ScreenSize;
		Rects.push_back(
			{FWidgetRect{Icon.Entity, glm::round(Middle - Pixels * 0.5f), glm::vec2(Pixels), Ndc.z}, &Icon});
	}
	std::stable_sort(Rects.begin(),
					 Rects.end(),
					 [](const FViewIconRect& A, const FViewIconRect& B) { return A.Rect.Depth > B.Rect.Depth; });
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
