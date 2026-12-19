/* Included last by Window.c. Keep COM declarations out of the GL renderer,
 * and load D3D11 only on an explicitly requested, HDR-enabled Windows display. */
#define COBJMACROS
#include <initguid.h>
#include <d3d11.h>
#include <dxgi1_4.h>

static struct {
    HWND parent, child;
    HMONITOR monitor;
    int w, h, pending, failed;
    HMODULE dll;
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    IDXGISwapChain3* chain;
    ID3D11Texture2D* back;
} stdHdrWin;

void stdHdrDisplay_Hide(void)
{
    stdHdrWin.pending = 0;
    if (stdHdrWin.child && (GetWindowLongPtrW(stdHdrWin.child, GWL_STYLE) & WS_VISIBLE))
        ShowWindow(stdHdrWin.child, SW_HIDE);
}

void stdHdrDisplay_Shutdown(void)
{
    stdHdrDisplay_Hide();
    if (stdHdrWin.back) ID3D11Texture2D_Release(stdHdrWin.back);
    if (stdHdrWin.chain) IDXGISwapChain3_Release(stdHdrWin.chain);
    if (stdHdrWin.context) {
        ID3D11DeviceContext_Flush(stdHdrWin.context);
        ID3D11DeviceContext_Release(stdHdrWin.context);
    }
    if (stdHdrWin.device) ID3D11Device_Release(stdHdrWin.device);
    if (stdHdrWin.child) DestroyWindow(stdHdrWin.child);
    if (stdHdrWin.dll) FreeLibrary(stdHdrWin.dll);
    memset(&stdHdrWin, 0, sizeof(stdHdrWin));
}

static HRESULT stdHdrDisplay_Create(void)
{
    IDXGIDevice* dxgi = NULL;
    IDXGIAdapter* adapter = NULL;
    IDXGIFactory2* factory = NULL;
    IDXGISwapChain1* chain = NULL;
    UINT support = 0;
    DXGI_SWAP_CHAIN_DESC1 desc = {0};
    const DXGI_COLOR_SPACE_TYPE colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
    stdHdrWin.dll = LoadLibraryExW(L"d3d11.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!stdHdrWin.dll) return HRESULT_FROM_WIN32(GetLastError());
    PFN_D3D11_CREATE_DEVICE createDevice = (PFN_D3D11_CREATE_DEVICE)(void*)
        GetProcAddress(stdHdrWin.dll, "D3D11CreateDevice");
    if (!createDevice) return E_NOINTERFACE;

    /* A child clips to the game client. No activation, input, taskbar entry,
     * display mode switch or global desktop HDR setting changes. */
    stdHdrWin.child = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, L"STATIC", L"",
        WS_CHILD | WS_DISABLED | SS_BLACKRECT, 0, 0, stdHdrWin.w, stdHdrWin.h,
        stdHdrWin.parent, NULL, GetModuleHandleW(NULL), NULL);
    if (!stdHdrWin.child) return HRESULT_FROM_WIN32(GetLastError());

    HRESULT hr = createDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0,
                              D3D11_SDK_VERSION, &stdHdrWin.device, NULL, &stdHdrWin.context);
    if (FAILED(hr)) goto done;
    hr = ID3D11Device_QueryInterface(stdHdrWin.device, &IID_IDXGIDevice, (void**)&dxgi);
    if (FAILED(hr)) goto done;
    hr = IDXGIDevice_GetAdapter(dxgi, &adapter);
    if (FAILED(hr)) goto done;
    hr = IDXGIAdapter_GetParent(adapter, &IID_IDXGIFactory2, (void**)&factory);
    if (FAILED(hr)) goto done;
    desc.Width = stdHdrWin.w;
    desc.Height = stdHdrWin.h;
    desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    hr = IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown*)stdHdrWin.device,
                                              stdHdrWin.child, &desc, NULL, NULL, &chain);
    if (FAILED(hr)) goto done;
    hr = IDXGIFactory2_MakeWindowAssociation(factory, stdHdrWin.child,
                                              DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    if (FAILED(hr)) goto done;
    hr = IDXGISwapChain1_QueryInterface(chain, &IID_IDXGISwapChain3, (void**)&stdHdrWin.chain);
    if (FAILED(hr)) goto done;
    hr = IDXGISwapChain3_CheckColorSpaceSupport(stdHdrWin.chain, colorSpace, &support);
    if (FAILED(hr)) goto done;
    if (!(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)) {
        hr = DXGI_ERROR_UNSUPPORTED;
        goto done;
    }
    hr = IDXGISwapChain3_SetColorSpace1(stdHdrWin.chain, colorSpace);
    if (FAILED(hr)) goto done;
    hr = IDXGISwapChain3_GetBuffer(stdHdrWin.chain, 0, &IID_ID3D11Texture2D, (void**)&stdHdrWin.back);
done:
    if (chain) IDXGISwapChain1_Release(chain);
    if (factory) IDXGIFactory2_Release(factory);
    if (adapter) IDXGIAdapter_Release(adapter);
    if (dxgi) IDXGIDevice_Release(dxgi);
    return hr;
}

static void stdHdrDisplay_Fail(HRESULT hr)
{
    stdPlatform_Printf("scRGB: Windows presentation failed (0x%08lx), using SDR.\n", (unsigned long)hr);
    stdHdrDisplay_Shutdown();
    stdHdrWin.failed = 1; /* Retry on window/display change, not every frame. */
}

static HWND stdHdrDisplay_CurrentWindow(int w, int h)
{
    if (!displayWindow || Main_bHeadless || Window_bRenderProbe || stdCapture_IsRequested() ||
        Window_needsRecreate || !jkGame_isDDraw || jkCutscene_isRendering ||
        jkGuiBuildMulti_bRendering || jkGuiRend_IsMenuActive()) return NULL;
    SDL_WindowFlags flags = SDL_GetWindowFlags(displayWindow);
    if ((flags & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) || !(flags & SDL_WINDOW_INPUT_FOCUS) ||
        ((flags & SDL_WINDOW_FULLSCREEN) && SDL_GetWindowFullscreenMode(displayWindow)))
        return NULL;
    SDL_PropertiesID props = SDL_GetWindowProperties(displayWindow);
    if (!SDL_GetBooleanProperty(props, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false) ||
        SDL_GetFloatProperty(props, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 1.0f) <= 1.0f) {
        static int warned;
        if (!warned) stdPlatform_Printf("scRGB: SDL reports no HDR headroom on this window, using SDR.\n");
        warned = 1;
        return NULL;
    }
    HWND parent = (HWND)SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    RECT r;
    if (!parent || GetForegroundWindow() != parent || !GetClientRect(parent, &r) ||
        r.right != w || r.bottom != h) return NULL;
    return parent;
}

int stdHdrDisplay_Begin(int w, int h)
{
    stdHdrWin.pending = 0;
    if (stdHdrWin.failed || w < 1 || h < 1) return 0;
    HWND parent = stdHdrDisplay_CurrentWindow(w, h);
    if (!parent) return 0;
    HMONITOR monitor = MonitorFromWindow(parent, MONITOR_DEFAULTTONULL);
    if (!monitor) return 0;
    if (stdHdrWin.chain && parent == stdHdrWin.parent && monitor == stdHdrWin.monitor &&
        w == stdHdrWin.w && h == stdHdrWin.h) return 1;
    stdHdrDisplay_Shutdown();
    stdHdrWin.parent = parent;
    stdHdrWin.monitor = monitor;
    stdHdrWin.w = w;
    stdHdrWin.h = h;
    HRESULT hr = stdHdrDisplay_Create();
    if (FAILED(hr) || !stdHdrWin.back) {
        stdHdrDisplay_Fail(hr);
        return 0;
    }
    return 1;
}

void stdHdrDisplay_Submit(const void* rgba16f)
{
    if (!stdHdrWin.back || !rgba16f) return;
    ID3D11DeviceContext_UpdateSubresource(stdHdrWin.context, (ID3D11Resource*)stdHdrWin.back,
                                         0, NULL, rgba16f, stdHdrWin.w * 8u, 0);
    stdHdrWin.pending = 1;
}

int stdHdrDisplay_Present(void)
{
    if (!stdHdrWin.pending || stdHdrDisplay_CurrentWindow(stdHdrWin.w, stdHdrWin.h) != stdHdrWin.parent) {
        stdHdrDisplay_Hide();
        return 0;
    }
    stdHdrWin.pending = 0;
    int showing = !IsWindowVisible(stdHdrWin.child);
    if (showing) ShowWindow(stdHdrWin.child, SW_SHOWNOACTIVATE);
    HRESULT hr = IDXGISwapChain3_Present(stdHdrWin.chain, jkPlayer_enableVsync ? 1 : 0, 0);
    if (FAILED(hr)) stdHdrDisplay_Fail(hr);
    else if (hr != S_OK) stdHdrDisplay_Hide();
    else if (showing) stdPlatform_Printf("scRGB: Windows DXGI RGBA16F presentation active (%dx%d).\n",
                                         stdHdrWin.w, stdHdrWin.h);
    return hr == S_OK;
}
