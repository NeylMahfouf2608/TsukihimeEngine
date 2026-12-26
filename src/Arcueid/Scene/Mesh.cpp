#include "Mesh.h"
#include <meshoptimizer.h>
#include <cmath>
#include <numbers>

namespace Arcueid::Scene {



    using namespace RHI::DX12;

    void GenerateUVSphere(
        float radius,
        uint32_t slices,
        uint32_t stacks,
        std::vector<Vertex>& outVertices,
        std::vector<uint32_t>& outIndices) {
        outVertices.clear();
        outIndices.clear();

        constexpr float pi = std::numbers::pi_v<float>;

        for (uint32_t stack = 0; stack <= stacks; ++stack) {
            const float v = static_cast<float>(stack) / static_cast<float>(stacks);
            const float phi = v * pi;

            for (uint32_t slice = 0; slice <= slices; ++slice) {
                const float u = static_cast<float>(slice) / static_cast<float>(slices);
                const float theta = u * 2.0f * pi;

                const float nx = std::sin(phi) * std::cos(theta);
                const float ny = std::cos(phi);
                const float nz = std::sin(phi) * std::sin(theta);

                outVertices.push_back({
                    { nx * radius, ny * radius, nz * radius },
                    { nx, ny, nz},
                    {u,v}
                    });
            }
        }

        const uint32_t ring = slices + 1;
        for (uint32_t stack = 0; stack < stacks; ++stack) {
            for (uint32_t slice = 0; slice < slices; ++slice) {
                const uint32_t a = stack * ring + slice;
                const uint32_t b = a + ring;
                const uint32_t c = b + 1;
                const uint32_t d = a + 1;

                outIndices.push_back(a);
                outIndices.push_back(d);
                outIndices.push_back(b);

                outIndices.push_back(d);
                outIndices.push_back(c);
                outIndices.push_back(b);
            }
        }
    }

}