struct VertexOutput {
  float4 pos : SV_Position;
  float2 uv;
};

struct TonemapPC {
  float exposure;
  uint op; // 0 - None, 1 - ACES, 2 - Reinhard
};

[[vk::binding(0, 0)]]
Sampler2D gHdr;
[[vk::push_constant]]
TonemapPC gPush;

[shader("vertex")]
VertexOutput vertMain(uint id: SV_VertexID) {
  VertexOutput output;
  float2 uv = float2((id << 1) & 2, id & 2);
  output.uv = uv;
  output.pos = float4(uv * 2.0 - 1.0, 0.0, 1.0);
  return output;
}

float3 ACES(float3 x) { // Narkowicz fit
  return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

float3 LinearToSRGB(float3 c) {
  c = saturate(c);
  return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

[shader("fragment")]
float4 fragMain(VertexOutput i) : SV_Target {
  float3 hdr = gHdr.Sample(i.uv).rgb * gPush.exposure;
  float3 ldr = hdr;

  if (gPush.op == 1)
    ldr = ACES(hdr);
  else if (gPush.op == 2)
    ldr = hdr / (1.0 + hdr);

  return float4(LinearToSRGB(ldr), 1.0);
}
