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

Secure-desktop transitions and a full Windows reboot were not exercised. TV acceptance was reported by the owner before installing the service. The CI release still requires a repository and its release signing secret.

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
