<p align="center"><img src="branding/helios/arcadia-helios.png" width="300" alt="Arcadia Helios"></p>

# Arcadia Helios

A Windows x64 game streaming host for Arcadia and Moonlight, based on Sunshine. Pair from a native dashboard, keep the host in the notification area, and connect to the Arcadia library or your desktop.

- [Player guide and controller setup](helios/README.md)
- [Build instructions, Windows tests and control protocol](helios/BUILD.md)
- [Product identity](helios/branding.cmake) and [Windows icon](branding/helios/helios.ico)

## Phase 1 preview

Hosting is off until started. The default connection stays on this computer. To connect a TV, choose your private network address and add that IP in Moonlight. The Windows dashboard can pair, decline and forget devices. It shares the current display and system audio. The controller driver is optional and requires separate installation.

The optional Windows service is installed separately. Google TV and physical controller acceptance passed on the portable build. The service passed its local Moonlight verification on Windows.

## Upstream

Derived from [Sunshine](https://github.com/SunshineStream/Sunshine) at `63d35f702ee9e362e43263742981836ec0710384`. This repository preserves the [upstream documentation and credits](UPSTREAM.md), [license](LICENSE) and [notices](NOTICE). Use the Helios instructions above to build this edition.
