#include "Hooks.h"
#include "NativePreviewCompositor.h"
#include "PreviewCompositeMath.h"
#include "PreviewCompositeShader.h"
#include "PreviewCapturePolicy.h"
#include <REX/W32/D3D11.h>
#include <REX/W32/D3DCOMPILER.h>
#include <REX/W32/COMPTR.h>
#include <REX/W32/KERNEL32.h>
#include <new>

namespace NativePreviewCompositor {
    namespace W=REX::W32;
    struct State {
        W::ComPtr<W::ID3D11Device> device;
        W::ComPtr<W::ID3D11DeviceContext> deferred;
        W::ComPtr<W::ID3D11VertexShader> vs;
        W::ComPtr<W::ID3D11PixelShader> ps;
        W::ComPtr<W::ID3D11SamplerState> sampler;
        W::ComPtr<W::ID3D11RasterizerState> rasterizer;
        W::ComPtr<W::ID3D11Buffer> constants;
        W::ComPtr<W::ID3D11Texture2D> output;
        W::ComPtr<W::ID3D11RenderTargetView> rtv;
        W::ComPtr<W::ID3D11ShaderResourceView> srv;
        W::ComPtr<W::ID3D11Query> completion;
        std::uint32_t width=0,height=0,submitted=0;
        bool pending=false,failed=false;
    };
    void Reset(State*& s) {delete s;s=nullptr;}
    namespace {
        bool Initialize(State& s,W::ID3D11Device& device,std::uint32_t width,std::uint32_t height) {
            // No loader calls or compiler dependency on the default path.
            // Explicitly opt in; first experiment may incur shader creation cost.
            auto module=W::GetModuleHandleW(L"d3dcompiler_47.dll");
            if(!module) {REX::INFO("preview compositor: d3dcompiler_47 not already loaded");return false;}
            auto compile=reinterpret_cast<decltype(&W::D3DCompile)>(W::GetProcAddress(module,"D3DCompile"));
            if(!compile) return false;
            W::ComPtr<W::ID3DBlob> vsCode,psCode,error;
            const auto shader=PreviewCompositeShader::Source;
            constexpr auto size=sizeof(PreviewCompositeShader::Source)-1;
            auto build=[&](const char* entry,const char* profile,W::ComPtr<W::ID3DBlob>& code) {
                error.Reset();
                const auto hr=compile(shader,size,"TouchBoyPreview",nullptr,nullptr,entry,profile,
                    W::D3DCOMPILE_ENABLE_STRICTNESS,0,code.GetAddressOf(),error.GetAddressOf());
                if(hr<0 || !code.Get()) {
                    REX::INFO("preview compositor: shader {} compile failed {}",entry,static_cast<long>(hr));
                    return false;
                }
                return true;
            };
            if(!build("VSMain","vs_5_0",vsCode) || !build("PSMain","ps_5_0",psCode)) return false;
            s.device=&device;s.width=width;s.height=height;
            if(device.CreateDeferredContext(0,s.deferred.GetAddressOf())<0 ||
                device.CreateVertexShader(vsCode.Get()->GetBufferPointer(),vsCode.Get()->GetBufferSize(),
                    nullptr,s.vs.GetAddressOf())<0 ||
                device.CreatePixelShader(psCode.Get()->GetBufferPointer(),psCode.Get()->GetBufferSize(),
                    nullptr,s.ps.GetAddressOf())<0) return false;
            W::D3D11_SAMPLER_DESC sampler{};
            sampler.filter=W::D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            sampler.addressU=sampler.addressV=sampler.addressW=W::D3D11_TEXTURE_ADDRESS_CLAMP;
            sampler.maxAnisotropy=1;sampler.comparisonFunc=W::D3D11_COMPARISON_ALWAYS;
            sampler.maxLOD=0.f;
            W::D3D11_RASTERIZER_DESC rs{};
            rs.fillMode=W::D3D11_FILL_SOLID;rs.cullMode=W::D3D11_CULL_NONE;rs.depthClipEnable=1;
            W::D3D11_BUFFER_DESC cb{};
            cb.byteWidth=sizeof(PreviewCompositeMath::Params);cb.usage=W::D3D11_USAGE_DEFAULT;
            cb.bindFlags=W::D3D11_BIND_CONSTANT_BUFFER;
            W::D3D11_TEXTURE2D_DESC out{};
            out.width=width;out.height=height;out.mipLevels=out.arraySize=1;
            out.format=W::DXGI_FORMAT_R8G8B8A8_UNORM;
            out.sampleDesc.count=1;out.usage=W::D3D11_USAGE_DEFAULT;
            out.bindFlags=W::D3D11_BIND_RENDER_TARGET|W::D3D11_BIND_SHADER_RESOURCE;
            W::D3D11_QUERY_DESC query{};query.query=W::D3D11_QUERY_EVENT;
            if(device.CreateSamplerState(&sampler,s.sampler.GetAddressOf())<0 ||
                device.CreateRasterizerState(&rs,s.rasterizer.GetAddressOf())<0 ||
                device.CreateBuffer(&cb,nullptr,s.constants.GetAddressOf())<0 ||
                device.CreateTexture2D(&out,nullptr,s.output.GetAddressOf())<0 ||
                device.CreateRenderTargetView(s.output.Get(),nullptr,s.rtv.GetAddressOf())<0 ||
                device.CreateShaderResourceView(s.output.Get(),nullptr,s.srv.GetAddressOf())<0 ||
                device.CreateQuery(&query,s.completion.GetAddressOf())<0) return false;
            return s.deferred.Get() && s.vs.Get() && s.ps.Get() && s.sampler.Get() &&
                s.rasterizer.Get() && s.constants.Get() && s.output.Get() && s.rtv.Get() &&
                s.srv.Get() && s.completion.Get();
        }
    }
    const char* Submit(State*& s,W::ID3D11Device& device,W::ID3D11DeviceContext& immediate,
        W::ID3D11ShaderResourceView* outgoing,W::ID3D11ShaderResourceView* incoming,
        std::uint32_t width,std::uint32_t height,float direction,float progress,std::uint32_t now) {
        if(!outgoing || !incoming || !PreviewCapturePolicy::SafeShape(width,height,1,1,1,0,true))
            return "invalid private inputs";
        if(s && s->failed) return "disabled after initialization failure";
        if(s && s->pending) return "previous private draw pending";
        if(s && (s->device.Get()!=&device || s->width!=width || s->height!=height)) Reset(s);
        if(!s) {
            s=new(std::nothrow) State;
            if(!s) return "allocation failed";
            if(!Initialize(*s,device,width,height)) {
                // Release partial allocations immediately; remember failure until
                // the capture session resets. Never retry every animation frame.
                Reset(s);s=new(std::nothrow) State;if(s) s->failed=true;
                return "initialization failed";
            }
        }
        auto* ctx=s->deferred.Get();
        ctx->ClearState(); // PRIVATE deferred context, never immediate ClearState.
        auto params=PreviewCompositeMath::Transition(direction,progress);
        ctx->UpdateSubresource(s->constants.Get(),0,nullptr,&params,0,0);
        auto* rtv=s->rtv.Get();
        ctx->OMSetRenderTargets(1,&rtv,nullptr);
        constexpr float clear[4]{0,0,0,0};
        ctx->ClearRenderTargetView(rtv,clear);
        const W::D3D11_VIEWPORT viewport{0.f,0.f,float(width),float(height),0.f,1.f};
        ctx->RSSetViewports(1,&viewport);ctx->RSSetState(s->rasterizer.Get());
        ctx->OMSetBlendState(nullptr,nullptr,0xffffffffu);
        ctx->IASetPrimitiveTopology(W::D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(s->vs.Get(),nullptr,0);ctx->PSSetShader(s->ps.Get(),nullptr,0);
        W::ID3D11ShaderResourceView* views[]{outgoing,incoming};
        ctx->PSSetShaderResources(0,2,views);
        auto* sampler=s->sampler.Get();ctx->PSSetSamplers(0,1,&sampler);
        auto* cb=s->constants.Get();ctx->PSSetConstantBuffers(0,1,&cb);
        ctx->Draw(3,0);
        W::ComPtr<W::ID3D11CommandList> list;
        if(ctx->FinishCommandList(0,list.GetAddressOf())<0 || !list.Get()) {
            Reset(s);return "deferred recording failed";
        }
        // D3D11 restores immediate pipeline state, including previous bindings.
        // The only RTV addressed by this list belongs to Touch Boy.
        immediate.ExecuteCommandList(list.Get(),1);
        immediate.End(s->completion.Get());
        s->pending=true;s->submitted=now;
        return "private draw queued";
    }
    void Poll(State*& s,W::ID3D11DeviceContext& immediate,std::uint32_t now) {
        if(!s || !s->pending) return;
        W::BOOL complete=0;
        const auto hr=immediate.GetData(s->completion.Get(),&complete,sizeof(complete),W::D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if(hr==0 && complete) {
            s->pending=false;
            REX::INFO("preview compositor: private GPU draw completed after {} ms (pixels not inspected)",now-s->submitted);
        } else if(hr<0 || now-s->submitted>1500u) {
            REX::INFO("preview compositor: completion unavailable hr={} elapsed={}ms",static_cast<long>(hr),now-s->submitted);
            Reset(s);
        }
    }
}
