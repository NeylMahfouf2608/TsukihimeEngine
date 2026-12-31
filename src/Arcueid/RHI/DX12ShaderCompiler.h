#pragma once

#include <slang.h>
#include <slang-com-ptr.h>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <filesystem>

namespace Arcueid::RHI::DX12 {

    struct ShaderBytecode {
        std::vector<uint8_t> data;

        [[nodiscard]] bool IsValid() const noexcept { return !data.empty(); }
        [[nodiscard]] const void* GetBufferPointer() const noexcept { return data.data(); }
        [[nodiscard]] size_t GetBufferSize() const noexcept { return data.size(); }
    };

    class DX12ShaderCompiler {
    public:
        DX12ShaderCompiler() = default;
        ~DX12ShaderCompiler();

        DX12ShaderCompiler(const DX12ShaderCompiler&) = delete;
        DX12ShaderCompiler& operator=(const DX12ShaderCompiler&) = delete;

        void Initialize(const std::vector<std::string>& searchPaths = {});
        void Shutdown() noexcept;

        [[nodiscard]] ShaderBytecode CompileFromFile(std::string_view moduleName, std::string_view entryPoint,
                                                     std::string_view profile = "sm_6_6") const;

        [[nodiscard]] ShaderBytecode CompileFromSource(std::string_view moduleName, std::string_view sourceCode,
                                                       std::string_view entryPoint,
                                                       std::string_view profile = "sm_6_6") const;
        void AddSearchPath(const std::filesystem::path& path);

    private:
        [[nodiscard]] Slang::ComPtr<slang::ISession> CreateSession(std::string_view profile) const;
        [[nodiscard]] ShaderBytecode LinkAndExtractDXIL(slang::ISession* session, slang::IModule* module,
                                                        std::string_view entryPoint) const;

        Slang::ComPtr<slang::IGlobalSession> m_globalSession;
        std::vector<std::string> m_searchPaths;
    };

} // namespace Arcueid::RHI::DX12