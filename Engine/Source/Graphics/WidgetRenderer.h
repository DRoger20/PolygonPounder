#pragma once

#include "Core/Components.h"
#include "Core/Font.h"
#include "Core/Scene.h"
#include "Core/WidgetLayout.h"
#include "Graphics/RenderDevice.h"

#include <nvrhi/nvrhi.h>

#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

/** Widgets to draw a frame around, whatever they show, and icons to draw in its colour: the editor's selection. */
struct FWidgetFrames
{
	std::span<const FEntity> Entities;
	/** Authored for display. */
	glm::vec4 Color{1.0f};
	/** Thickness in pixels, from the widget's edge inwards. */
	int32 Width = 2;
};

/** What the user interface is drawn over. */
struct FWidgetTarget
{
	nvrhi::ITexture& Color;
	/** Of the scene in Color, as large as it: what hides widgets in the world. Null where there is none. */
	nvrhi::ITexture* Depth = nullptr;
	/** What Color shows; null is what the scene's camera sees. */
	const FCameraView* View = nullptr;
	/** Drawn below the widgets; they need a View. */
	std::span<const FViewIcon> Icons{};
	/** The scene's own widgets are drawn too. */
	bool bDrawWidgets = true;
};

/**
 * Draws a scene's user interface over an image: its widgets (LayoutWidgets) with their Images, ProgressBars and
 * TextBlocks. FRenderer owns one, and draws it last. Colours are authored for display and images shown as their files
 * look, whatever the target's format; tone mapping does not touch them.
 */
class FWidgetRenderer
{
public:
	/**
	 * WhiteTexture stands in where an Image or a ProgressBar has no texture. Returns nullptr (after logging) if the
	 * pipeline resources cannot be created.
	 */
	static std::unique_ptr<FWidgetRenderer> Create(FRenderDevice& Device, nvrhi::TextureHandle WhiteTexture);

	~FWidgetRenderer();
	FWidgetRenderer(const FWidgetRenderer&) = delete;
	FWidgetRenderer& operator=(const FWidgetRenderer&) = delete;

	/** Reads a font file's bytes for text, or returns InvalidFontId after logging why it cannot. */
	FFontId LoadFont(std::vector<uint8> Data, std::string Name);
	bool IsValidFont(FFontId Id) const { return Id < Fonts.size(); }

	/**
	 * Records the scene's user interface into the open CommandList, over what Target shows. Textures are the
	 * renderer's, by FTextureId: typeless RGBA8 ones.
	 */
	void Draw(nvrhi::ICommandList& CommandList,
			  const FScene& Scene,
			  const FWidgetTarget& Target,
			  std::span<const nvrhi::TextureHandle> Textures,
			  const FWidgetFrames& Frames);

private:
	/** One rectangle, as Widget.vert reads it. */
	struct FQuad
	{
		glm::vec4 Rect{0.0f};
		glm::vec4 UV{0.0f, 0.0f, 1.0f, 1.0f};
		glm::vec4 Color{1.0f};
		/** FWidgetRect::Depth. */
		float Depth = 0.0f;
	};

	/** Quads in a row that read the same texture. */
	struct FBatch
	{
		nvrhi::IBindingSet* BindingSet = nullptr;
		bool bText = false;
		uint32 FirstQuad = 0;
		uint32 NumQuads = 0;
	};

	struct FGpuFont
	{
		std::unique_ptr<FFont> Font;
		nvrhi::TextureHandle Atlas;
		nvrhi::BindingSetHandle BindingSet;
		/** FFont::GetAtlasVersion of what Atlas has. */
		uint32 UploadedVersion = 0;
	};

	explicit FWidgetRenderer(FRenderDevice& InDevice);

	bool Initialize();
	bool MakeFont(std::vector<uint8> Data, std::string Name, FGpuFont& OutFont);
	/** The font, or the engine's for ids that are none. Null when not even that can be made. */
	FGpuFont* GetFont(FFontId Id);
	nvrhi::BindingSetHandle CreateBindingSet(nvrhi::ITexture* Texture, nvrhi::Format Format);
	nvrhi::IBindingSet* GetTextureBindingSet(FTextureId Id, std::span<const nvrhi::TextureHandle> Textures);
	nvrhi::IGraphicsPipeline* GetPipeline(nvrhi::IFramebuffer* Framebuffer);
	bool EnsureQuadBuffer();

	void AddQuad(nvrhi::IBindingSet* BindingSet, bool bText, const FQuad& Quad);
	void AddText(const FWidgetRect& Rect, const FTextBlockComponent& Text, float Scale);
	void AddFrame(const FWidgetRect& Rect, const FWidgetFrames& Frames, nvrhi::IBindingSet* White);

	FRenderDevice& Device;
	nvrhi::TextureHandle WhiteTexture;
	nvrhi::ShaderHandle VertexShader;
	nvrhi::ShaderHandle PixelShader;
	nvrhi::InputLayoutHandle InputLayout;
	nvrhi::BindingLayoutHandle BindingLayout;
	nvrhi::SamplerHandle Sampler;
	/** By the target's format and that of its depth. */
	std::unordered_map<uint32, nvrhi::GraphicsPipelineHandle> Pipelines;
	nvrhi::BufferHandle QuadBuffer;
	/** By FTextureId; InvalidTextureId is the white texture. */
	std::unordered_map<FTextureId, nvrhi::BindingSetHandle> TextureBindingSets;
	std::vector<FGpuFont> Fonts;
	/** Made for the first text that uses it. */
	FGpuFont DefaultFont;

	// The frame being drawn, kept for their memory.
	std::vector<FQuad> Quads;
	std::vector<FBatch> Batches;
};
