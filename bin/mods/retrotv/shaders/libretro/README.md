# libretro's slang shaders

From https://github.com/libretro/slang-shaders (commit 4227936, 2026-12-12), unchanged; the presets
beside this folder (../xbrz.slangp, ../scalefx.slangp, ../crt-easymode.slangp,
../crt-lottes.slangp, ../crt-lottes-flat.slangp) are libretro's with the paths pointing here.
VIDEO OPTIONS' PIXEL FILTER and CRT choose them (src/pixel_filter.c); the Retro TV mod lists
them with its own.

| File | Shader | Author | Licence |
|---|---|---|---|
| stock.slang | the picture as it is (the first pass) | libretro | no notice of its own (libretro's repository) |
| xbrz-freescale-pass0/resolve/pass1.slang | xBRZ freescale | Zenju; Hyllian; libretro | GPL 3 (xBRZ); MIT (Hyllian's parts) |
| scalefx-pass0..4.slang | ScaleFX | Sp00kyFox | MIT |
| crt-easymode.slang | crt-easymode | EasyMode | GPL |
| crt-lottes.slang | crt-lottes | Timothy Lottes | public domain |

Each file carries its own notice.
