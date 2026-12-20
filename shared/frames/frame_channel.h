// SPDX-License-Identifier: MIT
/**
 * @file frame_channel.h
 * @brief Single-frame Windows GPU transport. No host or emulator dependencies.
 */
#pragma once
#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <cstdint>
#include <memory>

namespace arcadia_frames {
  using Microsoft::WRL::ComPtr;
  using owned_handle = std::unique_ptr<void, decltype(&CloseHandle)>;  ///< Local NT handle.

  /** @brief Immutable descriptor negotiated once per surface, little endian. */
  struct descriptor {
    uint32_t version = 1;  ///< Protocol version.
    uint32_t width = 0;  ///< Pixels.
    uint32_t height = 0;  ///< Pixels.
    uint32_t format = DXGI_FORMAT_B8G8R8A8_UNORM;  ///< SDR BGRA or RGBA.
    uint32_t numerator = 0;  ///< Frames per second numerator.
    uint32_t denominator = 0;  ///< Frames per second denominator.
    LUID adapter {};  ///< Device identity, including on hybrid GPUs.

    /** @brief Refuse unsupported surfaces before importing any resources. */
    bool valid() const {
      return version == 1 && width && height && width <= 8192 && height <= 8192 &&
             (format == DXGI_FORMAT_B8G8R8A8_UNORM || format == DXGI_FORMAT_R8G8B8A8_UNORM) &&
             denominator && denominator <= 1001 && numerator >= denominator && numerator <= 240 * denominator;
    }
  };
  static_assert(sizeof(descriptor) == 32);

  /** @brief Identify the GPU used for rendering. Cross-adapter copies are outside this protocol. */
  inline HRESULT device_id(ID3D11Device *device, LUID &id) {
    if (!device) return E_INVALIDARG;
    ComPtr<IDXGIDevice> dx;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc {};
    auto hr = device->QueryInterface(IID_PPV_ARGS(dx.GetAddressOf()));
    if (SUCCEEDED(hr)) hr = dx->GetAdapter(adapter.GetAddressOf());
    if (SUCCEEDED(hr)) hr = adapter->GetDesc(&desc);
    if (SUCCEEDED(hr)) id = desc.AdapterLuid;
    return hr;
  }

  /** @brief One producer and one consumer share a texture and a monotonic GPU fence. */
  struct endpoint {
    descriptor info {};  ///< Current immutable surface description.
    ComPtr<ID3D11Texture2D> texture;  ///< GPU-local shared image.
    ComPtr<ID3D11Fence> fence;  ///< Odd values are ready, even values have been consumed.
    ComPtr<ID3D11DeviceContext4> queue;  ///< Immediate context used for ordered copies.
    uint64_t next = 1;  ///< Next odd value for this endpoint.

    /** @brief Bind a device that supports shared fences. */
    HRESULT bind(ID3D11Device *device, ComPtr<ID3D11Device5> &gpu) {
      if (!device || texture || fence) return E_INVALIDARG;
      auto hr = device->QueryInterface(IID_PPV_ARGS(gpu.GetAddressOf()));
      if (FAILED(hr)) return hr;
      ComPtr<ID3D11DeviceContext> context;
      device->GetImmediateContext(context.GetAddressOf());
      return context.As(&queue);
    }

    /** @brief Signal only after submitting the image write or read. Never enqueue a wait on an absent peer. */
    HRESULT signal(bool consumed) {
      const auto hr = queue->Signal(fence.Get(), next + (consumed ? 1 : 0));
      if (SUCCEEDED(hr)) {
        queue->Flush();
        next += 2;
      }
      return hr;
    }
  };

  /** @brief Own and export unnamed NT handles. Transfer only to a verified consumer. */
  struct producer final: endpoint {
    owned_handle image_handle {nullptr, CloseHandle};  ///< Texture NT handle.
    owned_handle fence_handle {nullptr, CloseHandle};  ///< Shared fence NT handle.

    /** @brief Create a new generation. The caller replaces the object on resize or adapter change. */
    HRESULT create(ID3D11Device *device, descriptor desc) {
      if (!desc.valid()) return E_INVALIDARG;
      ComPtr<ID3D11Device5> gpu;
      auto hr = bind(device, gpu);
      if (FAILED(hr)) return hr;
      info = desc;
      hr = device_id(device, info.adapter);
      if (FAILED(hr)) return hr;
      D3D11_TEXTURE2D_DESC t {};
      t.Width = info.width;
      t.Height = info.height;
      t.Format = static_cast<DXGI_FORMAT>(info.format);
      t.MipLevels = t.ArraySize = t.SampleDesc.Count = 1;
      t.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
      t.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED;
      hr = device->CreateTexture2D(&t, nullptr, texture.GetAddressOf());
      if (FAILED(hr)) return hr;
      ComPtr<IDXGIResource1> resource;
      hr = texture.As(&resource);
      if (FAILED(hr)) return hr;
      HANDLE h = nullptr;
      hr = resource->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &h);
      if (FAILED(hr)) return hr;
      image_handle.reset(h);
      hr = gpu->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(fence.GetAddressOf()));
      if (FAILED(hr)) return hr;
      hr = fence->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &h);
      if (SUCCEEDED(hr)) fence_handle.reset(h);
      return hr;
    }

    /** @brief Drop the candidate if the host still owns the previous image or the GPU failed. */
    bool writable() const {
      return fence && fence->GetCompletedValue() == next - 1;
    }

    /** @brief Copy a completed single-sample source then notify the reader without blocking gameplay. */
    HRESULT publish(ID3D11Texture2D *source) {
      if (!source || !fence) return E_INVALIDARG;
      if (!writable()) return S_FALSE;
      D3D11_TEXTURE2D_DESC d {};
      source->GetDesc(&d);
      ComPtr<ID3D11Device> src, dst;
      source->GetDevice(src.GetAddressOf());
      texture->GetDevice(dst.GetAddressOf());
      if (src.Get() != dst.Get() || d.Width != info.width || d.Height != info.height ||
          d.Format != info.format || d.ArraySize != 1 || d.MipLevels != 1 || d.SampleDesc.Count != 1 ||
          source == texture.Get()) return E_INVALIDARG;
      queue->CopyResource(texture.Get(), source);
      return signal(false);
    }
  };

  /** @brief Import a surface on the encoder GPU. */
  struct consumer final: endpoint {
    /** @brief Validate both the supplied descriptor and the actual resource. Handles stay caller-owned. */
    HRESULT open(ID3D11Device *device, const descriptor &desc, HANDLE image, HANDLE sync) {
      if (!desc.valid() || !image || !sync) return E_INVALIDARG;
      ComPtr<ID3D11Device5> gpu;
      auto hr = bind(device, gpu);
      if (FAILED(hr)) return hr;
      LUID adapter {};
      hr = device_id(device, adapter);
      if (FAILED(hr)) return hr;
      if (adapter.HighPart != desc.adapter.HighPart || adapter.LowPart != desc.adapter.LowPart) return E_INVALIDARG;
      hr = gpu->OpenSharedResource1(image, IID_PPV_ARGS(texture.GetAddressOf()));
      if (FAILED(hr)) return hr;
      D3D11_TEXTURE2D_DESC d {};
      texture->GetDesc(&d);
      if (d.Width != desc.width || d.Height != desc.height || d.Format != desc.format ||
          d.MipLevels != 1 || d.ArraySize != 1 || d.SampleDesc.Count != 1 ||
          !(d.BindFlags & D3D11_BIND_SHADER_RESOURCE)) return E_INVALIDARG;
      info = desc;
      return gpu->OpenSharedFence(sync, IID_PPV_ARGS(fence.GetAddressOf()));
    }

    /** @brief Consume at most one frame. Submit a copy or scaling pass on this queue before returning. */
    template<class Submit>
    HRESULT receive(Submit submit) {
      if (!fence) return E_UNEXPECTED;
      auto done = fence->GetCompletedValue();
      if (done > next) return E_FAIL;
      if (done != next) return S_FALSE;
      auto hr = submit(queue.Get(), texture.Get());
      if (FAILED(hr)) return hr;
      return signal(true);
    }
  };
}
