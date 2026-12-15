# Installation

Install the SDK on the machine that runs the CLI. The SDK includes the CLI, host tools, headers, CMake helpers, framework resources, and target libraries. See [Platform Support](platforms.md) for target toolchain and runtime requirements.

## Windows

Run in PowerShell:

```powershell
irm https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.ps1 | iex
```

The installer uses `%LOCALAPPDATA%\HuxerUI` by default, sets the user `HUXERUI_HOME` environment variable, and adds `%HUXERUI_HOME%\bin` to the user `PATH`. Windows release archives target x86_64 hosts.

## macOS, Linux, and Android

Run in an interactive shell:

```bash
curl -fsSL https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.sh | sh
# Non-interactive shells (without a controlling terminal):
curl -fsSL https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.sh | sh -s -- --yes
```

The default prefix is `~/Library/Developer/HuxerUI` on macOS and `~/.local/share/HuxerUI` on Linux and Android (Termux). The installer adds `HUXERUI_HOME` and the SDK `bin` directory to your shell profile (`~/.zprofile` or `~/.bash_profile` on macOS, `~/.zshrc` or `~/.bashrc` on Linux and Android, or `~/.profile` for other shells), links `~/.local/bin/huxerui` to the active SDK CLI for default macOS and Linux installations, and selects the matching archive: macOS `arm64`/`x86_64`, Linux `aarch64`/`x86_64` (verifying the [glibc requirement](platforms.md#linux) before running the CLI), or Android `arm64-v8a` for Termux.

On Windows or Unix, open a new terminal after installation and verify the SDK:

```bash
huxerui doctor
```

## Explicit version, prefix, or local archive

Download the installer before passing flags. Omitting the version installs the latest GitHub release, and rerunning against an existing SDK prefix upgrades or replaces it after verifying the directory contains a HuxerUI SDK.

```powershell
Invoke-WebRequest https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.ps1 -OutFile install.ps1
.\install.ps1 -Version 0.7.1 -Prefix D:\Environment\HuxerUI -Yes
.\install.ps1 -Archive .\huxerui-sdk-0.7.1-windows-x86_64.zip -Yes
```

```bash
curl -fsSLO https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.sh
sh install.sh --version 0.7.1 --prefix "$HOME/Environment/HuxerUI" --yes
sh install.sh --archive ./huxerui-sdk-0.7.1-linux-x86_64.tar.gz --yes
sh install.sh --archive ./huxerui-sdk-0.7.1-android-arm64-v8a.tar.gz --yes
```

When using `-Archive` / `--archive`, place the matching `.sha256` file beside the archive. Both files must match the host platform and architecture.

## SDK versions

Manage installed SDK versions from any directory (requires HuxerUI 0.4.0 or newer):

```bash
huxerui sdk list
huxerui sdk use 0.7.1
huxerui sdk update --check
huxerui sdk update
```

- `sdk list` shows the original SDK and locally installed versions, marking the installer default with `*`.
- `sdk use <version>` switches to an installed version offline, or prompts before downloading a missing version.
- `sdk update` checks the latest stable GitHub release, prompts before switching, and keeps earlier versions. Pass `--check` to compare without downloading or switching.

Pass `--yes` to `sdk use` or `sdk update` to skip confirmation. Additional versions live under `<prefix>-versions/<version>`. On default macOS and Linux installations, switching updates the `~/.local/bin/huxerui` symlink and refreshes `HUXERUI_HOME` and `PATH` in your shell profile for new terminals (on Unix, the existing shell profile is reused and printed—migrating legacy Linux `~/.zprofile`/`~/.bash_profile` entries to `~/.zshrc`/`~/.bashrc` when those files exist—or you can reload the current shell with `. <profile> && hash -r`). If `HUXERUI_HOME` in an existing shell points to a removed SDK directory, `huxerui sdk` falls back to the running CLI's installation. To override the SDK for one command, see [Select an SDK for one invocation](getting-started.md#select-an-sdk-for-one-invocation).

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
