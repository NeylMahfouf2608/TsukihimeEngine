struct MipConstants {
    uint srcTexIndex;
    uint dstTexIndex;
    uint samplerIndex;
    uint srcMipLevel;
    uint dstWidth;
    uint dstHeight;
    uint isSRGB;
    uint pad;
};
ConstantBuffer<MipConstants> gMip : register(b0);

float3 LinearToSRGB(float3 c) {
    float3 lo = c * 12.92;
    float3 hi = 1.055 * pow(max(c, 0.0), 1.0 / 2.4) - 0.055;
    return select(c <= 0.0031308, lo, hi);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void csMain(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= gMip.dstWidth || dtid.y >= gMip.dstHeight) {
        return;
    }

    Texture2D<float4> srcTex = ResourceDescriptorHeap[gMip.srcTexIndex];
    RWTexture2D<float4> dstTex = ResourceDescriptorHeap[gMip.dstTexIndex];
    SamplerState linearClamp = SamplerDescriptorHeap[gMip.samplerIndex];

    float2 uv = (float2(dtid.xy) + 0.5) / float2(gMip.dstWidth, gMip.dstHeight);
    float4 color = srcTex.SampleLevel(linearClamp, uv, float(gMip.srcMipLevel));

    if (gMip.isSRGB != 0) {
        color.rgb = LinearToSRGB(color.rgb);
    }

    dstTex[dtid.xy] = color;
}
