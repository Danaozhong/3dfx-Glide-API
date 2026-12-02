# LibreQuake

![A map of LibreQuake rendered on the chip simulator](../../docs/csim_progress/v3_temple.png)

`examples/quake` draws a map of [LibreQuake](https://github.com/lavenderdotpet/LibreQuake), the free replacement of the Quake data, like GLQuake did on a Voodoo2: palette textures with mipmaps on TMU0, multiplied with the lightmaps on TMU1 in one pass.

`quake` shows the views of the map, `quake <frames>` writes them as PNG images. `tests/csim` compares them with golden thumbnails. The map and its license are in [`data`](data/README.md).
