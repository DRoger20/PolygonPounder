#pragma once

#include <nvrhi/nvrhi.h>

/**
 * Shader binding conventions for hand written GLSL. NVRHI offsets each resource class so HLSL register spaces
 * can share one descriptor set; for GLSL we use fixed, non-overlapping ranges instead:
 *
 *   constant buffers      binding   0..15
 *   shader resources      binding  16..31   (textures, structured buffers)
 *   samplers              binding  32..47
 *   unordered access      binding  48..63
 *
 * A constant buffer in layout slot N is therefore `layout(set = 0, binding = N)` in GLSL, a texture in slot N is
 * `binding = 16 + N`, and so on. A pipeline with several binding layouts gives each its own register space and
 * descriptor set (`setRegisterSpaceAndDescriptorSet`): the mesh colour pass has the view in set 0 and the material
 * in set 1.
 */
inline nvrhi::BindingLayoutDesc MakeBindingLayoutDesc(nvrhi::ShaderType Visibility)
{
	nvrhi::BindingLayoutDesc Desc;
	Desc.visibility = Visibility;
	Desc.bindingOffsets.setConstantBufferOffset(0)
		.setShaderResourceOffset(16)
		.setSamplerOffset(32)
		.setUnorderedAccessViewOffset(48);
	return Desc;
}
