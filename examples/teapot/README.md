# Utah Teapot

![The Utah teapot rendered on the chip simulator](../../docs/csim_progress/v1_teapot.png)

`examples/teapot` renders the [Utah teapot](https://en.wikipedia.org/wiki/Utah_teapot) with Glide3x on a Voodoo3/4/5, or on the chip simulator. The teapot is tessellated from its Bezier patches and lit per vertex on the CPU, like Glide applications of the time did, above a checkered floor with its shadow and under a sky gradient. Everything is Gouraud shaded and depth buffered, without textures, fog or alpha blending.

`teapot` turns the teapot until a key is pressed (on the simulator, also until its window is closed). Without a window (no Qt, or `CSIM_WINDOW=0`), it writes `teapot000.png` instead. `teapot <frames> [prefix]` writes the frames as PNG images, with the teapot turning a full circle over them. `tests/csim` renders the same scene.
