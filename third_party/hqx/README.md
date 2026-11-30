# HQ3X provenance and license election

PokeDaisy's HQ3X CPU operation/cross tables are derived from `grom358/hqx` commit `a1c7d415f4bb7b947c4c2e47faf220b0148f4bac` (`src/hq3x.c`, `src/common.h`, `src/init.c`, and `src/hqx.h`). Its OpenGL passes and 256x144 lookup texture follow `libretro/glsl-shaders` commit `a35069864b4bf30f8c8e740d57206543fb7e745e` (`hqx/shader-files/hqx-pass1.glsl`, `hqx-pass2.glsl`, and `hqx/resources/hq3x.png`). The unmodified upstream copies are included under `upstream/` for reference and to make the complete algorithm, interpolation rules, GLSL passes, and original LUT available.

Upstream copyright and license:

- Copyright (C) 2003 Maxim Stepin
- Copyright (C) 2010 Cameron Zemek
- Copyright (C) 2011 Francois Gannaz
- Copyright (C) 2014 Jules Blok
- GNU Lesser General Public License 2.1 or (at your option) any later version

**License election:** under section 3 of LGPL 2.1, PokeDaisy explicitly elects to apply GNU GPL version 3 to the HQ3X-derived work instead of LGPL 2.1. This is an explicit LGPL-2.1-or-later to GPLv3 section-3 election for the copies distributed by PokeDaisy, not a GPL-2.0-only combination. The combined work remains GPL-3.0 under the top-level `LICENSE`. The upstream notices remain intact, and `third_party/licenses/hqx-LGPL-2.1.txt` records the election with the full LGPL 2.1 text.

No GPL-2.0-only Gambatte code is included, linked, or used for HQ3X. The armGBA core also deliberately excludes its Gambatte Game Boy side.

The original PNG has SHA-256 `d83f491caf19255426749e1b7b91be3fe4910bada78c541523835602085d948d`. Run:

```sh
python3 third_party/hqx/generate_hq3x_lut.py --check
```

The dependency-free generator decodes the original PNG, emits the C representation, and verifies all 36,864 indices and the exact weight tuples embedded in `linux/display_gl_shaders.c` and `linux/display_gl.c`. The CPU's corresponding operation/cross tables remain in `linux/display_shader.c`; the exact integrated source commit is identified in each package's `SOURCE.txt`.

Native and PortMaster packages include this file, the generator, the original sources and GLSL passes, the original LUT, the LGPL text/election, and the AMD CAS and existing libretro shader notices under `licenses/`.
