#pragma once
#include <dxgi.h>
#include <cstdlib>
#include <initializer_list>
#include <cwchar>

namespace pmcs {
inline bool is_nvidia(UINT vendor, const wchar_t* name) {
    return vendor == 0x10DE || (name && std::wcsstr(name, L"NVIDIA"));
}
inline bool has_nvidia_adapter() {
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))))
        return false;
    bool found = false;
    for (UINT i = 0; !found; ++i) {
        IDXGIAdapter1* adapter = nullptr;
        if (FAILED(factory->EnumAdapters1(i, &adapter))) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)))
            found = is_nvidia(desc.VendorId, desc.Description);
        adapter->Release();
    }
    factory->Release();
    return found;
}

// Before SDL loads Vulkan, including on hybrid systems with an integrated display.
inline void configure_nvidia(bool detected) {
    if (!detected) return;
    auto fallback = [](const char* name, const char* value) {
        if (!std::getenv(name)) _putenv_s(name, value);
    };
    fallback("VK_LOADER_LAYERS_DISABLE", "implicit");
    for (auto key : {"PMCS_VK_RECORD_WORKER", "PMCS_VK_ASYNC_PIPELINES", "PMCS_VK_ASYNC_SHADERS",
                     "PMCS_VK_REUSE_UNIFORM_SNAPSHOTS", "PMCS_VK_REUSE_FEEDBACK_IMAGES",
                     "PMCS_VK_PIPELINE_LOOKASIDE", "PMCS_VK_DESCRIPTOR_RANKS",
                     "PMCS_VK_SKIP_REDUNDANT_BINDS", "PMCS_VK_SHADER_ADDRESS_MEMO",
                     "PMCS_VK_FETCH_MEMO", "PMCS_VK_SPECIALIZE_INDICES", "PMCS_VK_SHADER_STATE_MEMO",
                     "PMCS_VK_SKIP_VERTEX_BINDS", "PMCS_VK_SAMPLER_MEMO", "PMCS_VK_SPARSE_HASH_MEMO",
                     "PMCS_VK_SHADER_KEY_DIRTY", "PMCS_VK_REUSE_VERTEX_SNAPSHOTS",
                     "PMCS_VK_VERTEX_HISTORY_REUSE", "PMCS_VK_BATCH_RUNS", "PMCS_VK_INDEX_RUNS"})
        fallback(key, "0");
    fallback("PMCS_VK_NO_VERTEX_REUSE", "1");
}
}
