# Aeven

A lightweight, native Windows browser built with **[Blood](https://github.com/anomalyco/blood)** (`0.0.26`), **D3D12 / DirectWrite (`ui`)**, **WebView2** (pure C `COBJMACROS`), and **SQLite** (`bsqlite`).

> Navegador nativo leve para Windows escrito em **Blood**, com interface D3D12/DirectWrite, motor WebView2 e persistência local em SQLite.

## Highlights

- **Native Windows shell (no terminal):** unified titlebar, tab hit-testing, 4 themes (`BloodDark`, `ChromeDark`, `OledBlack`, `Light`), and 3 switchable full-bleed icons (`Eclipse`, `Garnet`, `Capillary`).
- **Aeven Shields 2.0:** `Off` / `Standard` / `Aggressive` modes with EasyList / EasyPrivacy lists on disk, 1-click list updates, network blocking, cosmetic CSS, JS hardening, and per-tab blocked-domain controls (allow/block individually).
- **Omnibox & Navigation:** bangs (`!g`, `!yt`, `!gh`, `!b`, `!ddg`), live history/bookmark autocomplete (`Up`/`Down`/`Tab`/`Enter`), real tab favicons (`ICoreWebView2_15` + WIC), find in page (`Ctrl+F`), per-tab zoom (`25%–500%`), tab mute (`Ctrl+M`), and bookmarks bar (`Ctrl+Shift+B`).
- **Tabs & Power User:** vertical tabs sidebar (220pt, toggleable), drag/reorder & colored collapsible tab groups (`Ctrl+Shift+Left`/`Right`/`G`), reopen closed tab (`Ctrl+Shift+T`, up to 25 per window), pin tabs, Smart Tab Hibernation + manual sleep (`Zz`).
- **Privacy & Storage:** isolated private windows (no history/session/downloads written to SQLite), native downloads manager (`Ctrl+J` via `ICoreWebView2_4`), SQLite persistence for history, bookmarks, site shields, prefs, and sessions.
- **Default browser integration:** `HKCU` HTTP/HTTPS/HTML registration, CLI URL launch, and single-instance `WM_COPYDATA`.

See [ROADMAP.md](ROADMAP.md) for the full v0.1–v0.4 checklist.

## Download

Grab the latest Windows x64 zip from [Releases](https://github.com/Naraku15/aeven/releases), extract both `aeven.exe` and `WebView2Loader.dll` into the same folder, and run `aeven.exe`.

**Requirements:**
- Windows 10/11 (x64)
- Microsoft Edge WebView2 Runtime (preinstalled on Windows 11)

## Build from source

Requires **Blood `0.0.26`** (currently targeted by `workspace.blood`) with the Windows toolchain (`clang` / `lld-link` / Windows SDK).

```powershell
blood build app
```

The native WebView2 / Win32 glue lives in `app/native/` (`webview_win.c`, `win_default_browser.c`, `shields_updater.c`).

## Architecture

| Path | Role |
|---|---|
| `app/` | Native shell, D3D12 UI, WebView2 FFI & C glue |
| `pkg/core/` | Browser core logic |
| `pkg/shields/` | Shields engine, EasyList/EasyPrivacy rules & parser |
| `pkg/store/` | SQLite persistence (`history`, `bookmarks`, `site_shields`, `prefs`, `downloads`, `session_tabs`) |
| `vendor/webview2/` | WebView2 headers & loader library |

## Status

Active early release (`v0.4.0` feature milestone; package version in `app/package.blood` is `0.2.0`). Planned next: upgrade workspace toolchain to **Blood `0.0.28`** and WebView2 right-click image translation.

## License

Copyright (c) 2026 Aeven / Naraku15. License file not yet added (all rights reserved until chosen).
