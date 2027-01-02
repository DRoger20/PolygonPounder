#pragma once

#include "Core/ImageData.h"
#include "Core/Material.h"
#include "Core/Reflection.h"
#include "Graphics/RenderDevice.h"

#include <nvrhi/nvrhi.h>

#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

/**
 * Small pictures of a project's files, for the Content Browser: images, models and prefabs as they look in the light of
 * a sun, and materials on a ball.
 *
 * A file's picture is made after it is first asked for, kept, and made again once the file has been written again.
 * (That of a prefab does not follow the models and textures that the prefab names, nor that of a material its parent.)
 * Files are read on threads of their own, so that large ones do not hold up the editor. Models and prefabs are then
 * drawn by a renderer that is made for one picture and goes with all that it was given, so that looking at a folder
 * does not fill the GPU's memory with what is in it.
 */
class FThumbnails
{
public:
	/**
	 * Pictures have the colours that a user interface drawn to a target of TargetFormat shows them right with.
	 * Materials is what RegisterRendererAssets takes, and may be called on any thread.
	 */
	FThumbnails(FRenderDevice& InDevice,
				const FTypeRegistry& InTypes,
				std::filesystem::path InProjectRoot,
				nvrhi::Format TargetFormat,
				FMaterialShaderSource InMaterials = {});
	/** Waits for the files that are being read. */
	~FThumbnails();

	FThumbnails(const FThumbnails&) = delete;
	FThumbnails& operator=(const FThumbnails&) = delete;

	/** The width and height of all pictures, in pixels. What is not square is in the middle, with nothing beside it. */
	static constexpr uint32 Size = 128;
	/** The most files that are read at a time. */
	static constexpr size_t MaxReads = 4;

	/**
	 * Whether files of this name are of a kind that has pictures: images (PNG, JPEG, BMP, TGA), models, prefabs and
	 * materials.
	 */
	static bool HasPicture(std::string_view FileName);
	/** Whether files of this name are images. */
	static bool IsImage(std::string_view FileName);

	/**
	 * The picture of a file of the project (a relative path) that was last written at Time; the one of before while
	 * there is none of that yet, and nullptr without any, also when none can be made. Whoever shows it asks in every
	 * frame: files that nobody asked for since the last Update are not read.
	 */
	nvrhi::ITexture* Get(const std::string& Path, std::filesystem::file_time_type Time);

	/**
	 * Begins to read files that were asked for since the last call, the first ones first, and makes pictures of those
	 * that were read. Call it before the frame's Gets. It draws one model or prefab at most, which takes some
	 * milliseconds, and none without bMayDraw.
	 */
	void Update(bool bMayDraw);

	/**
	 * Whether the calling thread is making a picture just now. What it logs then is about files that nobody uses yet,
	 * and is said again when somebody does.
	 */
	static bool IsWorking();

private:
	/** A file as it was at some time. */
	struct FFileState
	{
		std::string Path;
		std::filesystem::file_time_type Time;
	};
	struct FPicture
	{
		std::filesystem::file_time_type Time;
		/** None if none could be made. */
		nvrhi::TextureHandle Texture;
	};

	/** What was read of a file for its picture. */
	struct FContent;
	class FContentResolver;
	struct FRead
	{
		FFileState File;
		std::future<std::unique_ptr<FContent>> Content;
	};

	/** On a thread of its own. */
	static std::unique_ptr<FContent> Read(const FTypeRegistry& Types,
										  const std::filesystem::path& ProjectRoot,
										  const FMaterialShaderSource& Materials,
										  const std::string& Path);
	nvrhi::TextureHandle Upload(const FImageData& Image);
	/** Draws what a model or prefab adds to a scene; nullptr if there is nothing to be seen. */
	nvrhi::TextureHandle Draw(FContent& Content);

	FRenderDevice& Device;
	const FTypeRegistry& Types;
	std::filesystem::path ProjectRoot;
	nvrhi::Format Format;
	FMaterialShaderSource Materials;
	nvrhi::CommandListHandle CommandList;
	std::unordered_map<std::string, FPicture> Pictures;
	/** What was asked for since the last Update and is not there. */
	std::vector<FFileState> Wanted;
	/** Those that are being read, or were and wait for their picture. */
	std::vector<FRead> Reads;
};
