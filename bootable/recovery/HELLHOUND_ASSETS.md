# Hellhound UI asset and license notes

## User-supplied artwork

- Splash reference: `splash-user-supplied.png`, 735x1384 PNG, SHA-256 `1439e1ff1da21e1e4717b8fb83c8677c7ebfb9160cd217ca215fb4f7f4308b98`. user-supplied reference artwork bundled at user request.
- UI background reference: `background-user-supplied.png`, 860x1290 PNG, SHA-256 `fa158532dc50423570fe3c9e5b53ad3c3e749b64b7164f4afe7b11db8a5d5618`. user-supplied reference artwork bundled at user request.
- The supplied manifest is preserved as `hellhound-manifest.json` in the bundled image directories. These two references are not claimed as CC0; the earlier CC0 wolf is not used.
- `hh_splash_bg.png`, `hh_bg.png`, `splashlogo.png`, `logo.png`, and the button/pressed-state PNGs are original host-side compositions and derivatives of the user-supplied references.
- Exact reference PNGs and the manifest are bundled in `gui/theme/common/images` for modern themes and `gui/devices/*/res/images` for the legacy Pad Pro source. Density image directories contain the processed assets used by each resolution; the large reference PNGs are not duplicated into every density, keeping recovery images within partition limits.

## UI implementation

The dark textured backgrounds use the user-supplied background reference with blur, darkening, scrims, and vignette. The splash and header emblem use the user-supplied splash reference. Buttons use original bevel, gradient, shadow, and pressed-state artwork. `highlightresource` references use the existing GUIImage/GUIButton highlight support; no C++ rewrite was made. The compiled version remains 4.0-0 and device-specific partition/reboot changes are preserved.

## Upstream

TWRP is the Team Win Recovery Project, https://twrp.me/, distributed under the GNU General Public License. This fork's device-specific code and assets remain subject to their respective project licenses.
