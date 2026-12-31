# displayinfo (`@christiangrothaus/displayinfo`)

A C++ Node addon that reads display state Electron doesn't expose. This repo is public. Nothing here may know about an app that uses it: no app names, analytics or private details, also not in comments.

When you change something a future session needs to know (a command, convention or pitfall), update this file in the same change.

## Anti-cheat safety (read before touching the native code)

Apps that use this addon run next to games protected by kernel anti-cheats (Easy Anti-Cheat, BattlEye, Vanguard, FACEIT, VAC). Anything that looks like a cheat can get their users flagged or banned. Calling only `OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION)` on the foreground game, to read its exe name, has been flagged by EAC.

- Never open a handle to another process (`OpenProcess`, `DuplicateHandle`, `NtOpenProcess`), not even with minimal rights, and never read or write its memory, enumerate its modules, inject DLLs, create remote threads, or hook inside it.
- Never hook or capture a game's rendering (DirectX/Vulkan/OpenGL present hooks, swap-chain access, reading the game's frame).
- No simulated input, and nothing that reads game state to react to it (aim, recoil, triggers).
- Allowed: user32 window queries on any window (`GetForegroundWindow`, `GetWindowRect`, `GetClassNameW`, `GetWindowLongPtrW`, `GetWindowThreadProcessId`), system-wide state (`SHQueryUserNotificationState`, DXGI/DisplayConfig) and process-list snapshots for names (`CreateToolhelp32Snapshot`).
- If a feature seems to need anything outside the allowed list, stop and ask first. Apps poll some of these functions, and a flagged call then repeats every interval.

## Functions (`displayinfo.cpp`)

Each takes a native window handle in a `Buffer` and looks at the monitor that window is on.

The message of a failed Windows API always has the form `<API> failed with 0x<8 hex digits>` (`FormatApiError`). Apps parse it, so changing the form is a breaking change.

- `getDisplayHdrInfo` returns `{ isHdr, maxLuminance, sdrWhiteLevel }`, with luminance in nits.
  - `isHdr` and `maxLuminance` come from DXGI (`IDXGIOutput6::GetDesc1`, color space G2084/P2020). `sdrWhiteLevel` comes from the DisplayConfig API (`DISPLAYCONFIG_SDR_WHITE_LEVEL`), scaled to nits. Windows has no event for changes to it, so apps have to poll.
  - It returns `undefined` only when no DXGI output or display path matches the monitor (e.g. over Remote Desktop). When a DXGI call fails, it throws an `Error` naming the API, with the HRESULT (unsigned) in its `code` property.
  - A DisplayConfig failure doesn't throw: the DXGI values are still valid, so it returns them without `sdrWhiteLevel` and puts an `Error` in `sdrWhiteLevelError`, whose `code` is the plain Win32 code, not an HRESULT. Apps compare these codes, so don't convert them. These failures happen in normal use (display asleep or changing, Remote Desktop, drivers without the SDR white level). `QueryDisplayConfig` is retried once on `ERROR_INSUFFICIENT_BUFFER`, which only means the displays changed between the two calls.
- `isExclusiveFullscreenOnWindowDisplay` is true while a Direct3D app runs in exclusive fullscreen (`SHQueryUserNotificationState` → `QUNS_RUNNING_D3D_FULL_SCREEN`) and the foreground window is on the same monitor. Borderless fullscreen reports `QUNS_BUSY` and isn't counted. Games that Windows' fullscreen optimizations run as flip-model borderless may still report exclusive fullscreen while overlays are visible. It throws when `SHQueryUserNotificationState` fails, with the HRESULT only in the message.
- `getForegroundFullscreenApp` returns `{ processName, isExclusiveFullscreen }` when the foreground window fills the monitor: not maximized or minimized, no caption, and its rect covers the monitor rect, so both exclusive and borderless fullscreen count.
  - `processName` is the executable's file name only (no path, since paths can contain the user's name). It comes from a process-list snapshot (`Process32FirstW`/`NextW`), **never** from `OpenProcess` on the game.
  - It returns `undefined` for windowed or maximized apps, other monitors, the desktop (`Progman` / `WorkerW` / shell window) and the calling process. It throws when `CreateToolhelp32Snapshot` fails, with the error code only in the message. Browsers and video players in fullscreen match too.

## Build and release

- `npm run build` (`node-gyp rebuild`) writes `build/Release/displayinfo.node` for Node's ABI and `npm test` checks that it loads. Apps build it for their own ABI, for example through Electron Forge.
- Keep the binary's name (`target_name` in `binding.gyp`), because apps find crashes in it by `displayinfo.node`. A crash offset only resolves against `build/Release/displayinfo.pdb` of the same build.
- The `install` script does nothing on purpose. Without one, npm compiles any package with a `binding.gyp` on install, for Node, which Electron apps can't use and which fails when the app has an older `node-gyp`. `gypfile: false` doesn't prevent that, because npm ignores it when it installs from a lockfile.
- `index.d.ts` holds the types. Update it, the README and `test.js` when the exports change.
- To try a change in an app before releasing it, run `npm link <path to this folder>` there and `npm run build` here after each change. The rebuild also makes Electron Forge compile the addon for Electron again, which it otherwise skips.
- To release: bump `version` in `package.json` (major when an app has to change something), commit, tag the commit `vX.Y.Z`, and push both. Never move a published tag: apps lock the tarball's checksum. Apps then install `https://github.com/christiangrothaus/displayinfo/archive/refs/tags/vX.Y.Z.tar.gz`.
