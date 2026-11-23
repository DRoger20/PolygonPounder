#version 450

layout(location = 0) in vec3 InPosition;

layout(push_constant) uniform FShadow
{
	mat4 LightModelViewProjection;
} Shadow;

void main()
{
	gl_Position = Shadow.LightModelViewProjection * vec4(InPosition, 1.0);
}
