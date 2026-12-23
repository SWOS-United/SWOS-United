#version 450

/*
 * LQ2x, LQ3x, HQ2x, HQ3x: each source pixel becomes 2x2 or 3x3, blended from its neighbours as a
 * table says. Which of the eight neighbours differ from it (256 cases) and which of the four beside
 * it differ from each other (16) choose the table's entry (README.md: the tables' authors, their
 * layout). LQ: differ = another colour. HQ: differ = further apart than a threshold in YUV.
 */

layout(push_constant) uniform Push
{
	vec4 SourceSize;
	vec4 OriginalSize;
	vec4 OutputSize;
	uint FrameCount;
	float LQHQ_YUV;
} params;

#pragma parameter LQHQ_YUV "Compare colours in YUV (HQ)" 0.0 0.0 1.0 1.0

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
layout(set = 0, binding = 3) uniform sampler2D Table;

vec3 yuv(vec3 c)
{
   return trunc(vec3(dot(c, vec3(0.299, 0.587, 0.114)), dot(c, vec3(-0.169, -0.331, 0.5)),
                     dot(c, vec3(0.5, -0.419, -0.081))));
}

float differ(vec3 a, vec3 b)
{
   vec3 limit = vec3(0.5);
   if (params.LQHQ_YUV > 0.5) {
      a = yuv(a);
      b = yuv(b);
      limit = vec3(48.5, 7.5, 6.5);
   }
   return any(greaterThan(abs(a - b), limit)) ? 1.0 : 0.0;
}

/* the neighbours by number: 0 1 2 / 3 4 5 / 6 7 8, 4 the pixel itself; its colour 0..255 */
vec3 at(vec2 pixel, float k)
{
   float row = floor((k + 0.5) / 3.0);
   vec2 p = clamp(pixel + vec2(k - row * 3.0 - 1.0, row - 1.0), vec2(0.0), params.SourceSize.xy - 1.0);
   return floor(textureLod(Source, (p + 0.5) * params.SourceSize.zw, 0.0).rgb * 255.0 + 0.5);
}

void main()
{
   float n = floor(params.OutputSize.x * params.SourceSize.z + 0.5);
   vec2 pos = vTexCoord * params.SourceSize.xy;
   vec2 pixel = floor(pos);
   vec2 part = min(floor((pos - pixel) * n), vec2(n - 1.0));

   vec3 c = at(pixel, 4.0);
   vec3 up = at(pixel, 1.0), left = at(pixel, 3.0), right = at(pixel, 5.0), down = at(pixel, 7.0);
   float around = differ(at(pixel, 0.0), c) + 2.0 * differ(up, c) + 4.0 * differ(at(pixel, 2.0), c) +
                  8.0 * differ(left, c) + 16.0 * differ(right, c) + 32.0 * differ(at(pixel, 6.0), c) +
                  64.0 * differ(down, c) + 128.0 * differ(at(pixel, 8.0), c);
   float beside = differ(up, right) + 2.0 * differ(right, down) + 4.0 * differ(down, left) + 8.0 * differ(left, up);

   vec2 entry = (vec2(around, beside) * n + part + 0.5) / (vec2(256.0, 16.0) * n);
   vec3 t = floor(textureLod(Table, entry, 0.0).rgb * 255.0 + 0.5);
   float k1 = floor((t.r + 0.5) / 9.0), w1 = floor((t.g + 0.5) / 9.0), w2 = t.b;
   float k0 = t.r - 9.0 * k1, k2 = t.g - 9.0 * w1;

   vec3 mixed = (at(pixel, k0) * (16.0 - w1 - w2) + at(pixel, k1) * w1 + at(pixel, k2) * w2) / 16.0;
   FragColor = vec4(mixed / 255.0, 1.0);
}
