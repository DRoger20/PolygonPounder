#include "Core/LevelStreaming.h"

#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/LevelLoader.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/Scene.h"
#include "Core/SceneSerializer.h"

#include <glm/glm.hpp>

#include <optional>
#include <utility>

namespace
{
/** A piece goes a little farther away than it comes, or one at the edge would come and go all the time. */
constexpr float UnloadDistanceFactor = 1.2f;

bool IsSameScene(const std::string& A, const std::string& B)
{
	return FAssetManager::NormalizeReference(A) == FAssetManager::NormalizeReference(B);
}
} // namespace

FLevelStreamingSystem::FLevelStreamingSystem(const FTypeRegistry& InTypes,
											 FAssetManager& InAssets,
											 FLevelLoader& InLoader)
	: Types(InTypes), Assets(InAssets), Loader(InLoader)
{
}

void FLevelStreamingSystem::OnBeginFrame(FScene& Scene)
{
	FRegistry& Registry = Scene.GetRegistry();
	Registry.ForEach<FProgressBarComponent>(
		[this](FEntity, FProgressBarComponent& Bar)
		{
			if (Bar.bShowsLoading)
			{
				Bar.Percent = Loader.GetOpeningProgress();
			}
		});

	// Those whose component has gone, with or without its entity.
	for (auto Piece = Pieces.begin(); Piece != Pieces.end();)
	{
		if (!Registry.HasComponent<FLevelStreamingComponent>(Piece->first))
		{
			RemovePiece(Scene, Piece->first, Piece->second);
			Piece = Pieces.erase(Piece);
		}
		else
		{
			++Piece;
		}
	}

	const std::optional<FCameraView> View = Scene.GetCameraView();
	bool bAdded = true;
	// More than once in the first frame only, for pieces that have others in them.
	while (bAdded)
	{
		bAdded = false;
		struct FWish
		{
			FEntity Entity;
			std::string Scene;
			bool bFromStart = false;
			bool bWanted = false;
		};
		std::vector<FWish> Wishes;
		Registry.ForEach<FLevelStreamingComponent>(
			[&](FEntity Entity, const FLevelStreamingComponent& Streaming)
			{
				const float Reach = Streaming.LoadDistance * (Streaming.bLoaded ? UnloadDistanceFactor : 1.0f);
				const bool bNear = View && glm::distance(glm::vec3(View->CameraToWorld[3]),
														 glm::vec3(Scene.GetWorldMatrix(Entity)[3])) < Reach;
				Wishes.push_back(
					{Entity, Streaming.Scene, Streaming.bShouldBeLoaded, bNear || Streaming.bShouldBeLoaded});
			});
		for (const FWish& Wish : Wishes)
		{
			FPiece& Piece = Pieces[Wish.Entity];
			if (Piece.Scene != Wish.Scene)
			{
				RemovePiece(Scene, Wish.Entity, Piece);
				Piece = FPiece{Wish.Scene, {}, false, false};
			}
			if (Piece.bLoaded && !Wish.bWanted)
			{
				RemovePiece(Scene, Wish.Entity, Piece);
				// What was below it may have been others of them.
				break;
			}
			if (Piece.bLoaded || Piece.bFailed || !Wish.bWanted || Wish.Scene.empty())
			{
				continue;
			}
			if (!Loader.Preload(Wish.Scene, "Assets"))
			{
				Piece.bFailed = true;
				continue;
			}
			if (bFirstFrame && Wish.bFromStart)
			{
				Loader.Finish(Wish.Scene);
			}
			if (Loader.IsPreloaded(Wish.Scene))
			{
				Piece.bLoaded = AddPiece(Scene, Wish.Entity, Piece);
				Piece.bFailed = !Piece.bLoaded;
				Registry.GetComponent<FLevelStreamingComponent>(Wish.Entity).bLoaded = Piece.bLoaded;
				bAdded = bFirstFrame;
				break;
			}
		}
	}
	bFirstFrame = false;
}

bool FLevelStreamingSystem::AddPiece(FScene& Scene, FEntity Entity, FPiece& Piece)
{
	const std::optional<FJson> Document = Loader.TakeDocument(Piece.Scene);
	for (FEntity Above = Scene.GetParent(Entity); !Above.IsNull(); Above = Scene.GetParent(Above))
	{
		const FLevelStreamingComponent* const Outer =
			Scene.GetRegistry().FindComponent<FLevelStreamingComponent>(Above);
		if (Outer != nullptr && IsSameScene(Outer->Scene, Piece.Scene))
		{
			PP_LOG(Assets, Error, "The scene '%s' cannot be streamed into itself", Piece.Scene.c_str());
			return false;
		}
	}
	const FSceneSerializer Serializer(Types, &Assets);
	FSceneLoadResult Result =
		Document ? Serializer.Load(Scene, *Document, Entity)
				 : Serializer.LoadFromFile(Scene, Assets.GetProjectRoot() / PathFromUtf8(Piece.Scene), Entity);
	for (const std::string& Warning : Result.Warnings)
	{
		PP_LOG(Assets, Warning, "%s: %s", Piece.Scene.c_str(), Warning.c_str());
	}
	if (!Result.bSuccess)
	{
		PP_LOG(Assets, Error, "Cannot load the scene %s: %s", Piece.Scene.c_str(), Result.Error.c_str());
		return false;
	}
	Piece.Roots = std::move(Result.Roots);
	return true;
}

void FLevelStreamingSystem::RemovePiece(FScene& Scene, FEntity Entity, FPiece& Piece)
{
	for (const FEntity Root : Piece.Roots)
	{
		// What the game has moved elsewhere is its own.
		if (Scene.GetRegistry().IsValid(Root) && Scene.GetParent(Root) == Entity)
		{
			Scene.DestroyEntity(Root);
		}
	}
	Piece.Roots.clear();
	Piece.bLoaded = false;
	if (FLevelStreamingComponent* const Streaming = Scene.GetRegistry().FindComponent<FLevelStreamingComponent>(Entity))
	{
		Streaming->bLoaded = false;
	}
}
