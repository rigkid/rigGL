# rigGL

![preview](examples/example-gl/img/preview.png)

OpenGL / GLES2 leaf on **rigRendering**.

Registers `GlGpuBackend` during pack setup: FBO targets, StageRing uploads (Pi-safe
row-by-row `glTexSubImage2D`), YUY2/NV12/Depth16/Gray8 unpack shaders, BGRA8
fallback on GLES2, and `blitToScreen` for CPU presenters such as **rigBlend2D**.

Desktop builds use GL 3.3; ARM / `RIGKIT_GLES` / ANGLE use GLES2 `#version 100`.

Teaching example: `examples/example-gl` (CPU pixels, `uploadTexture`, `blitToScreen`).

[API/docs](https://rigkid.github.io/rigGL/)
