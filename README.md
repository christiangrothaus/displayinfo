# displayinfo

A native Node addon for Windows that reads display state Electron doesn't expose: HDR luminance, and whether an app runs in fullscreen on a display.

## Install

It is installed from the tarball of a git tag; it isn't on npm.

```sh
npm install https://github.com/christiangrothaus/displayinfo/archive/refs/tags/v1.0.1.tar.gz
```

npm 12 and later block dependencies from a URL by default. Allow them for your own dependencies with `allow-remote=root` in your project's `.npmrc`.

The package ships C++ source, and installing it doesn't compile anything. npm 12 warns that it blocked the install script, which is harmless: the script does nothing. In an Electron app, Electron Forge or `@electron/rebuild` compiles it for Electron's ABI. For plain Node, run `npm explore @christiangrothaus/displayinfo -- npm run build`. Compiling needs Visual Studio's C++ build tools and Python.

## Use

Each function takes a native window handle, such as the one from Electron's `getNativeWindowHandle()`, and reports on the display that window is on.

```js
const {
  getDisplayHdrInfo,
  getForegroundFullscreenApp,
  isExclusiveFullscreenOnWindowDisplay
} = require('@christiangrothaus/displayinfo')

const handle = browserWindow.getNativeWindowHandle()

getDisplayHdrInfo(handle) // { isHdr, maxLuminance, sdrWhiteLevel }, in nits
getForegroundFullscreenApp(handle) // { processName, isExclusiveFullscreen } or undefined
isExclusiveFullscreenOnWindowDisplay(handle) // boolean
```

The types and their comments, including which errors are thrown, are in [index.d.ts](index.d.ts).

## Develop

`npm run build` compiles the addon and `npm test` checks that it loads.

## License

[MIT](LICENSE)
