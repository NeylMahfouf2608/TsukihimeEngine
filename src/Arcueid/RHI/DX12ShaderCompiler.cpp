#include "DX12ShaderCompiler.h"
#include <cassert>
#include <cstring>
#include <stdexcept>

namespace Arcueid::RHI::DX12 {

    DX12ShaderCompiler::~DX12ShaderCompiler() {
        Shutdown();
    }

    void DX12ShaderCompiler::Initialize(const std::vector<std::string>& searchPaths) {
        m_searchPaths = searchPaths;

        if (SLANG_FAILED(slang::createGlobalSession(m_globalSession.writeRef()))) {
            throw std::runtime_error("Failed to create Slang global session.");
        }
    }

    void DX12ShaderCompiler::Shutdown() noexcept {
        m_globalSession = nullptr;
        m_searchPaths.clear();
    }

    Slang::ComPtr<slang::ISession> DX12ShaderCompiler::CreateSession(std::string_view profile) const {
        assert(m_globalSession != nullptr);

        std::string profileStr(profile);
        slang::TargetDesc targetDesc{};
        targetDesc.format = SLANG_DXIL;
        targetDesc.profile = m_globalSession->findProfile(profileStr.c_str());

        std::vector<const char*> searchPathPtrs;
        searchPathPtrs.reserve(m_searchPaths.size());
        for (const auto& path : m_searchPaths) {
            searchPathPtrs.push_back(path.c_str());
        }

        slang::SessionDesc sessionDesc{};
        sessionDesc.targets = &targetDesc;
        sessionDesc.targetCount = 1;
        sessionDesc.searchPaths = searchPathPtrs.empty() ? nullptr : searchPathPtrs.data();
        sessionDesc.searchPathCount = static_cast<SlangInt>(searchPathPtrs.size());

        Slang::ComPtr<slang::ISession> session;
        if (SLANG_FAILED(m_globalSession->createSession(sessionDesc, session.writeRef()))) {
            throw std::runtime_error("Failed to create Slang compilation session.");
        }

        return session;
    }

    ShaderBytecode DX12ShaderCompiler::LinkAndExtractDXIL(slang::ISession* session, slang::IModule* module,
                                                          std::string_view entryPoint) const {
        std::string entryStr(entryPoint);
        Slang::ComPtr<slang::IEntryPoint> ep;
        if (SLANG_FAILED(module->findEntryPointByName(entryStr.c_str(), ep.writeRef())) || !ep) {
            throw std::runtime_error("Slang entry point not found: " + entryStr);
        }

        slang::IComponentType* components[] = {module, ep.get()};
        Slang::ComPtr<slang::IComponentType> composed;
        Slang::ComPtr<slang::IBlob> diagnostics;

        if (SLANG_FAILED(
                session->createCompositeComponentType(components, 2, composed.writeRef(), diagnostics.writeRef()))) {
            std::string msg =
                diagnostics ? static_cast<const char*>(diagnostics->getBufferPointer()) : "Unknown Slang link error.";
            throw std::runtime_error(msg);
        }

        Slang::ComPtr<slang::IComponentType> linked;
        if (SLANG_FAILED(composed->link(linked.writeRef(), diagnostics.writeRef()))) {
            std::string msg =
                diagnostics ? static_cast<const char*>(diagnostics->getBufferPointer()) : "Unknown Slang link error.";
            throw std::runtime_error(msg);
        }

        Slang::ComPtr<slang::IBlob> dxilBlob;
        if (SLANG_FAILED(linked->getEntryPointCode(0, 0, dxilBlob.writeRef(), diagnostics.writeRef()))) {
            std::string msg = diagnostics ? static_cast<const char*>(diagnostics->getBufferPointer())
                                          : "Failed to emit DXIL bytecode.";
            throw std::runtime_error(msg);
        }

        ShaderBytecode result;
        result.data.resize(dxilBlob->getBufferSize());
        std::memcpy(result.data.data(), dxilBlob->getBufferPointer(), result.data.size());
        return result;
    }

    ShaderBytecode DX12ShaderCompiler::CompileFromFile(std::string_view moduleName, std::string_view entryPoint,
                                                       std::string_view profile) const {
        auto session = CreateSession(profile);
        std::string nameStr(moduleName);

        Slang::ComPtr<slang::IBlob> diagnostics;
        slang::IModule* module = session->loadModule(nameStr.c_str(), diagnostics.writeRef());
        if (!module) {
            std::string msg = diagnostics ? static_cast<const char*>(diagnostics->getBufferPointer())
                                          : "Failed to load Slang module.";
            throw std::runtime_error(msg);
        }

        return LinkAndExtractDXIL(session.get(), module, entryPoint);
    }

    ShaderBytecode DX12ShaderCompiler::CompileFromSource(std::string_view moduleName, std::string_view sourceCode,
                                                         std::string_view entryPoint, std::string_view profile) const {
        auto session = CreateSession(profile);
        std::string nameStr(moduleName);
        std::string sourceStr(sourceCode);

        Slang::ComPtr<slang::IBlob> diagnostics;
        slang::IModule* module = session->loadModuleFromSourceString(nameStr.c_str(), (nameStr + ".slang").c_str(),
                                                                     sourceStr.c_str(), diagnostics.writeRef());

        if (!module) {
            std::string msg = diagnostics ? static_cast<const char*>(diagnostics->getBufferPointer())
                                          : "Failed to compile Slang source.";
            throw std::runtime_error(msg);
        }

        return LinkAndExtractDXIL(session.get(), module, entryPoint);
    }

    void DX12ShaderCompiler::AddSearchPath(const std::filesystem::path& path) {
        m_searchPaths.push_back(path.string());
    }
} // namespace Arcueid::RHI::DX12