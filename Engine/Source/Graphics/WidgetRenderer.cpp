#include "Graphics/WidgetRenderer.h"

#include "Core/Log.h"
#include "Core/TextLayout.h"
#include "Graphics/BindingConventions.h"

#include "Widget_frag.spv.h"
#include "Widget_vert.spv.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <utility>

namespace
{
// Must match the FWidget push constant block in Widget.vert and Widget.frag.
struct FWidgetConstants
{
	glm::vec2 TargetSize{1.0f};
	float DistancePerTexel = 0.0f;
	uint32 bLinearize = 0;
};
static_assert(sizeof(FWidgetConstants) == 16, "FWidgetConstants must match the push constant block");

/** The atlas's fields fall from 0.5 to 0 over the padding. */
constexpr float FontDistancePerTexel = 0.5f / static_cast<float>(FFont::SdfPadding);

float GetAlignment(EVerticalAlignment Alignment)
{
	switch (Alignment)
	{
		case EVerticalAlignment::Top:
			return 0.0f;
		case EVerticalAlignment::Center:
			return 0.5f;
		case EVerticalAlignment::Bottom:
			return 1.0f;
	}
	return 0.0f;
}

/** What a button's Image is drawn with: the colour of its state, or the image's own. */
const glm::vec4& GetButtonColor(const FButtonComponent& Button, const glm::vec4& ImageColor)
{
	if (!Button.bEnabled)
	{
		return Button.DisabledColor;
	}
	switch (Button.State)
	{
		case EButtonState::Normal:
			return ImageColor;
		case EButtonState::Hovered:
			return Button.HoveredColor;
		case EButtonState::Pressed:
			return Button.PressedColor;
	}
	return ImageColor;
}
} // namespace

FWidgetRenderer::FWidgetRenderer(FRenderDevice& InDevice) : Device(InDevice) {}

FWidgetRenderer::~FWidgetRenderer() = default;

std::unique_ptr<FWidgetRenderer> FWidgetRenderer::Create(FRenderDevice& Device, nvrhi::TextureHandle WhiteTexture)
{
	std::unique_ptr<FWidgetRenderer> Renderer(new FWidgetRenderer(Device));
	Renderer->WhiteTexture = std::move(WhiteTexture);
	if (!Renderer->Initialize())
	{
		PP_LOG(Renderer, Error, "Failed to create the user interface's resources");
		return nullptr;
	}
	return Renderer;
}

bool FWidgetRenderer::Initialize()
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	VertexShader = Device.CreateShader(nvrhi::ShaderType::Vertex, Widget_vert_spv, sizeof(Widget_vert_spv));
	PixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Widget_frag_spv, sizeof(Widget_frag_spv));
	if (!VertexShader || !PixelShader)
	{
		return false;
	}
	const auto MakeAttribute = [](const char* Name, size_t Offset, nvrhi::Format Format = nvrhi::Format::RGBA32_FLOAT)
	{
		return nvrhi::VertexAttributeDesc()
			.setName(Name)
			.setFormat(Format)
			.setOffset(static_cast<uint32>(Offset))
			.setElementStride(sizeof(FQuad))
			.setIsInstanced(true);
	};
	const nvrhi::VertexAttributeDesc Attributes[] = {
		MakeAttribute("RECT", offsetof(FQuad, Rect)),
		MakeAttribute("TEXCOORD", offsetof(FQuad, UV)),
		MakeAttribute("COLOR", offsetof(FQuad, Color)),
		MakeAttribute("DEPTH", offsetof(FQuad, Depth), nvrhi::Format::R32_FLOAT),
	};
	InputLayout = NvDevice->createInputLayout(Attributes, static_cast<uint32>(std::size(Attributes)), VertexShader);

	nvrhi::BindingLayoutDesc LayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Vertex | nvrhi::ShaderType::Pixel);
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FWidgetConstants)));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	BindingLayout = NvDevice->createBindingLayout(LayoutDesc);
	Sampler = NvDevice->createSampler(
		nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));
	return InputLayout && BindingLayout && Sampler && WhiteTexture;
}

nvrhi::BindingSetHandle FWidgetRenderer::CreateBindingSet(nvrhi::ITexture* Texture, nvrhi::Format Format)
{
	nvrhi::BindingSetDesc Desc;
	Desc.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FWidgetConstants)));
	Desc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, Texture, Format));
	Desc.addItem(nvrhi::BindingSetItem::Sampler(0, Sampler));
	return Device.GetDevice()->createBindingSet(Desc, BindingLayout);
}

bool FWidgetRenderer::MakeFont(std::vector<uint8> Data, std::string Name, FGpuFont& OutFont)
{
	std::string Error;
	std::unique_ptr<FFont> Font = FFont::CreateFromMemory(std::move(Data), std::move(Name), &Error);
	if (Font == nullptr)
	{
		PP_LOG(Renderer, Error, "%s", Error.c_str());
		return false;
	}
	nvrhi::TextureDesc Desc;
	Desc.width = static_cast<uint32>(FFont::AtlasSize);
	Desc.height = static_cast<uint32>(FFont::AtlasSize);
	Desc.format = nvrhi::Format::R8_UNORM;
	Desc.debugName = "Font Atlas";
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	nvrhi::TextureHandle Atlas = Device.GetDevice()->createTexture(Desc);
	nvrhi::BindingSetHandle BindingSet = Atlas ? CreateBindingSet(Atlas, nvrhi::Format::UNKNOWN) : nullptr;
	if (!BindingSet)
	{
		PP_LOG(Renderer, Error, "Failed to create the glyph atlas of %s", Font->GetName().c_str());
		return false;
	}
	OutFont = FGpuFont{std::move(Font), std::move(Atlas), std::move(BindingSet), 0};
	return true;
}

FFontId FWidgetRenderer::LoadFont(std::vector<uint8> Data, std::string Name)
{
	FGpuFont Font;
	if (!MakeFont(std::move(Data), std::move(Name), Font))
	{
		return InvalidFontId;
	}
	Fonts.push_back(std::move(Font));
	return static_cast<FFontId>(Fonts.size() - 1);
}

FWidgetRenderer::FGpuFont* FWidgetRenderer::GetFont(FFontId Id)
{
	if (IsValidFont(Id))
	{
		return &Fonts[Id];
	}
	if (DefaultFont.Font == nullptr)
	{
		const std::span<const uint8> Data = GetDefaultFontData();
		if (!MakeFont(std::vector<uint8>(Data.begin(), Data.end()), "Roboto", DefaultFont))
		{
			return nullptr;
		}
	}
	return &DefaultFont;
}

nvrhi::IBindingSet* FWidgetRenderer::GetTextureBindingSet(FTextureId Id, std::span<const nvrhi::TextureHandle> Textures)
{
	if (Id >= Textures.size())
	{
		Id = InvalidTextureId;
	}
	nvrhi::BindingSetHandle& BindingSet = TextureBindingSets[Id];
	if (!BindingSet)
	{
		// Read as the file has it, encoded for display like the colours that multiply it.
		BindingSet = CreateBindingSet(Id == InvalidTextureId ? WhiteTexture.Get() : Textures[Id].Get(),
									  nvrhi::Format::RGBA8_UNORM);
	}
	return BindingSet;
}

nvrhi::IGraphicsPipeline* FWidgetRenderer::GetPipeline(nvrhi::IFramebuffer* Framebuffer)
{
	const nvrhi::FramebufferInfoEx& Info = Framebuffer->getFramebufferInfo();
	const bool bHasDepth = Info.depthFormat != nvrhi::Format::UNKNOWN;
	nvrhi::GraphicsPipelineHandle& Pipeline =
		Pipelines[static_cast<uint32>(Info.colorFormats.at(0)) << 8 | static_cast<uint32>(Info.depthFormat)];
	if (!Pipeline)
	{
		nvrhi::GraphicsPipelineDesc Desc;
		Desc.inputLayout = InputLayout;
		Desc.VS = VertexShader;
		Desc.PS = PixelShader;
		Desc.primType = nvrhi::PrimitiveType::TriangleList;
		Desc.bindingLayouts = {BindingLayout};
		Desc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::None;
		Desc.renderState.depthStencilState.depthTestEnable = bHasDepth;
		Desc.renderState.depthStencilState.depthWriteEnable = false;
		Desc.renderState.depthStencilState.depthFunc = nvrhi::ComparisonFunc::LessOrEqual;
		nvrhi::BlendState::RenderTarget& Blend = Desc.renderState.blendState.targets[0];
		Blend.blendEnable = true;
		Blend.srcBlend = nvrhi::BlendFactor::SrcAlpha;
		Blend.destBlend = nvrhi::BlendFactor::InvSrcAlpha;
		Blend.srcBlendAlpha = nvrhi::BlendFactor::One;
		Blend.destBlendAlpha = nvrhi::BlendFactor::InvSrcAlpha;
		Pipeline = Device.GetDevice()->createGraphicsPipeline(Desc, Info);
		if (!Pipeline)
		{
			PP_LOG(Renderer, Error, "Failed to create the user interface's pipeline");
		}
	}
	return Pipeline;
}

bool FWidgetRenderer::EnsureQuadBuffer()
{
	const uint64 Bytes = static_cast<uint64>(Quads.size()) * sizeof(FQuad);
	if (!QuadBuffer || QuadBuffer->getDesc().byteSize < Bytes)
	{
		nvrhi::BufferDesc Desc;
		Desc.byteSize = std::max<uint64>(Bytes + Bytes / 2, 256 * sizeof(FQuad));
		Desc.isVertexBuffer = true;
		Desc.debugName = "Widget Quads";
		Desc.initialState = nvrhi::ResourceStates::VertexBuffer;
		Desc.keepInitialState = true;
		QuadBuffer = Device.GetDevice()->createBuffer(Desc);
	}
	return QuadBuffer != nullptr;
}

void FWidgetRenderer::AddQuad(nvrhi::IBindingSet* BindingSet, bool bText, const FQuad& Quad)
{
	if (BindingSet == nullptr)
	{
		return;
	}
	if (Batches.empty() || Batches.back().BindingSet != BindingSet)
	{
		Batches.push_back(FBatch{BindingSet, bText, static_cast<uint32>(Quads.size()), 0});
	}
	Quads.push_back(Quad);
	++Batches.back().NumQuads;
}

void FWidgetRenderer::AddText(const FWidgetRect& Rect, const FTextBlockComponent& Text, float Scale)
{
	// Written so NaN sizes fail too.
	const float Size = Text.FontSize * Scale;
	FGpuFont* Font = Text.Text.empty() || !(Size > 0.0f) ? nullptr : GetFont(Text.FontId);
	if (Font == nullptr)
	{
		return;
	}
	FTextLayoutSettings Settings;
	Settings.Size = Size;
	Settings.Width = Rect.Size.x;
	Settings.Justification = Text.Justification;
	Settings.bWrap = Text.bAutoWrapText;
	const FTextLayout Layout = LayoutText(*Font->Font, Text.Text, Settings);
	// The first baseline is on a whole pixel, so that the feet of letters are sharp and text does not swim.
	const float Ascent = Font->Font->GetAscent(Size);
	const float Top = Rect.Min.y + (Rect.Size.y - Layout.Size.y) * GetAlignment(Text.VerticalAlignment);
	const glm::vec2 Origin(std::round(Rect.Min.x), std::round(Top + Ascent) - Ascent);
	constexpr float AtlasSize = static_cast<float>(FFont::AtlasSize);
	for (const FGlyphQuad& Glyph : Layout.Glyphs)
	{
		FQuad Quad;
		Quad.Rect = glm::vec4(Origin + Glyph.Position, Glyph.Size);
		Quad.UV =
			glm::vec4(glm::vec2(Glyph.AtlasPosition), glm::vec2(Glyph.AtlasPosition + Glyph.AtlasSize)) / AtlasSize;
		Quad.Color = Text.Color;
		Quad.Depth = Rect.Depth;
		AddQuad(Font->BindingSet, true, Quad);
	}
}

void FWidgetRenderer::AddFrame(const FWidgetRect& Rect, const FWidgetFrames& Frames, nvrhi::IBindingSet* White)
{
	const float Width =
		std::min(static_cast<float>(std::max(Frames.Width, 0)), std::min(Rect.Size.x, Rect.Size.y) / 2.0f);
	const float InnerHeight = Rect.Size.y - 2.0f * Width;
	const glm::vec2 Max = Rect.Min + Rect.Size;
	FQuad Quad;
	Quad.Color = Frames.Color;
	for (const glm::vec4& Side : {glm::vec4(Rect.Min, Rect.Size.x, Width),
								  glm::vec4(Rect.Min.x, Max.y - Width, Rect.Size.x, Width),
								  glm::vec4(Rect.Min.x, Rect.Min.y + Width, Width, InnerHeight),
								  glm::vec4(Max.x - Width, Rect.Min.y + Width, Width, InnerHeight)})
	{
		Quad.Rect = Side;
		AddQuad(White, false, Quad);
	}
}

void FWidgetRenderer::Draw(nvrhi::ICommandList& CommandList,
						   const FScene& Scene,
						   const FWidgetTarget& Target,
						   std::span<const nvrhi::TextureHandle> Textures,
						   const FWidgetFrames& Frames)
{
	const nvrhi::TextureDesc& TargetDesc = Target.Color.getDesc();
	const glm::vec2 TargetSize(static_cast<float>(TargetDesc.width), static_cast<float>(TargetDesc.height));
	const std::vector<FWidgetRect> Layout =
		Target.bDrawWidgets ? LayoutWidgets(Scene, TargetSize, Target.View) : std::vector<FWidgetRect>();
	Quads.clear();
	Batches.clear();
	const auto IsFramed = [&Frames](FEntity Entity)
	{ return std::find(Frames.Entities.begin(), Frames.Entities.end(), Entity) != Frames.Entities.end(); };
	if (Target.View != nullptr)
	{
		for (const FViewIconRect& Icon : LayoutIcons(Target.Icons, TargetSize, *Target.View))
		{
			FQuad Quad;
			Quad.Rect = glm::vec4(Icon.Rect.Min, Icon.Rect.Size);
			Quad.Color = IsFramed(Icon.Rect.Entity) ? Frames.Color : Icon.Icon->Color;
			Quad.Depth = Icon.Rect.Depth;
			AddQuad(GetTextureBindingSet(Icon.Icon->TextureId, Textures), false, Quad);
		}
	}
	const FRegistry& Registry = Scene.GetRegistry();
	const float Scale = GetWidgetScale(TargetSize);
	for (const FWidgetRect& Rect : Layout)
	{
		if (const FImageComponent* Image = Registry.FindComponent<FImageComponent>(Rect.Entity))
		{
			FQuad Quad;
			Quad.Rect = glm::vec4(Rect.Min, Rect.Size);
			const FButtonComponent* Button = Registry.FindComponent<FButtonComponent>(Rect.Entity);
			Quad.Color = Button != nullptr ? GetButtonColor(*Button, Image->Color) : Image->Color;
			Quad.Depth = Rect.Depth;
			AddQuad(GetTextureBindingSet(Image->TextureId, Textures), false, Quad);
		}
		if (const FProgressBarComponent* Bar = Registry.FindComponent<FProgressBarComponent>(Rect.Entity))
		{
			const FProgressBarFill Fill = GetProgressBarFill(*Bar, Rect, Scale);
			FQuad Quad;
			Quad.Rect = glm::vec4(Fill.Min, Fill.Size);
			Quad.UV = glm::vec4(Fill.MinUV, Fill.MaxUV);
			Quad.Color = Bar->FillColor;
			Quad.Depth = Rect.Depth;
			AddQuad(GetTextureBindingSet(Bar->FillTextureId, Textures), false, Quad);
		}
		if (const FTextBlockComponent* Text = Registry.FindComponent<FTextBlockComponent>(Rect.Entity))
		{
			AddText(Rect, *Text, Scale);
		}
	}
	// Over everything, so that the frame of a covered widget shows too, and of one behind a wall.
	for (const FWidgetRect& Rect : Layout)
	{
		if (IsFramed(Rect.Entity))
		{
			AddFrame(Rect, Frames, GetTextureBindingSet(InvalidTextureId, Textures));
		}
	}
	if (Quads.empty())
	{
		return;
	}

	nvrhi::FramebufferDesc FramebufferDesc;
	FramebufferDesc.addColorAttachment(&Target.Color);
	if (Target.Depth != nullptr)
	{
		FramebufferDesc.setDepthAttachment(Target.Depth);
	}
	nvrhi::FramebufferHandle Framebuffer = Device.GetDevice()->createFramebuffer(FramebufferDesc);
	nvrhi::IGraphicsPipeline* Pipeline = Framebuffer ? GetPipeline(Framebuffer) : nullptr;
	if (Pipeline == nullptr || !EnsureQuadBuffer())
	{
		return;
	}
	const auto UploadAtlas = [&CommandList](FGpuFont& Font)
	{
		if (Font.Font != nullptr && Font.UploadedVersion != Font.Font->GetAtlasVersion())
		{
			CommandList.writeTexture(
				Font.Atlas, 0, 0, Font.Font->GetAtlasPixels().data(), static_cast<size_t>(FFont::AtlasSize));
			Font.UploadedVersion = Font.Font->GetAtlasVersion();
		}
	};
	UploadAtlas(DefaultFont);
	std::for_each(Fonts.begin(), Fonts.end(), UploadAtlas);
	CommandList.writeBuffer(QuadBuffer, Quads.data(), Quads.size() * sizeof(FQuad));

	FWidgetConstants Constants;
	Constants.TargetSize = TargetSize;
	Constants.bLinearize = nvrhi::getFormatInfo(TargetDesc.format).isSRGB ? 1u : 0u;
	nvrhi::GraphicsState State;
	State.pipeline = Pipeline;
	State.framebuffer = Framebuffer;
	State.vertexBuffers = {nvrhi::VertexBufferBinding().setBuffer(QuadBuffer).setSlot(0).setOffset(0)};
	State.viewport.addViewportAndScissorRect(nvrhi::Viewport(TargetSize.x, TargetSize.y));
	for (const FBatch& Batch : Batches)
	{
		State.bindings = {Batch.BindingSet};
		CommandList.setGraphicsState(State);
		Constants.DistancePerTexel = Batch.bText ? FontDistancePerTexel : 0.0f;
		CommandList.setPushConstants(&Constants, sizeof(Constants));
		nvrhi::DrawArguments Arguments;
		// Two triangles, whose corners Quad.glsl knows.
		Arguments.vertexCount = 6;
		Arguments.instanceCount = Batch.NumQuads;
		Arguments.startInstanceLocation = Batch.FirstQuad;
		CommandList.draw(Arguments);
	}
}
