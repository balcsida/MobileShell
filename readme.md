# MobileShell - A custom shell for Windows 10 / 11 Desktop/ARM64 (18362+)
<p>Made using C++ and Xaml Island</p>

The original project ([ADeltaX/MobileShell](https://github.com/ADeltaX/MobileShell)) is on hold.
The `unified` branch collects the work that kept happening in the forks, plus a few fixes, on top of upstream `xamlhost`.
See [What's in the unified branch](#whats-in-the-unified-branch).

### Running on a PC:
![pcMobileShell](demo/PC.png "MobileShell running on a PC")

### Running on a phone:
![phoneMobileShell](demo/Mobile.png "MobileShell running on a phone")

## What's supported:

- Battery status (charging, normal, saving)
- Detects (like w10m):
    - Focus Assist
    - Bluetooth
    - Location usage
    - WiFi
    - Cellular (+ dual sim)
- Double tap to sleep
- Rotation - DPI - display changes
- Follows theme colors (currently at launch only)
- Follows dark/light theme changes in real time
- Faster (?)
- Tablet/Desktop mode changes detection
- Windows 11: there is no tablet mode anymore, so the shell is always shown. Use the exit button on the left of the navigation bar to get the regular taskbar back
- Windows 11: tap the left half of the status bar for notifications, the right half for quick settings
- Clock follows the 12/24 hour setting of your region
- Optional start at login (startup task, when installed as a package)

## Using the navigation bar

- Back: tap. Long press / right click for Task View
- Start: tap. Long press / right click for the Win+X menu
- Swipe left / right on the bar to switch between apps
- Double tap on an empty spot to turn the screen off

## Building

Visual Studio 2022 (v143 toolset) or 2026 (v145) with the "Desktop development with C++" workload and a Windows 10/11 SDK (the projects default to 10.0.22621.0).

Open `src/MobileShellPlus.sln`, or from a Developer Command Prompt in the repository root:

```
msbuild src\MobileShellPlus\MobileShellPlus.vcxproj -t:Restore -p:RestorePackagesConfig=true -p:SolutionDir=%CD%\src\ -p:Configuration=Release -p:Platform=x64
msbuild src\MobileShellPlus\MobileShellPlus.vcxproj -p:Configuration=Release -p:Platform=x64
```

`Platform` can be `x64`, `Win32` or `ARM64` (the latter needs the MSVC ARM64 build tools component). Add `-p:WindowsTargetPlatformVersion=10.0` to use whatever SDK is installed.
The resulting `MobileShellPlus.exe` can be started directly, no installation needed.

Building the installable package (`MobileShellPackaging`) additionally needs the "Universal Windows Platform development" workload and your own signing certificate: put its thumbprint in `MobileShellPackaging.wapproj` and its subject in the `Publisher` attribute of `Package.appxmanifest`.

## What's in the unified branch

| From | What |
| --- | --- |
| [WOA-Project/MobileShell](https://github.com/WOA-Project/MobileShell) (gus33000) | Windows 11 support, exit button, notifications / quick settings split, airplane mode workaround, startup task, new start logo |
| [Pinguin2001/MobileShell](https://github.com/Pinguin2001/MobileShell) | Visual Studio 2022 toolset, Windows SDK 22621, C++/WinRT 2.0.230706.1 |
| [cakroni1580/MobileShell](https://github.com/cakroni1580/MobileShell) | Fix for building with current MSVC, removed a post-build step that copied to the author's `Z:` drive |
| Upstream PR #19 | Readme header |
| Upstream issue #17 | Bars now use the system theme right from the start |
| Upstream PR #5 (lost in the C++ rewrite) | Clock uses the region's time format again |
| New | GitHub Actions build for x64 / x86 / ARM64 |
| New | No more polling threads: toast placement and Wi-Fi signal are event driven, and everything that shows, hides or reconfigures the shell runs on the UI thread. Clean exit that always restores the taskbar |

## Issues:
- It's an alpha, expect some issues.
- Open bug reports and feature requests live in the [upstream tracker](https://github.com/ADeltaX/MobileShell/issues).

## Tasks

- [ ] Bug fixes (I have listed a lot of bugs to fix / unimplemented checks / unwanted features)

## License

This project is licensed under the MIT License - see the [LICENSE](LICENSE) file for details
