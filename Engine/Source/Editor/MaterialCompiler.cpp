#include "Editor/MaterialCompiler.h"

#include "Core/ByteStream.h"
#include "Core/GameExport.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Platform/Process.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <random>
#include <system_error>
#include <utility>

namespace
{
constexpr uint32 SpirvMagic = 0x07230203u;
/** So many materials that somebody works on at once. */
constexpr size_t MaxKnown = 128;

/** What the compiler said about its errors, without what is the same for all of them. */
std::string FindErrors(const std::string& Output)
{
	std::string Errors;
	for (size_t Begin = 0; Begin < Output.size();)
	{
		const size_t End = std::min(Output.find('\n', Begin), Output.size());
		std::string Line = Output.substr(Begin, End - Begin);
		Begin = End + 1;
		while (!Line.empty() && Line.back() == '\r')
		{
			Line.pop_back();
		}
		if (Line.starts_with("ERROR:") && Line.find("compilation terminated") == std::string::npos &&
			Line.find("compilation errors") == std::string::npos)
		{
			Errors += (Errors.empty() ? "" : "; ") + Line.substr(7);
		}
	}
	return Errors.empty() ? Output : Errors;
}

std::optional<std::vector<uint32>> ReadShader(const std::filesystem::path& File)
{
	const std::optional<std::vector<uint8>> Bytes = ReadFileBytes(File);
	if (!Bytes || Bytes->size() < sizeof(uint32) || Bytes->size() % sizeof(uint32) != 0)
	{
		return std::nullopt;
	}
	std::vector<uint32> Words(Bytes->size() / sizeof(uint32));
	std::memcpy(Words.data(), Bytes->data(), Bytes->size());
	return Words[0] == SpirvMagic ? std::optional(std::move(Words)) : std::nullopt;
}

/** Files that are gone when it is. */
class FTemporaryFiles
{
public:
	FTemporaryFiles() = default;
	~FTemporaryFiles()
	{
		for (const std::filesystem::path& File : Files)
		{
			std::error_code Error;
			std::filesystem::remove(File, Error);
		}
	}

	FTemporaryFiles(const FTemporaryFiles&) = delete;
	FTemporaryFiles& operator=(const FTemporaryFiles&) = delete;

	void Add(const std::filesystem::path& File) { Files.push_back(File); }

private:
	std::vector<std::filesystem::path> Files;
};
} // namespace

std::string JoinMaterialProblems(const std::vector<FMaterialProblem>& Problems)
{
	std::string Text;
	for (const FMaterialProblem& Problem : Problems)
	{
		Text += (Text.empty() ? "" : "; ") + Problem.Message;
	}
	return Text;
}

FMaterialCompiler::FMaterialCompiler(std::filesystem::path InProjectRoot, std::string InProgram)
	: ProjectRoot(std::move(InProjectRoot)), Program(std::move(InProgram)),
	  FilePrefix(std::to_string(std::random_device()()))
{
}

std::shared_ptr<const FCompiledMaterial> FMaterialCompiler::Compile(const FMaterialGraph& Graph,
																	std::vector<FMaterialProblem>& OutProblems)
{
	std::optional<FMaterialSource> Source = MakeMaterialSource(Graph, OutProblems);
	if (!Source)
	{
		return nullptr;
	}
	std::string Error;
	const std::shared_ptr<const FShaders> Shaders = GetShaders(*Source, Error);
	if (Shaders == nullptr)
	{
		OutProblems.push_back({0, Error});
		return nullptr;
	}
	Source->Material.Shaders = *Shaders;
	return std::make_shared<const FCompiledMaterial>(std::move(Source->Material));
}

std::shared_ptr<const FCompiledMaterial>
FMaterialCompiler::Load(std::string_view Reference, const FJson& Document, std::string& OutError)
{
	std::vector<std::string> Warnings;
	const std::optional<FMaterialGraph> Graph = ReadMaterialGraph(Document, Warnings, OutError);
	for (const std::string& Warning : Warnings)
	{
		PP_LOG(Materials, Warning, "%s: %s", std::string(Reference).c_str(), Warning.c_str());
	}
	if (!Graph)
	{
		return nullptr;
	}
	std::vector<FMaterialProblem> Problems;
	std::optional<FMaterialSource> Source = MakeMaterialSource(*Graph, Problems);
	if (!Source)
	{
		OutError = JoinMaterialProblems(Problems);
		return nullptr;
	}

	FCompiledMaterial& Material = Source->Material;
	const std::filesystem::path File = GetCompiledMaterialPath(ProjectRoot, Reference);
	const std::optional<std::vector<uint8>> OldBytes = ReadFileBytes(File);
	std::string ReadError;
	std::optional<FCompiledMaterial> Old = OldBytes ? ReadCompiledMaterial(*OldBytes, ReadError) : std::nullopt;
	if (Old && Old->InterfaceId == Material.InterfaceId && Old->SourceId == Material.SourceId)
	{
		Material.Shaders = std::move(Old->Shaders);
	}
	else
	{
		const std::shared_ptr<const FShaders> Shaders = GetShaders(*Source, OutError);
		if (Shaders == nullptr)
		{
			return nullptr;
		}
		Material.Shaders = *Shaders;
	}
	const std::vector<uint8> Bytes = WriteCompiledMaterial(Material);
	if ((!OldBytes || Bytes != *OldBytes) && !ReplaceFile(File, Bytes))
	{
		PP_LOG(Materials, Warning, "Cannot write %s, so it is compiled another time", PathToUtf8(File).c_str());
	}
	return std::make_shared<const FCompiledMaterial>(std::move(Material));
}

std::vector<std::string> FMaterialCompiler::CompileAll()
{
	std::vector<std::string> Errors;
	std::error_code Error;
	for (auto It = std::filesystem::recursive_directory_iterator(ProjectRoot, Error);
		 !Error && It != std::filesystem::recursive_directory_iterator();
		 It.increment(Error))
	{
		const std::string Name = PathToUtf8(It->path().filename());
		std::error_code TypeError;
		if (std::filesystem::is_directory(It->path(), TypeError))
		{
			// Exported games have copies.
			if (Name.starts_with('.') || Name == IntermediateFolderName ||
				std::filesystem::exists(It->path() / GameExportManifestName, TypeError))
			{
				It.disable_recursion_pending();
			}
			continue;
		}
		if (!IsMaterialFileName(Name))
		{
			continue;
		}
		const std::string Reference = PathToUtf8(It->path().lexically_relative(ProjectRoot));
		std::string Problem;
		const std::optional<FJson> Document = LoadJsonFile(It->path(), &Problem);
		const bool bUsable = Document && CheckMaterialDocument(*Document, Problem) &&
							 (IsMaterialChild(*Document) || Load(Reference, *Document, Problem) != nullptr);
		if (!bUsable)
		{
			Errors.push_back("The material " + Reference + " cannot be used: " + Problem);
		}
	}
	return Errors;
}

std::shared_ptr<const FMaterialCompiler::FShaders> FMaterialCompiler::GetShaders(const FMaterialSource& Source,
																				 std::string& OutError)
{
	const uint64 Id = Source.Material.SourceId;
	{
		const std::lock_guard<std::mutex> Lock(Mutex);
		const auto Found = Known.find(Id);
		if (Found != Known.end())
		{
			return Found->second;
		}
	}
	std::shared_ptr<const FShaders> Shaders = RunCompiler(Source, OutError);
	if (Shaders != nullptr)
	{
		const std::lock_guard<std::mutex> Lock(Mutex);
		if (Known.size() >= MaxKnown)
		{
			Known.clear();
		}
		Known[Id] = Shaders;
	}
	return Shaders;
}

std::shared_ptr<const FMaterialCompiler::FShaders> FMaterialCompiler::RunCompiler(const FMaterialSource& Source,
																				  std::string& OutError)
{
	if (!CanCompile())
	{
		OutError = "it is not compiled, and there is no compiler for shaders (glslangValidator)";
		return nullptr;
	}
	const std::filesystem::path Folder = ProjectRoot / CompiledMaterialsFolder / "Work";
	std::error_code Error;
	std::filesystem::create_directories(Folder, Error);
	const std::string Prefix = FilePrefix + "-" + std::to_string(NumRuns++) + "-";

	FTemporaryFiles Files;
	std::array<std::filesystem::path, NumMaterialShaders> Results;
	std::array<std::unique_ptr<FProcess>, NumMaterialShaders> Processes;
	for (size_t Index = 0; Index < NumMaterialShaders; ++Index)
	{
		if (Source.Shaders[Index].empty())
		{
			continue;
		}
		const std::filesystem::path Code = Folder / (Prefix + std::to_string(Index) + ".frag");
		Results[Index] = Folder / (Prefix + std::to_string(Index) + ".spv");
		Files.Add(Code);
		Files.Add(Results[Index]);
		std::ofstream Stream(Code, std::ios::binary);
		Stream << Source.Shaders[Index];
		Stream.close();
		if (!Stream)
		{
			OutError = "cannot write " + PathToUtf8(Code);
			return nullptr;
		}
		// The names alone: the compiler may not know what to do with other letters in the path.
		FProcessDesc Desc;
		Desc.Program = Program;
		Desc.WorkingDirectory = Folder;
		Desc.Arguments = {"-V",
						  "--target-env",
						  "vulkan1.2",
						  "-o",
						  PathToUtf8(Results[Index].filename()),
						  PathToUtf8(Code.filename())};
		std::string StartError;
		Processes[Index] = FProcess::Start(Desc, &StartError);
		if (Processes[Index] == nullptr)
		{
			OutError = "the compiler for shaders does not start: " + StartError;
			return nullptr;
		}
	}

	auto Shaders = std::make_shared<FShaders>();
	for (size_t Index = 0; Index < NumMaterialShaders; ++Index)
	{
		if (Processes[Index] == nullptr)
		{
			continue;
		}
		const int32 ExitCode = Processes[Index]->Wait();
		std::optional<std::vector<uint32>> Shader = ExitCode == 0 ? ReadShader(Results[Index]) : std::nullopt;
		if (!Shader)
		{
			OutError = "the compiler for shaders refuses it: " + FindErrors(Processes[Index]->ReadOutput());
			return nullptr;
		}
		(*Shaders)[Index] = std::move(*Shader);
	}
	return Shaders;
}
