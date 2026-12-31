// Checks that the build loads and rejects bad arguments. What a display reports depends on the machine.
const assert = require('node:assert')
const displayinfo = require('.')

const names = ['getDisplayHdrInfo', 'getForegroundFullscreenApp', 'isExclusiveFullscreenOnWindowDisplay']
assert.deepStrictEqual(Object.keys(displayinfo).sort(), names)
names.forEach((name) => assert.throws(() => displayinfo[name](), TypeError))
console.log('displayinfo loads')
