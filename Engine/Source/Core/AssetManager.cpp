#include "Core/AssetManager.h"

#include "Core/Log.h"
#include "Core/PathUtf8.h"

#include <vector>

FAssetManager::FAssetManager(std::filesystem::path InProjectRoot)
	: ProjectRoot(std::move(InProjectRoot)), Prefabs(ProjectRoot, *this)
{
}

void FAssetManager::SetLoader(EAssetType Type, FAssetLoader Loader)
{
	GetTable(Type).Loader = std::move(Loader);
	GetTable(Type).Reader = {};
}

void FAssetManager::SetPartLoader(EAssetType Type, FAssetPartLoader Loader, FAssetPartLister Lister)
{
	GetTable(Type).PartLoader = std::move(Loader);
	GetTable(Type).PartLister = std::move(Lister);
	GetTable(Type).PartReader = {};
}

void FAssetManager::SetReader(EAssetType Type, FAssetReader Reader)
{
	SetLoader(Type,
			  [Reader](const std::filesystem::path& File)
			  {
				  const FAssetFinisher Finisher = Reader(File);
				  return Finisher ? Finisher() : InvalidAssetId;
			  });
	GetTable(Type).Reader = std::move(Reader);
}

void FAssetManager::SetPartReader(EAssetType Type, FAssetPartReader Reader, FAssetPartLister Lister)
{
	SetPartLoader(
		Type,
		[Reader](const std::filesystem::path& File, std::string_view Part)
		{
			const FAssetFinisher Finisher = Reader(File, Part);
			return Finisher ? Finisher() : InvalidAssetId;
		},
		std::move(Lister));
	GetTable(Type).PartReader = std::move(Reader);
}

void FAssetManager::SetNeedLister(EAssetType Type, FAssetNeedLister Lister)
{
	GetTable(Type).NeedLister = std::move(Lister);
}

std::function<std::vector<FAssetKey>()> FAssetManager::MakeNeedsTask(EAssetType Type, std::string_view Reference) const
{
	const std::optional<std::string> Normalized = NormalizeReference(Reference);
	const FAssetNeedLister& Lister = GetTable(Type).NeedLister;
	if (!Normalized || !Lister)
	{
		return {};
	}
	return [Lister, File = FindFile(*Normalized).first]() { return Lister(File); };
}

std::pair<std::filesystem::path, std::string_view> FAssetManager::FindFile(const std::string& Normalized) const
{
	const std::string_view Reference = Normalized;
	const size_t PartStart = Reference.find('#');
	return {ProjectRoot / PathFromUtf8(Reference.substr(0, PartStart)),
			PartStart != std::string_view::npos ? Reference.substr(PartStart + 1) : std::string_view()};
}

std::function<FAssetFinisher()> FAssetManager::MakeReadTask(EAssetType Type, std::string_view Reference) const
{
	const std::optional<std::string> Normalized = NormalizeReference(Reference);
	if (!Normalized || Find(Type, Reference) != InvalidAssetId)
	{
		return {};
	}
	const FTypeTable& Table = GetTable(Type);
	const auto [File, Part] = FindFile(*Normalized);
	if (Part.empty())
	{
		return Table.Reader ? [Reader = Table.Reader, WholeFile = File]() { return Reader(WholeFile); }
							: std::function<FAssetFinisher()>();
	}
	return Table.PartReader			   ? [Reader = Table.PartReader, PartFile = File, Name = std::string(Part)]()
	{ return Reader(PartFile, Name); } : std::function<FAssetFinisher()>();
}

uint32 FAssetManager::Finish(EAssetType Type, std::string_view Reference, const FAssetFinisher& Finisher)
{
	// Somebody may have loaded it meanwhile.
	if (const uint32 Known = Find(Type, Reference); Known != InvalidAssetId)
	{
		return Known;
	}
	std::optional<std::string> Normalized = NormalizeReference(Reference);
	const uint32 Id = Normalized && Finisher ? Finisher() : InvalidAssetId;
	if (Id != InvalidAssetId)
	{
		GetTable(Type).ReferencesById.emplace(Id, *Normalized);
		GetTable(Type).IdsByReference.emplace(std::move(*Normalized), Id);
	}
	return Id;
}

bool FAssetManager::HasLoader(EAssetType Type) const
{
	return static_cast<bool>(GetTable(Type).Loader);
}

std::vector<std::string> FAssetManager::ListParts(EAssetType Type, std::string_view Reference) const
{
	const FAssetPartLister& Lister = GetTable(Type).PartLister;
	const std::optional<std::string> Path = NormalizeReference(Reference.substr(0, Reference.find('#')));
	if (!Lister || !Path)
	{
		return {};
	}
	std::vector<std::string> Parts = Lister(ProjectRoot / PathFromUtf8(*Path));
	for (std::string& Part : Parts)
	{
		Part.insert(0, *Path + "#");
	}
	return Parts;
}

bool FAssetManager::Register(EAssetType Type, std::string Reference, uint32 Id)
{
	if (Reference.empty() || Id == InvalidAssetId)
	{
		return false;
	}
	FTypeTable& Table = GetTable(Type);
	const auto ExistingReference = Table.IdsByReference.find(Reference);
	if (ExistingReference != Table.IdsByReference.end())
	{
		return ExistingReference->second == Id;
	}
	if (Table.ReferencesById.contains(Id))
	{
		return false;
	}
	Table.ReferencesById.emplace(Id, Reference);
	Table.IdsByReference.emplace(std::move(Reference), Id);
	return true;
}

uint32 FAssetManager::Load(EAssetType Type, std::string_view Reference)
{
	FTypeTable& Table = GetTable(Type);
	if (const uint32 Known = Find(Type, Reference); Known != InvalidAssetId)
	{
		return Known;
	}

	const std::string ReferenceText(Reference);
	const std::optional<std::string> Normalized = NormalizeReference(Reference);
	if (!Normalized)
	{
		PP_LOG(Assets, Warning, "%s \"%s\" is not a path inside the project", LexToString(Type), ReferenceText.c_str());
		return InvalidAssetId;
	}
	const auto [File, Part] = FindFile(*Normalized);
	if (Part.empty() ? !Table.Loader : !Table.PartLoader)
	{
		PP_LOG(Assets,
			   Warning,
			   Part.empty() ? "No loader for %s assets, cannot load \"%s\""
							: "%s assets have no parts, cannot load \"%s\"",
			   LexToString(Type),
			   Normalized->c_str());
		return InvalidAssetId;
	}

	const uint32 Id = Part.empty() ? Table.Loader(File) : Table.PartLoader(File, Part);
	if (Id == InvalidAssetId)
	{
		PP_LOG(Assets, Warning, "Cannot load %s \"%s\"", LexToString(Type), Normalized->c_str());
		return InvalidAssetId;
	}
	Table.ReferencesById.emplace(Id, *Normalized);
	Table.IdsByReference.emplace(*Normalized, Id);
	return Id;
}

uint32 FAssetManager::Find(EAssetType Type, std::string_view Reference) const
{
	const FTypeTable& Table = GetTable(Type);
	const auto Exact = Table.IdsByReference.find(Reference);
	if (Exact != Table.IdsByReference.end())
	{
		return Exact->second;
	}
	const std::optional<std::string> Normalized = NormalizeReference(Reference);
	if (!Normalized)
	{
		return InvalidAssetId;
	}
	const auto Found = Table.IdsByReference.find(*Normalized);
	return Found != Table.IdsByReference.end() ? Found->second : InvalidAssetId;
}

uint32 FAssetManager::GetNumAssets(EAssetType Type) const
{
	return static_cast<uint32>(GetTable(Type).IdsByReference.size());
}

std::optional<std::string> FAssetManager::NormalizeReference(std::string_view Reference)
{
	std::string_view Part;
	if (const size_t PartStart = Reference.find('#'); PartStart != std::string_view::npos)
	{
		Part = Reference.substr(PartStart + 1);
		Reference = Reference.substr(0, PartStart);
		if (Part.empty() || Part.find('\0') != std::string_view::npos)
		{
			return std::nullopt;
		}
	}
	// Colons cover drive letters ("C:"), Windows alternate data streams and URLs; a leading slash is an absolute
	// path. Neither can be a path inside the project.
	if (Reference.empty() || Reference.find(':') != std::string_view::npos ||
		Reference.find('\0') != std::string_view::npos || Reference.front() == '/' || Reference.front() == '\\')
	{
		return std::nullopt;
	}

	std::vector<std::string_view> Segments;
	size_t Start = 0;
	while (Start <= Reference.size())
	{
		size_t End = Reference.find_first_of("/\\", Start);
		if (End == std::string_view::npos)
		{
			End = Reference.size();
		}
		const std::string_view Segment = Reference.substr(Start, End - Start);
		if (Segment == "..")
		{
			if (Segments.empty())
			{
				return std::nullopt;
			}
			Segments.pop_back();
		}
		else if (!Segment.empty() && Segment != ".")
		{
			Segments.push_back(Segment);
		}
		Start = End + 1;
	}
	if (Segments.empty())
	{
		return std::nullopt;
	}

	std::string Normalized;
	for (const std::string_view Segment : Segments)
	{
		if (!Normalized.empty())
		{
			Normalized += '/';
		}
		Normalized += Segment;
	}
	if (!Part.empty())
	{
		Normalized += '#';
		Normalized += Part;
	}
	return Normalized;
}

std::string FAssetManager::GetAssetPath(EAssetType Type, uint32 Id) const
{
	const FTypeTable& Table = GetTable(Type);
	const auto Found = Table.ReferencesById.find(Id);
	return Found != Table.ReferencesById.end() ? Found->second : std::string();
}
