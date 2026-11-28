#include "platform/gpu.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include <SDL3/SDL.h>
#include <d3d11.h>

namespace dbar::platform::gpu {
namespace {

ID3D11Device* device = nullptr;
ID3D11DeviceContext* context = nullptr;
IDXGISwapChain* swap_chain = nullptr;
ID3D11RenderTargetView* target = nullptr;
SDL_Window* host_window = nullptr;
int target_width = 0, target_height = 0;

void create_target() {
    ID3D11Texture2D* back_buffer = nullptr;
    if (SUCCEEDED(swap_chain->GetBuffer(0, IID_PPV_ARGS(&back_buffer))) && back_buffer) {
        device->CreateRenderTargetView(back_buffer, nullptr, &target);
        back_buffer->Release();
    }
}

void release_target() {
    if (target) { target->Release(); target = nullptr; }
}

}

bool init(SDL_Window* window, std::string& error) {
    const HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!hwnd) { error = "The window has no native handle."; return false; }
    host_window = window;
    DXGI_SWAP_CHAIN_DESC description{};
    description.BufferCount = 2;
    description.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.OutputWindow = hwnd;
    description.SampleDesc.Count = 1;
    description.Windowed = TRUE;
    description.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL level{};
    // WARP is the software fallback: a remote session or a machine with a
    // broken driver still gets a working bar, just not an accelerated one.
    HRESULT result = E_FAIL;
    for (const D3D_DRIVER_TYPE driver : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        result = D3D11CreateDeviceAndSwapChain(nullptr, driver, nullptr, 0, levels, 2, D3D11_SDK_VERSION, &description, &swap_chain, &device, &level, &context);
        if (SUCCEEDED(result)) break;
    }
    if (FAILED(result)) { error = "Direct3D 11 is not available on this machine."; return false; }
    SDL_GetWindowSizeInPixels(window, &target_width, &target_height);
    create_target();
    return true;
}

void shutdown() {
    release_target();
    if (swap_chain) { swap_chain->Release(); swap_chain = nullptr; }
    if (context) { context->Release(); context = nullptr; }
    if (device) { device->Release(); device = nullptr; }
}

void imgui_init() { ImGui_ImplDX11_Init(device, context); }
void imgui_shutdown() { ImGui_ImplDX11_Shutdown(); }
void imgui_new_frame() { ImGui_ImplDX11_NewFrame(); }

void render(ImDrawData* draw_data, float r, float g, float b, bool vsync) {
    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(host_window, &width, &height);
    if (width > 0 && height > 0 && (width != target_width || height != target_height)) {
        // The bar is resized whenever the icon size changes, so the swap
        // chain follows the window here instead of waiting for an event.
        release_target();
        swap_chain->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0);
        target_width = width;
        target_height = height;
        create_target();
    }
    if (target) {
        const float clear[4] = {r, g, b, 1.0f};
        context->OMSetRenderTargets(1, &target, nullptr);
        context->ClearRenderTargetView(target, clear);
        ImGui_ImplDX11_RenderDrawData(draw_data);
    }
    // The other windows (settings, menus, tooltips) draw between the main
    // window's draw and its present, so all of them show the same frame.
    if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
        ImGui::UpdatePlatformWindows();
        ImGui::RenderPlatformWindowsDefault();
    }
    swap_chain->Present(vsync ? 1 : 0, 0);
}

std::uint64_t create_texture(const std::uint8_t* rgba, int width, int height) {
    if (!device || !rgba || width <= 0 || height <= 0) return 0;
    D3D11_TEXTURE2D_DESC description{};
    description.Width = static_cast<UINT>(width);
    description.Height = static_cast<UINT>(height);
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_IMMUTABLE;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = rgba;
    data.SysMemPitch = static_cast<UINT>(width) * 4;
    ID3D11Texture2D* texture = nullptr;
    if (FAILED(device->CreateTexture2D(&description, &data, &texture)) || !texture) return 0;
    ID3D11ShaderResourceView* view = nullptr;
    device->CreateShaderResourceView(texture, nullptr, &view);
    texture->Release(); // the view keeps it alive
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(view));
}

void destroy_texture(std::uint64_t id) {
    if (!id) return;
    reinterpret_cast<ID3D11ShaderResourceView*>(static_cast<std::uintptr_t>(id))->Release();
}

}
