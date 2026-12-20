// Standalone DX11 environment self-check (not part of the runtime build).
// 1) D3D11CreateDevice (hardware, WARP fallback reported)
// 2) D3DCompileFromFile on the staged UAV VS/PS HLSL
// Prints one STATUS line per step; exit code 0 only if both pass.
#include <windows.h>
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <string>
#include <iostream>
#include <fstream>

static std::wstring ExeDir()
{
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p(buf);
    auto pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : p.substr(0, pos);
}

static bool CompileShader(const std::wstring &dir, const char *file, const char *entry, const char *target, std::string &err)
{
    std::wstring path = dir + L"\\shaders\\" + std::wstring(file, file + strlen(file));
    Microsoft::WRL::ComPtr<ID3DBlob> blob, errBlob;
    HRESULT hr = D3DCompileFromFile(path.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                     entry, target, 0, 0, &blob, &errBlob);
    if (FAILED(hr))
    {
        if (errBlob) err.assign(static_cast<const char *>(errBlob->GetBufferPointer()), errBlob->GetBufferSize());
        else err = "HRESULT 0x" + std::to_string(hr);
        return false;
    }
    return true;
}

int main()
{
    auto dir = ExeDir();
    std::wcout << L"[selfcheck] exe dir: " << dir << L"\n";

    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    D3D_FEATURE_LEVEL gotLevel = D3D_FEATURE_LEVEL_10_0;

    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                    D3D11_SDK_VERSION, &device, &gotLevel, &context);
    const char *driver = "HARDWARE";
    if (FAILED(hr))
    {
        wprintf(L"[selfcheck] hardware device failed (0x%08X), trying WARP\n", hr);
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2,
                                D3D11_SDK_VERSION, &device, &gotLevel, &context);
        driver = "WARP";
    }

    if (FAILED(hr))
    {
        std::cout << "[selfcheck] STATUS: D3D11CreateDevice FAILED 0x" << std::hex << hr << "\n";
        return 2;
    }
    std::cout << "[selfcheck] STATUS: device OK (" << driver << ", feature level 0x"
              << std::hex << gotLevel << ")\n";

    std::string err;
    bool vs = CompileShader(dir, "gs_uav_vs.hlsl", "vsMain", "vs_5_0", err);
    std::cout << "[selfcheck] STATUS: VS shader " << (vs ? "COMPILED" : ("FAILED: " + err)) << "\n";
    bool ps = CompileShader(dir, "gs_uav_ps.hlsl", "psMain", "ps_5_0", err);
    std::cout << "[selfcheck] STATUS: PS shader " << (ps ? "COMPILED" : ("FAILED: " + err)) << "\n";

    return (vs && ps) ? 0 : 3;
}
