#include "Hooks.h"
#include "Config.h"
#include "NativePreviewProbe.h"
#include "NativePreviewCompositor.h"
#include <atomic>
#include "PreviewCapturePolicy.h"
#include <RE/B/BSGraphics.h>
#include <RE/I/Interface3D.h>
#include <RE/I/Inventory3DManager.h>
#include <RE/M/Main.h>
#include <REX/W32/D3D11_4.h>
#include <REX/W32/COMPTR.h>
#include <REX/W32/KERNEL32.h>

// Research-only retention. Source identity is a candidate, not proof of
// item-only pixels or producer completion. Never display the captured image,
// modify engine resources, change context protection, or install a D3D hook.
namespace NativePreviewProbe {
    namespace {
        namespace W=REX::W32;
        using Renderer=RE::Interface3D::Renderer;
        using Policy=PreviewCapturePolicy::AttemptGate;
        struct TryRendererLock {
            W::CRITICAL_SECTION* lock;
            bool held;
            explicit TryRendererLock(RE::BSGraphics::RendererData& data):
                lock(&data.rendererLock.criticalSection),held(W::TryEnterCriticalSection(lock)) {}
            ~TryRendererLock(){if(held) W::LeaveCriticalSection(lock);}
            TryRendererLock(const TryRendererLock&)=delete;
            TryRendererLock& operator=(const TryRendererLock&)=delete;
        };
        // Explicit releases on UI exit/device change. No COM teardown in a
        // static destructor (DLL loader lock). Keep at most one private texture.
        struct State {
            RE::IMenu* menu=nullptr;
            const void* movie=nullptr;
            W::ID3D11Device* device=nullptr; // compared only; texture owns device lifetime
            W::ID3D11Texture2D* texture=nullptr;
            W::ID3D11ShaderResourceView* view=nullptr;
            NativePreviewCompositor::State* compositor=nullptr;
            W::D3D11_TEXTURE2D_DESC desc{};
            Policy attempted;
            std::uint32_t lastReport=0;
            bool reported=false;
            bool valid=false;
            bool fusion=false,map=false;
            bool surfaceAttempted=false;
            const void* observedSurface=nullptr;
            const void* observedTexture=nullptr;
            int observedSlot=-1;
            std::uint32_t observedCount=0;
        } g;
        void ReleaseTexture() {
            NativePreviewCompositor::Reset(g.compositor);
            if(g.view) g.view->Release();
            if(g.texture) g.texture->Release();
            g.view=nullptr;g.texture=nullptr;g.device=nullptr;g.desc={};g.valid=false;
        }
        void Reset() {ReleaseTexture();g={};}
        bool RGBA8(W::DXGI_FORMAT f) {
            return f==W::DXGI_FORMAT_R8G8B8A8_UNORM || f==W::DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
                f==W::DXGI_FORMAT_B8G8R8A8_UNORM || f==W::DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        }
        bool SameShape(const W::D3D11_TEXTURE2D_DESC& a,const W::D3D11_TEXTURE2D_DESC& b) {
            return a.width==b.width && a.height==b.height && a.format==b.format &&
                a.mipLevels==b.mipLevels && a.arraySize==b.arraySize &&
                a.sampleDesc.count==b.sampleDesc.count && a.sampleDesc.quality==b.sampleDesc.quality;
        }
        bool BoundAsOutput(W::ID3D11DeviceContext& context,W::ID3D11Texture2D* source) {
            W::ID3D11RenderTargetView* outputs[8]{};
            context.OMGetRenderTargets(8,outputs,nullptr);
            bool bound=false;
            for(auto* out:outputs) {
                if(!out) continue;
                W::ComPtr<W::ID3D11Resource> resource;
                out->GetResource(resource.GetAddressOf());
                if(resource.Get()==static_cast<W::ID3D11Resource*>(source)) bound=true;
                out->Release();
            }
            return bound;
        }
        template<class View>
        bool References(View* view,W::ID3D11Texture2D* texture) {
            if(!view || !texture) return false;
            W::ComPtr<W::ID3D11Resource> resource;
            view->GetResource(resource.GetAddressOf());
            return resource.Get()==static_cast<W::ID3D11Resource*>(texture);
        }
        bool ContextReady(RE::BSGraphics::RendererData& data) {
            if(!data.initialized || !data.device || !data.context) return false;
            if(data.device->GetDeviceRemovedReason()<0 ||
                (data.device->GetCreationFlags()&W::D3D11_CREATE_DEVICE_SINGLETHREADED) ||
                data.context->GetType()!=W::D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
            W::ComPtr<W::ID3D11Multithread> mt;
            if(data.context->QueryInterface(W::IID_ID3D11Multithread,
                reinterpret_cast<void**>(mt.GetAddressOf()))<0 ||
                !mt.Get() || !mt.Get()->GetMultithreadProtected()) return false;
            W::ComPtr<W::ID3D11Device> ctxDevice;
            data.context->GetDevice(ctxDevice.GetAddressOf());
            return ctxDevice.Get()==data.device;
        }
        const char* CopyCandidate(RE::BSGraphics::RendererData& data,Renderer& item,Renderer& menu,std::uint32_t now,bool physical=false) {
            if(!data.initialized || !data.device || !data.context) return "device unavailable";
            auto* device=data.device;auto* context=data.context;
            if(device->GetCreationFlags()&W::D3D11_CREATE_DEVICE_SINGLETHREADED) return "single-threaded device";
            if(device->GetDeviceRemovedReason()<0) {ReleaseTexture();return "device removed";}
            if(context->GetType()!=W::D3D11_DEVICE_CONTEXT_IMMEDIATE) return "not immediate context";
            W::ComPtr<W::ID3D11Multithread> mt;
            if(context->QueryInterface(W::IID_ID3D11Multithread,reinterpret_cast<void**>(mt.GetAddressOf()))<0 ||
                !mt.Get() || !mt.Get()->GetMultithreadProtected()) return "context protection unavailable";
            // The engine lock is already held; never turn protection on or
            // explicitly Enter the D3D lock while holding the engine lock.
            W::ComPtr<W::ID3D11Device> ctxDevice;
            context->GetDevice(ctxDevice.GetAddressOf());
            if(ctxDevice.Get()!=device) return "context/device mismatch";
            const int slot=item.customRenderTarget;
            if(!PreviewCapturePolicy::ValidTarget(slot)) return "invalid target slot";
            auto& target=data.renderTargets[slot];
            auto* source=target.texture;
            if(!source) return "target absent";
            if(physical) {
                if(!References(target.rtView,source) || !References(target.srView,source))
                    return "physical target views disagree";
                for(auto& window:data.renderWindow) {
                    if(source==window.swapChainRenderTarget.texture ||
                        source==window.swapChainRenderTarget.copyTexture) return "aliases swapchain";
                }
            } else for(int other:{menu.customRenderTarget,menu.customSwapTarget}) {
                if(PreviewCapturePolicy::ValidTarget(other) &&
                    (source==data.renderTargets[other].texture || source==data.renderTargets[other].copyTexture))
                    return "aliased menu texture";
            }
            W::ComPtr<W::ID3D11Device> sourceDevice;
            source->GetDevice(sourceDevice.GetAddressOf());
            if(sourceDevice.Get()!=device) return "source/device mismatch";
            W::D3D11_TEXTURE2D_DESC desc{};
            source->GetDesc(&desc);
            if(!PreviewCapturePolicy::SafeShape(desc.width,desc.height,desc.mipLevels,desc.arraySize,
                desc.sampleDesc.count,desc.sampleDesc.quality,RGBA8(desc.format)) ||
                desc.usage!=W::D3D11_USAGE_DEFAULT || desc.cpuAccessFlags || desc.miscFlags)
                return "unsupported format/shape/usage";
            if(BoundAsOutput(*context,source) || target.uaView) return "source currently bound as RTV or has UAV";
            if(g.texture && (g.device!=device || !SameShape(g.desc,desc))) ReleaseTexture();
            if(!g.texture) {
                auto copyDesc=desc;
                copyDesc.bindFlags=W::D3D11_BIND_SHADER_RESOURCE;
                W::ComPtr<W::ID3D11Texture2D> texture;
                W::ComPtr<W::ID3D11ShaderResourceView> view;
                if(device->CreateTexture2D(&copyDesc,nullptr,texture.GetAddressOf())<0 || !texture.Get())
                    return "texture allocation failed";
                if(device->CreateShaderResourceView(texture.Get(),nullptr,view.GetAddressOf())<0 || !view.Get())
                    return "SRV allocation failed";
                g.texture=texture.Detach();g.view=view.Detach();g.desc=desc;g.device=device;
            }
            context->CopyResource(g.texture,source);
            // CopyResource queues GPU work; successful submission is NOT a
            // completion fence or evidence of visible/correct pixels.
            if(device->GetDeviceRemovedReason()<0) {ReleaseTexture();return "device removed after copy";}
            g.valid=true;
            REX::INFO("preview probe: {} GPU copy queued {}x{} format={} bytes={} (not displayed, content unverified)",
                physical?"physical surface":"inventory",desc.width,desc.height,int(desc.format),std::uint64_t(desc.width)*desc.height*4);
            if(Config::Get().slideGPUComposite) {
                // Exercise both shader slots using the same private capture.
                // Do not sample a second unverified live engine render target.
                const auto* result=NativePreviewCompositor::Submit(g.compositor,*device,*context,
                    g.view,g.view,desc.width,desc.height,1.f,.5f,now);
                REX::INFO("preview compositor: duplicate-source smoke test {}",result);
            }
            return "queued";
        }
    }

    void Tick(RE::IMenu* menu,RE::Inventory3DManager* inventory,std::uint32_t serial,
        bool active,bool outgoingUnmodified,std::uint32_t now) {
        const auto& cfg=Config::Get();
        if(!cfg.slideRendererDiagnostics && !cfg.slideGPUProbe) return;
        auto* main=RE::Main::GetSingleton();
        if(!main || main->threadID!=W::GetCurrentThreadId()) {
            static std::atomic_flag warned{};
            if(menu && !warned.test_and_set())
                REX::INFO("preview probe: skipped on non-main thread actual={} expected={}",W::GetCurrentThreadId(),main?main->threadID:0);
            return;
        }
        if(!menu || !menu->uiMovie) {if(g.menu) Reset();return;}
        if(g.menu!=menu || g.movie!=menu->uiMovie.get()) {
            Reset();g.menu=menu;g.movie=menu->uiMovie.get();
            g.fusion=W::GetModuleHandleW(L"FusionFramework.dll")!=nullptr;
            g.map=W::GetModuleHandleW(L"FusionMap.dll")!=nullptr;
            REX::INFO("preview probe: session begin FusionFramework={} FusionMap={} retentionOptIn={} (no private calls or hooks)",
                g.fusion,g.map,cfg.slideGPUProbe);
        }
        if(!active) g.valid=false;
        const bool attempt=cfg.slideGPUProbe && !cfg.slidePhysicalCapture && active && outgoingUnmodified && g.attempted.Take(serial);
        const bool report=!g.reported || now-g.lastReport>=1000;
        if(!attempt && !report && !g.texture && !g.compositor) return;
        auto* item=inventory && !inventory->str3DRendererName.empty() ?
            Renderer::GetByName(inventory->str3DRendererName):nullptr;
        auto* surface=!menu->customRendererName.empty()?Renderer::GetByName(menu->customRendererName):nullptr;
        const bool separate=item && surface && item!=surface &&
            item->offscreenElement && item->offscreenElement.get()!=surface->offscreenElement.get() &&
            item->offscreenElement.get()!=surface->screenAttachedElementRoot.get() &&
            item->offscreenElement.get()!=surface->worldAttachedElementRoot.get() &&
            PreviewCapturePolicy::SeparateTarget(item->customRenderTarget,item->customSwapTarget,
                surface->customRenderTarget,surface->customSwapTarget);
        if(report) {
            g.reported=true;g.lastReport=now;
            REX::INFO("preview probe: itemRenderer='{}' menuRenderer='{}' same={} target={}/{} menuTarget={}/{} distinctCandidate={} itemLoaded={} pending={} offscreen={} root={}",
                inventory?inventory->str3DRendererName.c_str():"",menu->customRendererName.c_str(),
                item && item==surface,item?item->customRenderTarget:-1,item?item->customSwapTarget:-1,
                surface?surface->customRenderTarget:-1,surface?surface->customSwapTarget:-1,separate,
                inventory && inventory->itemBase && inventory->loadedModels.size()>0,
                inventory && inventory->queueShowItem,item && item->offscreen3DEnabled,
                item?static_cast<const void*>(item->offscreenElement.get()):nullptr);
        }
        // Observe physical surface independently of inventory isolation.
        if(cfg.slideRendererDiagnostics || cfg.slidePhysicalCapture) {
            if(report || (cfg.slidePhysicalCapture && g.compositor)) {
                auto* data=RE::BSGraphics::GetRendererData();
                if(data && data->initialized) {
                    TryRendererLock lock(*data);
                    if(lock.held && ContextReady(*data)) {
                        if(g.texture && g.device!=data->device) ReleaseTexture();
                        if(cfg.slidePhysicalCapture && g.compositor)
                            NativePreviewCompositor::Poll(g.compositor,*data->context,now);
                        if(report && surface) {
                            const int slot=surface->customRenderTarget;
                            const bool valid=PreviewCapturePolicy::ValidTarget(slot);
                            auto* texture=valid?data->renderTargets[slot].texture:nullptr;
                            const bool views=texture && References(data->renderTargets[slot].rtView,texture) &&
                                References(data->renderTargets[slot].srView,texture);
                            W::D3D11_TEXTURE2D_DESC desc{};
                            if(texture) texture->GetDesc(&desc);
                            REX::INFO("physical surface: name='{}' mode={} effect={} target={}/{} geometryCount={} worldRoot={} screenRoot={} premult={}/{} texture={} viewsMatch={} {}x{} format={}",
                                surface->name.c_str(),surface->screenmode.underlying(),surface->postfx.underlying(),
                                slot,surface->customSwapTarget,surface->displayGeometry.size(),
                                static_cast<const void*>(surface->worldAttachedElementRoot.get()),
                                static_cast<const void*>(surface->screenAttachedElementRoot.get()),
                                surface->usePremultAlpha,surface->useFullPremultAlpha,static_cast<void*>(texture),
                                views,desc.width,desc.height,int(desc.format));
                            const bool candidate=surface->enabled && views &&
                                surface->screenmode==RE::Interface3D::ScreenMode::kWorldAttached &&
                                surface->displayGeometry.size()>0 && surface->worldAttachedElementRoot.get();
                            if(candidate && g.observedSurface==surface && g.observedTexture==texture && g.observedSlot==slot)
                                g.observedCount=2;
                            else {g.observedSurface=surface;g.observedTexture=texture;g.observedSlot=slot;g.observedCount=candidate?1u:0u;}
                            if(cfg.slidePhysicalCapture && !g.surfaceAttempted && !active && !g.map && candidate && g.observedCount>=2) {
                                g.surfaceAttempted=true;
                                REX::INFO("physical surface: one-shot private retention result={}",
                                    CopyCandidate(*data,*surface,*surface,now,true));
                            }
                        } else if(report) g.observedCount=0;
                    } else if(report) {
                        g.observedCount=0;
                        REX::INFO("physical surface: protected context or renderer lock unavailable");
                    }
                } else if(report) g.observedCount=0;
            }
            if(cfg.slidePhysicalCapture) return;
        }
        if(!attempt && !g.texture) return;
        if(attempt) g.valid=false;
        // Fusion Map owns additional Pip-Boy surfaces; leave its active
        // installation in diagnostics-only mode until its ordering is tested.
        const char* reject=nullptr;
        if(g.map) reject="FusionMap loaded";
        else if(!separate || !item->enabled || !item->offscreen3DEnabled) reject="no distinct enabled offscreen candidate";
        else if(!inventory || !inventory->itemBase || !inventory->loadedModels.size() ||
            inventory->queueShowItem || inventory->loadTask.get() || inventory->disableInputUserCount>0)
            reject="inventory not settled";
        if(reject) {
            if(g.texture) ReleaseTexture();
            if(attempt) REX::INFO("preview probe: skipped serial={} reason={}",serial,reject);
            return;
        }
        auto* data=RE::BSGraphics::GetRendererData();
        if(!data || !data->initialized) {
            ReleaseTexture();
            if(attempt) REX::INFO("preview probe: skipped serial={} no initialized renderer",serial);
            return;
        }
        TryRendererLock lock(*data);
        if(!lock.held) {
            if(attempt) REX::INFO("preview probe: skipped serial={} renderer busy",serial);
            return;
        }
        if(g.texture && (g.device!=data->device || !data->device ||
            data->device->GetDeviceRemovedReason()<0)) ReleaseTexture();
        if(g.compositor && data->context && data->device && g.device==data->device && ContextReady(*data))
            NativePreviewCompositor::Poll(g.compositor,*data->context,now);
        if(attempt) REX::INFO("preview probe: serial={} result={}",serial,CopyCandidate(*data,*item,*surface,now));
    }
}
