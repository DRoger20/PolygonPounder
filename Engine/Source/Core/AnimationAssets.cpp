#include "Core/AnimationAssets.h"

#include "Core/AnimationEvents.h"
#include "Core/AnimationImport.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"

#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
/** The file read last, kept for the next skeleton or animation from it: a model's prefab asks for both. */
struct FLastFile
{
	std::filesystem::path File;
	std::filesystem::file_time_type Time;
	std::optional<FAnimationData> Data;
};

/** The bones and animations in a file, read unless it is the last one and has not changed; nullptr, with the reason
 * logged, if it cannot be read. */
const FAnimationData* LoadData(FLastFile& Last, const std::filesystem::path& File)
{
	std::error_code Error;
	const std::filesystem::file_time_type Time = std::filesystem::last_write_time(File, Error);
	if (!Last.Data || Last.File != File || Last.Time != Time)
	{
		Last.Data.reset();
		std::ifstream Stream(File, std::ios::binary);
		if (!Stream)
		{
			return nullptr;
		}
		const std::vector<uint8> Bytes{std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>()};
		if (Stream.bad())
		{
			return nullptr;
		}
		FAnimationImportResult Import =
			ImportAnimationsFromMemory(Bytes.data(), Bytes.size(), PathToUtf8(File.filename()));
		for (const std::string& Warning : Import.Warnings)
		{
			PP_LOG(Assets, Warning, "%s", Warning.c_str());
		}
		if (!Import.Data)
		{
			PP_LOG(Assets, Warning, "%s", Import.Error.c_str());
			return nullptr;
		}
		Last.File = File;
		Last.Time = Time;
		Last.Data = std::move(Import.Data);
	}
	return &*Last.Data;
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

uint32 LoadSkeleton(FAnimationLibrary& Library, FLastFile& Last, const std::filesystem::path& File)
{
	const FAnimationData* Data = LoadData(Last, File);
	if (Data == nullptr)
	{
		return InvalidAssetId;
	}
	return Library.AddSkeleton(Data->Skeleton);
}

/** Adds an animation of a file with the events that it has. */
uint32 AddWithEvents(FAnimationLibrary& Library, const std::filesystem::path& File, FAnimationClip Clip)
{
	FAnimationEvents Events = LoadAnimationEvents(File).value_or(FAnimationEvents());
	if (const auto Found = Events.find(Clip.Name); Found != Events.end())
	{
		Clip.Events = std::move(Found->second);
	}
	return Library.AddAnimation(std::move(Clip));
}

/** Loads the animation with a name, or the first one when Name is empty. */
uint32
LoadAnimation(FAnimationLibrary& Library, FLastFile& Last, const std::filesystem::path& File, std::string_view Name)
{
	const FAnimationData* Data = LoadData(Last, File);
	if (Data == nullptr)
	{
		return InvalidAssetId;
	}
	const std::string FileName = PathToUtf8(File.filename());
	if (Data->Animations.empty())
	{
		PP_LOG(Assets, Warning, "'%s' has no animations", FileName.c_str());
		return InvalidAssetId;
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
			return InvalidAssetId;
		}
		return AddWithEvents(Library, File, *Found);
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
	return AddWithEvents(Library, File, Data->Animations.front());
}
} // namespace

void RegisterAnimationAssets(FAssetManager& Assets, FAnimationLibrary& Library)
{
	// One last file for both, so instantiating a model reads its bones and animations once.
	const auto Last = std::make_shared<FLastFile>();
	Assets.SetLoader(EAssetType::Skeleton,
					 [&Library, Last](const std::filesystem::path& File)
					 { return LoadSkeleton(Library, *Last, File); });
	Assets.SetLoader(EAssetType::Animation,
					 [&Library, Last](const std::filesystem::path& File)
					 { return LoadAnimation(Library, *Last, File, std::string_view()); });
	Assets.SetPartLoader(
		EAssetType::Animation,
		[&Library, Last](const std::filesystem::path& File, std::string_view Part)
		{ return LoadAnimation(Library, *Last, File, Part); },
		[Last](const std::filesystem::path& File)
		{
			std::vector<std::string> Names;
			if (const FAnimationData* Data = LoadData(*Last, File))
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
