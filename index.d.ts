export type DisplayHdrInfo = {
  isHdr: boolean
  /** Peak luminance in nits */
  maxLuminance: number
  /**
   * Luminance SDR content is shown at in HDR mode ("SDR content brightness" in Windows), in nits.
   * Left out when the DisplayConfig API fails, see `sdrWhiteLevelError`.
   */
  sdrWhiteLevel?: number
  /** Why `sdrWhiteLevel` is missing: the DisplayConfig API failed, while the DXGI values are still valid */
  sdrWhiteLevelError?: DisplayInfoApiError
}
/** A failed Windows API: the message names the API and its error code, `code` holds the code (unsigned) */
export type DisplayInfoApiError = Error & { code: number }
/**
 * HDR info of the display the window is on, undefined when Windows doesn't report it (no DXGI output or display
 * path matches the display). Throws a `DisplayInfoApiError` when a DXGI API fails.
 */
export function getDisplayHdrInfo(windowHandle: Buffer): DisplayHdrInfo | undefined
/**
 * True while a Direct3D app runs in exclusive fullscreen in the foreground on the display the window is on. Games
 * that Windows runs with fullscreen optimizations can report it while overlays are still visible.
 * Throws when SHQueryUserNotificationState fails.
 */
export function isExclusiveFullscreenOnWindowDisplay(windowHandle: Buffer): boolean
export type ForegroundFullscreenApp = {
  /** Executable file name without its path, e.g. `cs2.exe` */
  processName: string
  isExclusiveFullscreen: boolean
}
/**
 * The foreground app when it fills the display the window is on, in exclusive or borderless fullscreen. Undefined
 * for windowed and maximized apps, the desktop, other displays and the calling process's own windows.
 * The name comes from a process-list snapshot; the game's process is never opened, which anti-cheats would flag.
 * Throws when the snapshot can't be taken.
 */
export function getForegroundFullscreenApp(windowHandle: Buffer): ForegroundFullscreenApp | undefined
