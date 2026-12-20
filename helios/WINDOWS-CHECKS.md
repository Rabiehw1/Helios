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
