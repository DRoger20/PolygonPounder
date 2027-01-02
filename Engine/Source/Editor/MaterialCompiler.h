#pragma once

#include "Core/Json.h"
#include "Core/Material.h"
#include "Editor/MaterialGraph.h"
#include "Editor/MaterialShader.h"

#include <array>
#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * Makes of a project's material graphs what the renderer draws with, by running the compiler for shaders that the
 * engine itself was built with. What comes out is kept in the project (GetCompiledMaterialPath), where exported games
 * have it from, and only made again when the code of a material changes: other numbers and textures take no compiling.
 *
 * All of it can be called from any thread.
 */
class FMaterialCompiler
{
public:
	/**
	 * Program is glslangValidator. Without it (an empty text), only what was compiled before can be used. Files are
	 * written below the project's Intermediate folder.
	 */
	FMaterialCompiler(std::filesystem::path InProjectRoot, std::string InProgram);

	FMaterialCompiler(const FMaterialCompiler&) = delete;
	FMaterialCompiler& operator=(const FMaterialCompiler&) = delete;

	bool CanCompile() const { return !Program.empty(); }

	/** Compiles a graph that is in no file yet, such as one that is being edited; null, with the reasons, if it cannot.
	 */
	std::shared_ptr<const FCompiledMaterial> Compile(const FMaterialGraph& Graph,
													 std::vector<FMaterialProblem>& OutProblems);

	/**
	 * The same for the document of a file of the project, from what was made of it before if that still fits. This is
	 * an FMaterialShaderSource. What is left out of the graph is logged.
	 */
	std::shared_ptr<const FCompiledMaterial>
	Load(std::string_view Reference, const FJson& Document, std::string& OutError);

	/**
	 * Compiles all material files of the project that are not, as before an export. Returns what went wrong, a text for
	 * each file.
	 */
	std::vector<std::string> CompileAll();

private:
	using FShaders = std::array<std::vector<uint32>, NumMaterialShaders>;

	/** The shaders for a source, as they were compiled in this run already or by running the compiler. */
	std::shared_ptr<const FShaders> GetShaders(const FMaterialSource& Source, std::string& OutError);
	std::shared_ptr<const FShaders> RunCompiler(const FMaterialSource& Source, std::string& OutError);

	std::filesystem::path ProjectRoot;
	std::string Program;
	/** Tells the temporary files of this compiler from those of others that work on the same project. */
	std::string FilePrefix;
	std::atomic<uint32> NumRuns = 0;
	std::mutex Mutex;
	/** By FCompiledMaterial::SourceId. */
	std::map<uint64, std::shared_ptr<const FShaders>> Known;
};

/** All problems in one text, for where there is room for no more. */
std::string JoinMaterialProblems(const std::vector<FMaterialProblem>& Problems);
