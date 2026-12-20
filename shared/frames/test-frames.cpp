// SPDX-License-Identifier: MIT
/**
 * @file test-frames.cpp
 * @brief Two-process Windows GPU smoke test, including a deliberately slow consumer.
 */
#include "frame_channel.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::printf("FAIL %d %s\n", __LINE__, #x); return 1; } } while (0)
#define OK(x) do { HRESULT result = (x); if (result != S_OK) { std::printf("FAIL %d %s = %08lx\n", __LINE__, #x, result); return 1; } } while (0)

namespace {
  using namespace arcadia_frames;
  using clock_type = std::chrono::steady_clock;
  constexpr int count = 120;  ///< Test frames.
  constexpr descriptor mode {1, 1920, 1080, DXGI_FORMAT_B8G8R8A8_UNORM, 60000, 1001};  ///< Test stream.

  /** @brief A bounded wait for the benchmark only. Production renderers poll and skip. */
  bool completed(ID3D11Fence *fence, uint64_t target, HANDLE event) {
    return SUCCEEDED(fence->SetEventOnCompletion(target, event)) &&
           WaitForSingleObject(event, 3000) == WAIT_OBJECT_0 && fence->GetCompletedValue() == target;
  }

  /** @brief Import inherited handles, copy into private GPU memory and verify endpoint pixels. */
  int consume(ID3D11Device *device, char **argv) {
    owned_handle image(reinterpret_cast<HANDLE>(std::stoull(argv[2])), CloseHandle);
    owned_handle sync(reinterpret_cast<HANDLE>(std::stoull(argv[3])), CloseHandle);
    descriptor desc = mode;
    desc.adapter.LowPart = std::stoul(argv[4]);
    desc.adapter.HighPart = std::stol(argv[5]);
    auto wrong = desc;
    ++wrong.width;
    consumer mismatch;
    CHECK(mismatch.open(device, wrong, image.get(), sync.get()) == E_INVALIDARG);
    wrong = desc;
    ++wrong.adapter.LowPart;
    consumer different;
    CHECK(different.open(device, wrong, image.get(), sync.get()) == E_INVALIDARG);
    consumer peer;
    OK(peer.open(device, desc, image.get(), sync.get()));
    D3D11_TEXTURE2D_DESC t {};
    peer.texture->GetDesc(&t);
    t.MiscFlags = 0;
    ComPtr<ID3D11Texture2D> local, pixel;
    OK(device->CreateTexture2D(&t, nullptr, local.GetAddressOf()));
    t.Width = t.Height = 1;
    t.BindFlags = 0;
    t.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    t.Usage = D3D11_USAGE_STAGING;
    OK(device->CreateTexture2D(&t, nullptr, pixel.GetAddressOf()));
    owned_handle event(CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle);
    for (int i = 0; i < count; ++i) {
      CHECK(completed(peer.fence.Get(), peer.next, event.get()));
      if (!i) Sleep(80);
      OK(peer.receive([&](auto *ctx, auto *src) {
        ctx->CopyResource(local.Get(), src);
        return S_OK;
      }));
      if (i == 0 || i == count - 1) {
        D3D11_BOX box {960, 540, 0, 961, 541, 1};
        peer.queue->CopySubresourceRegion(pixel.Get(), 0, 0, 0, 0, local.Get(), 0, &box);
        D3D11_MAPPED_SUBRESOURCE data {};
        OK(peer.queue->Map(pixel.Get(), 0, D3D11_MAP_READ, 0, &data));
        auto color = *static_cast<uint32_t *>(data.pData);
        peer.queue->Unmap(pixel.Get(), 0);
        CHECK(color == (i ? 0xff0000ffu : 0xffff0000u));
      }
    }
    return 0;
  }

  /** @brief Pass only these two handles to the consumer, without public names or global objects. */
  HANDLE spawn(const producer &sender) {
    std::array<HANDLE,2> handles {};
    owned_handle image(nullptr, CloseHandle), sync(nullptr, CloseHandle);
    auto duplicate = [](HANDLE source, owned_handle &target) {
      HANDLE h = nullptr;
      if (!DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(), &h, 0, TRUE, DUPLICATE_SAME_ACCESS)) return false;
      target.reset(h);
      return true;
    };
    if (!duplicate(sender.image_handle.get(), image) || !duplicate(sender.fence_handle.get(), sync)) return nullptr;
    handles = {image.get(), sync.get()};
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<BYTE> buffer(bytes);
    STARTUPINFOEXW info {};
    info.StartupInfo.cb = sizeof(info);
    info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
    if (!InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &bytes)) return nullptr;
    PROCESS_INFORMATION process {};
    wchar_t path[32768] {};
    if (GetModuleFileNameW(nullptr, path, 32768) &&
        UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                  handles.data(), sizeof(handles), nullptr, nullptr)) {
      std::wstring cmd = std::wstring(L"\"") + path + L"\" --read";
      for (auto h : handles) cmd += L" " + std::to_wstring(reinterpret_cast<uintptr_t>(h));
      cmd += L" " + std::to_wstring(sender.info.adapter.LowPart) + L" " + std::to_wstring(sender.info.adapter.HighPart);
      if (CreateProcessW(path, cmd.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                         nullptr, nullptr, &info.StartupInfo, &process)) CloseHandle(process.hThread);
    }
    DeleteProcThreadAttributeList(info.lpAttributeList);
    return process.hProcess;
  }
}

/** @brief Render a known alternating color pattern and time acknowledged GPU copies. */
int main(int argc, char **argv) {
  ComPtr<ID3D11Device> gpu;
  ComPtr<ID3D11DeviceContext> ctx;
  OK(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                       nullptr, 0, D3D11_SDK_VERSION, gpu.GetAddressOf(), nullptr, ctx.GetAddressOf()));
  if (argc == 6 && std::string(argv[1]) == "--read") return consume(gpu.Get(), argv);
  CHECK(argc == 1);
  auto bad = mode;
  bad.denominator = 0;
  CHECK(!bad.valid());
  bad = mode;
  bad.height = 0;
  CHECK(!bad.valid());
  producer sender;
  OK(sender.create(gpu.Get(), mode));
  D3D11_TEXTURE2D_DESC desc {};
  sender.texture->GetDesc(&desc);
  desc.MiscFlags = 0;
  ComPtr<ID3D11Texture2D> frame;
  ComPtr<ID3D11RenderTargetView> target;
  OK(gpu->CreateTexture2D(&desc, nullptr, frame.GetAddressOf()));
  OK(gpu->CreateRenderTargetView(frame.Get(), nullptr, target.GetAddressOf()));
  owned_handle child(spawn(sender), CloseHandle);
  CHECK(child);
  owned_handle event(CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle);
  std::vector<double> timings;
  for (int i = 0; i < count; ++i) {
    const float rgb[] = {i % 2 ? 0.f : 1.f, 0, i % 2 ? 1.f : 0.f, 1};
    ctx->ClearRenderTargetView(target.Get(), rgb);
    auto begin = clock_type::now();
    OK(sender.publish(frame.Get()));
    if (!i) CHECK(sender.publish(frame.Get()) == S_FALSE);
    if (!completed(sender.fence.Get(), sender.next - 1, event.get())) {
      DWORD code = 0;
      GetExitCodeProcess(child.get(), &code);
      std::printf("No response at frame %d reader exit %lu\n", i, code);
      return 1;
    }
    if (i >= 10) timings.push_back(std::chrono::duration<double,std::milli>(clock_type::now() - begin).count());
  }
  DWORD code = 1;
  CHECK(WaitForSingleObject(child.get(), 4000) == WAIT_OBJECT_0 && GetExitCodeProcess(child.get(), &code) && !code);
  std::sort(timings.begin(), timings.end());
  std::printf("GPU round trip %ux%u, %d frames, median %.3f ms p95 %.3f ms\n",
              mode.width, mode.height, count, timings[timings.size()/2], timings[(timings.size()*95-1)/100]);
  // The absent reader can never stall the game or cause an overwrite.
  OK(sender.publish(frame.Get()));
  CHECK(sender.publish(frame.Get()) == S_FALSE);
  std::puts("Descriptor checks, pixel checks, stalled reader, exit and backpressure passed");
}
