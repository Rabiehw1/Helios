/**
 * @file helios/process_audio.h
 * @brief Windows application loopback for one validated game tree. Never opens the desktop mix.
 */
#pragma once
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <vector>
#include <wrl/client.h>

namespace helios::tv {
  using Microsoft::WRL::ComPtr;

  /** @brief Agile completion handler. Windows retains a reference even if activation times out. */
  class activation final: public IActivateAudioInterfaceCompletionHandler {
    std::atomic<ULONG> refs {1};  ///< Creator and in-flight activation references.

  public:
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);  ///< Completion signal.
    HRESULT result = E_PENDING;  ///< Driver activation result.
    ComPtr<IAudioClient> client;  ///< Loopback endpoint.
    /** @brief Release the wait handle when the last reference goes away. */
    ~activation() {
      if (done) CloseHandle(done);
    }
    /** @brief Advertise a free-threaded callback. */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
      if (!out) return E_POINTER;
      *out = nullptr;
      if (id != __uuidof(IUnknown) && id != __uuidof(IAgileObject) &&
          id != __uuidof(IActivateAudioInterfaceCompletionHandler)) return E_NOINTERFACE;
      *out = static_cast<IActivateAudioInterfaceCompletionHandler *>(this);
      AddRef();
      return S_OK;
    }
    /** @brief Keep the callback alive. */
    ULONG STDMETHODCALLTYPE AddRef() override {
      return ++refs;
    }
    /** @brief Destroy only after the waiter and callback have both finished. */
    ULONG STDMETHODCALLTYPE Release() override {
      auto left = --refs;
      if (!left) delete this;
      return left;
    }
    /** @brief Transfer the endpoint to the waiting stream. */
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation *op) override {
      ComPtr<IUnknown> object;
      HRESULT hr = E_FAIL;
      result = op->GetActivateResult(&hr, object.GetAddressOf());
      if (SUCCEEDED(result)) result = hr;
      if (SUCCEEDED(result)) result = object ? object.As(&client) : E_POINTER;
      SetEvent(done);
      return S_OK;
    }
  };

  /** @brief Process-specific WASAPI reader for 48 kHz float Opus input. */
  class game_audio {
    ComPtr<IAudioClient> client;  ///< Active process loopback endpoint.
    ComPtr<IAudioCaptureClient> reader;  ///< Stream packet reader.
    std::vector<float> pending;  ///< Remainder of the last Windows packet.
    size_t offset = 0;  ///< Next unconsumed sample.
    unsigned channels = 0;  ///< Negotiated Moonlight layout.
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);  ///< Packet availability event.

  public:
    game_audio() = default;
    game_audio(const game_audio &) = delete;
    game_audio &operator=(const game_audio &) = delete;
    /** @brief Close the stream before releasing its event handle. */
    ~game_audio() {
      close();
      if (event) CloseHandle(event);
    }

    /** @brief Discard buffered audio on any change of game or stream. */
    void close() {
      if (client) client->Stop();
      reader.Reset();
      client.Reset();
      pending.clear();
      offset = 0;
    }

    /** @brief Activate include-tree capture without changing playback devices. */
    HRESULT open(DWORD pid, unsigned count) {
      close();
      if (!pid || !event || (count != 2 && count != 6 && count != 8)) return E_INVALIDARG;
      static const auto mm = LoadLibraryExW(L"mmdevapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
      if (!mm) return E_NOTIMPL;
      static const auto activate = reinterpret_cast<decltype(&ActivateAudioInterfaceAsync)>(
        GetProcAddress(mm, "ActivateAudioInterfaceAsync"));
      if (!activate) return E_NOTIMPL;
      // MinGW lacks audioclientactivationparams.h. These are the three DWORDs
      // of AUDIOCLIENT_ACTIVATION_PARAMS for PROCESS_LOOPBACK / INCLUDE_TREE.
      DWORD params[] = {1, pid, 0};
      PROPVARIANT blob {};
      blob.vt = VT_BLOB;
      blob.blob = {sizeof(params), reinterpret_cast<BYTE *>(params)};
      ComPtr<activation> waiter;
      waiter.Attach(new activation());
      if (!waiter->done) return E_OUTOFMEMORY;
      ComPtr<IActivateAudioInterfaceAsyncOperation> op;
      auto hr = activate(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &blob, waiter.Get(), op.GetAddressOf());
      if (FAILED(hr)) return hr;
      if (WaitForSingleObject(waiter->done, 1500) != WAIT_OBJECT_0) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
      if (FAILED(waiter->result)) return waiter->result;
      auto endpoint = waiter->client;
      WAVEFORMATEXTENSIBLE fmt {};
      fmt.Format = {WAVE_FORMAT_EXTENSIBLE, static_cast<WORD>(count), 48000, 48000 * count * 4,
                    static_cast<WORD>(count * 4), 32, 22};
      fmt.Samples.wValidBitsPerSample = 32;
      fmt.dwChannelMask = count == 2 ? 3 : count == 6 ? 0x3f : 0x63f;
      fmt.SubFormat = {3, 0, 0x10, {0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71}};
      hr = endpoint->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                                  AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM,
                                0, 0, &fmt.Format, nullptr);
      if (FAILED(hr)) return hr;
      ComPtr<IAudioCaptureClient> stream;
      hr = endpoint->GetService(IID_PPV_ARGS(stream.GetAddressOf()));
      if (FAILED(hr)) return hr;
      ResetEvent(event);
      hr = endpoint->SetEventHandle(event);
      if (FAILED(hr)) return hr;
      hr = endpoint->Start();
      if (FAILED(hr)) return hr;
      channels = count;
      client = endpoint;
      reader = stream;
      return S_OK;
    }

    /** @brief Read one encoder frame, with a bounded wait even if the process dies. */
    HRESULT read(std::vector<float> &out) {
      if (!reader) return E_UNEXPECTED;
      const auto deadline = GetTickCount64() + 40;
      size_t n = 0;
      while (n < out.size()) {
        if (offset == pending.size()) {
          BYTE *bytes = nullptr;
          UINT32 frames = 0;
          DWORD flags = 0;
          auto hr = reader->GetBuffer(&bytes, &frames, &flags, nullptr, nullptr);
          if (FAILED(hr)) return hr;
          if (!frames) {
            auto now = GetTickCount64();
            if (now >= deadline || WaitForSingleObject(event, static_cast<DWORD>(deadline - now)) != WAIT_OBJECT_0) {
              std::fill(out.begin() + n, out.end(), 0.0f);
              return S_FALSE;
            }
            continue;
          }
          pending.resize(size_t(frames) * channels);
          if (flags & AUDCLNT_BUFFERFLAGS_SILENT || !bytes) std::fill(pending.begin(), pending.end(), 0.0f);
          else std::memcpy(pending.data(), bytes, pending.size() * sizeof(float));
          hr = reader->ReleaseBuffer(frames);
          if (FAILED(hr)) return hr;
          offset = 0;
        }
        auto take = std::min(out.size() - n, pending.size() - offset);
        std::copy_n(pending.data() + offset, take, out.data() + n);
        offset += take;
        n += take;
      }
      return S_OK;
    }
  };
}
