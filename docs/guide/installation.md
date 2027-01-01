# Installation

Install the SDK on the machine that runs the CLI. The SDK includes the CLI, host tools, headers, CMake helpers, framework resources, and target libraries. See [Platform Support](platforms.md) for target toolchain and runtime requirements.

## Windows

Run in PowerShell:

```powershell
irm https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.ps1 | iex
```

The installer uses `%LOCALAPPDATA%\HuxerUI` by default, sets the user `HUXERUI_HOME` environment variable, and adds `%HUXERUI_HOME%\bin` to the user `PATH`. Windows release archives target x86_64 hosts and default to Windows 10+.

### Windows 7 compatibility SDK

To build applications that also run on Windows 7 SP1 (with Platform Update), install the dedicated Windows 7 compatibility SDK (`huxerui-sdk-<version>-windows-win7-x86_64.zip`). It ships static CRT (`/MT` in Release, `/MTd` in Debug) libraries built with `HUXERUI_WINDOWS_7_COMPAT=ON` and bundles YY-Thunks so apps built with modern MSVC toolchains link cleanly without Windows 8+ imports or external VC++ runtime DLLs:

```powershell
& ([scriptblock]::Create((irm https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.ps1))) -Win7
```

You can also download `huxerui-sdk-<version>-windows-win7-x86_64.zip` from GitHub Releases and install it with `-Archive` or its bundled `install.cmd`. Installing into a separate `-Prefix` (for example `D:\Environment\HuxerUI-Win7`) lets both Windows 10+ and Windows 7 SDKs coexist, and `huxerui sdk update` / `huxerui sdk list` preserves and labels the installed Windows 7 variant.

## macOS, Linux, and Android

Run in an interactive shell:

```bash
curl -fsSL https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.sh | sh
```

The default prefix is `~/Library/Developer/HuxerUI` on macOS and `~/.local/share/HuxerUI` on Linux and Android (Termux). The installer adds `HUXERUI_HOME` and the SDK `bin` directory to your shell profile (`~/.zprofile` or `~/.bash_profile` on macOS, `~/.zshrc` or `~/.bashrc` on Linux and Android, or `~/.profile` for other shells) and selects the matching archive: macOS `arm64`/`x86_64`, Linux `aarch64`/`x86_64` (verifying the [glibc requirement](platforms.md#linux) before running the CLI), or Android `arm64-v8a` for Termux.

On Windows or Unix, open a new terminal after installation and verify the SDK:

```bash
huxerui doctor
```

## Release mirrors

When GitHub Releases is slow or unreachable, install and update the SDK from an HTTPS releases mirror that serves `<mirror>/latest` (redirecting over HTTPS to `.../tag/v<version>`) and `<mirror>/download/v<version>/<archive>` (alongside `<archive>.sha256`). Every downloaded archive is still verified against its `.sha256` checksum.

For users in mainland China, the official CNB mirror is available at `https://cnb.cool/HuxerUI/HuxerUI/-/releases`:

```powershell
irm https://cnb.cool/HuxerUI/HuxerUI/-/releases/latest/download/install.ps1 | iex
```

```bash
curl -fsSL https://cnb.cool/HuxerUI/HuxerUI/-/releases/latest/download/install.sh | sh
```

You can also pass a mirror URL explicitly to the standalone installers (`-Mirror <url|default>` on Windows, `--mirror <url|default>` on macOS, Linux, and Android), set `HUXERUI_MIRROR=<url|default>` in the environment, or pass `--mirror <url|default>` to `huxerui sdk use` and `huxerui sdk update`:

```powershell
.\install.ps1 -Mirror https://cnb.cool/HuxerUI/HuxerUI/-/releases -Yes
```

```bash
sh install.sh --mirror https://cnb.cool/HuxerUI/HuxerUI/-/releases --yes
huxerui sdk update --mirror https://cnb.cool/HuxerUI/HuxerUI/-/releases
huxerui sdk update --mirror default
```

Mirror selection resolves in priority order: `-Mirror` / `--mirror`, then `HUXERUI_MIRROR`, then the SDK's persisted `share/huxerui/sdk-mirror.txt`, and finally the upstream default (`https://github.com/HuxerUI/HuxerUI/releases`). Non-default mirror URLs configured by a mirror-hosted installer or passed via `-Mirror` / `--mirror` (without `--check`) are recorded in `share/huxerui/sdk-mirror.txt` so subsequent `huxerui sdk use` and `huxerui sdk update` runs reuse the mirror automatically; `HUXERUI_MIRROR` overrides only the current invocation without modifying persisted settings, and `--mirror default` clears the persisted mirror to return to GitHub Releases.

## Install from a downloaded release archive

Each release SDK archive bundles its platform installer (`install.ps1` and `install.cmd` on Windows; `install.sh` on macOS, Linux, and Android). Extract the archive and run the bundled installer with no arguments to install into the default directory, pass a destination directory to install elsewhere, or pass `.` to register the extracted directory in place.

**Windows**

Extract `huxerui-sdk-<version>-windows-x86_64.zip` (or `huxerui-sdk-<version>-windows-win7-x86_64.zip` for Windows 7 compatibility), then double-click `install.cmd` or run in Command Prompt / PowerShell:

```powershell
.\install.cmd
.\install.cmd D:\Environment\HuxerUI
.\install.ps1 -Prefix D:\Environment\HuxerUI -Yes
```

**macOS, Linux, and Android**

Extract `huxerui-sdk-<version>-<platform>-<arch>.tar.gz` and run:

```bash
cd huxerui-sdk-0.9.7-macos-arm64
./install.sh
./install.sh "$HOME/Environment/HuxerUI"
./install.sh .
```

## Explicit version, prefix, or standalone archive

Download the standalone installer before passing release-selection flags. Omitting the version installs the latest GitHub release, and rerunning against an existing SDK prefix upgrades or replaces it after verifying the directory contains a HuxerUI SDK.

```powershell
Invoke-WebRequest https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.ps1 -OutFile install.ps1
.\install.ps1 -Version 0.9.7 -Prefix D:\Environment\HuxerUI -Yes
.\install.ps1 -Win7 -Prefix D:\Environment\HuxerUI-Win7 -Yes
.\install.ps1 -Archive .\huxerui-sdk-0.9.7-windows-x86_64.zip -Yes
```

```bash
curl -fsSLO https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.sh
sh install.sh --version 0.9.7 --prefix "$HOME/Environment/HuxerUI" --yes
sh install.sh --archive ./huxerui-sdk-0.9.7-linux-x86_64.tar.gz --yes
sh install.sh --archive ./huxerui-sdk-0.9.7-android-arm64-v8a.tar.gz --yes
```

When using `-Archive` / `--archive`, place the matching `.sha256` file beside the archive. Both files must match the host platform and architecture.

## SDK versions

Manage installed SDK versions from any directory (requires HuxerUI 0.4.0 or newer):

```bash
huxerui sdk list
huxerui sdk use 0.9.7
huxerui sdk update --check
huxerui sdk update
huxerui sdk update --mirror https://cnb.cool/HuxerUI/HuxerUI/-/releases
```

- `sdk list` shows the original SDK and locally installed versions, marking the installer default with `*`.
- `sdk use <version>` switches to an installed version offline, or prompts before downloading a missing version.
- `sdk update` checks the latest stable release from the active release source (GitHub Releases or the configured [release mirror](#release-mirrors)), prompts before switching, and keeps earlier versions. Pass `--check` to compare without downloading or switching, or `--mirror <url|default>` to override and persist the release source (`--check` does not modify persisted settings).

Pass `--yes` to `sdk use` or `sdk update` to skip confirmation. Additional versions live under `<prefix>-versions/<version>`, and the running CLI must belong to the `HUXERUI_HOME` SDK. After switching, `HUXERUI_HOME` and `PATH` point to the chosen SDK in new terminals (on Unix, the existing shell profile is reused and printed, or you can reload the current shell with `. <profile> && hash -r`). To override the SDK for one command, see [Select an SDK for one invocation](getting-started.md#select-an-sdk-for-one-invocation).

## Uninstall

Pass the installation prefix when uninstalling; the installer refuses to remove directories that do not contain a recognizable HuxerUI SDK.

```powershell
.\install.ps1 -Uninstall -Yes
```

```bash
sh install.sh --uninstall --yes
```

## Toolchains

After installing the SDK, follow [Diagnose the environment](getting-started.md#diagnose-the-environment) to verify and install target toolchains.

For HarmonyOS development, install the HuxerUI SDK for your desktop operating system and run `huxerui setup ohos`. See [HarmonyOS toolchain requirements](../../platform/ohos/README.md#requirements) for supported hosts and manual configuration.
