#version 450

/*
 * The filtered picture to the window's size: its pixels kept sharp, only the edges between them
 * blended -- as if enlarged by a whole number first, then smoothly to the size that is left.
 */

layout(push_constant) uniform Push
{
	vec4 SourceSize;
	vec4 OriginalSize;
	vec4 OutputSize;
	uint FrameCount;
} params;

layout(std140, set = 0, binding = 0) uniform UBO
{
	mat4 MVP;
} global;

#pragma stage vertex
layout(location = 0) in vec4 Position;
layout(location = 1) in vec2 TexCoord;
layout(location = 0) out vec2 vTexCoord;

void main()
{
   gl_Position = global.MVP * Position;
   vTexCoord = TexCoord;
}

#pragma stage fragment
layout(location = 0) in vec2 vTexCoord;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 2) uniform sampler2D Source;

void main()
{
   vec2 whole = max(ceil(params.OutputSize.xy * params.SourceSize.zw - 0.01), vec2(1.0));
   vec2 pos = vTexCoord * params.SourceSize.xy;
   vec2 off = fract(pos) - 0.5;
   vec2 flat_ = 0.5 - 0.5 / whole;
   off = (off - clamp(off, -flat_, flat_)) * whole + 0.5;
   FragColor = vec4(textureLod(Source, (floor(pos) + off) * params.SourceSize.zw, 0.0).rgb, 1.0);
}
