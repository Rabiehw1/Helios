# Helios 0.1.0 Windows verification

The local x64 build ran as the signed-in user. Testing used stock portable Moonlight and isolated pairing profiles. No driver, Windows service, firewall rule, or Arcadia update was installed.

| Check | Observation |
| --- | --- |
| Product identity | Both executable resources identified Arcadia Helios. All ten icon sizes in each binary matched the approved ICO byte for byte. |
| Offline startup | No host child existed until Start host. The loopback test bound TCP 47984, 47989 and 48010 locally, with no management listener on 47990. |
| Pairing | Moonlight initiated pairing. The dashboard accepted the PIN. The backend rejected a malformed request, kept an approved device across a full host restart and removed it on revocation. |
| Arcadia target | Moonlight connected to the Arcadia tile with the library already running. Arcadia stayed open after disconnect. Cold launch was not tested. |
| Moving video | A separate test advertised a synthetic moving pattern. The final build delivered 55 of 55 expected color changes over 11 seconds. The client requested H.264, 1920×1080, 60 fps and 25 Mbps. This measures video continuity only. |
| GPU | The NVIDIA encoder initialized for H.264. The optional YUV 4:4:4 capability probe failed. After the cleanup fix, there were no attempts to unregister unregistered completion events. The video log confirmed encryption. |
| Exit | Stop host cleared pairing controls. Both pattern test host processes exited with code 0. Arcadia remained open. |
| Packaging | SHA-256 and all 44 ZIP members matched the staged package. The ViGEmBus installer passed Windows Authenticode verification. The installer was never launched. |

## Windows service 0.1.1

The owner verified Google TV and physical controller playback on the original preview. On Windows the service registered with automatic startup and ran a separate console broker. It started offline, rejected the wildcard address and opened only the selected loopback sockets. Closing the control client left the stream host running. A temporary Moonlight client paired beside the original client. Both survived a host restart. The temporary device listed Arcadia, connected, was identified as the sole active client and was revoked without removing the original. Hosting was stopped afterward. The service remains available.

Secure-desktop transitions and a full Windows reboot were not exercised. TV acceptance was reported by the owner before installing the service. The CI release still requires a repository. The release signing secret is optional.

## Home network discovery 0.1.2

The installed service kept its original paired client through the upgrade. The home-network preflight accepted the selected private Wi-Fi subnet and rejected a larger prefix, a different subnet, the default route and Any. The new program path, both port sets, private profile, interface and exact address filters passed the read-only discovery test. The host returned the expected name and address from GameStream.

The Windows PC could not see its own advertisement in a local browse test. On a separate Google TV the user confirmed Moonlight discovered Arcadia Helios automatically and showed the Arcadia tile. Service telemetry independently reported the original paired client connected and actively streaming. A self-query on the host is insufficient for the TV acceptance test.

Use PowerShell 7 for local setup on systems where Windows PowerShell blocks local scripts. The upgrade did not change execution policy. Test automatic discovery again on a separate device after changing the selected network, installing a new service build or changing the discovery implementation.

## Arcadia selection 0.1.3

The preview installation pins the isolated Arcadia executable. The offline tests checked the production default, separate handoff files, and missing, altered or malformed preview selections. On Windows the service update preserved the existing home Wi-Fi scope and the paired device. The installed session helper launched the isolated preview while the production window was minimized. A second invocation reused the preview process. The original process stayed minimized throughout. The preview occupied the primary display at 1920 × 1080.

The first live check uncovered a launcher timing issue. The pre-launch tick value could precede the recorded session start, so an unsigned subtraction made a fresh session appear expired. Retest full-window bounds on a real display alongside the in-memory SDL tests. A Windows helper test alone does not establish that the TV controller owns focus.

A separate local stock Moonlight client paired temporarily, listed Arcadia, started the Arcadia tile and connected. The preview went from a window to 1920 × 1080 and back to the same window bounds on disconnect. The original pairing remained when the temporary test device was removed. The local capture did not show the preview as the foreground process during the stream. Verify controller focus separately on the remote TV.

## Windows display capture 0.1.4

On the affected PC, Arcadia was foreground and fullscreen on the Windows primary at (0, 0) with a 1280 × 720 TV mode. The earlier host log showed an offset of (1280, 0) and capture width 1920. It was streaming the adjacent monitor. This is why the launcher rectangle check by itself passed even when the TV showed a desktop.

The DXGI selection test used both attached monitors in both orders. Both passes selected the primary, which Windows numbered DISPLAY2. The initial local picture comparison was inconclusive because the preview was covered. Subsequent runs included an existing window and a cold start. A temporary Moonlight client on the second display opened Arcadia at 720p, disconnected without quitting, and connected again at 1080p. Both runs returned to the prior window bounds after disconnecting. On the cold run 3444 of 3600 aligned color samples matched within a 28-level per-channel tolerance at 720p and 3453 of 3600 matched at 1080p. These comparisons check library presentation and scaling, not video fidelity or controller latency. No images were saved. Only the temporary pairing was removed.

For regression testing use a PC with a non-first primary monitor. Keep the Moonlight client on the secondary display if testing locally. Confirm that the client shows Arcadia's controls on a cold launch, reconnect and window reuse. Confirm a running game is not relaunched on resume and check actual TV input separately. The primary display is shared, so unrelated windows in front of Arcadia can still be visible to clients.

## Windows TV checks for 0.1.6

Build with the existing UCRT64 workflow. Keep the new host and matching launcher together. Run from the repository root in the UCRT64 shell.

```sh
g++ -std=c++20 -O2 -Wall -Wextra -Werror -static helios/test-menu-chord.cpp -o cmake-build-win/test-menu-chord.exe
cmake-build-win/test-menu-chord.exe
g++ -std=c++20 -DNOMINMAX -O2 -static helios/test-tv-game.cpp -o cmake-build-win/test-tv-game.exe -lole32 -luuid -lwinmm
cmake-build-win/test-tv-game.exe
```

The default observer test uses a hidden Windows window and a real direct child. It plays no audio. When a sound endpoint is available, run `cmake-build-win/test-tv-game.exe --audio 2` and repeat with 6 and 8. Two quiet tones play at the current volume. The first channel must contain the selected 700 Hz tone at more than 20 times the unrelated 1300 Hz tone. Use the matching Arcadia checkout's `tools/test-tv-handoff.ps1` to verify the Windows sender and observer together.

Arcadia mode uses [Windows application loopback](https://learn.microsoft.com/en-us/samples/microsoft/windows-classic-samples/applicationloopbackaudio-sample/) for the verified game process and its children. It requires Windows build 20348 or later. An activation failure emits silence and logs an error for diagnosis. The explicit Desktop option retains the original endpoint mix. Test idle silence, first game, second game, restart, disconnect, reconnect and an unrelated notification. Verify the service account can see the selected launcher's minimized window.

Test 50 and 60000/1001 content with a client negotiated at 60 and again at 30. Check the host capture rate log, the actual TV cadence, any repeats and the reset to the negotiated rate on return. The host only adjusts capture pacing. It never requests a system display change. Test player 2 arriving first, controller removal during gameplay, releasing held inputs and reconnecting in reverse order. A live player assignment depends on the Windows device order and the emulator's mapping.

The separate [Phase 4 prototype](../shared/frames/README.md) remains outside the shipped capture path.

## Stereo playback on TV speakers

Compare the same opening and the same gameplay scene with only one set of speakers audible at a time. If the PC is audible in the room, silence its physical speakers separately. Muting the Windows game session can also silence process loopback. Leave the system volume and the game's mix unchanged during the comparison.

For a two-speaker TV, test Moonlight Stereo and PCM stereo on the playback device. Note the original output format first. Check the opening, dialogue, music and effects independently. Repeat after reconnecting. Keep surround-capable setups separate from this stereo test.

In the December 20, 2026 test with a Hisense Roku TV, listening to the TV alone cleared the opening. In 007 Everything or Nothing, gunshots remained quiet until the playback device was set to PCM stereo. Changing Moonlight's equalizer support made the result worse. Helios 0.1.7 logged 48 kHz stereo at 256 kbps. Raising the bitrate alone did not resolve either symptom. The exact processing stage inside the playback device was not measured.
