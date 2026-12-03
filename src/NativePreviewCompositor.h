#pragma once
#include <cstdint>
namespace REX::W32 {
    struct ID3D11Device;
    struct ID3D11DeviceContext;
    struct ID3D11ShaderResourceView;
}
namespace NativePreviewCompositor {
    struct State;
    // Caller owns synchronization and validated device/context identities.
    // Only private SRVs may be supplied. No swapchain or engine output target.
    const char* Submit(State*& state,REX::W32::ID3D11Device& device,
        REX::W32::ID3D11DeviceContext& immediate,
        REX::W32::ID3D11ShaderResourceView* outgoing,
        REX::W32::ID3D11ShaderResourceView* incoming,
        std::uint32_t width,std::uint32_t height,float direction,
        float progress,std::uint32_t now);
    void Poll(State*& state,REX::W32::ID3D11DeviceContext& immediate,std::uint32_t now);
    void Reset(State*& state);
}
