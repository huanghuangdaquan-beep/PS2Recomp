// PS2X DX11 classic-frame present (PERF-DX11P).
//
// Replaces the Vulkan swapchain blit in ps2xSdlPresent() with a Direct3D 11
// path: RGBA frame -> dynamic texture -> letterboxed fullscreen triangle ->
// IDXGISwapChain::Present. For GPUs without Vulkan drivers (Intel HD 4400)
// this removes the software-Vulkan (lavapipe) present cost (~51 ms/frame).
//
// Env:
//   PS2X_DX11=1                   enable (checked by ps2x_dx11_present_active)
//   PS2X_DX11_PRESENT_INTERVAL=N  DXGI sync interval, default 1 (0 = no wait)
//
// The window itself is still created with SDL_WINDOW_VULKAN and the Vulkan
// device stays initialized (rdgfx/fsr paths untouched); only the classic
// frame blit + Present is rerouted. If D3D11 init fails, ps2x_dx11_present_rgba
// returns 0 and the caller falls back to the Vulkan path.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <mutex>
#include <string>

extern "C" void *ps2xSdlGetNativeWindowHandle(); // ps2_sdl_platform.cpp
// Player-visible renderer failure notice (title bar + renderer_failure.txt),
// implemented in ps2_sdl_platform.cpp. Deduped per stage there.
extern "C" void ps2xRendererFailureNotice(const char *stage, const char *detail);

// stderr is routed to NUL unless PS2X_VERBOSE_LOG=1 (ps2_runtime.cpp initStderrRedirection),
// so route DX11 present diagnostics through ps2xSafeLog (writes to the saved real stderr).
extern void ps2xSafeLog(const char *fmt, ...);

// C++ linkage: defined in config/ps2x_config.cpp:459 (no extern "C").
// Mirrors the aspect-mode lookup used by the Vulkan blit in ps2_sdl_platform.cpp.
int ps2xGfxGetAspectMode();

namespace
{
    // Lifecycle state machine. The old one-shot `tried` latch meant a
    // transient failure (no HWND at first call, device removed/reset) disabled
    // DX11 for the whole process and never released the partial swapchain.
    // Doc reference: GOW-native-pc technical writeup sec 8.12 (host lifecycle
    // reset) and sec 15.4 (explicit failure over silent implicit degradation).
    enum class InitState
    {
        Never = 0,
        Ok = 1,
        PermanentFail = 2, // shader/driver rejection, bad descriptor: no retry
        TransientFail = 3, // device removed, window not ready: bounded retry
    };

    struct Dx11Present
    {
        InitState state = InitState::Never;
        bool ok = false; // mirrors state == Ok (read by last_rect getter)
        uint32_t retryCount = 0;
        uint64_t nextRetryCall = 0;
        uint64_t presentCalls = 0;
        std::string lastError;
        ID3D11Device *dev = nullptr;
        ID3D11DeviceContext *ctx = nullptr;
        IDXGISwapChain *swap = nullptr;
        ID3D11RenderTargetView *rtv = nullptr;
        ID3D11Texture2D *tex = nullptr;
        ID3D11ShaderResourceView *texSrv = nullptr;
        uint32_t texW = 0, texH = 0;
        uint32_t swapW = 0, swapH = 0;
        ID3D11VertexShader *vs = nullptr;
        ID3D11PixelShader *ps = nullptr;
        ID3D11SamplerState *samp = nullptr;
        ID3D11RasterizerState *rast = nullptr;
        ID3D11Buffer *vsCb = nullptr;
        uint32_t interval = 1;
        uint64_t frames = 0;
        uint64_t noFramePresents = 0;
        int32_t lastDstX = 0, lastDstY = 0, lastDstW = 0, lastDstH = 0;
        uint32_t lastSwapW = 0, lastSwapH = 0;
        bool firstFrameLogged = false;
        bool noFrameLogged = false;
        bool deviceLostLogged = false;
        uint64_t lastResizeFailLog = 0;
        uint64_t lastMapFailLog = 0;
        uint64_t lastPresentFailLog = 0;
    };
    Dx11Present g_p;

    constexpr uint32_t kMaxInitRetries = 10;
    constexpr uint64_t kRetryBackoffCalls = 120; // ~2 s at 60 Hz

    bool isDeviceRemovedHr(HRESULT hr)
    {
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET ||
            hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR)
            return true;
        if (g_p.dev)
        {
            const HRESULT removed = g_p.dev->GetDeviceRemovedReason();
            if (removed == DXGI_ERROR_DEVICE_REMOVED || removed == DXGI_ERROR_DEVICE_RESET)
                return true;
        }
        return false;
    }

    // Release every COM object and reset geometry. Safe to call mid-init
    // (partial objects) and from ps2x_dx11_present_shutdown().
    void releaseAll()
    {
        if (g_p.vsCb) { g_p.vsCb->Release(); g_p.vsCb = nullptr; }
        if (g_p.rast) { g_p.rast->Release(); g_p.rast = nullptr; }
        if (g_p.samp) { g_p.samp->Release(); g_p.samp = nullptr; }
        if (g_p.ps) { g_p.ps->Release(); g_p.ps = nullptr; }
        if (g_p.vs) { g_p.vs->Release(); g_p.vs = nullptr; }
        if (g_p.texSrv) { g_p.texSrv->Release(); g_p.texSrv = nullptr; }
        if (g_p.tex) { g_p.tex->Release(); g_p.tex = nullptr; }
        if (g_p.rtv) { g_p.rtv->Release(); g_p.rtv = nullptr; }
        if (g_p.swap) { g_p.swap->Release(); g_p.swap = nullptr; }
        if (g_p.ctx) { g_p.ctx->Release(); g_p.ctx = nullptr; }
        if (g_p.dev) { g_p.dev->Release(); g_p.dev = nullptr; }
        g_p.texW = g_p.texH = 0;
        g_p.swapW = g_p.swapH = 0;
        g_p.ok = false;
        g_p.deviceLostLogged = false;
    }

    // Record a structured init failure, print it once per attempt, release
    // partial resources, and schedule either a permanent give-up or a bounded
    // transient retry. Returns false so callers can `return failInit(...)`.
    bool failInit(const char *stage, HRESULT hr, const char *detail, bool permanent)
    {
        char hrBuf[16] = {};
        if (FAILED(hr))
            std::snprintf(hrBuf, sizeof(hrBuf), "0x%08lx", static_cast<unsigned long>(hr));
        else
            std::snprintf(hrBuf, sizeof(hrBuf), "n/a");

        g_p.lastError = std::string("[dx11p] init failed at ") + stage +
                        " hr=" + hrBuf + (detail && *detail ? std::string(" (") + detail + ")" : "");

        ps2xSafeLog( "%s\n", g_p.lastError.c_str());

        releaseAll();

        if (permanent)
        {
            g_p.state = InitState::PermanentFail;
            g_p.retryCount = kMaxInitRetries;
            ps2xSafeLog( "[dx11p] permanent DX11 failure; using Vulkan fallback for this process\n");
        }
        else
        {
            ++g_p.retryCount;
            if (g_p.retryCount >= kMaxInitRetries)
            {
                g_p.state = InitState::PermanentFail;
                ps2xSafeLog(
                             "[dx11p] gave up after %u transient init attempts; using Vulkan fallback\n",
                             kMaxInitRetries);
            }
            else
            {
                g_p.state = InitState::TransientFail;
                g_p.nextRetryCall = g_p.presentCalls + kRetryBackoffCalls;
                ps2xSafeLog(
                             "[dx11p] will retry init after %llu present calls (attempt %u/%u)\n",
                             static_cast<unsigned long long>(kRetryBackoffCalls),
                             g_p.retryCount, kMaxInitRetries);
            }
        }

        // Permanent give-up (unsupported FL, driver-rejected shader, exhausted
        // retries): surface it to the player. Retryable transient failures
        // (no HWND yet, device removed at creation) stay quiet here; the
        // runtime device-loss latch below notifies separately.
        if (g_p.state == InitState::PermanentFail)
            ps2xRendererFailureNotice("dx11-present", g_p.lastError.c_str());
        return false;
    }

    // Device removed/reset at runtime: tear down and schedule a bounded rebuild.
    void markDeviceLost(const char *where, HRESULT hr)
    {
        if (!g_p.deviceLostLogged)
        {
            g_p.deviceLostLogged = true;
            ps2xSafeLog(
                         "[dx11p] %s: device removed/reset hr=0x%08lx; tearing down and scheduling rebuild\n",
                         where, static_cast<unsigned long>(hr));
        }
        releaseAll();
        g_p.state = InitState::TransientFail;
        g_p.nextRetryCall = g_p.presentCalls + kRetryBackoffCalls;
        g_p.lastError = std::string("[dx11p] device lost at ") + where;

        // Device removal/reset is a latched renderer failure even though we
        // attempt a bounded rebuild; the notice is deduped per stage.
        ps2xRendererFailureNotice("dx11-present-device", g_p.lastError.c_str());
    }

    // uvScale crops the uploaded (often 640x512) texture to the valid display
    // region (e.g. 640x448). The fullscreen triangle still covers the whole
    // letterboxed viewport; only the sampled UV range is reduced.
    static const char kVs[] = R"hlsl(
cbuffer VsConstants : register(b0)
{
    float2 uvScale;
    float2 uvPad;
};
struct Out
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};
Out main(uint vid : SV_VertexID)
{
    Out o;
    float2 baseUv = float2((vid << 1) & 2, vid & 2);
    o.uv = baseUv * uvScale;
    o.pos = float4(baseUv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}
)hlsl";

    static const char kPs[] = R"hlsl(
Texture2D src : register(t0);
SamplerState samp : register(s0);
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    return src.Sample(samp, uv);
}
)hlsl";

    bool initDx11Present()
    {
        if (g_p.state == InitState::Ok)
            return true;
        if (g_p.state == InitState::PermanentFail)
            return false;
        if (g_p.state == InitState::TransientFail && g_p.presentCalls < g_p.nextRetryCall)
            return false;

        // Diagnostic forced-failure hook, mirroring the GOW project's
        // GOW_GS_FAIL_TEST=context|shaders (GOW tech writeup sec 8.11/15.4). Unset by
        // default; PS2X_DX11_FAIL_TEST=init|shader exercises the failure and
        // cleanup paths without touching the normal rendering path.
        static const char *s_failTest = []() -> const char * {
            const char *e = std::getenv("PS2X_DX11_FAIL_TEST");
            return (e && e[0]) ? e : "";
        }();
        if (s_failTest[0] == 'i')
            return failInit("forced-init", E_FAIL, "PS2X_DX11_FAIL_TEST=init", true);

        g_p.state = InitState::Never;

        void *hwndPtr = ps2xSdlGetNativeWindowHandle();
        if (!hwndPtr)
            return failInit("window", E_HANDLE, "no native HWND yet", false);
        HWND hwnd = static_cast<HWND>(hwndPtr);

        // PS2X_DX11_PRESENT_INTERVAL: DXGI sync interval, legal range 0..4.
        // Validate with endptr/ERANGE/leading-minus; any unparseable, empty,
        // out-of-range or negative value falls back to the default 1. The
        // clamped member is what Present() actually consumes (see Present call).
        uint32_t parsedInterval = 1u;
        if (const char *iv = std::getenv("PS2X_DX11_PRESENT_INTERVAL"); iv && *iv != '\0')
        {
            const char *s = iv;
            while (std::isspace(static_cast<unsigned char>(*s)))
                ++s;
            const bool leadingMinus = (*s == '-');
            errno = 0;
            char *end = nullptr;
            const unsigned long v = std::strtoul(iv, &end, 10);
            const bool noDigits = (end == iv);
            const char *t = end;
            while (std::isspace(static_cast<unsigned char>(*t)))
                ++t;
            const bool trailingOk = (*t == '\0');
            if (errno != ERANGE && !noDigits && trailingOk && !leadingMinus && v <= 4u)
                parsedInterval = static_cast<uint32_t>(v);
        }
        g_p.interval = std::min<uint32_t>(std::max<uint32_t>(parsedInterval, 0u), 4u);

        RECT rc{};
        GetClientRect(hwnd, &rc);
        const uint32_t W = std::max<uint32_t>(static_cast<uint32_t>(rc.right - rc.left), 64u);
        const uint32_t H = std::max<uint32_t>(static_cast<uint32_t>(rc.bottom - rc.top), 64u);

        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferDesc.Width = W;
        sd.BufferDesc.Height = H;
        sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.BufferDesc.RefreshRate.Numerator = 0;
        sd.BufferDesc.RefreshRate.Denominator = 1;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2;
        sd.OutputWindow = hwnd;
        sd.Windowed = TRUE;
        // R15 ARCH-FIX: Prefer modern FLIP_DISCARD on Win10+ (no extra DWM blit);
        // if the driver/OS rejects it, fall back to classic DISCARD once.
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        sd.Flags = 0;

        UINT flags = 0;
#ifdef _DEBUG
        flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
        D3D_FEATURE_LEVEL fls[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_10_0;
        HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, fls, 4, D3D11_SDK_VERSION,
                                                   &sd, &g_p.swap, &g_p.dev, &got, &g_p.ctx);
        if (hr == E_INVALIDARG)
            hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, fls + 1, 3, D3D11_SDK_VERSION,
                                               &sd, &g_p.swap, &g_p.dev, &got, &g_p.ctx);
        if (FAILED(hr) && sd.SwapEffect == DXGI_SWAP_EFFECT_FLIP_DISCARD)
        {
            // FLIP_DISCARD unsupported on this driver/OS: tear down partial objects
            // and retry the swapchain with the classic DISCARD effect.
            if (g_p.swap) { g_p.swap->Release(); g_p.swap = nullptr; }
            if (g_p.dev)  { g_p.dev->Release();  g_p.dev  = nullptr; }
            if (g_p.ctx)  { g_p.ctx->Release();  g_p.ctx  = nullptr; }
            sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, fls, 4, D3D11_SDK_VERSION,
                                               &sd, &g_p.swap, &g_p.dev, &got, &g_p.ctx);
            if (hr == E_INVALIDARG)
                hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, fls + 1, 3, D3D11_SDK_VERSION,
                                                   &sd, &g_p.swap, &g_p.dev, &got, &g_p.ctx);
        }
        if (FAILED(hr))
        {
            // Unsupported feature level / invalid swapchain descriptor will
            // not change on retry; device-removed can be transient.
            const bool permanent = (hr == DXGI_ERROR_UNSUPPORTED || hr == E_NOINTERFACE || hr == E_INVALIDARG);
            return failInit("device+swapchain", hr,
                            permanent ? "unsupported FL or invalid desc" : "driver/device error",
                            permanent);
        }
        ps2xSafeLog( "[dx11p] present ready (fl %u.%u, %ux%u, interval %u)\n",
                    (unsigned)(got >> 12), (unsigned)((got >> 8) & 0xF), W, H, g_p.interval);

        ID3D11Texture2D *back = nullptr;
        hr = g_p.swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&back);
        if (FAILED(hr) || !back)
            return failInit("GetBuffer(0)", hr, nullptr, !isDeviceRemovedHr(hr));

        hr = g_p.dev->CreateRenderTargetView(back, nullptr, &g_p.rtv);
        back->Release();
        if (FAILED(hr) || !g_p.rtv)
            return failInit("CreateRenderTargetView", hr, nullptr, !isDeviceRemovedHr(hr));

        g_p.swapW = W;
        g_p.swapH = H;

        // Forced shader-rejection path: device+swapchain+RTV exist, so this
        // also verifies that partial resources are released on failure.
        if (s_failTest[0] == 's')
            return failInit("shader", E_FAIL, "PS2X_DX11_FAIL_TEST=shader", true);

        ID3DBlob *vsB = nullptr, *psB = nullptr, *err = nullptr;
        if (FAILED(D3DCompile(kVs, sizeof(kVs) - 1, "dx11p_vs", nullptr, nullptr, "main", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsB, &err)))
        {
            const char *msg = err ? static_cast<const char *>(err->GetBufferPointer()) : "unknown compile error";
            return failInit("VS compile", E_FAIL, msg, true);
        }
        if (FAILED(D3DCompile(kPs, sizeof(kPs) - 1, "dx11p_ps", nullptr, nullptr, "main", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psB, &err)))
        {
            const char *msg = err ? static_cast<const char *>(err->GetBufferPointer()) : "unknown compile error";
            return failInit("PS compile", E_FAIL, msg, true);
        }
        hr = g_p.dev->CreateVertexShader(vsB->GetBufferPointer(), vsB->GetBufferSize(), nullptr, &g_p.vs);
        vsB->Release();
        if (FAILED(hr) || !g_p.vs)
            return failInit("CreateVertexShader", hr, "driver rejected compiled VS", true);

        hr = g_p.dev->CreatePixelShader(psB->GetBufferPointer(), psB->GetBufferSize(), nullptr, &g_p.ps);
        psB->Release();
        if (FAILED(hr) || !g_p.ps)
            return failInit("CreatePixelShader", hr, "driver rejected compiled PS", true);

        D3D11_SAMPLER_DESC sm{};
        sm.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sm.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sm.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        hr = g_p.dev->CreateSamplerState(&sm, &g_p.samp);
        if (FAILED(hr) || !g_p.samp)
            return failInit("CreateSamplerState", hr, nullptr, !isDeviceRemovedHr(hr));

        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode = D3D11_FILL_SOLID;
        rs.CullMode = D3D11_CULL_NONE;
        rs.DepthClipEnable = TRUE;
        hr = g_p.dev->CreateRasterizerState(&rs, &g_p.rast);
        if (FAILED(hr) || !g_p.rast)
            return failInit("CreateRasterizerState", hr, nullptr, !isDeviceRemovedHr(hr));

        // 16-byte VS constant buffer (uvScale.xy + pad), dynamic per frame.
        D3D11_BUFFER_DESC cbd{};
        cbd.ByteWidth = 16;
        cbd.Usage = D3D11_USAGE_DYNAMIC;
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        hr = g_p.dev->CreateBuffer(&cbd, nullptr, &g_p.vsCb);
        if (FAILED(hr) || !g_p.vsCb)
            return failInit("CreateBuffer(vsCb)", hr, nullptr, !isDeviceRemovedHr(hr));

        g_p.state = InitState::Ok;
        g_p.ok = true;
        g_p.retryCount = 0;
        g_p.lastError.clear();
        return true;
    }

    bool ensureTexture(uint32_t w, uint32_t h)
    {
        if (g_p.tex && g_p.texW == w && g_p.texH == h)
            return true;
        // Unbind the old SRV before releasing it; otherwise the context keeps
        // a dangling binding until the end-of-frame null bind.
        if (g_p.ctx && g_p.texSrv)
        {
            ID3D11ShaderResourceView *nullSrv = nullptr;
            g_p.ctx->PSSetShaderResources(0, 1, &nullSrv);
        }
        if (g_p.texSrv)
        {
            g_p.texSrv->Release();
            g_p.texSrv = nullptr;
        }
        if (g_p.tex)
        {
            g_p.tex->Release();
            g_p.tex = nullptr;
        }
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DYNAMIC;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        HRESULT hr = g_p.dev->CreateTexture2D(&td, nullptr, &g_p.tex);
        if (FAILED(hr) || !g_p.tex)
        {
            if (isDeviceRemovedHr(hr))
                markDeviceLost("CreateTexture2D", hr);
            else
                ps2xSafeLog( "[dx11p] CreateTexture2D(%ux%u) failed: 0x%08lx\n",
                             w, h, static_cast<unsigned long>(hr));
            return false;
        }
        hr = g_p.dev->CreateShaderResourceView(g_p.tex, nullptr, &g_p.texSrv);
        if (FAILED(hr) || !g_p.texSrv)
        {
            if (isDeviceRemovedHr(hr))
                markDeviceLost("CreateShaderResourceView", hr);
            else
                ps2xSafeLog( "[dx11p] CreateShaderResourceView failed: 0x%08lx\n",
                             static_cast<unsigned long>(hr));
            return false;
        }
        g_p.texW = w;
        g_p.texH = h;
        ps2xSafeLog( "[dx11p] dynamic texture %ux%u (R8G8B8A8)\n", w, h);
        return true;
    }

    // Returns false if the swapchain/RTV is unusable; the caller must fall back.
    bool resizeSwapchain(HWND hwnd)
    {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const uint32_t W = std::max<uint32_t>(static_cast<uint32_t>(rc.right - rc.left), 64u);
        const uint32_t H = std::max<uint32_t>(static_cast<uint32_t>(rc.bottom - rc.top), 64u);
        if (W == g_p.swapW && H == g_p.swapH && g_p.rtv)
            return true;

        if (g_p.rtv)
        {
            g_p.rtv->Release();
            g_p.rtv = nullptr;
        }
        HRESULT hr = g_p.swap->ResizeBuffers(0, W, H, DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr))
        {
            if (isDeviceRemovedHr(hr))
            {
                markDeviceLost("ResizeBuffers", hr);
                return false;
            }
            // The old RTV is already released; the next frame retries. Throttle
            // the log so a persistent resize failure cannot flood stderr.
            if (g_p.presentCalls - g_p.lastResizeFailLog >= 300u)
            {
                g_p.lastResizeFailLog = g_p.presentCalls;
                ps2xSafeLog( "[dx11p] ResizeBuffers(%ux%u) failed: 0x%08lx; retrying\n",
                            W, H, static_cast<unsigned long>(hr));
            }
            return false;
        }
        ID3D11Texture2D *back = nullptr;
        hr = g_p.swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&back);
        if (FAILED(hr) || !back)
        {
            if (isDeviceRemovedHr(hr))
                markDeviceLost("resize GetBuffer", hr);
            else if (g_p.presentCalls - g_p.lastResizeFailLog >= 300u)
            {
                g_p.lastResizeFailLog = g_p.presentCalls;
                ps2xSafeLog( "[dx11p] resize GetBuffer failed: 0x%08lx\n",
                             static_cast<unsigned long>(hr));
            }
            return false;
        }
        hr = g_p.dev->CreateRenderTargetView(back, nullptr, &g_p.rtv);
        back->Release();
        if (FAILED(hr) || !g_p.rtv)
        {
            if (isDeviceRemovedHr(hr))
                markDeviceLost("resize CreateRenderTargetView", hr);
            else if (g_p.presentCalls - g_p.lastResizeFailLog >= 300u)
            {
                g_p.lastResizeFailLog = g_p.presentCalls;
                ps2xSafeLog( "[dx11p] resize CreateRenderTargetView failed: 0x%08lx\n",
                             static_cast<unsigned long>(hr));
            }
            return false;
        }
        g_p.swapW = W;
        g_p.swapH = H;
        ps2xSafeLog( "[dx11p] swapchain resized to %ux%u\n", W, H);
        return true;
    }
} // namespace

extern "C" int ps2x_dx11_present_active()
{
    static const bool s_on = []() {
        const char *e = std::getenv("PS2X_DX11");
        ps2xSafeLog( "[dx11p] active check: PS2X_DX11=%s\n", e ? e : "(null)");
        return e && e[0] == '1';
    }();
    return s_on ? 1 : 0;
}

// Last letterboxed destination rect (in swapchain pixels), for the FEAT-PICK
// mouse mapping in ps2_sdl_platform.cpp. Returns 1 once a frame was presented.
extern "C" int ps2x_dx11_present_last_rect(int *x, int *y, int *w, int *h,
                                           uint32_t *swapW, uint32_t *swapH)
{
    if (!g_p.ok || g_p.lastDstW <= 0 || g_p.lastDstH <= 0)
        return 0;
    if (x) *x = g_p.lastDstX;
    if (y) *y = g_p.lastDstY;
    if (w) *w = g_p.lastDstW;
    if (h) *h = g_p.lastDstH;
    if (swapW) *swapW = g_p.lastSwapW;
    if (swapH) *swapH = g_p.lastSwapH;
    return 1;
}

// Human-readable reason for the last init/runtime failure (empty when healthy).
// The pointer is owned by this TU and stays valid until the next failure or
// shutdown; copy it immediately if you need to retain it.
extern "C" const char *ps2x_dx11_present_last_error()
{
    return g_p.lastError.c_str();
}

// Release the DX11 device/swapchain before the SDL window is destroyed and
// reset the state machine so a later SDL re-init can start fresh. Called from
// ps2xSdlShutdown() (ps2_sdl_platform.cpp).
extern "C" void ps2x_dx11_present_shutdown()
{
    releaseAll();
    g_p.state = InitState::Never;
    g_p.retryCount = 0;
    g_p.nextRetryCall = 0;
    g_p.presentCalls = 0;
    g_p.lastError.clear();
    g_p.firstFrameLogged = false;
    g_p.noFrameLogged = false;
    g_p.lastDstX = g_p.lastDstY = g_p.lastDstW = g_p.lastDstH = 0;
    g_p.lastSwapW = g_p.lastSwapH = 0;
}

// rgba may be null (clear + present black, matching the Vulkan no-frame branch).
// validW/validH: optional right/bottom crop of the source frame (FIX-R5 semantics).
// Returns 1 if presented via D3D11, 0 if the caller should use the Vulkan path.
extern "C" int ps2x_dx11_present_rgba(const uint8_t *rgba, uint32_t w, uint32_t h, uint32_t strideBytes, uint32_t validW, uint32_t validH)
{
    if (!ps2x_dx11_present_active())
        return 0;
    ++g_p.presentCalls;
    if (!initDx11Present())
        return 0;

    HWND hwnd = static_cast<HWND>(ps2xSdlGetNativeWindowHandle());
    if (!hwnd)
        return 0;
    if (!resizeSwapchain(hwnd) || !g_p.rtv)
    {
        // Swapchain/RTV unusable: let the caller try the Vulkan path.
        return 0;
    }

    const bool haveFrame = (rgba != nullptr && w > 0 && h > 0);
    bool uploaded = false;
    if (haveFrame)
    {
        if (!ensureTexture(w, h))
        {
            // ensureTexture already printed the reason or marked device loss.
            return 0;
        }
        D3D11_MAPPED_SUBRESOURCE mp{};
        HRESULT mapHr = g_p.ctx->Map(g_p.tex, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp);
        if (FAILED(mapHr) || !mp.pData)
        {
            if (isDeviceRemovedHr(mapHr))
                markDeviceLost("Map(texture)", mapHr);
            else if (g_p.presentCalls - g_p.lastMapFailLog >= 300u)
            {
                g_p.lastMapFailLog = g_p.presentCalls;
                ps2xSafeLog( "[dx11p] Map(texture) failed: 0x%08lx; falling back to Vulkan\n",
                             static_cast<unsigned long>(mapHr));
            }
            return 0;
        }
        const uint32_t rowBytes = w * 4u;
        const uint32_t srcStride = strideBytes ? strideBytes : rowBytes;
        auto *dst = static_cast<uint8_t *>(mp.pData);
        if (srcStride == rowBytes && mp.RowPitch == rowBytes)
        {
            // Tightly packed source + destination: one contiguous copy.
            std::memcpy(dst, rgba, static_cast<size_t>(rowBytes) * h);
        }
        else
        {
            for (uint32_t y = 0; y < h; ++y)
                std::memcpy(dst + static_cast<size_t>(y) * mp.RowPitch,
                             rgba + static_cast<size_t>(y) * srcStride, rowBytes);
        }
        g_p.ctx->Unmap(g_p.tex, 0);
        uploaded = true;
    }

    // Crop the uploaded frame to the valid display region (FIX-R5). The Vulkan
    // blit does the same via srcOffsets in ps2_sdl_platform.cpp (cropW/cropH).
    uint32_t cropW = 0, cropH = 0;
    if (uploaded)
    {
        cropW = (validW > 0) ? std::min(validW, w) : w;
        cropH = (validH > 0) ? std::min(validH, h) : h;
        if (cropW == 0) cropW = w;
        if (cropH == 0) cropH = h;
    }

    // Letterbox geometry, identical to the Vulkan path
    // (ps2_sdl_platform.cpp:2574-2608): aspect mode 2=16:9, 3=1.6, 4=native
    // (source aspect), everything else (incl. fill=mode1) is 4:3.
    int dstX = 0, dstY = 0, dstW = static_cast<int>(g_p.swapW);
    int dstH = static_cast<int>(g_p.swapH);
    float uMax = 1.0f, vMax = 1.0f;
    int aspectMode = 0;
    if (uploaded)
    {
        aspectMode = ps2xGfxGetAspectMode();
        float curAspect = 4.0f / 3.0f;
        if (aspectMode == 2)
            curAspect = 16.0f / 9.0f;
        else if (aspectMode == 3)
            curAspect = 1.6f;
        else if (aspectMode == 4)
            curAspect = 0.0f; // native/source region aspect
        else
            curAspect = 4.0f / 3.0f;

        float dstWidth, dstHeight;
        if (curAspect > 0.0f)
        {
            dstWidth = std::min(static_cast<float>(g_p.swapW),
                                static_cast<float>(g_p.swapH) * curAspect);
            dstHeight = dstWidth / curAspect;
        }
        else
        {
            const float scale = std::min(static_cast<float>(g_p.swapW) / static_cast<float>(cropW),
                                         static_cast<float>(g_p.swapH) / static_cast<float>(cropH));
            dstWidth = static_cast<float>(cropW) * scale;
            dstHeight = static_cast<float>(cropH) * scale;
        }
        dstW = static_cast<int>(dstWidth);
        dstH = static_cast<int>(dstHeight);
        dstX = (static_cast<int>(g_p.swapW) - dstW) / 2;
        dstY = (static_cast<int>(g_p.swapH) - dstH) / 2;

        // UV range that covers only the cropped source region.
        uMax = static_cast<float>(cropW) / static_cast<float>(w);
        vMax = static_cast<float>(cropH) / static_cast<float>(h);
    }

    D3D11_VIEWPORT vp{static_cast<float>(dstX), static_cast<float>(dstY),
                      static_cast<float>(dstW), static_cast<float>(dstH), 0.0f, 1.0f};

    const float clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    g_p.ctx->OMSetRenderTargets(1, &g_p.rtv, nullptr);
    g_p.ctx->ClearRenderTargetView(g_p.rtv, clear);
    g_p.ctx->RSSetViewports(1, &vp);
    g_p.ctx->RSSetState(g_p.rast);
    g_p.ctx->IASetInputLayout(nullptr);
    g_p.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_p.ctx->VSSetShader(g_p.vs, nullptr, 0);
    g_p.ctx->PSSetShader(g_p.ps, nullptr, 0);

    if (g_p.vsCb)
    {
        D3D11_MAPPED_SUBRESOURCE cbMap{};
        if (SUCCEEDED(g_p.ctx->Map(g_p.vsCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &cbMap)))
        {
            const float cbData[4] = {uMax, vMax, 0.0f, 0.0f};
            std::memcpy(cbMap.pData, cbData, sizeof(cbData));
            g_p.ctx->Unmap(g_p.vsCb, 0);
        }
        ID3D11Buffer *cb = g_p.vsCb;
        g_p.ctx->VSSetConstantBuffers(0, 1, &cb);
    }

    // Only draw when this call actually uploaded a frame. A null frame clears
    // to black instead of sampling a stale texture (matches Vulkan no-frame).
    if (uploaded && g_p.texSrv)
    {
        g_p.ctx->PSSetShaderResources(0, 1, &g_p.texSrv);
        g_p.ctx->PSSetSamplers(0, 1, &g_p.samp);
        g_p.ctx->Draw(3, 0);
    }

    ID3D11ShaderResourceView *nullSrv = nullptr;
    g_p.ctx->PSSetShaderResources(0, 1, &nullSrv);

    HRESULT presentHr = g_p.swap->Present(g_p.interval, 0);
    if (FAILED(presentHr))
    {
        if (isDeviceRemovedHr(presentHr))
        {
            // Full teardown + bounded rebuild; the caller falls back to Vulkan
            // until the retry succeeds.
            markDeviceLost("Present", presentHr);
        }
        else if (g_p.presentCalls - g_p.lastPresentFailLog >= 300u)
        {
            g_p.lastPresentFailLog = g_p.presentCalls;
            ps2xSafeLog(
                         "[dx11p] Present failed hr=0x%08lx; falling back to Vulkan\n",
                         static_cast<unsigned long>(presentHr));
        }
        return 0;
    }

    g_p.lastDstX = dstX;
    g_p.lastDstY = dstY;
    g_p.lastDstW = dstW;
    g_p.lastDstH = dstH;
    g_p.lastSwapW = g_p.swapW;
    g_p.lastSwapH = g_p.swapH;

    if (uploaded)
        g_p.noFrameLogged = false;
    if (uploaded && !g_p.firstFrameLogged)
    {
        g_p.firstFrameLogged = true;
        ps2xSafeLog(
                     "[dx11p] first frame: tex=%ux%u crop=%ux%u valid=%ux%u swap=%ux%u "
                     "aspectMode=%d dst=%d,%d %dx%d uv=(%.3f,%.3f) interval=%u\n",
                     w, h, cropW, cropH, validW, validH, g_p.swapW, g_p.swapH,
                     aspectMode, dstX, dstY, dstW, dstH, uMax, vMax, g_p.interval);
    }
    if (!uploaded)
    {
        ++g_p.noFramePresents;
        if (!g_p.noFrameLogged || (g_p.noFramePresents % 300u) == 0u)
        {
            g_p.noFrameLogged = true;
            ps2xSafeLog(
                         "[dx11p] no CPU frame (hasFrame=false); clear+present black (#%llu)\n",
                         static_cast<unsigned long long>(g_p.noFramePresents));
        }
    }

    if ((++g_p.frames % 300u) == 0u)
        ps2xSafeLog( "[dx11p] %llu presents\n", static_cast<unsigned long long>(g_p.frames));
    return 1;
}
