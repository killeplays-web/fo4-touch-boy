// Compile exactly the runtime shader with the Windows SDK compiler.
#include "PreviewCompositeShader.h"
#include <windows.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdio>

int main() {
    for(int i=0;i<2;++i) {
        Microsoft::WRL::ComPtr<ID3DBlob> code,errors;
        const auto hr=D3DCompile(PreviewCompositeShader::Source,sizeof(PreviewCompositeShader::Source)-1,
            "TouchBoyPreview",nullptr,nullptr,i?"PSMain":"VSMain",i?"ps_5_0":"vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_WARNINGS_ARE_ERRORS,0,
            code.GetAddressOf(),errors.GetAddressOf());
        if(FAILED(hr) || !code.Get()) {
            if(errors.Get()) std::fwrite(errors->GetBufferPointer(),1,errors->GetBufferSize(),stderr);
            return 1;
        }
        std::printf("%s compiled (%zu bytes)\n",i?"PSMain":"VSMain",code->GetBufferSize());
    }
    return 0;
}
