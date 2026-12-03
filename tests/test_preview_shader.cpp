// Standalone Windows software-renderer test. No game or GPU readback in the DLL.
#include "PreviewCompositeShader.h"
#include "PreviewCompositeMath.h"
#include <windows.h>
#include <d3dcompiler.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdint>
#include <cmath>
using Microsoft::WRL::ComPtr;

static int PixelTest(ID3DBlob* vsCode,ID3DBlob* psCode) {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
    if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,&level,1,D3D11_SDK_VERSION,
        dev.GetAddressOf(),nullptr,ctx.GetAddressOf()))) {
        std::fprintf(stderr,"WARP initialization failed\n");return 1;
    }
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    if(FAILED(dev->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,vs.GetAddressOf())) ||
       FAILED(dev->CreatePixelShader(psCode->GetBufferPointer(),psCode->GetBufferSize(),nullptr,ps.GetAddressOf()))) return 1;
    D3D11_TEXTURE2D_DESC td{};
    td.Width=td.Height=1;td.MipLevels=td.ArraySize=1;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count=1;td.Usage=D3D11_USAGE_DEFAULT;td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    // A half-transparent red layer and an opaque blue layer.
    const std::uint8_t red[]{255,0,0,128},blue[]{0,0,255,255};
    D3D11_SUBRESOURCE_DATA initA{red,4,4},initB{blue,4,4};
    ComPtr<ID3D11Texture2D> a,b,out,readback;
    ComPtr<ID3D11ShaderResourceView> av,bv;
    ComPtr<ID3D11RenderTargetView> rt;
    if(FAILED(dev->CreateTexture2D(&td,&initA,a.GetAddressOf())) ||
       FAILED(dev->CreateTexture2D(&td,&initB,b.GetAddressOf())) ||
       FAILED(dev->CreateShaderResourceView(a.Get(),nullptr,av.GetAddressOf())) ||
       FAILED(dev->CreateShaderResourceView(b.Get(),nullptr,bv.GetAddressOf()))) return 1;
    td.BindFlags=D3D11_BIND_RENDER_TARGET;
    if(FAILED(dev->CreateTexture2D(&td,nullptr,out.GetAddressOf())) ||
       FAILED(dev->CreateRenderTargetView(out.Get(),nullptr,rt.GetAddressOf()))) return 1;
    td.BindFlags=0;td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    if(FAILED(dev->CreateTexture2D(&td,nullptr,readback.GetAddressOf()))) return 1;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_ALWAYS;sd.MaxAnisotropy=1;
    ComPtr<ID3D11SamplerState> sampler;
    D3D11_RASTERIZER_DESC rs{};rs.FillMode=D3D11_FILL_SOLID;rs.CullMode=D3D11_CULL_NONE;rs.DepthClipEnable=TRUE;
    ComPtr<ID3D11RasterizerState> raster;
    D3D11_BUFFER_DESC cb{};cb.ByteWidth=sizeof(PreviewCompositeMath::Params);cb.Usage=D3D11_USAGE_DEFAULT;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> buffer;
    if(FAILED(dev->CreateSamplerState(&sd,sampler.GetAddressOf())) ||
       FAILED(dev->CreateRasterizerState(&rs,raster.GetAddressOf())) ||
       FAILED(dev->CreateBuffer(&cb,nullptr,buffer.GetAddressOf()))) return 1;
    D3D11_VIEWPORT vp{0,0,1,1,0,1};
    auto* target=rt.Get();auto* samp=sampler.Get();auto* constants=buffer.Get();
    ID3D11ShaderResourceView* views[]{av.Get(),bv.Get()};
    ctx->RSSetViewports(1,&vp);ctx->RSSetState(raster.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
    ctx->PSSetShaderResources(0,2,views);ctx->PSSetSamplers(0,1,&samp);
    ctx->PSSetConstantBuffers(0,1,&constants);
    // Endpoint, midpoint, endpoint: expected premultiplied RGBA8.
    const float progress[]{0.f,.5f,1.f};
    const int expected[][4]={{128,0,0,128},{64,0,128,192},{0,0,255,255}};
    for(int i=0;i<3;++i) {
        auto params=PreviewCompositeMath::Transition(1.f,progress[i]);
        ctx->UpdateSubresource(buffer.Get(),0,nullptr,&params,0,0);
        ctx->OMSetRenderTargets(1,&target,nullptr);ctx->Draw(3,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(readback.Get(),out.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if(FAILED(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&map))) return 1;
        auto* px=static_cast<const std::uint8_t*>(map.pData);
        bool ok=true;
        for(int k=0;k<4;++k) if(std::abs(int(px[k])-expected[i][k])>2) ok=false;
        std::printf("progress %.2f: %u %u %u %u (%s)\n",progress[i],
            unsigned(px[0]),unsigned(px[1]),unsigned(px[2]),unsigned(px[3]),ok?"PASS":"FAIL");
        ctx->Unmap(readback.Get(),0);
        if(!ok) return 1;
    }
    return 0;
}
int main() {
    ComPtr<ID3DBlob> shaders[2];
    for(int i=0;i<2;++i) {
        ComPtr<ID3DBlob> errors;
        const auto hr=D3DCompile(PreviewCompositeShader::Source,sizeof(PreviewCompositeShader::Source)-1,
            "TouchBoyPreview",nullptr,nullptr,i?"PSMain":"VSMain",i?"ps_5_0":"vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_WARNINGS_ARE_ERRORS,0,
            shaders[i].GetAddressOf(),errors.GetAddressOf());
        if(FAILED(hr) || !shaders[i].Get()) {
            if(errors.Get()) std::fwrite(errors->GetBufferPointer(),1,errors->GetBufferSize(),stderr);
            return 1;
        }
        std::printf("%s compiled (%zu bytes)\n",i?"PSMain":"VSMain",shaders[i]->GetBufferSize());
    }
    return PixelTest(shaders[0].Get(),shaders[1].Get());
}
