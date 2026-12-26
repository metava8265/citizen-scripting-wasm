#include <windows.h>
#include <windowsx.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <math.h>
#include <psapi.h>
#include <atomic>
#include <utility>
#include <imgui.h>
#include <imgui_impl_dx12.h>

extern "C" {
#include "core.h"
}

struct OverlayFrame {
        ID3D12CommandAllocator *allocator;
        u64 done;
};

struct OverlayInput {
        UINT message;
        WPARAM w;
        LPARAM l;
};

struct Overlay {
        IDXGISwapChain *given;
        IDXGISwapChain3 *chain;
        ID3D12Device *device;
        ID3D12CommandQueue *queue;
        ID3D12CommandQueue *upload;
        ID3D12DescriptorHeap *rtv;
        ID3D12DescriptorHeap *srv;
        u64 srv_free;
        u32 srv_step;
        ID3D12GraphicsCommandList *list;
        ID3D12Fence *fence;
        HANDLE event;
        u64 fenced;
        OverlayFrame frames[8];
        u32 next;
        HWND window;
        u64 presented;
        s64 drawn;
        float scale;
        bool f7;
};

static Overlay overlay;
static SRWLOCK overlay_lock = SRWLOCK_INIT;
static SRWLOCK overlay_notice_lock = SRWLOCK_INIT;
static char overlay_notice[1024];
static s64 overlay_notice_at;
static void *overlay_queue_table;
static HWND overlay_window;
static WNDPROC overlay_window_next;
static ImFont *overlay_notice_face;
static ImFont *overlay_face;
static std::atomic<bool> overlay_open;
static std::atomic<bool> overlay_released;
static std::atomic<bool> overlay_let_go;
static std::atomic<bool> overlay_hovered;
static bool overlay_opened;
static bool overlay_cursor_wanted;
static bool overlay_cursor_shown;
static int overlay_cursor_raised;
static RECT overlay_cursor_clip;
static bool overlay_cursor_clipped;
static SRWLOCK overlay_input_lock = SRWLOCK_INIT;
static OverlayInput overlay_inputs[256];
static u32 overlay_input_count;
static SHORT (WINAPI *overlay_async_key)(int vk);
static SHORT (WINAPI *overlay_key)(int vk);
static BOOL (WINAPI *overlay_keyboard)(PBYTE keys);
static bool overlay_told;
static bool overlay_told_other;
static thread_local bool overlay_inside;
static HRESULT (STDMETHODCALLTYPE *overlay_present_next)(IDXGISwapChain *, UINT, UINT);
static HRESULT (STDMETHODCALLTYPE *overlay_present1_next)(IDXGISwapChain1 *, UINT, UINT, const DXGI_PRESENT_PARAMETERS *);

static void *overlay_read(const void *at)
{
        return client_readable((uintptr_t)at, sizeof(void *)) ? *(void *const *)at : NULL;
}

static bool overlay_focused(void)
{
        return overlay_open && !overlay_released;
}

static void overlay_release(IUnknown *const *held, size_t count)
{
        for (size_t i = 0; i < count; i++) {
                if (held[i]) {
                        held[i]->Release();
                }
        }
}

static bool overlay_patch(void **slot, void *to)
{
        DWORD old = 0;
        if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) {
                return false;
        }
        InterlockedExchangePointer(slot, to);
        VirtualProtect(slot, sizeof *slot, old, &old);
        return true;
}

static void overlay_srv_alloc(ImGui_ImplDX12_InitInfo *info, D3D12_CPU_DESCRIPTOR_HANDLE *cpu, D3D12_GPU_DESCRIPTOR_HANDLE *gpu)
{
        (void)info;
        u32 slot = (u32)__builtin_ctzll(overlay.srv_free);
        overlay.srv_free &= ~(1ull << slot);
        cpu->ptr = overlay.srv->GetCPUDescriptorHandleForHeapStart().ptr + (SIZE_T)slot * overlay.srv_step;
        gpu->ptr = overlay.srv->GetGPUDescriptorHandleForHeapStart().ptr + (UINT64)slot * overlay.srv_step;
}

static void overlay_srv_free(ImGui_ImplDX12_InitInfo *info, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE gpu)
{
        (void)info;
        (void)gpu;
        u32 slot = (u32)((cpu.ptr - overlay.srv->GetCPUDescriptorHandleForHeapStart().ptr) / overlay.srv_step);
        overlay.srv_free |= 1ull << slot;
}

static LRESULT CALLBACK overlay_window_proc(HWND window, UINT message, WPARAM w, LPARAM l)
{
        bool focused = overlay_focused();
        bool mouse = message >= WM_MOUSEFIRST && message <= WM_MOUSELAST;
        bool keys = message == WM_KEYDOWN || message == WM_KEYUP || message == WM_CHAR;
        bool click = message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN || message == WM_XBUTTONDOWN;
        if (focused && click && !overlay_hovered) {
                overlay_released = true;
                overlay_let_go = true;
                focused = false;
        }
        if (focused != overlay_cursor_shown) {
                overlay_cursor_shown = focused;
                if (focused) {
                        overlay_cursor_clipped = GetClipCursor(&overlay_cursor_clip);
                        ClipCursor(NULL);
                        overlay_cursor_raised = 0;
                        while (ShowCursor(TRUE) < 0) {
                                overlay_cursor_raised++;
                        }
                        overlay_cursor_raised++;
                        SetCursor(LoadCursor(NULL, IDC_ARROW));
                } else {
                        for (; overlay_cursor_raised > 0; overlay_cursor_raised--) {
                                ShowCursor(FALSE);
                        }
                        if (overlay_cursor_clipped) {
                                ClipCursor(&overlay_cursor_clip);
                        }
                }
        }
        if (focused && message == WM_SETCURSOR && LOWORD(l) == HTCLIENT) {
                SetCursor(LoadCursor(NULL, IDC_ARROW));
                return TRUE;
        }
        if (focused && (mouse || keys)) {
                AcquireSRWLockExclusive(&overlay_input_lock);
                if (overlay_input_count < sizeof overlay_inputs / sizeof *overlay_inputs) {
                        overlay_inputs[overlay_input_count++] = OverlayInput{ message, w, l };
                }
                ReleaseSRWLockExclusive(&overlay_input_lock);
                return 0;
        }
        if (focused && message == WM_INPUT) {
                return DefWindowProcW(window, message, w, l);
        }
        return CallWindowProcW(overlay_window_next, window, message, w, l);
}

static SHORT WINAPI overlay_async_key_held(int vk)
{
        return overlay_focused() ? 0 : overlay_async_key(vk);
}

static SHORT WINAPI overlay_key_held(int vk)
{
        return overlay_focused() ? 0 : overlay_key(vk);
}

static BOOL WINAPI overlay_keyboard_held(PBYTE keys)
{
        BOOL read = overlay_keyboard(keys);
        if (read && overlay_focused()) {
                memset(keys, 0, 256);
        }
        return read;
}

static void overlay_take_keys(void)
{
        HMODULE self = NULL;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(void *)overlay_take_keys, &self);
        HMODULE modules[1024];
        DWORD bytes = 0;
        if (!K32EnumProcessModules(GetCurrentProcess(), modules, sizeof modules, &bytes)) {
                return;
        }
        void *const from[] = { (void *)overlay_async_key, (void *)overlay_key, (void *)overlay_keyboard };
        void *const to[] = { (void *)overlay_async_key_held, (void *)overlay_key_held, (void *)overlay_keyboard_held };
        for (DWORD m = 0; m < bytes / sizeof *modules && m < sizeof modules / sizeof *modules; m++) {
                if (modules[m] == self) {
                        continue;
                }
                u8 *base = (u8 *)modules[m];
                const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
                const IMAGE_DATA_DIRECTORY *imports = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
                if (!imports->VirtualAddress || !imports->Size) {
                        continue;
                }
                for (const IMAGE_IMPORT_DESCRIPTOR *d = (const IMAGE_IMPORT_DESCRIPTOR *)(base + imports->VirtualAddress); d->Name; d++) {
                        for (void **slot = (void **)(base + d->FirstThunk); *slot; slot++) {
                                for (size_t k = 0; k < sizeof from / sizeof *from; k++) {
                                        if (*slot == from[k]) {
                                                overlay_patch(slot, to[k]);
                                        }
                                }
                        }
                }
        }
}

static void overlay_teardown(void)
{
        if (overlay.list && overlay.event) {
                overlay.fence->SetEventOnCompletion(overlay.fenced, overlay.event);
                WaitForSingleObject(overlay.event, 1000);
        }
        if (ImGui::GetCurrentContext() && ImGui::GetIO().BackendRendererUserData) {
                ImGui_ImplDX12_Shutdown();
        }
        for (u32 i = 0; i < 8; i++) {
                if (overlay.frames[i].allocator) {
                        overlay.frames[i].allocator->Release();
                }
        }
        IUnknown *const held[] = { overlay.list, overlay.fence, overlay.srv, overlay.rtv, overlay.upload, overlay.queue, overlay.device, overlay.chain };
        overlay_release(held, sizeof held / sizeof *held);
        if (overlay.event) {
                CloseHandle(overlay.event);
        }
        overlay = Overlay{};
}

static void overlay_draw(IDXGISwapChain *given, UINT flags)
{
        if (overlay_inside || (flags & DXGI_PRESENT_TEST)) {
                return;
        }
        AcquireSRWLockExclusive(&overlay_lock);
        u64 now = GetTickCount64();
        if (given != overlay.given && overlay.list && now - overlay.presented < 500) {
                if (!overlay_told_other) {
                        overlay_told_other = true;
                        DXGI_SWAP_CHAIN_DESC desc = {};
                        given->GetDesc(&desc);
                        client_log(LOG_INFO, "Another %ux%u swap chain (%p) presents too; the overlay stays on the first", desc.BufferDesc.Width, desc.BufferDesc.Height, (void *)given);
                }
                ReleaseSRWLockExclusive(&overlay_lock);
                return;
        }
        if (given != overlay.given) {
                overlay_teardown();
                overlay.given = given;
                bool found = SUCCEEDED(given->QueryInterface(IID_PPV_ARGS(&overlay.chain))) && SUCCEEDED(overlay.chain->GetDevice(IID_PPV_ARGS(&overlay.device)));
                for (size_t offset = 0; found && offset < 0x1000 && !overlay.queue; offset += sizeof(void *)) {
                        void *candidate = overlay_read((const u8 *)given + offset);
                        if (!candidate || overlay_read(candidate) != overlay_queue_table) {
                                continue;
                        }
                        ID3D12CommandQueue *queue = (ID3D12CommandQueue *)candidate;
                        ID3D12Device *owner = NULL;
                        if (queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT && SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&owner)))) {
                                if (owner == overlay.device) {
                                        queue->AddRef();
                                        overlay.queue = queue;
                                }
                                owner->Release();
                        }
                }
                if (found && !overlay.queue && !overlay_told) {
                        overlay_told = true;
                        client_log(LOG_WARN, "The overlay is off: the game swap chain doesn't show which command queue presents it");
                }
                if (overlay.queue) {
                        DXGI_SWAP_CHAIN_DESC1 desc = {};
                        overlay.chain->GetDesc1(&desc);
                        overlay.chain->GetHwnd(&overlay.window);
                        D3D12_DESCRIPTOR_HEAP_DESC rtv = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0 };
                        D3D12_DESCRIPTOR_HEAP_DESC srv = { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 64, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
                        D3D12_COMMAND_QUEUE_DESC upload = {};
                        upload.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
                        bool made = SUCCEEDED(overlay.device->CreateCommandQueue(&upload, IID_PPV_ARGS(&overlay.upload)));
                        made = made && SUCCEEDED(overlay.device->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&overlay.rtv)));
                        made = made && SUCCEEDED(overlay.device->CreateDescriptorHeap(&srv, IID_PPV_ARGS(&overlay.srv)));
                        made = made && SUCCEEDED(overlay.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&overlay.fence)));
                        for (u32 i = 0; i < 8 && made; i++) {
                                made = SUCCEEDED(overlay.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&overlay.frames[i].allocator)));
                        }
                        made = made && SUCCEEDED(overlay.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, overlay.frames[0].allocator, NULL, IID_PPV_ARGS(&overlay.list)));
                        made = made && SUCCEEDED(overlay.list->Close());
                        overlay.event = CreateEventW(NULL, FALSE, FALSE, NULL);
                        if (!made || !overlay.event) {
                                client_log(LOG_WARN, "The overlay is off: its Direct3D 12 objects couldn't be made");
                                overlay_teardown();
                                overlay.given = given;
                        }
                        if (overlay.list) {
                                overlay.srv_free = ~0ull;
                                overlay.srv_step = overlay.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                                if (!ImGui::GetCurrentContext()) {
                                        ImGui::CreateContext();
                                        ImGuiIO &io = ImGui::GetIO();
                                        io.IniFilename = NULL;
                                        io.LogFilename = NULL;
                                        ImFontConfig config;
                                        config.OversampleH = 2;
                                        config.OversampleV = 2;
                                        config.FontDataOwnedByAtlas = false;
                                        wchar_t path[520];
                                        DWORD length = GetEnvironmentVariableW(L"WINDIR", path, sizeof path / sizeof *path);
                                        _snwprintf(path, sizeof path / sizeof *path, L"%ls\\Fonts\\consola.ttf", length && length < sizeof path / sizeof *path - 32 ? path : L"C:\\Windows");
                                        char *face = NULL;
                                        size_t size = 0;
                                        if (client_read_file(path, 1u << 24, &face, &size)) {
                                                overlay_face = io.Fonts->AddFontFromMemoryTTF(face, (int)size, 12.0f, &config);
                                        } else {
                                                config.SizePixels = 12.0f;
                                                overlay_face = io.Fonts->AddFontDefault(&config);
                                        }
                                        overlay_notice_face = client_notice_face_size ? io.Fonts->AddFontFromMemoryTTF((void *)client_notice_face, (int)client_notice_face_size, 25.0f, &config) : NULL;
                                }
                                if (overlay_window != overlay.window) {
                                        if (overlay_window_next && (WNDPROC)GetWindowLongPtrW(overlay_window, GWLP_WNDPROC) == overlay_window_proc) {
                                                SetWindowLongPtrW(overlay_window, GWLP_WNDPROC, (LONG_PTR)overlay_window_next);
                                                overlay_window_next = NULL;
                                        }
                                        if (!overlay_window_next) {
                                                overlay_window = overlay.window;
                                                overlay_window_next = (WNDPROC)SetWindowLongPtrW(overlay.window, GWLP_WNDPROC, (LONG_PTR)overlay_window_proc);
                                        }
                                }
                                ImGui_ImplDX12_InitInfo info;
                                info.Device = overlay.device;
                                info.CommandQueue = overlay.upload;
                                info.NumFramesInFlight = 8;
                                info.RTVFormat = desc.Format;
                                info.DSVFormat = DXGI_FORMAT_UNKNOWN;
                                info.SrvDescriptorHeap = overlay.srv;
                                info.SrvDescriptorAllocFn = overlay_srv_alloc;
                                info.SrvDescriptorFreeFn = overlay_srv_free;
                                ImGui_ImplDX12_Init(&info);
                                client_log(LOG_INFO, "Resolution (%ux%u), swap chain (%p)", desc.Width, desc.Height, (void *)given);
                        }
                }
        }
        overlay.presented = now;
        if (overlay.list) {
                bool f7 = GetForegroundWindow() == overlay_window && (GetAsyncKeyState(VK_F7) & 0x8000);
                if (f7 && !overlay.f7) {
                        if (overlay_open && overlay_released) {
                                overlay_released = false;
                                overlay_let_go = true;
                        } else {
                                overlay_open = !overlay_open;
                                overlay_released = false;
                                overlay_opened = overlay_open;
                                if (overlay_open) {
                                        overlay_take_keys();
                                }
                        }
                        AcquireSRWLockExclusive(&overlay_input_lock);
                        overlay_input_count = 0;
                        ReleaseSRWLockExclusive(&overlay_input_lock);
                }
                overlay.f7 = f7;
                if (overlay_focused() != overlay_cursor_wanted) {
                        overlay_cursor_wanted = overlay_focused();
                        PostMessageW(overlay_window, WM_NULL, 0, 0);
                }
                char notice[sizeof overlay_notice];
                LARGE_INTEGER now;
                LARGE_INTEGER frequency;
                QueryPerformanceCounter(&now);
                QueryPerformanceFrequency(&frequency);
                AcquireSRWLockShared(&overlay_notice_lock);
                memcpy(notice, overlay_notice, sizeof notice);
                float age = (float)(now.QuadPart - overlay_notice_at) / (float)frequency.QuadPart;
                ReleaseSRWLockShared(&overlay_notice_lock);
                bool noticed = notice[0] && age < 4.0f;
                OverlayFrame *frame = &overlay.frames[overlay.next % 8];
                if ((noticed || overlay_open) && overlay.fence->GetCompletedValue() >= frame->done) {
                        DXGI_SWAP_CHAIN_DESC1 desc = {};
                        overlay.chain->GetDesc1(&desc);
                        float scale = fminf(fmaxf((float)desc.Height / 720.0f, 0.6f), 4.0f);
                        scale = roundf(scale * 20.0f) / 20.0f;
                        if (fabsf(scale - overlay.scale) > 0.01f) {
                                ImGuiStyle style;
                                ImGui::StyleColorsDark(&style);
                                style.ScaleAllSizes(scale);
                                style.FontScaleMain = scale;
                                ImGui::GetStyle() = style;
                                overlay.scale = scale;
                        }
                        ImGui_ImplDX12_NewFrame();
                        ImGuiIO &io = ImGui::GetIO();
                        RECT client = {};
                        GetClientRect(overlay_window, &client);
                        float sx = client.right > 0 ? (float)desc.Width / (float)client.right : 1.0f;
                        float sy = client.bottom > 0 ? (float)desc.Height / (float)client.bottom : 1.0f;
                        io.DisplaySize = ImVec2((float)desc.Width, (float)desc.Height);
                        io.DeltaTime = overlay.drawn ? fmaxf((float)(now.QuadPart - overlay.drawn) / (float)frequency.QuadPart, 0.0001f) : 1.0f / 60.0f;
                        overlay.drawn = now.QuadPart;
                        OverlayInput inputs[sizeof overlay_inputs / sizeof *overlay_inputs];
                        AcquireSRWLockExclusive(&overlay_input_lock);
                        u32 count = overlay_input_count;
                        memcpy(inputs, overlay_inputs, count * sizeof *inputs);
                        overlay_input_count = 0;
                        ReleaseSRWLockExclusive(&overlay_input_lock);
                        for (u32 i = 0; i < count; i++) {
                                const OverlayInput &e = inputs[i];
                                ImGuiKey key;
                                switch (e.message) {
                                case WM_MOUSEMOVE:
                                        io.AddMousePosEvent((float)GET_X_LPARAM(e.l) * sx, (float)GET_Y_LPARAM(e.l) * sy);
                                        break;
                                case WM_LBUTTONDOWN:
                                case WM_LBUTTONDBLCLK:
                                case WM_LBUTTONUP:
                                        io.AddMouseButtonEvent(ImGuiMouseButton_Left, e.message != WM_LBUTTONUP);
                                        break;
                                case WM_RBUTTONDOWN:
                                case WM_RBUTTONDBLCLK:
                                case WM_RBUTTONUP:
                                        io.AddMouseButtonEvent(ImGuiMouseButton_Right, e.message != WM_RBUTTONUP);
                                        break;
                                case WM_MBUTTONDOWN:
                                case WM_MBUTTONDBLCLK:
                                case WM_MBUTTONUP:
                                        io.AddMouseButtonEvent(ImGuiMouseButton_Middle, e.message != WM_MBUTTONUP);
                                        break;
                                case WM_MOUSEWHEEL:
                                        io.AddMouseWheelEvent(0.0f, (float)GET_WHEEL_DELTA_WPARAM(e.w) / (float)WHEEL_DELTA);
                                        break;
                                case WM_CHAR:
                                        io.AddInputCharacterUTF16((ImWchar16)e.w);
                                        break;
                                case WM_KEYDOWN:
                                case WM_KEYUP:
                                        key = e.w >= 'A' && e.w <= 'Z' ? (ImGuiKey)(ImGuiKey_A + (int)(e.w - 'A')) : ImGuiKey_None;
                                        for (const auto &[vk, named] : { std::pair<WPARAM, ImGuiKey>{ VK_BACK, ImGuiKey_Backspace }, std::pair<WPARAM, ImGuiKey>{ VK_TAB, ImGuiKey_Tab }, std::pair<WPARAM, ImGuiKey>{ VK_RETURN, ImGuiKey_Enter }, std::pair<WPARAM, ImGuiKey>{ VK_ESCAPE, ImGuiKey_Escape }, std::pair<WPARAM, ImGuiKey>{ VK_CONTROL, ImGuiMod_Ctrl }, std::pair<WPARAM, ImGuiKey>{ VK_SHIFT, ImGuiMod_Shift }, std::pair<WPARAM, ImGuiKey>{ VK_PRIOR, ImGuiKey_PageUp }, std::pair<WPARAM, ImGuiKey>{ VK_NEXT, ImGuiKey_PageDown }, std::pair<WPARAM, ImGuiKey>{ VK_END, ImGuiKey_End }, std::pair<WPARAM, ImGuiKey>{ VK_HOME, ImGuiKey_Home }, std::pair<WPARAM, ImGuiKey>{ VK_LEFT, ImGuiKey_LeftArrow }, std::pair<WPARAM, ImGuiKey>{ VK_UP, ImGuiKey_UpArrow }, std::pair<WPARAM, ImGuiKey>{ VK_RIGHT, ImGuiKey_RightArrow }, std::pair<WPARAM, ImGuiKey>{ VK_DOWN, ImGuiKey_DownArrow }, std::pair<WPARAM, ImGuiKey>{ VK_INSERT, ImGuiKey_Insert }, std::pair<WPARAM, ImGuiKey>{ VK_DELETE, ImGuiKey_Delete } }) {
                                                key = vk == e.w ? named : key;
                                        }
                                        if (key != ImGuiKey_None) {
                                                io.AddKeyEvent(key, e.message == WM_KEYDOWN);
                                        }
                                        break;
                                }
                        }
                        ImGui::NewFrame();
                        if (noticed) {
                                float alpha = fminf(fmaxf(fminf(age / 0.25f, (4.0f - age) / 0.25f), 0.0f), 1.0f);
                                ImGui::PushFont(overlay_notice_face, 25.0f);
                                float em = ImGui::GetFontSize();
                                ImVec2 size = ImGui::CalcTextSize(notice);
                                float x = (io.DisplaySize.x - size.x) * 0.5f;
                                float y = io.DisplaySize.y * 0.105f;
                                ImVec2 from(x - em * 0.55f, y - em * 0.12f);
                                ImVec2 to(x + size.x + em * 0.55f, y + size.y + em * 0.12f);
                                float line = fmaxf(em * 0.06f, 1.0f);
                                float outline = fmaxf(em * 0.03f, 1.0f);
                                float out = (line + outline) * 0.5f;
                                ImDrawList *draw = ImGui::GetForegroundDrawList();
                                draw->AddRect(ImVec2(from.x - out, from.y - out), ImVec2(to.x + out, to.y + out), ImGui::ColorConvertFloat4ToU32(ImVec4(0.0f, 0.0f, 0.0f, alpha)), 0.0f, outline);
                                draw->AddRectFilled(from, to, ImGui::ColorConvertFloat4ToU32(ImVec4(0.84f, 0.23f, 0.29f, alpha)));
                                draw->AddRect(from, to, ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 0.56f, 0.6f, alpha)), 0.0f, line);
                                draw->AddText(ImVec2(x, y), ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 1.0f, 1.0f, alpha)), notice);
                                ImGui::PopFont();
                        }
                        if (overlay_open) {
                                float height = scale * 720.0f;
                                float pixels = height >= 1080.0f ? 15.0f * height / 1080.0f : height >= 936.0f ? 12.0f + 3.0f * (height - 936.0f) / 144.0f : height >= 720.0f ? 11.0f + (height - 720.0f) / 216.0f : 11.0f * height / 720.0f;
                                overlay_open = console_draw(overlay_face, roundf(pixels), overlay_released, overlay_let_go, overlay_opened);
                                overlay_let_go = false;
                                overlay_opened = false;
                        }
                        overlay_hovered = io.WantCaptureMouse;
                        ImGui::Render();
                        overlay.next++;
                        ID3D12Resource *buffer = NULL;
                        if (SUCCEEDED(overlay.chain->GetBuffer(overlay.chain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&buffer)))) {
                                frame->allocator->Reset();
                                overlay.list->Reset(frame->allocator, NULL);
                                D3D12_CPU_DESCRIPTOR_HANDLE target = overlay.rtv->GetCPUDescriptorHandleForHeapStart();
                                overlay.device->CreateRenderTargetView(buffer, NULL, target);
                                D3D12_RESOURCE_BARRIER barrier = {};
                                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                                barrier.Transition.pResource = buffer;
                                barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                                barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
                                barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
                                overlay.list->ResourceBarrier(1, &barrier);
                                overlay.list->OMSetRenderTargets(1, &target, FALSE, NULL);
                                overlay.list->SetDescriptorHeaps(1, &overlay.srv);
                                ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), overlay.list);
                                barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
                                barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
                                overlay.list->ResourceBarrier(1, &barrier);
                                overlay.list->Close();
                                ID3D12CommandList *lists[] = { overlay.list };
                                overlay.queue->ExecuteCommandLists(1, lists);
                                overlay.queue->Signal(overlay.fence, ++overlay.fenced);
                                frame->done = overlay.fenced;
                                buffer->Release();
                        }
                }
        }
        ReleaseSRWLockExclusive(&overlay_lock);
}

static HRESULT STDMETHODCALLTYPE overlay_present(IDXGISwapChain *given, UINT interval, UINT flags)
{
        overlay_draw(given, flags);
        bool inside = overlay_inside;
        overlay_inside = true;
        HRESULT result = overlay_present_next(given, interval, flags);
        overlay_inside = inside;
        return result;
}

static HRESULT STDMETHODCALLTYPE overlay_present1(IDXGISwapChain1 *given, UINT interval, UINT flags, const DXGI_PRESENT_PARAMETERS *parameters)
{
        overlay_draw(given, flags);
        bool inside = overlay_inside;
        overlay_inside = true;
        HRESULT result = overlay_present1_next(given, interval, flags, parameters);
        overlay_inside = inside;
        return result;
}

extern "C" void overlay_notify(const char *text, size_t size)
{
        wchar_t wide[1024];
        int letters = MultiByteToWideChar(CP_UTF8, 0, text, (int)(size < 1023 ? size : 1023), wide, 1023);
        wchar_t upper[1024];
        int changed = LCMapStringEx(LOCALE_NAME_USER_DEFAULT, LCMAP_UPPERCASE, wide, letters, upper, 1023, NULL, NULL, 0);
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        AcquireSRWLockExclusive(&overlay_notice_lock);
        int bytes = WideCharToMultiByte(CP_UTF8, 0, upper, changed, overlay_notice, (int)sizeof overlay_notice - 1, NULL, NULL);
        overlay_notice[bytes > 0 ? bytes : 0] = 0;
        overlay_notice_at = now.QuadPart;
        ReleaseSRWLockExclusive(&overlay_notice_lock);
}

extern "C" bool overlay_game_has_keys(void)
{
        return !overlay_focused() && (!overlay_window || GetForegroundWindow() == overlay_window);
}

extern "C" void overlay_quit(void)
{
        PostMessageW(overlay_window, WM_SYSCOMMAND, SC_CLOSE, 0);
}

extern "C" void overlay_install(void)
{
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        *(void **)&overlay_async_key = (void *)GetProcAddress(user32, "GetAsyncKeyState");
        *(void **)&overlay_key = (void *)GetProcAddress(user32, "GetKeyState");
        *(void **)&overlay_keyboard = (void *)GetProcAddress(user32, "GetKeyboardState");
        HMODULE d3d12 = LoadLibraryW(L"d3d12.dll");
        HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
        PFN_D3D12_CREATE_DEVICE create_device = d3d12 ? (PFN_D3D12_CREATE_DEVICE)(void *)GetProcAddress(d3d12, "D3D12CreateDevice") : NULL;
        HRESULT (WINAPI *create_factory)(REFIID, void **) = dxgi ? (HRESULT (WINAPI *)(REFIID, void **))(void *)GetProcAddress(dxgi, "CreateDXGIFactory1") : NULL;
        if (!create_device || !create_factory) {
                client_log(LOG_WARN, "The overlay is off: d3d12.dll or dxgi.dll couldn't be loaded");
                return;
        }
        HWND window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 8, 8, NULL, NULL, NULL, NULL);
        ID3D12Device *device = NULL;
        ID3D12CommandQueue *queue = NULL;
        IDXGIFactory2 *factory = NULL;
        IDXGISwapChain1 *chain = NULL;
        D3D12_COMMAND_QUEUE_DESC queue_desc = {};
        queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        DXGI_SWAP_CHAIN_DESC1 chain_desc = {};
        chain_desc.Width = 8;
        chain_desc.Height = 8;
        chain_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        chain_desc.SampleDesc.Count = 1;
        chain_desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        chain_desc.BufferCount = 2;
        chain_desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        bool made = window && SUCCEEDED(create_device(NULL, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)));
        made = made && SUCCEEDED(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue)));
        made = made && SUCCEEDED(create_factory(IID_PPV_ARGS(&factory)));
        made = made && SUCCEEDED(factory->CreateSwapChainForHwnd(queue, window, &chain_desc, NULL, NULL, &chain));
        if (made) {
                void **table = *(void ***)chain;
                overlay_queue_table = *(void **)queue;
                *(void **)&overlay_present_next = table[8];
                *(void **)&overlay_present1_next = table[22];
                if (!overlay_patch(&table[8], (void *)overlay_present) || !overlay_patch(&table[22], (void *)overlay_present1)) {
                        client_log(LOG_WARN, "The overlay is off: Present couldn't be hooked");
                }
        } else {
                client_log(LOG_WARN, "The overlay is off: a Direct3D 12 swap chain couldn't be made to find Present");
        }
        IUnknown *const held[] = { chain, factory, queue, device };
        overlay_release(held, sizeof held / sizeof *held);
        if (window) {
                DestroyWindow(window);
        }
}
