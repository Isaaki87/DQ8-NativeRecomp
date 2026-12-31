// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 IronGS Core contributors
//
// G5: a line as the rectangle one output pixel wide that Vulkan's strictLines and Direct3D 12's narrow quadrilateral lines draw.
// Direct3D 11 has only Bresenham lines and wide ones of its own. The vertices are those of hw_vertex.vert.
cbuffer VertexPush : register(b1) {
  float2 target_size;
  float scale;
};

struct Vertex {
  float2 st : TEXCOORD0;
  float q : TEXCOORD1;
  float4 rgba : TEXCOORD2;
  float fog : TEXCOORD3;
  float2 uv : TEXCOORD4;
  noperspective float z : TEXCOORD5;
  nointerpolation uint palette_row : TEXCOORD6;
  nointerpolation uint2 uvclamp : TEXCOORD7;
  float4 position : SV_Position;  // w is 1
};

[maxvertexcount(4)]
void main(line Vertex ends[2], inout TriangleStream<Vertex> corners) {
  // DQ8 Native Recomp (2026-12-29, R28): the draws go through a viewport of 4096 native pixels a side (hw_vertex.vert), not the target's
  // size: with the target's, a line came out up to eight pixels wide.
  const float2 viewport = float2(4096.0, 4096.0) * scale;
  const float2 along = (ends[1].position.xy - ends[0].position.xy) * viewport;  // twice the length in pixels: only its direction counts
  const float size = length(along);
  if (size == 0.0) return;
  const float2 side = float2(-along.y, along.x) / size / viewport;  // half a pixel, in clip space (two units across)
  for (uint i = 0; i < 4; ++i) {
    Vertex corner = ends[i >> 1];
    corner.palette_row = ends[0].palette_row;
    corner.uvclamp = ends[0].uvclamp;
    corner.position.xy += (i & 1) != 0 ? side : -side;
    corners.Append(corner);
  }
}
