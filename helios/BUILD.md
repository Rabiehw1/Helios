# Helios development

Helios uses the upstream Sunshine GameStream, capture, input, audio and encoder code. The portable host and dashboard run as the signed-in user. The optional Windows supervisor places the protected capture broker on the active console using the Sunshine service model. All app launches use the signed-in player token. Keep their sources and licensing separate from the Arcadia launcher.

## Windows build

The Windows workflow lists the exact MSYS2 UCRT64 packages and the submodules to initialize. Use a short checkout path or enable Git long paths in this checkout. From the project root, build with the UCRT64 shell.

```sh
cmake -S . -B cmake-build-win -G Ninja -DBUILD_DOCS=OFF -DBUILD_TESTS=OFF -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG" -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG" -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build cmake-build-win --target sunshine --parallel 4
```

In PowerShell 7, run `./helios/package.ps1 -Test`. This compiles the dashboard with the .NET Framework 4.8 compiler, checks the optional driver's SHA-256 and Authenticode signer, tests the packaged resources and settings, and writes an allowlisted ZIP, checksum and host manifest into cmake-build-win. It never runs the driver installer. Run `./helios/icons.ps1` before rebuilding if the approved artwork changes. The Windows icon is embedded in both executables. Change names and version in branding.cmake and rebuild both components together.

For an interactive test in an idle desktop session with Arcadia installed, set `HELIOS_TEST_WINDOWS=1` before running the checks. To include pairing and the real library launch, set `HELIOS_TEST_MOONLIGHT` to an isolated copy of stock Moonlight.exe with portable.dat and a clean client profile. This test needs the standard host ports free. Do not use a personal Moonlight profile. The test creates a fresh isolated host profile, checks the loopback listeners and disconnect behavior, and deletes test pairing material from the host. Discard the isolated test client profile afterward.

The Windows workflow builds artifacts on manual runs and publishes on pushes to main. Other branches, including prerelease branches, never publish. Upstream workflows are retained outside the active workflow directory. The workflow emits manifest.json in Arcadia's release format. Signing is optional: when ARCADIA_SIGNING_KEY is set in the release environment, it also publishes manifest.json.sig. Arcadia does not require or check the signature. No secrets belong in the repository.

## Service controls

Install from a verified complete package using an administrator token. The service launches its fixed broker on the active console and ties it to a Windows job. A session-specific named pipe ArcadiaHelios-<session ID> accepts one UTF-8 JSON request per connection, terminated by a newline, at most 512 KiB. Its ACL restricts control to the console owner and SYSTEM, excluding network logons. The response is one JSON line. Start accepts a private IPv4 address, 15000, 25000 or 50000 kbps, a desktop flag and up to six fixed game tile IDs with small PNGs. No command paths are accepted. Stop disables future hosting. The capture host and the library run under distinct identities. Run test-service.ps1 on an idle installation to check service lifecycle.

## Controller shortcut

The service sets `back_button_timeout = -1` and uses the TV shortcut. Each client controller gets its own timer on the existing serialized input queue. A one-second hold produces a 120 ms Guide pulse. The host masks the simultaneous Back and Start report until both buttons are released so emulators with their own chord cannot toggle twice. A button pressed on its own is forwarded immediately.

Run `g++ -std=c++20 -O2 -Wall -Wextra -Werror -static helios/test-menu-chord.cpp -o cmake-build-win/test-menu-chord.exe && ./cmake-build-win/test-menu-chord.exe` in UCRT64. This tests report timing without requiring a physical controller or a virtual bus. Repeat on a real TV with a held chord, staggered release, a reconnect during the hold and two controllers before signing off.

## Capture and reconnect

For automatic Windows capture the DXGI output list and the capture device both check the Windows primary monitor flag. Do this again after mode changes. Arcadia uses the primary display for TV sessions. Device enumeration order and monitor numbers can disagree with Windows' primary display. Do not substitute another desktop while the target display is unavailable. Explicit output choices still use the selected device name.

Run `g++ -std=c++20 -O2 -static helios/test-display.cpp -ldxgi -ldxguid -luser32 -o cmake-build-win/test-display.exe && ./cmake-build-win/test-display.exe` in UCRT64 on an interactive Windows desktop. The test checks both enumeration orders, manual selection, stale names and detached outputs. With two screens, compare the Moonlight client picture with Arcadia on the primary screen at both the desktop and TV resolutions. Disconnect without quitting, wait for the library window to restore, and reconnect. Verify the library returns to fullscreen. A running game should keep control and never receive a duplicate launch.

## Selecting an Arcadia build

The Windows installer accepts an optional `-PreviewLauncher` pointing to an isolated local Arcadia preview. It stores the absolute path and file digest beside the protected helper for this installation only. The host always registers the same fixed Helios helper for Moonlight. Only the signed-in player's helper resolves and launches the selected executable. The service and Moonlight never accept a launch path over the network or control pipe.

A preview uses `tv-preview-request.json`. The installed launcher uses `tv-request.json`. Both the library and per-game tiles use the same selection. The helper matches an existing process by Windows session and full executable path. A stale or invalid selection must fail without starting the installed library. The offline package tests cover selection, routing and invalid previews. Verify a cold start and a second launch with both builds open before switching the pilot.

## Moonlight discovery

The Windows host registers `_nvstream._tcp.local` on the adapter owning the selected address, using its nonzero Windows interface index for registration and withdrawal. A missing or ambiguous interface disables publication. A loopback session never registers. The existing Windows DNS Client handles mDNS. No new multicast firewall rule is required.

The optional home-network rules permit only the installed host's TCP 47984, 47989 and 48010 and UDP 47998 through 48000. Ordinary upgrades move existing program filters without broadening their scope. On a private LAN run `test-discovery.ps1` with the approved address, interface and subnet to check the installation. Confirm the PC appears in Moonlight on a second device as well.

## Local control protocol

A controller writes the restricted host config and one application to a per-user folder. Set HELIOS_HOME to that absolute folder. Start helios-host.exe in its own installation directory with redirected standard handles and no shell. Only the initiating process should hold the write end of the input pipe. Read diagnostic logs from stderr independently. A closed input pipe shuts down the host. No administration web server is started.

Send newline-delimited JSON objects under 4096 bytes, one request at a time. Read lines starting with `@helios ` on stdout. The response is a JSON object with an `ok` flag. Do not log PINs or put them on the host command line.

| Action | Fields | Result |
| --- | --- | --- |
| status | none | Pending device IDs, names and addresses, paired client UUIDs and stream activity |
| pair | id, pin | Match only the specified pending request and submit its four-digit PIN |
| deny | id | Cancel that request |
| forget | id | Revoke that client UUID and end the active stream |
| stop | none | Begin shutdown and exit without sending a reply |

Host.Configure sets the bitrate limit and registers a single fixed launch target before startup. Apply changes by stopping and restarting the host. The library launches detached without elevation so that a client disconnect cannot terminate the library or a running emulator. No remote device can supply executable paths. Moonlight still captures the full display in either mode.

## Physical acceptance

Verify Moonlight on Google TV with a paired controller on an isolated home LAN. Confirm the dashboard device address, controller navigation in the library, Reality launch, audio, return to library, disconnect, reconnect, revocation and host restart. Keep protected Windows screens out of the test. A successful local loopback stream does not establish TV latency, physical controls or speaker output.
