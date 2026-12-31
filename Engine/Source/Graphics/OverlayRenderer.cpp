#include "Graphics/OverlayRenderer.h"

#include "Core/Log.h"
#include "Graphics/BindingConventions.h"
#include "Graphics/BufferCapacity.h"

#include "Overlay_frag.spv.h"
#include "Overlay_vert.spv.h"

#include <glm/gtc/color_space.hpp>

#include <algorithm>

namespace
{
// Must match the FOverlay push constant block in Overlay.vert and Overlay.frag.
struct FOverlayConstants
{
	glm::mat4 ViewProjection{1.0f};
	glm::vec4 Color{1.0f};
};
static_assert(sizeof(FOverlayConstants) == 80, "FOverlayConstants must match the push constant block");

/** More would be no picture any more, and the buffer's size has to stay a sensible number. */
constexpr uint32 MaxVertices = 3u << 22;
} // namespace

FOverlayRenderer::FOverlayRenderer(FRenderDevice& InDevice) : Device(InDevice) {}

FOverlayRenderer::~FOverlayRenderer() = default;

std::unique_ptr<FOverlayRenderer> FOverlayRenderer::Create(FRenderDevice& Device)
{
	std::unique_ptr<FOverlayRenderer> Renderer(new FOverlayRenderer(Device));
	if (!Renderer->Initialize())
	{
		PP_LOG(Renderer, Error, "Failed to create the overlay's resources");
		return nullptr;
	}
	return Renderer;
}

bool FOverlayRenderer::Initialize()
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	VertexShader = Device.CreateShader(nvrhi::ShaderType::Vertex, Overlay_vert_spv, sizeof(Overlay_vert_spv));
	PixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Overlay_frag_spv, sizeof(Overlay_frag_spv));
	if (!VertexShader || !PixelShader)
	{
		return false;
	}
	const nvrhi::VertexAttributeDesc Position = nvrhi::VertexAttributeDesc()
													.setName("POSITION")
													.setFormat(nvrhi::Format::RGB32_FLOAT)
													.setElementStride(sizeof(glm::vec3));
	InputLayout = NvDevice->createInputLayout(&Position, 1, VertexShader);
	nvrhi::BindingLayoutDesc LayoutDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Vertex | nvrhi::ShaderType::Pixel);
	LayoutDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FOverlayConstants)));
	BindingLayout = NvDevice->createBindingLayout(LayoutDesc);
	if (!InputLayout || !BindingLayout)
	{
		return false;
	}
	nvrhi::BindingSetDesc SetDesc;
	SetDesc.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FOverlayConstants)));
	BindingSet = NvDevice->createBindingSet(SetDesc, BindingLayout);
	return BindingSet != nullptr;
}

nvrhi::IGraphicsPipeline* FOverlayRenderer::GetPipeline(nvrhi::IFramebuffer* Framebuffer)
{
	const nvrhi::FramebufferInfoEx& Info = Framebuffer->getFramebufferInfo();
	nvrhi::GraphicsPipelineHandle& Pipeline = Pipelines[static_cast<uint32>(Info.colorFormats.at(0))];
	if (!Pipeline)
	{
		nvrhi::GraphicsPipelineDesc Desc;
		Desc.inputLayout = InputLayout;
		Desc.VS = VertexShader;
		Desc.PS = PixelShader;
		Desc.primType = nvrhi::PrimitiveType::TriangleList;
		Desc.bindingLayouts = {BindingLayout};
		Desc.renderState.rasterState.cullMode = nvrhi::RasterCullMode::None;
		Desc.renderState.depthStencilState.depthTestEnable = true;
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
			PP_LOG(Renderer, Error, "Failed to create the overlay's pipeline");
		}
	}
	return Pipeline;
}

bool FOverlayRenderer::EnsureVertexBuffer(uint32 NumVertices)
{
	const uint64 Bytes = static_cast<uint64>(NumVertices) * sizeof(glm::vec3);
	if (!VertexBuffer || VertexBuffer->getDesc().byteSize < Bytes)
	{
		nvrhi::BufferDesc Desc;
		Desc.byteSize = GetBufferCapacity(NumVertices, MaxVertices) * sizeof(glm::vec3);
		Desc.isVertexBuffer = true;
		Desc.debugName = "Overlay Vertices";
		Desc.initialState = nvrhi::ResourceStates::VertexBuffer;
		Desc.keepInitialState = true;
		VertexBuffer = Device.GetDevice()->createBuffer(Desc);
	}
	return VertexBuffer != nullptr;
}

void FOverlayRenderer::Draw(nvrhi::ICommandList& CommandList,
							nvrhi::ITexture& ColorTarget,
							nvrhi::ITexture& Depth,
							const glm::mat4& ViewProjection,
							std::span<const glm::vec3> Triangles,
							const glm::vec4& Color)
{
	const uint32 NumVertices = static_cast<uint32>(std::min<size_t>(Triangles.size(), MaxVertices) / 3 * 3);
	if (NumVertices == 0)
	{
		return;
	}
	nvrhi::FramebufferHandle Framebuffer = Device.GetDevice()->createFramebuffer(
		nvrhi::FramebufferDesc().addColorAttachment(&ColorTarget).setDepthAttachment(&Depth));
	nvrhi::IGraphicsPipeline* Pipeline = Framebuffer ? GetPipeline(Framebuffer) : nullptr;
	if (Pipeline == nullptr || !EnsureVertexBuffer(NumVertices))
	{
		return;
	}
	CommandList.writeBuffer(VertexBuffer, Triangles.data(), static_cast<size_t>(NumVertices) * sizeof(glm::vec3));

	const nvrhi::TextureDesc& TargetDesc = ColorTarget.getDesc();
	FOverlayConstants Constants;
	Constants.ViewProjection = ViewProjection;
	// An sRGB target encodes what is written to it.
	Constants.Color = nvrhi::getFormatInfo(TargetDesc.format).isSRGB
						  ? glm::vec4(glm::convertSRGBToLinear(glm::vec3(Color)), Color.a)
						  : Color;
	nvrhi::GraphicsState State;
	State.pipeline = Pipeline;
	State.framebuffer = Framebuffer;
	State.bindings = {BindingSet};
	State.vertexBuffers = {nvrhi::VertexBufferBinding().setBuffer(VertexBuffer).setSlot(0).setOffset(0)};
	State.viewport.addViewportAndScissorRect(
		nvrhi::Viewport(static_cast<float>(TargetDesc.width), static_cast<float>(TargetDesc.height)));
	CommandList.setGraphicsState(State);
	CommandList.setPushConstants(&Constants, sizeof(Constants));
	nvrhi::DrawArguments Arguments;
	Arguments.vertexCount = NumVertices;
	CommandList.draw(Arguments);
}
