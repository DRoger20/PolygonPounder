#version 450

// Fullscreen triangle generated from the vertex index; needs no vertex buffer.
layout(location = 0) out vec2 OutUV;
layout(location = 1) out vec2 OutNDC;

void main()
{
	const vec2 Position = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
	// NVRHI flips the viewport, so clip y = -1 is the bottom of the screen and samples the bottom row.
	OutUV = vec2(Position.x, 1.0 - Position.y);
	OutNDC = Position * 2.0 - 1.0;
	gl_Position = vec4(Position * 2.0 - 1.0, 0.0, 1.0);
}
