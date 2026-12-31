#include "Ui/ImGuiRenderer.h"

#include "Core/Assert.h"
#include "Core/Log.h"
#include "Graphics/BindingConventions.h"

#include "ImGui_frag.spv.h"
#include "ImGui_vert.spv.h"

#include <algorithm>
#include <cstddef>

namespace
{
struct FImGuiConstants
{
	float Scale[2];
	float Translate[2];
	float Output[4];
};

/** Binding sets of user textures not drawn for this many frames are released. */
constexpr uint64 BindingSetLifetimeFrames = 120;

/**
 * ImGui's standard "reset render state" callback: identifies the request rather than doing anything, because every
 * draw command sets the complete graphics state anyway.
 */
void ResetRenderState(const ImDrawList*, const ImDrawCmd*) {}
} // namespace

std::unique_ptr<FImGuiRenderer> FImGuiRenderer::Create(FRenderDevice& Device)
{
	if (ImGui::GetCurrentContext() == nullptr)
	{
		PP_LOG(Ui, Error, "Create an ImGui context before its renderer");
		return nullptr;
	}
	ImGuiIO& Io = ImGui::GetIO();
	if (Io.BackendRendererUserData != nullptr)
	{
		PP_LOG(Ui, Error, "The current ImGui context already has a renderer");
		return nullptr;
	}
	std::unique_ptr<FImGuiRenderer> Renderer(new FImGuiRenderer(Device));
	if (!Renderer->Initialize())
	{
		return nullptr;
	}
	Renderer->Context = ImGui::GetCurrentContext();
	Io.BackendRendererUserData = Renderer.get();
	Io.BackendRendererName = "Polygon Pounder NVRHI";
	Io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;
	ImGui::GetPlatformIO().DrawCallback_ResetRenderState = &ResetRenderState;
	return Renderer;
}

FImGuiRenderer::~FImGuiRenderer()
{
	if (Context == nullptr)
	{
		return;
	}
	ImGuiContext* const Previous = ImGui::GetCurrentContext();
	ImGui::SetCurrentContext(Context);
	// ImGui keeps the pixels: marking the textures destroyed makes it ask the next renderer to create them again.
	for (auto& [Texture, Handle] : ManagedTextures)
	{
		Texture->SetTexID(ImTextureID_Invalid);
		Texture->SetStatus(ImTextureStatus_Destroyed);
	}
	ManagedTextures.clear();
	ImGuiIO& Io = ImGui::GetIO();
	Io.BackendRendererUserData = nullptr;
	Io.BackendRendererName = nullptr;
	Io.BackendFlags &= ~(ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures);
	ImGui::GetPlatformIO().DrawCallback_ResetRenderState = nullptr;
	ImGui::SetCurrentContext(Previous);
}

ImTextureID FImGuiRenderer::GetTextureId(nvrhi::ITexture* Texture)
{
	return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(Texture));
}

nvrhi::Format FImGuiRenderer::GetImageFormat(nvrhi::Format TargetFormat)
{
	const bool bSrgb = TargetFormat == nvrhi::Format::SRGBA8_UNORM || TargetFormat == nvrhi::Format::SBGRA8_UNORM;
	return bSrgb ? nvrhi::Format::SRGBA8_UNORM : nvrhi::Format::RGBA8_UNORM;
}

bool FImGuiRenderer::Initialize()
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	VertexShader = Device.CreateShader(nvrhi::ShaderType::Vertex, ImGui_vert_spv, sizeof(ImGui_vert_spv));
	PixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, ImGui_frag_spv, sizeof(ImGui_frag_spv));

	const nvrhi::VertexAttributeDesc Attributes[] = {
		nvrhi::VertexAttributeDesc()
			.setName("POSITION")
			.setFormat(nvrhi::Format::RG32_FLOAT)
			.setOffset(offsetof(ImDrawVert, pos))
			.setElementStride(sizeof(ImDrawVert)),
		nvrhi::VertexAttributeDesc()
			.setName("TEXCOORD")
			.setFormat(nvrhi::Format::RG32_FLOAT)
			.setOffset(offsetof(ImDrawVert, uv))
			.setElementStride(sizeof(ImDrawVert)),
		nvrhi::VertexAttributeDesc()
			.setName("COLOR")
			.setFormat(nvrhi::Format::RGBA8_UNORM)
			.setOffset(offsetof(ImDrawVert, col))
			.setElementStride(sizeof(ImDrawVert)),
	};
	if (!VertexShader || !PixelShader)
	{
		PP_LOG(Ui, Error, "Failed to create the ImGui shaders");
		return false;
	}
	InputLayout = NvDevice->createInputLayout(Attributes, 3, VertexShader);

	nvrhi::BindingLayoutDesc LayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Vertex | nvrhi::ShaderType::Pixel);
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FImGuiConstants)));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	BindingLayout = NvDevice->createBindingLayout(LayoutDesc);

	Sampler = NvDevice->createSampler(
		nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));
	CommandList = NvDevice->createCommandList();
	if (!InputLayout || !BindingLayout || !Sampler || !CommandList)
	{
		PP_LOG(Ui, Error, "Failed to create the ImGui renderer's resources");
		return false;
	}
	return true;
}

nvrhi::IGraphicsPipeline* FImGuiRenderer::GetPipeline(nvrhi::IFramebuffer* Framebuffer)
{
	const nvrhi::Format Format = Framebuffer->getFramebufferInfo().colorFormats.at(0);
	nvrhi::GraphicsPipelineHandle& Pipeline = Pipelines[static_cast<uint32>(Format)];
	if (!Pipeline)
	{
		nvrhi::GraphicsPipelineDesc Desc;
		Desc.inputLayout = InputLayout;
		Desc.VS = VertexShader;
		Desc.PS = PixelShader;
		Desc.primType = nvrhi::PrimitiveType::TriangleList;
		Desc.bindingLayouts = {BindingLayout};
		Desc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::None;
		Desc.renderState.rasterState.scissorEnable = true;
		Desc.renderState.depthStencilState.depthTestEnable = false;
		Desc.renderState.depthStencilState.depthWriteEnable = false;
		nvrhi::BlendState::RenderTarget& Blend = Desc.renderState.blendState.targets[0];
		Blend.blendEnable = true;
		Blend.srcBlend = nvrhi::BlendFactor::SrcAlpha;
		Blend.destBlend = nvrhi::BlendFactor::InvSrcAlpha;
		Blend.srcBlendAlpha = nvrhi::BlendFactor::One;
		Blend.destBlendAlpha = nvrhi::BlendFactor::InvSrcAlpha;
		Pipeline = Device.GetDevice()->createGraphicsPipeline(Desc, Framebuffer->getFramebufferInfo());
	}
	return Pipeline;
}

nvrhi::IBindingSet* FImGuiRenderer::GetBindingSet(ImTextureID Id)
{
	if (Id == ImTextureID_Invalid)
	{
		return nullptr;
	}
	FCachedBindingSet& Cached = BindingSets[Id];
	if (!Cached.BindingSet)
	{
		// The binding set keeps the texture alive, so its address cannot be reused by another texture meanwhile.
		nvrhi::ITexture* Texture = reinterpret_cast<nvrhi::ITexture*>(static_cast<uintptr_t>(Id));
		nvrhi::BindingSetDesc Desc;
		Desc.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FImGuiConstants)));
		Desc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, Texture));
		Desc.addItem(nvrhi::BindingSetItem::Sampler(0, Sampler));
		Cached.BindingSet = Device.GetDevice()->createBindingSet(Desc, BindingLayout);
	}
	Cached.LastUsedFrame = FrameNumber;
	return Cached.BindingSet;
}

void FImGuiRenderer::UpdateTexture(ImTextureData& Texture)
{
	if (Texture.Status == ImTextureStatus_WantDestroy)
	{
		BindingSets.erase(Texture.GetTexID());
		ManagedTextures.erase(&Texture);
		Texture.SetTexID(ImTextureID_Invalid);
		Texture.SetStatus(ImTextureStatus_Destroyed);
		return;
	}
	if (Texture.Status != ImTextureStatus_WantCreate && Texture.Status != ImTextureStatus_WantUpdates)
	{
		return;
	}
	PP_CHECKF(Texture.Format == ImTextureFormat_RGBA32, "ImGui textures are expected in RGBA32");
	nvrhi::TextureHandle& Handle = ManagedTextures[&Texture];
	if (Texture.Status == ImTextureStatus_WantCreate || !Handle)
	{
		nvrhi::TextureDesc Desc;
		Desc.width = static_cast<uint32>(Texture.Width);
		Desc.height = static_cast<uint32>(Texture.Height);
		Desc.format = nvrhi::Format::RGBA8_UNORM;
		Desc.debugName = "ImGui Texture";
		Desc.initialState = nvrhi::ResourceStates::ShaderResource;
		Desc.keepInitialState = true;
		Handle = Device.GetDevice()->createTexture(Desc);
		if (!Handle)
		{
			PP_LOG(Ui, Error, "Failed to create a %dx%d ImGui texture", Texture.Width, Texture.Height);
			ManagedTextures.erase(&Texture);
			return;
		}
	}
	// Updates only touch a few new glyphs; writing the whole texture is simpler and still cheap at atlas sizes.
	CommandList->writeTexture(Handle, 0, 0, Texture.Pixels, static_cast<size_t>(Texture.GetPitch()));
	Texture.SetTexID(GetTextureId(Handle));
	Texture.SetStatus(ImTextureStatus_OK);
}

bool FImGuiRenderer::EnsureBuffers(size_t NumVertices, size_t NumIndices)
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	const uint64 VertexBytes = static_cast<uint64>(NumVertices) * sizeof(ImDrawVert);
	if (!VertexBuffer || VertexBuffer->getDesc().byteSize < VertexBytes)
	{
		nvrhi::BufferDesc Desc;
		Desc.byteSize = std::max<uint64>(VertexBytes + VertexBytes / 2, 64 * 1024);
		Desc.isVertexBuffer = true;
		Desc.debugName = "ImGui Vertices";
		Desc.initialState = nvrhi::ResourceStates::VertexBuffer;
		Desc.keepInitialState = true;
		VertexBuffer = NvDevice->createBuffer(Desc);
	}
	const uint64 IndexBytes = static_cast<uint64>(NumIndices) * sizeof(ImDrawIdx);
	if (!IndexBuffer || IndexBuffer->getDesc().byteSize < IndexBytes)
	{
		nvrhi::BufferDesc Desc;
		Desc.byteSize = std::max<uint64>(IndexBytes + IndexBytes / 2, 32 * 1024);
		Desc.isIndexBuffer = true;
		Desc.debugName = "ImGui Indices";
		Desc.initialState = nvrhi::ResourceStates::IndexBuffer;
		Desc.keepInitialState = true;
		IndexBuffer = NvDevice->createBuffer(Desc);
	}
	return VertexBuffer && IndexBuffer;
}

void FImGuiRenderer::Render(ImDrawData* DrawData, nvrhi::ITexture* Target)
{
	if (DrawData == nullptr || Target == nullptr)
	{
		return;
	}
	++FrameNumber;
	std::erase_if(BindingSets,
				  [this](const auto& Entry)
				  { return FrameNumber - Entry.second.LastUsedFrame > BindingSetLifetimeFrames; });

	CommandList->open();
	if (DrawData->Textures != nullptr)
	{
		for (ImTextureData* Texture : *DrawData->Textures)
		{
			if (Texture->Status != ImTextureStatus_OK)
			{
				UpdateTexture(*Texture);
			}
		}
	}

	const float Width = DrawData->DisplaySize.x * DrawData->FramebufferScale.x;
	const float Height = DrawData->DisplaySize.y * DrawData->FramebufferScale.y;
	if (DrawData->TotalVtxCount > 0 && Width > 0.0f && Height > 0.0f &&
		EnsureBuffers(static_cast<size_t>(DrawData->TotalVtxCount),
					  static_cast<size_t>(DrawData->TotalIdxCount) + IndicesPerWord - 1))
	{
		uint64 VertexOffset = 0;
		Indices.clear();
		for (const ImDrawList* List : DrawData->CmdLists)
		{
			const uint64 VertexBytes = static_cast<uint64>(List->VtxBuffer.Size) * sizeof(ImDrawVert);
			CommandList->writeBuffer(VertexBuffer, List->VtxBuffer.Data, VertexBytes, VertexOffset);
			VertexOffset += VertexBytes;
			Indices.insert(Indices.end(), List->IdxBuffer.begin(), List->IdxBuffer.end());
		}
		// Small buffer writes become vkCmdUpdateBuffer, which writes whole 4-byte words: NVRHI rounds the size up and
		// reads that much, so an odd number of 16-bit indices must be followed by one more.
		Indices.resize((Indices.size() + IndicesPerWord - 1) / IndicesPerWord * IndicesPerWord, 0);
		CommandList->writeBuffer(IndexBuffer, Indices.data(), Indices.size() * sizeof(ImDrawIdx));

		nvrhi::FramebufferHandle Framebuffer =
			Device.GetDevice()->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(Target));
		nvrhi::IGraphicsPipeline* Pipeline = GetPipeline(Framebuffer);

		const ImVec2 Origin = DrawData->DisplayPos;
		const ImVec2 Scale = DrawData->FramebufferScale;
		FImGuiConstants Constants{};
		Constants.Scale[0] = 2.0f / DrawData->DisplaySize.x;
		Constants.Scale[1] = -2.0f / DrawData->DisplaySize.y;
		Constants.Translate[0] = -1.0f - Origin.x * Constants.Scale[0];
		Constants.Translate[1] = 1.0f - Origin.y * Constants.Scale[1];
		Constants.Output[0] = nvrhi::getFormatInfo(Target->getDesc().format).isSRGB ? 1.0f : 0.0f;

		uint32 GlobalVertex = 0;
		uint32 GlobalIndex = 0;
		for (const ImDrawList* List : DrawData->CmdLists)
		{
			for (const ImDrawCmd& Command : List->CmdBuffer)
			{
				if (Command.UserCallback != nullptr)
				{
					if (Command.UserCallback != &ResetRenderState)
					{
						Command.UserCallback(List, &Command);
					}
					continue;
				}
				// Clip rectangles are in display coordinates; scissors are in target pixels.
				const float MinX = std::clamp((Command.ClipRect.x - Origin.x) * Scale.x, 0.0f, Width);
				const float MinY = std::clamp((Command.ClipRect.y - Origin.y) * Scale.y, 0.0f, Height);
				const float MaxX = std::clamp((Command.ClipRect.z - Origin.x) * Scale.x, 0.0f, Width);
				const float MaxY = std::clamp((Command.ClipRect.w - Origin.y) * Scale.y, 0.0f, Height);
				nvrhi::IBindingSet* BindingSet = GetBindingSet(Command.GetTexID());
				if (MaxX <= MinX || MaxY <= MinY || Command.ElemCount == 0 || BindingSet == nullptr)
				{
					continue;
				}

				nvrhi::GraphicsState State;
				State.pipeline = Pipeline;
				State.framebuffer = Framebuffer;
				State.bindings = {BindingSet};
				State.vertexBuffers = {nvrhi::VertexBufferBinding().setBuffer(VertexBuffer).setSlot(0).setOffset(0)};
				State.indexBuffer =
					nvrhi::IndexBufferBinding()
						.setBuffer(IndexBuffer)
						.setFormat(sizeof(ImDrawIdx) == 2 ? nvrhi::Format::R16_UINT : nvrhi::Format::R32_UINT);
				State.viewport.addViewport(nvrhi::Viewport(Width, Height));
				State.viewport.addScissorRect(nvrhi::Rect(static_cast<int>(MinX),
														  static_cast<int>(MaxX + 0.5f),
														  static_cast<int>(MinY),
														  static_cast<int>(MaxY + 0.5f)));
				CommandList->setGraphicsState(State);
				CommandList->setPushConstants(&Constants, sizeof(Constants));

				nvrhi::DrawArguments Arguments;
				Arguments.vertexCount = Command.ElemCount;
				Arguments.startIndexLocation = Command.IdxOffset + GlobalIndex;
				Arguments.startVertexLocation = Command.VtxOffset + GlobalVertex;
				CommandList->drawIndexed(Arguments);
			}
			GlobalVertex += static_cast<uint32>(List->VtxBuffer.Size);
			GlobalIndex += static_cast<uint32>(List->IdxBuffer.Size);
		}
	}
	CommandList->close();
	Device.GetDevice()->executeCommandList(CommandList);
}
