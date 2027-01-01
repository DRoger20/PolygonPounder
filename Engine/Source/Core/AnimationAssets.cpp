#include "Core/AnimationAssets.h"

#include "Core/AnimationEvents.h"
#include "Core/AnimationImport.h"
#include "Core/FileCache.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"

#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
/** The files that skeletons and animations come from: a model's prefab asks for both. */
using FAnimationFileCache = TFileCache<FAnimationData>;

/** The bones and animations in a file, or nothing, with the reason logged. */
std::optional<FAnimationData> ReadData(const std::filesystem::path& File)
{
	std::ifstream Stream(File, std::ios::binary);
	if (!Stream)
	{
		return std::nullopt;
	}
	const std::vector<uint8> Bytes{std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>()};
	if (Stream.bad())
	{
		return std::nullopt;
	}
	FAnimationImportResult Import = ImportAnimationsFromMemory(Bytes.data(), Bytes.size(), PathToUtf8(File.filename()));
	for (const std::string& Warning : Import.Warnings)
	{
		PP_LOG(Assets, Warning, "%s", Warning.c_str());
	}
	if (!Import.Data)
	{
		PP_LOG(Assets, Warning, "%s", Import.Error.c_str());
	}
	return std::move(Import.Data);
}

/** The names of a file's animations, for messages: "'Idle', 'Walk'". */
std::string ListNames(const FAnimationData& Data)
{
	std::string Names;
	for (const FAnimationClip& Clip : Data.Animations)
	{
		Names += (Names.empty() ? "'" : ", '") + Clip.Name + "'";
	}
	return Names;
}

FAssetFinisher ReadSkeleton(FAnimationLibrary& Library, FAnimationFileCache& Files, const std::filesystem::path& File)
{
	std::shared_ptr<const FAnimationData> Data = Files.Find(File);
	return Data ? [&Library, Data]() { return Library.AddSkeleton(Data->Skeleton); } : FAssetFinisher();
}

/** An animation of a file with the events that it has. Keeps what else is in the file while the animation waits. */
FAssetFinisher ReadWithEvents(FAnimationLibrary& Library,
							  const std::filesystem::path& File,
							  FAnimationClip Clip,
							  std::shared_ptr<const FAnimationData> Data)
{
	FAnimationEvents Events = LoadAnimationEvents(File).value_or(FAnimationEvents());
	if (const auto Found = Events.find(Clip.Name); Found != Events.end())
	{
		Clip.Events = std::move(Found->second);
	}
	return [&Library, Clip = std::move(Clip), Data = std::move(Data)]() { return Library.AddAnimation(Clip); };
}

/** Reads the animation with a name, or the first one when Name is empty. */
FAssetFinisher ReadAnimation(FAnimationLibrary& Library,
							 FAnimationFileCache& Files,
							 const std::filesystem::path& File,
							 std::string_view Name)
{
	std::shared_ptr<const FAnimationData> Data = Files.Find(File);
	if (Data == nullptr)
	{
		return {};
	}
	const std::string FileName = PathToUtf8(File.filename());
	if (Data->Animations.empty())
	{
		PP_LOG(Assets, Warning, "'%s' has no animations", FileName.c_str());
		return {};
	}
	if (!Name.empty())
	{
		const FAnimationClip* Found = Data->FindAnimation(Name);
		if (Found == nullptr)
		{
			PP_LOG(Assets,
				   Warning,
				   "'%s' has no animation '%s'; its animations are %s",
				   FileName.c_str(),
				   std::string(Name).c_str(),
				   ListNames(*Data).c_str());
			return {};
		}
		return ReadWithEvents(Library, File, *Found, std::move(Data));
	}
	if (Data->Animations.size() > 1)
	{
		PP_LOG(Assets,
			   Log,
			   "'%s' has the animations %s: this is the first, and the others are found as \"%s#<name>\"",
			   FileName.c_str(),
			   ListNames(*Data).c_str(),
			   FileName.c_str());
	}
	const FAnimationClip& First = Data->Animations.front();
	return ReadWithEvents(Library, File, First, std::move(Data));
}
} // namespace

void RegisterAnimationAssets(FAssetManager& Assets, FAnimationLibrary& Library)
{
	// One for both, so instantiating a model reads its bones and animations once.
	const auto Files = std::make_shared<FAnimationFileCache>(&ReadData);
	Assets.SetReader(EAssetType::Skeleton,
					 [&Library, Files](const std::filesystem::path& File)
					 { return ReadSkeleton(Library, *Files, File); });
	Assets.SetReader(EAssetType::Animation,
					 [&Library, Files](const std::filesystem::path& File)
					 { return ReadAnimation(Library, *Files, File, std::string_view()); });
	Assets.SetPartReader(
		EAssetType::Animation,
		[&Library, Files](const std::filesystem::path& File, std::string_view Part)
		{ return ReadAnimation(Library, *Files, File, Part); },
		[Files](const std::filesystem::path& File)
		{
			std::vector<std::string> Names;
			if (const std::shared_ptr<const FAnimationData> Data = Files->Find(File))
			{
				for (const FAnimationClip& Clip : Data->Animations)
				{
					Names.push_back(Clip.Name);
				}
			}
			return Names;
		});
}

bool SaveAnimationEventsOf(const FAssetManager& Assets,
						   FAnimationLibrary& Library,
						   FAnimationId Id,
						   const std::vector<FAnimationEvent>& Events,
						   std::string& OutError)
{
	const FAnimationClip* const Clip = Library.FindAnimation(Id);
	const std::string Reference = Assets.GetAssetPath(EAssetType::Animation, Id);
	if (Clip == nullptr || Reference.empty())
	{
		OutError = "The animation is from no file of the project";
		return false;
	}
	const std::string Name = Clip->Name;
	const std::string FileReference = Reference.substr(0, Reference.find('#'));
	const std::filesystem::path File = Assets.GetProjectRoot() / PathFromUtf8(FileReference);
	std::optional<FAnimationEvents> All = LoadAnimationEvents(File);
	if (!All)
	{
		// Written by hand, and with a mistake in it, which is no reason to lose the rest.
		OutError = PathToUtf8(GetAnimationEventsFile(File).filename()) + " cannot be read: the log says why";
		return false;
	}
	(*All)[Name] = Events;
	if (!SaveAnimationEvents(File, *All, OutError))
	{
		return false;
	}
	// It may be loaded by its name and as the first one of its file.
	for (const std::string& Each : {FileReference, FileReference + "#" + Name})
	{
		const FAnimationId Loaded = Assets.Find(EAssetType::Animation, Each);
		if (const FAnimationClip* Found = Library.FindAnimation(Loaded); Found != nullptr && Found->Name == Name)
		{
			Library.SetEvents(Loaded, Events);
		}
	}
	return true;
}
