# The Progress of the Chip Simulator

What the Napalm (VSA-100) chip simulator `CSIM` (`swlibs/csim`) could render,
step by step. Every image was drawn with the Glide3 API of this repository,
which sent its commands to the simulated chip, exactly as it would to a
Voodoo4/5. The images of each version are in `csim_progress/`, named after
the version.

## Version 1: Gouraud Shaded Triangles

November 20, 2026, commit
[81b6aa2](https://github.com/Danaozhong/3dfx-Glide-API/commit/81b6aa2)

The first working simulator: the command FIFO, triangle setup and the
rasterizer, with flat and Gouraud shading, and the depth buffer. No textures
yet.

![The first triangles of the simulator, flat and Gouraud shaded](csim_progress/v1_first_triangles.png)

The first image the simulator displayed: a flat and a Gouraud shaded
triangle.

![The Utah teapot](csim_progress/v1_teapot.png)

The Utah teapot of `examples/teapot`, lit per vertex on the CPU like Glide
games did, Gouraud shaded and depth buffered.

## Version 2: Texture Mapping on One TMU

November 22, 2026, commit
[d3ce3e1](https://github.com/Danaozhong/3dfx-Glide-API/commit/d3ce3e1)

The first texture unit (TMU0): perspective correct texture coordinates,
mipmap level selection, point sampling and bilinear filtering, wrap, clamp
and mirror, and all uncompressed texture formats, including palettes and NCC
tables. The second TMU only passed on black.

![A texture in perspective](csim_progress/v2_perspective_texture.png)

`test20` of the 3dfx Glide3 SDK (`examples/3dfx`): a texture on a plane in
perspective.

![A texture behind a Gouraud shaded triangle](csim_progress/v2_texture_and_gouraud.png)

`test25` of the 3dfx Glide3 SDK: a texture behind a Gouraud shaded triangle.

## Version 3: Two TMUs, Trilinear Filtering and Texture Compression

December 1, 2026, pull request
[#50](https://github.com/Danaozhong/3dfx-Glide-API/pull/50)

The second TMU (TMU1), whose texture TMU0 combines with its own, trilinear
filtering in one pass with both TMUs or in two passes with one, and the
compressed texture formats FXT1, DXT1, DXT2/3 and DXT4/5.

The images are maps of [LibreQuake](https://github.com/lavenderdotpet/LibreQuake),
drawn by `examples/quake` like GLQuake did on a Voodoo2: the palette textures
with their mipmaps on TMU0, bilinear filtered, multiplied with the lightmaps
on TMU1 in one pass.

![The temple of lq_e0m6](csim_progress/v3_quake_temple.png)

`lq_e0m6`, "Great Greek Grinder", the map in `examples/quake/data`: the view
of the intermission, with the sky on a dome around the eye.

![A room of lq_e0m1](csim_progress/v3_quake_tech_base.png)

`lq_e0m1`, "Baseless Base Banter": the view of the intermission.

![A room of lq_e0m8](csim_progress/v3_quake_hell.png)

`lq_e0m8`, "Satan's Smelly Spawn": the view at the start. The maps of these
two images are not in the repository; `quake --map` draws them from the
LibreQuake release.
