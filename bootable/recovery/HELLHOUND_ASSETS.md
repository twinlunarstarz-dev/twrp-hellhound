# Hellhound UI asset and license notes

## User-supplied artwork

- Splash reference: `splash-user-supplied.png`, 735x1384 PNG, SHA-256 `1439e1ff1da21e1e4717b8fb83c8677c7ebfb9160cd217ca215fb4f7f4308b98`. user-supplied reference artwork bundled at user request.
- UI background reference: `background-user-supplied.png`, 860x1290 PNG, SHA-256 `fa158532dc50423570fe3c9e5b53ad3c3e749b64b7164f4afe7b11db8a5d5618`. user-supplied reference artwork bundled at user request.
- The supplied manifest is preserved as `hellhound-manifest.json` in the bundled image directories. These two references are not claimed as CC0; the earlier CC0 wolf is not used.
- `hh_splash_bg.png`, `hh_bg.png`, `splashlogo.png`, `logo.png`, and the button/pressed-state PNGs are original host-side compositions and derivatives of the user-supplied references.
- Exact reference PNGs and the manifest are bundled in `gui/theme/common/images` for modern themes and `gui/devices/*/res/images` for the legacy Pad Pro source. Density image directories contain the processed assets used by each resolution; the large reference PNGs are not duplicated into every density, keeping recovery images within partition limits.

## UI implementation

The dark textured backgrounds use the user-supplied background reference with blur, darkening, scrims, and vignette. The splash and header emblem use the user-supplied splash reference. Buttons use original bevel, gradient, shadow, and pressed-state artwork. `highlightresource` references use the existing GUIImage/GUIButton highlight support; no C++ rewrite was made. The compiled version remains 4.0-0 and device-specific partition/reboot changes are preserved.

## Original tribal title bar

The `title_bar.png` assets in `portrait_hdpi`, `portrait_mdpi`, `landscape_hdpi`, `landscape_mdpi`, and `watch_mdpi` are original project-generated red/black tribal artwork. They use gradient shading, angular chevrons, and a demon-eye motif; no external image license is required.

- `gui/theme/portrait_hdpi/images/title_bar.png`: 1080x256, SHA-256 `5b1717e73e35e9612735c6772377a6c35cd408b6518424ce3b817e151b221863`.
- `gui/theme/portrait_mdpi/images/title_bar.png`: 480x110, SHA-256 `6b31eefc7e23e6ebc2b9ec977455968cba2321d0a0690c97cc24cf1dba74b6a1`.
- `gui/theme/landscape_hdpi/images/title_bar.png`: 1920x192, SHA-256 `6458293f34485951f54288f1e0e9bde1a3025cd3a290a12911ee1162051a640d`.
- `gui/theme/landscape_mdpi/images/title_bar.png`: 800x80, SHA-256 `5b66907bba09fe3fd762ffc0406e84bdae3c2794b8784a267e08d9e00f7dfaa0`.
- `gui/theme/watch_mdpi/images/title_bar.png`: 320x20, SHA-256 `2bb7aed606820cf470030cc21390de571e37d1fc5231c669b2ea905b91bf2c95`.

The shared page/status-bar templates reference `title_bar` instead of a flat accent-color fill. Recovery-side OpenRecoveryScript controls added to `gui/gui.cpp`: `tap=x,y`, `swipe=x1,y1,x2,y2`, `press=x,y`, `release=x,y`, and `guistatus`. The framebuffer capture helper now selects the visible buffer using `mode` and `pan`.

## Upstream

TWRP is the Team Win Recovery Project, https://twrp.me/, distributed under the GNU General Public License. This fork's device-specific code and assets remain subject to their respective project licenses.
