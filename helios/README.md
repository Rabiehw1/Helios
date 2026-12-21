# Arcadia Helios for Windows

Helios streams your primary Windows display to Moonlight. In Arcadia mode it sends game audio only. Desktop mode includes system audio. Arcadia opens on that display even when Windows labels it Display 2. Other windows on the primary display can also appear on the TV. It runs in the notification area while your Windows session is open. The first installation starts offline. It never opens ports on your router.

## Start the host

1. Extract the entire ZIP and open **helios.exe** as a regular Windows user. Keep the host executable, assets and dashboard together.
2. Choose **This PC only** for a local test, or select your trusted home Wi-Fi or Ethernet address. Avoid VPN and public networks.
3. Choose a bitrate limit. Start with 25 Mbps for 1080p60. Set the actual resolution and frame rate in Moonlight.
4. Choose **Arcadia** to open or focus the installed Arcadia library. **Desktop** leaves the current window in place. Both share the whole display. Close sensitive windows first. Arcadia mode needs the matching launcher and Windows application loopback support. The library stays silent. A failed audio connection keeps the stream silent and retries. Desktop mode shares all Windows sound.
5. Select **Start host** and wait for **Ready**. Minimize to the tray. Double-click the gold sun to return. In portable mode, closing the dashboard stops the host. In service mode, choose **Stop host** to stop streaming. Closing the dashboard leaves a service stream running.

## Windows service

In Arcadia, use **Settings → Streaming → Windows setup** to install or update Helios. Arcadia checks the installed service version before requesting Windows administrator approval. The native setup preserves the existing pairings and home-network rules. To install a verified extracted release manually, run `helios-setup.exe --install` as administrator. The automatic ArcadiaHelios service starts idle. Selecting Start host opts in to background hosting on your chosen IP, including after login. Stop host clears that choice. Use one dashboard at a time and close any older portable hosts first. To unregister without removing pairing data, run install-service.ps1 with -Remove as administrator.

## Pair a TV

Use Moonlight's Add PC option and enter the IPv4 address shown by Helios. Automatic discovery is off. Enter the four-digit PIN from the TV into Helios. Check the requesting device and address before selecting **Pair**. Choose **Forget** to remove a device and end the active stream.

On a home connection, Moonlight should discover **Arcadia Helios**. Select that PC to see **Arcadia** and any game tiles. If the TV's network filters multicast, use **Add PC** with the IPv4 address shown by Helios. **This PC only** disables discovery and cannot accept TV connections.

By default the installer creates no firewall rules. To explicitly grant home access, run the included firewall setup script `install-service.ps1` as administrator with both `-PrivateInterface` and `-PrivateSubnet` set to the private adapter's exact name and directly attached IPv4 subnet in CIDR notation. This limits inbound traffic to the installed host program, the selected interface and local address, the home subnet and the Private profile. Updates retain the scope and update the program path. Uninstall removes the managed rules. If your address changes, recheck the rules. Keep public access off.

## Controller

If your TV uses Guide for its Home screen, hold Back and Start together for one second to send Guide to the emulator. Release both before repeating. A single Back or Start still works normally.

Keyboard, mouse and touch forwarding are off. If the dashboard says the virtual gamepad is unavailable, **Driver folder** opens the bundled signed ViGEmBus 1.22.0 installer location. Installing this optional Windows driver requires administrator approval. Restart Helios afterward. Only the installer needs elevated permissions.

## Data and scope

Host settings, logs, the host certificate, private key and paired devices are kept per Windows user under `%LOCALAPPDATA%\Arcadia Helios`. Never share this folder. Pairing and bitrate persist. Each new dashboard session defaults to local-only and Arcadia. The optional Windows service keeps its own settings in a protected, account-specific folder under Program Files. It copies your identity and pairings at first installation. It serves only the installing account on the local console, preserves the session when locked and stops the worker at sign-out. Windows lock and UAC display behavior requires an on-device check. The default library is `%ProgramFiles(x86)%\Arcadia\arcadia.exe`.

## Preview testing

For an isolated Arcadia test, run the installer with `-PreviewLauncher` and the absolute path to the matching preview's `arcadia.exe`. Both the Arcadia tile and individual games will use that build. The installer pins the executable location and SHA-256 digest for this service installation. Reinstall with the new preview path after rebuilding the preview. Run the installer without the preview option to restore the default library. Pairings are retained.

### Independent TV pilot

Use `-PrivateTV` together with `-PreviewLauncher` to enable independent streaming. The preview needs exactly one extended, non-primary Virtual Display Driver monitor, a dedicated Arcadia preview, and a private-tv-v1 build for each console. Install the signed virtual adapter separately. This mode excludes desktop capture and listens for a local 48 kHz stereo stream from the active emulator or the verified Arcadia preview during a launcher-owned intro. Use Helios 0.1.10 or later for launcher audio. Keep Moonlight on stereo. Run the Windows display selector test before connecting. Physical desktop audio and other applications must stay off the TV during testing. The virtual display is part of the same Windows session. Keep other windows off that monitor. Remove the option on reinstall to revert to ordinary game streaming.

On Windows the private display follows the stream viewport and requested FPS at RTSP setup, including resumes. The first viewer sets the mode. Additional viewers cannot resize an active stream. Resolution must match a driver mode. If the exact rate is unavailable the closest advertised progressive refresh wins, with ties going higher. An unsupported size keeps the current virtual mode. The selected mode stays in place across disconnects and is re-evaluated on the next stream. Windows display settings are never saved to the registry. The host log records requested and applied modes. Normal desktop streaming is unaffected.

Run `helios/test-private-mode.cpp` for selection checks. Only run its `--live` option on an idle test machine with the virtual driver installed. It switches that output through 720p30, 1080p60/120, 1440p60 and 4K60 before restoring the previous mode. The emulator's internal rendering scale is independent of these display settings.

## Credits

This Windows host is derived from Sunshine v2026.914.233613 at commit `63d35f702ee9e362e43263742981836ec0710384`. See LICENSE and NOTICE. The separate ViGEmBus installer is distributed unchanged with its own license. Source and build notes are in the Helios repository.
