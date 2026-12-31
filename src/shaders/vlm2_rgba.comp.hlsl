// VLM-2's HD canvas (half-float pixel-register values: Y << 6, (Cr - 128) << 6, (Cb - 128) << 6) to RGBA8, as
// HdRenderer::Rgba: video-range YCrCb (BT.601) to RGB.
// Storage buffers are ByteAddressBuffers: SDL's D3D12 backend makes every storage-buffer view RAW (stride 0), and a
// StructuredBuffer read through a raw view is undefined - NVIDIA computes the address itself, other drivers (AMD)
// take the stride from the view and read element 0 everywhere (a black picture).
ByteAddressBuffer Pic : register(t0, space0);  // half floats Y Cr Cb -, 8 bytes a pixel
RWTexture2D<unorm float4> Out : register(u0, space1);
cbuffer Frame : register(b0, space2) {
  uint4 size;  // w h
  float4 tone; // colour, bright, vignette (vlm2_tone.h)
};

[numthreads(16, 16, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  if (id.x >= size.x || id.y >= size.y) return;
  const uint2 h = Pic.Load2((id.y * size.x + id.x) * 8);
  const float4 s = float4(f16tof32(h.x), f16tof32(h.x >> 16), f16tof32(h.y), 0);
  const float Y = saturate((s.x * (1.0 / 64) - 16) * (1.0 / 219));
  const float cr = saturate((s.y * (1.0 / 64) + 112) * (1.0 / 224)) - 0.5;
  const float cb = saturate((s.z * (1.0 / 64) + 112) * (1.0 / 224)) - 0.5;
  const float3 rgb = float3(Y + 1.402 * cr, Y - 0.34413 * cb - 0.714136 * cr, Y + 1.772 * cb);
  if (tone.x == 1 && tone.y == 1 && tone.z == 0) {
    Out[id.xy] = float4(saturate(rgb), 1);
    return;
  }
  const float2 d = (float2(id.xy) + 0.5) / float2(size.xy) * 2 - 1;
  const float s1 = saturate((sqrt(d.x * d.x + d.y * d.y) - 0.3) / 0.9);
  const float k = tone.y * (1 - tone.z * s1 * s1 * (3 - 2 * s1));
  Out[id.xy] = float4(saturate((Y + (saturate(rgb) - Y) * tone.x) * k), 1);
}
