# Direct frames on Windows

This MIT component is a prototype. The installed capture path still uses the Windows display. The renderer and host keep their own licenses. A new renderer needs only the contract below and the MIT header. Avoid pulling host dependencies into the renderer.

## Surface and ownership

Allocate one GPU texture for one producer and one consumer. Pass a 32-byte little-endian version 1 descriptor, an unnamed shared texture handle and an unnamed shared fence handle. Only deliver handles to a verified peer in the same user session. The test uses a restricted Windows handle inheritance list between two copies of itself. Numeric handles in an unrelated process have no meaning. Never accept a handle from a Moonlight request or use globally writable objects.

The fields in order are version, width, height, DXGI format, rate numerator, rate denominator and the adapter LUID. Each of the first six fields is a 32-bit unsigned integer. Width and height are in pixels. The rate is rational. Supported formats are SDR BGRA8 and RGBA8 UNORM, single mip, single slice and single sample. Reject invalid size, format, rate, adapter or a mismatch between the descriptor and the opened surface. Replace the entire channel on resize, format change, device loss or game restart.

| Completed fence value | Action |
| --- | --- |
| 0 or 2n | The producer can write the next complete frame. While the previous frame is still pending, drop the new candidate. |
| 2n + 1 | Frame ready. The consumer submits its copy or scaling pass on the immediate context. |
| 2n + 2 | The consumer has submitted a signal ordered after its last read. Only a completed signal allows reuse. |

The first ready value is 1. The consumer must finish all reads from the shared resource before releasing ownership. A queued scaler should write to a host-owned output at the client's fixed stream size. Check for device removal, invalid sequences and stale frames. Drop the channel on failure. The game must always be free to present locally. The tests use bounded waits for measurements. Never place a synchronous wait or pixel readback on the game's presentation thread.

## Reproduce on Windows

From Helios in an MSYS2 UCRT64 shell with the Reality checkout alongside it, run

```sh
g++ -std=c++20 -DNOMINMAX -O2 -static shared/frames/test-frames.cpp -o cmake-build-win/test-frames.exe -ld3d11 -ldxgi -ldxguid -luuid
cmake-build-win/test-frames.exe
R=../Reality-streaming
D=$R/external/parallel-rdp
gcc -O2 -DVK_USE_PLATFORM_WIN32_KHR -I$D/vulkan-headers/include -c $D/volk/volk.c -o cmake-build-win/tv-volk.o
g++ -std=c++20 -DNOMINMAX -O2 -static -DVK_USE_PLATFORM_WIN32_KHR -I$D/volk -I$D/vulkan-headers/include -Ishared/frames $R/tools/test-tv-frames.cpp cmake-build-win/tv-volk.o -o cmake-build-win/test-tv-frames.exe -ld3d11 -ldxgi -ldxguid -luuid
cmake-build-win/test-tv-frames.exe
```

The two-process hardware test checks 120 generated 1920 × 1080 frames, verifies the first and last colors, rejects mismatched descriptors, stalls the reader and exercises a missing peer. Its timer starts before the producer copy and stops when the reader's acknowledgement completes. The first ten frames warm up the driver. On the RTX 5060 the median was 0.242 ms and the 95th percentile was 0.279 ms in one run. This excludes rendering, encoding, networking and display.

Reality's standalone test uses its own Vulkan loader. It matches the D3D11 adapter by LUID, imports an NT D3D11 texture and D3D12-compatible fence as Vulkan memory and a timeline semaphore, renders alternating colors, releases external ownership and checks all 60 pixels and acknowledgements at 1280 × 720. It uses a single process for the cross-API check. The tests complement each other.

## Next pilot

1. Keep the normal display capture as the default. Use an opt-in Reality test build with a verified handle exchange. Publish after the final game and menu composite. Include the opening or wait for the first complete game frame before switching sources.
2. Use direct frames only for a validated live game. Scale on the GPU into the negotiated stream size. Resume display capture on return, timeout, invalid generation, unsupported GPU or renderer reset. Ensure that transitions do not expose another window.
3. Compare the same race, resolution, controller, network and TV under both capture modes. Count misses and repeats. Measure input-to-display median and p95, frame interval variance, encoder delay and disconnect behavior. Record raw data with the build IDs. The transport benchmark alone cannot justify a rollout.
4. Extend to another emulator only after the real TV comparison shows a worthwhile, repeatable improvement.
