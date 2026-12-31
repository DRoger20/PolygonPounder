#pragma once

#include <nvrhi/nvrhi.h>

// NVRHI keeps what a command list draws to, reads or copies until the GPU is done with it, but not a texture that is
// only cleared: replaced in the next frame, it would be destroyed while the GPU still clears it. So clear with these,
// which first ask for the state that a clear needs anyway: that is something NVRHI keeps textures for.

/** Fills a colour texture with one colour, and keeps it until that is done. */
inline void ClearColorTexture(nvrhi::ICommandList& CommandList, nvrhi::ITexture* Texture, const nvrhi::Color& Color)
{
	CommandList.setTextureState(Texture, nvrhi::AllSubresources, nvrhi::ResourceStates::CopyDest);
	CommandList.clearTextureFloat(Texture, nvrhi::AllSubresources, Color);
}

/** Fills a depth texture, or the given layers of it, with one depth, and keeps it until that is done. */
inline void ClearDepthTexture(nvrhi::ICommandList& CommandList,
							  nvrhi::ITexture* Texture,
							  float Depth = 1.0f,
							  const nvrhi::TextureSubresourceSet& Subresources = nvrhi::AllSubresources)
{
	CommandList.setTextureState(Texture, Subresources, nvrhi::ResourceStates::CopyDest);
	CommandList.clearDepthStencilTexture(Texture, Subresources, true, Depth, false, 0);
}
