#include "PBR.slang"

struct Vertex {
    float3 position;
    float3 normal;
    float2 uv;
};

struct Meshlet {
    uint vertexOffset;
    uint triangleOffset;
    uint vertexCount;
    uint triangleCount;
};

struct MeshletBounds {
    float3 center;
    float radius;
    float3 coneApex;
    uint packedCone;
};

struct InstanceData {
    float4x4 world;
};

struct MaterialData {
    float4 baseColorFactor;
    float metallicFactor;
    float roughnessFactor;
    float alphaCutoff;
    uint flags; // bit 0: doubleSided, bit 1: alphaMask

    uint albedoTexIndex;
    uint albedoSamplerIndex;
    uint normalTexIndex;
    uint normalSamplerIndex;

    uint metallicRoughnessTexIndex;
    uint metallicRoughnessSamplerIndex;
    uint pad0;
    uint pad1;
};

struct DrawConstants {
    uint vertexBufferIndex;
    uint meshletBufferIndex;
    uint meshletVerticesIndex;
    uint meshletTrianglesIndex;
    uint meshletBoundsIndex;
    uint instanceBufferIndex;
    uint materialBufferIndex;
    uint meshletOffset;
    uint meshletCount;
    uint instanceIndex;
    uint materialIndex;
    uint debugMeshlets;
};
ConstantBuffer<DrawConstants> gDraw : register(b0);

struct FrameConstants {
    float4x4 viewProj;
    float4 frustumPlanes[6];
    float4 cameraPos;
};
ConstantBuffer<FrameConstants> gFrame : register(b1);

struct MeshletPayload {
    uint meshletIndices[32];
};
groupshared MeshletPayload sPayload;

float ApplyGeometricSpecularAA(float3 worldNormal, float roughness) {
    float3 dndu = ddx(worldNormal);
    float3 dndv = ddy(worldNormal);
    float variance = 0.25 * (dot(dndu, dndu) + dot(dndv, dndv));
    float kernelRoughness2 = min(2.0 * variance, 0.18);
    return sqrt(clamp(roughness * roughness + kernelRoughness2, 0.0016, 1.0));
}

bool IsVisible(MeshletBounds b, float4x4 world, float maxScale, bool doubleSided) {
    float3 centerWS = mul(world, float4(b.center, 1.0)).xyz;
    float radiusWS = b.radius * maxScale;

    [unroll]
    for (uint i = 0; i < 6; ++i) {
        if (dot(gFrame.frustumPlanes[i].xyz, centerWS) + gFrame.frustumPlanes[i].w < -radiusWS) {
            return false;
        }
    }

    if (!doubleSided) {
        int4 unpacked = int4(
            int(b.packedCone << 24) >> 24,
            int(b.packedCone << 16) >> 24,
            int(b.packedCone << 8)  >> 24,
            int(b.packedCone)       >> 24
        );
        float4 cone = float4(unpacked) / 127.0;
        if (cone.w < 0.99) {
            float3 apexWS = mul(world, float4(b.coneApex, 1.0)).xyz;
            float3 axisWS = normalize(mul((float3x3)world, cone.xyz));
            float3 viewDir = normalize(apexWS - gFrame.cameraPos.xyz);
            if (dot(viewDir, axisWS) >= cone.w) {
                return false;
            }
        }
    }

    return true;
}

[shader("amplification")]
[WaveSize(32)]
[numthreads(32, 1, 1)]
void asMain(uint gtid : SV_GroupThreadID, uint gid : SV_GroupID) {
    StructuredBuffer<InstanceData> instances = ResourceDescriptorHeap[gDraw.instanceBufferIndex];
    StructuredBuffer<MaterialData> materials = ResourceDescriptorHeap[gDraw.materialBufferIndex];

    float4x4 world = instances[gDraw.instanceIndex].world;
    float sx = length(float3(world[0][0], world[1][0], world[2][0]));
    float sy = length(float3(world[0][1], world[1][1], world[2][1]));
    float sz = length(float3(world[0][2], world[1][2], world[2][2]));
    float maxScale = max(sx, max(sy, sz));
    bool doubleSided = (materials[gDraw.materialIndex].flags & 1u) != 0;

    uint localMeshlet = gid * 32 + gtid;
    bool visible = false;

    if (localMeshlet < gDraw.meshletCount) {
        StructuredBuffer<MeshletBounds> boundsBuf = ResourceDescriptorHeap[gDraw.meshletBoundsIndex];
        visible = IsVisible(boundsBuf[gDraw.meshletOffset + localMeshlet], world, maxScale, doubleSided);
    }

    if (visible) {
        uint outIndex = WavePrefixCountBits(visible);
        sPayload.meshletIndices[outIndex] = gDraw.meshletOffset + localMeshlet;
    }

    uint visibleCount = WaveActiveCountBits(visible);
    DispatchMesh(visibleCount, 1, 1, sPayload);
}

struct MSOutput {
    float4 position : SV_Position;
    float3 worldPos : POSITION0;
    float3 worldNormal : NORMAL0;
    float2 uv : TEXCOORD0;
    nointerpolation uint meshletID : COLOR1;
};

[shader("mesh")]
[numthreads(128, 1, 1)]
[outputtopology("triangle")]
void msMain(
    uint gtid : SV_GroupThreadID,
    uint gid : SV_GroupID,
    in payload MeshletPayload payload,
    out vertices MSOutput verts[64],
    out indices uint3 tris[124])
{
    StructuredBuffer<Meshlet> meshlets = ResourceDescriptorHeap[gDraw.meshletBufferIndex];
    StructuredBuffer<Vertex> vertices = ResourceDescriptorHeap[gDraw.vertexBufferIndex];
    StructuredBuffer<uint> meshletVertices = ResourceDescriptorHeap[gDraw.meshletVerticesIndex];
    StructuredBuffer<uint> meshletTriangles = ResourceDescriptorHeap[gDraw.meshletTrianglesIndex];
    StructuredBuffer<InstanceData> instances = ResourceDescriptorHeap[gDraw.instanceBufferIndex];

    uint globalMeshletID = payload.meshletIndices[gid];
    Meshlet m = meshlets[globalMeshletID];
    InstanceData inst = instances[gDraw.instanceIndex];

    SetMeshOutputCounts(m.vertexCount, m.triangleCount);

    if (gtid < m.vertexCount) {
        uint vertexIndex = meshletVertices[m.vertexOffset + gtid];
        Vertex v = vertices[vertexIndex];
        float4 worldPos = mul(inst.world, float4(v.position, 1.0));
        verts[gtid].position = mul(gFrame.viewProj, worldPos);
        verts[gtid].worldPos = worldPos.xyz;
        verts[gtid].worldNormal = normalize(mul((float3x3)inst.world, v.normal));
        verts[gtid].uv = v.uv;
        verts[gtid].meshletID = globalMeshletID;
    }

    if (gtid < m.triangleCount) {
        uint packed = meshletTriangles[m.triangleOffset + gtid];
        tris[gtid] = uint3(packed & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF);
    }
}

float3 MeshletColor(uint id) {
    uint hash = id * 747796405u + 2891336453u;
    hash = ((hash >> ((hash >> 28u) + 4u)) ^ hash) * 277803737u;
    hash = (hash >> 22u) ^ hash;
    return float3(
        float(hash & 0xFFu) / 255.0,
        float((hash >> 8u) & 0xFFu) / 255.0,
        float((hash >> 16u) & 0xFFu) / 255.0
    );
}

[shader("pixel")]
float4 psMain(MSOutput input, bool isFrontFace : SV_IsFrontFace) : SV_Target {
    StructuredBuffer<MaterialData> materials = ResourceDescriptorHeap[gDraw.materialBufferIndex];
    MaterialData mat = materials[gDraw.materialIndex];

    float4 baseColor = mat.baseColorFactor;
    if (mat.albedoTexIndex != 0xFFFFFFFFu) {
        Texture2D albedoTex = ResourceDescriptorHeap[mat.albedoTexIndex];
        SamplerState samp = SamplerDescriptorHeap[mat.albedoSamplerIndex];
        baseColor *= albedoTex.Sample(samp, input.uv);
    }

    if ((mat.flags & 2u) != 0 && baseColor.a < mat.alphaCutoff) {
        discard;
    }

    float3 geomN = normalize(input.worldNormal);
    if (!isFrontFace) {
        geomN = -geomN;
    }

    float3 N = geomN;
    if (mat.normalTexIndex != 0xFFFFFFFFu) {
        Texture2D normalTex = ResourceDescriptorHeap[mat.normalTexIndex];
        SamplerState samp = SamplerDescriptorHeap[mat.normalSamplerIndex];
        float3 mapN = normalTex.Sample(samp, input.uv).xyz * 2.0 - 1.0;
        N = PerturbNormal(geomN, input.worldPos, input.uv, mapN);
    }

    float roughness = mat.roughnessFactor;
    float metallic = mat.metallicFactor;
    if (mat.metallicRoughnessTexIndex != 0xFFFFFFFFu) {
        Texture2D mrTex = ResourceDescriptorHeap[mat.metallicRoughnessTexIndex];
        SamplerState samp = SamplerDescriptorHeap[mat.metallicRoughnessSamplerIndex];
        float4 mr = mrTex.Sample(samp, input.uv);
        roughness *= mr.g;
        metallic *= mr.b;
    }
    roughness = clamp(roughness, 0.04, 1.0);
    roughness = ApplyGeometricSpecularAA(geomN, roughness);

    if (gDraw.debugMeshlets != 0) {
        float3 Ldbg = normalize(float3(0.4, 0.9, -0.3));
        float ndotl = saturate(dot(N, Ldbg)) * 0.8 + 0.2;
        return float4(MeshletColor(input.meshletID) * ndotl, 1.0);
    }

    float3 V = normalize(gFrame.cameraPos.xyz - input.worldPos);
    float3 L = normalize(float3(0.35, 0.92, -0.2));
    float3 sunRadiance = float3(3.2, 3.0, 2.7);
    float3 Lo = EvaluateDirectionalPBR(N, V, L, baseColor.rgb, metallic, roughness, sunRadiance);

    float3 skyColor = float3(0.18, 0.22, 0.30);
    float3 groundColor = float3(0.08, 0.07, 0.06);
    float3 ambient = lerp(groundColor, skyColor, N.y * 0.5 + 0.5) * baseColor.rgb * (1.0 - metallic * 0.5);

    float3 color = ACESFilm(Lo + ambient);
    color = pow(color, 1.0 / 2.2);
    return float4(color, 1.0);
}