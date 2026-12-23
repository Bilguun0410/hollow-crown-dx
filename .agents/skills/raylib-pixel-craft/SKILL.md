---
name: raylib-pixel-craft
description: Enforces crisp pixel-perfect rendering, sprite pipeline discipline, 2D shaders, and game feel for Raylib 2D pixel-art games. Load before writing or refactoring any rendering, camera, sprite, or shader code.
---

# Raylib 2D Pixel Craft

## 1. Pixel-Perfect Render Pipeline
- **Virtual Resolution:** Render gameplay to a low-res `RenderTexture2D` at a 16:9 integer-friendly base (e.g., `320x180`, `480x270`, or `640x360`) that divides cleanly into 1080p, 1440p, and 4K.
- **Point Filtering Everywhere:** Call `SetTextureFilter(tex, TEXTURE_FILTER_POINT)` on every loaded `Texture2D`, `Font.texture`, and `RenderTexture2D.texture`. Never leave default bilinear filtering on pixel art.
- **Integer Upscaling:** Scale the `RenderTexture2D` to the window using the largest integer scale factor (`scale = floor(min(winW/virtW, winH/virtH))`) with centered letterboxing. Never stretch to non-integer dimensions.
- **No Mixels:** Keep all sprites, particles, tiles, and pixel fonts at 1x virtual pixel density. Draw crisp HD UI/text *after* `EndTextureMode()` only if intentionally separating HUD from pixel world.

## 2. Zero Sub-Pixel Jitter
- **Snap Draw Coordinates:** Keep physics/movement in `float`, but snap sprite draw positions with `roundf()` / `floorf()` when rendering to the virtual canvas.
- **Smooth Pixel-Perfect Camera:** Use Raylib's dual-camera pattern: snap `worldSpaceCamera.target` to integer pixels (`truncf`), and apply the fractional remainder (`(screenCam - worldCam) * virtualRatio`) to the upscaled screen-space draw offset to eliminate diagonal wobble.
- **Avoid Arbitrary Runtime Rotation:** Do not rotate pixel sprites by arbitrary float angles on the low-res canvas; use 90° steps, pre-drawn directional frames, or a dedicated pixel-art rotation shader.

## 3. Sprite & Atlas Hygiene
- **Single Texture Atlas:** Pack animations and tiles into power-of-two atlases (`1024x1024`, `2048x2048`) to minimize texture binds.
- **1px Edge Padding:** Extrude or pad tile/sprite borders by 1px in the atlas to prevent UV seam bleeding during camera movement.
- **Consistent Pivot:** Align character origins to bottom-center (feet) for top-down/isometric Y-sorting and grounding.

## 4. High-Impact 2D Shaders & Juice
When polishing visuals or combat feel, prefer lightweight GLSL 330 fragment shaders over heavy asset duplication:
- **Hit-Flash Shader:** Override non-transparent pixels to pure white (`vec4(1.0)`) for 60–100ms on damage.
- **Palette-Swap Shader:** Remap indexed/grayscale sprite colors via a 1D LUT texture for enemy variants, team colors, or status effects.
- **Outline Shader:** Sample 4-neighbor alpha offsets (`±texelSize`) to draw crisp 1px selection/highlight outlines.
- **Juice Defaults:** Pair attacks/impacts with trauma-based screen shake (decays quadratically), 30–60ms hit-stop (freeze animation/physics, keep shake), and squash-and-stretch on jump/land.

## 5. Review Checklist Before Finishing
- [ ] Every sprite, font, and `RenderTexture2D` uses `TEXTURE_FILTER_POINT`.
- [ ] Camera and sprite draws do not shimmer when moving diagonally.
- [ ] All `LoadTexture`, `LoadRenderTexture`, and `LoadShader` calls have matching `Unload*` calls.
