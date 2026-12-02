# The 3dfx SDK Examples

`examples/3dfx` contains the original test programs of the 3dfx Glide3 SDK (`test00` to `test49`, `sbench` and `display`), each showing one Glide feature. They are built with `-DGLIDE_BUILD_3DFX_EXAMPLES=ON`. With `-DBUILD_HAL_CSIM=ON`, they run on the chip simulator.

![test24 running on macOS](../../docs/csim_running_macos.png)

`test24` running 3dfx Glide on macOS using the chip simulator (anti-aliasing is not working yet).

Build the examples as follows:
```sh
mkdir bin_examples
cd bin_examples
cmake -DBUILD_HAL_CSIM=ON -DGLIDE_BUILD_3DFX_EXAMPLES=ON ..
cmake --build .
ctest -L 3dfx
```
Because the programs were designed to run on their own, `ctest` runs each of them for 3 frames and writes the rendered images to `examples/3dfx/images` in the build directory. Started by hand, a program runs as 3dfx designed it.
