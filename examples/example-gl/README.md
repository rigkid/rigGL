# example-gl

Teaching example for **rigGL**: the CPU presenter path. The app fills a small 160x120 RGBA buffer on the CPU each frame, uploads it with `uploadTexture`, and presents it fullscreen with `blitToScreen`. Software rasterizers such as **rigBlend2D** present the same way.

What it shows:

1. Register **rigRendering** and the **rigGL** leaf in `setup()`; rigGL registers its `GlGpuBackend` during pack setup.
2. Fetch the backend with `rig::rendering::gpuBackend(engine)` - the app never calls `gl*` directly.
3. Keep the upload small and allocation-free per frame so it stays smooth on Pi (GLES2).

Desktop builds run GL 3.3; ARM, `RIGKIT_GLES`, and ANGLE builds run GLES2.

```bash
cmake -S . -B build
cmake --build build --target example-gl
./build/bin/example-gl
```
