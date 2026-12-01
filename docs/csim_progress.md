# The Progress of the Chip Simulator

What the Napalm (VSA-100) chip simulator `CSIM` (`swlibs/csim`) could render,
version by version. Every version draws the same three views of
[LibreQuake](https://github.com/lavenderdotpet/LibreQuake) maps, so that
the images can be compared side by side and checked for artifacts:

- **Temple**: `lq_e0m6`, "Great Greek Grinder", the view of the
  intermission. The map is in `examples/quake/data`.
- **Tech base**: `lq_e0m1`, "Baseless Base Banter", the view of the
  intermission.
- **Hell**: `lq_e0m8`, "Satan's Smelly Spawn", the view at the start.

The scene of `examples/quake` drew them with the Glide3 API of this
repository, which sent its commands to the simulated chip exactly as it would
to a Voodoo4/5. Each version draws them with the features its simulator had
(`quake::Detail`): Gouraud shading only, the textures on one TMU, or the
textures on one TMU and the lightmaps on the other. The images are in
`csim_progress/`, named after the version.

## Version 1: Gouraud Shaded Triangles

November 20, 2026, commit
[81b6aa2](https://github.com/Danaozhong/3dfx-Glide-API/commit/81b6aa2)

The first working simulator: the command FIFO, triangle setup and the
rasterizer, with flat and Gouraud shading, and the depth buffer. No textures
yet.

The scene gives each vertex the average color of its face's texture, times
the lightmap at the vertex, and the chip interpolates the colors across the
triangles. The sky is the average color of the sky texture.

![Temple, version 1](csim_progress/v1_temple.png)
![Tech base, version 1](csim_progress/v1_tech_base.png)
![Hell, version 1](csim_progress/v1_hell.png)

The first image the simulator ever displayed, a flat and a Gouraud shaded
triangle, and the Utah teapot of `examples/teapot`:

![The first triangles of the simulator, flat and Gouraud shaded](csim_progress/v1_first_triangles.png)
![The Utah teapot](csim_progress/v1_teapot.png)

## Version 2: Texture Mapping on One TMU

November 22, 2026, commit
[d3ce3e1](https://github.com/Danaozhong/3dfx-Glide-API/commit/d3ce3e1)

The first texture unit (TMU0): perspective correct texture coordinates,
mipmap level selection, point sampling and bilinear filtering, wrap, clamp
and mirror, and all uncompressed texture formats, including palettes and NCC
tables. The second TMU only passed on black.

The scene puts the palette textures with their mipmaps on TMU0, bilinear
filtered, and multiplies them with the vertex colors, which hold the
lightmap at the vertices. The lighting is still as coarse as the triangles,
so shadows and light spots are missing.

![Temple, version 2](csim_progress/v2_temple.png)
![Tech base, version 2](csim_progress/v2_tech_base.png)
![Hell, version 2](csim_progress/v2_hell.png)

## Version 3: Two TMUs, Trilinear Filtering and Texture Compression

December 1, 2026, pull request
[#50](https://github.com/Danaozhong/3dfx-Glide-API/pull/50)

The second TMU (TMU1), whose texture TMU0 combines with its own, trilinear
filtering in one pass with both TMUs or in two passes with one, and the
compressed texture formats FXT1, DXT1, DXT2/3 and DXT4/5.

The scene draws the maps like GLQuake did on a Voodoo2: the textures on
TMU0, multiplied with the lightmaps on TMU1 in one pass, with the light per
16 texels instead of per vertex.

![Temple, version 3](csim_progress/v3_temple.png)
![Tech base, version 3](csim_progress/v3_tech_base.png)
![Hell, version 3](csim_progress/v3_hell.png)

## Rendering a Version

`tools/csim_progress/render_version.sh` renders the three views with the
simulator of any commit. It checks the commit out into a temporary
worktree, builds the current `examples/quake` scene against the Glide and the
simulator of that commit, and writes `v<version>_temple.png`,
`v<version>_tech_base.png` and `v<version>_hell.png`:

```sh
tools/csim_progress/render_version.sh <commit> <version> <maps> <output> [gouraud | one-tmu | two-tmus]
```

`<maps>` is a directory with `lq_e0m1.bsp`, `lq_e0m6.bsp`, `lq_e0m8.bsp` and
`palette.lmp`, from `id1/pak0.pak` of the `lite.zip` of a LibreQuake release.
The last argument is what the simulator of the commit can draw: `two-tmus`,
the default, for version 3 and later. The images above were rendered with:

```sh
tools/csim_progress/render_version.sh 81b6aa2 1 maps docs/csim_progress gouraud
tools/csim_progress/render_version.sh d3ce3e1 2 maps docs/csim_progress one-tmu
tools/csim_progress/render_version.sh 6d3d666 3 maps docs/csim_progress
```

A new version gets the next number, a section here, and its three images.
