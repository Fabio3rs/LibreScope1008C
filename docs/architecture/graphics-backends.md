# Graphics Backends and Rendering Hardware Interface (RHI) Selection

The Qt 6 decoupled the Qt Quick Scene Graph from APIs specific graphics through the layer **Qt RHI (Rendering Hardware Interface)**. This document guides the selection, diagnosis and configuration of the backends in **Hantek 1008C Native**.

---

## 1. Architecture Overview RHI

The RHI translates geometry primitives (`QSGGeometry`), pipeline states and shaders to the API low-level graphics platform host:

```
+-------------------------------------------------------------+
|             Qt Quick Scene Graph (QSGGeometryNode)          |
+-------------------------------------------------------------+
                              |
                              v
+-------------------------------------------------------------+
|               Qt RHI (Rendering Hardware Interface)         |
+-------------------------------------------------------------+
        |                 |                 |                 |
        v                 v                 v                 v
  +-----------+     +-----------+     +-----------+     +-----------+
  |  Vulkan   |     | Direct3D  |     | OpenGL ES |     |   Metal   |
  |  1.1/1.3  |     |   11/12   |     | 2.0 / 3.x |     |  (macOS)  |
  +-----------+     +-----------+     +-----------+     +-----------+
```

---

## 2. Selection and Environment Variables

The selection of the graphical backend can be forced before booting the executable via environment variable `QSG_RHI_BACKEND`:

### 2.1. Windows
- **Direct3D 11:**
  ```powershell
  $env:QSG_RHI_BACKEND = "d3d11"
  .\build\hantek_quick.exe
  ```
- **Vulkan:**
  ```powershell
  $env:QSG_RHI_BACKEND = "vulkan"
  .\build\hantek_quick.exe
  ```
- **OpenGL Desktop:**
  ```powershell
  $env:QSG_RHI_BACKEND = "opengl"
  .\build\hantek_quick.exe
  ```

### 2.2. Linux e Raspberry Pi

The variables below are from Qt. The combinations for Raspberry Pi were not executed in a Pi ([status](raspberry-pi-compatibility.md)).

- **Vulkan (Raspberry Pi 4 / Pi 5 com driver Mesa `v3dv`):**
  ```bash
  export QSG_RHI_BACKEND=vulkan
  ./hantek_quick
  ```
- **OpenGL ES 2.0 / 3.x (Raspberry Pi 3B+ / Pi 4 com Mesa `vc4` / `v3d`):**
  ```bash
  export QSG_RHI_BACKEND=opengl
  ./hantek_quick
  ```

---

## 3. Diagnosis and Inspection at Execution Time

To enable detailed telemetry on the graphical pipeline, video adapter, GPU limits and active extensions, use:

```bash
export QSG_INFO=1
```

The exit will report:
```text
rhi backend set to Vulkan
Physical device: Broadcom VideoCore VII
Driver version: Mesa 24.1.0
Supported formats: R8G8B8A8_UNORM, ...
Swapchain buffer count: 3
```

---

## 4. Guidelines for Shaders and Portable Geometry

1. **Avoid Exclusive Modern Shaders:** Do not use tessellation or geometric shaders, which are not supported on OpenGL ES 2.0 (Raspberry Pi 3B+).
2. **Simple Topologies:** Using `QSGGeometry::DrawLines` and `QSGGeometry::DrawLineStrip`.
3. **Standard Materials:** Using `QSGFlatColorMaterial` ensures that Qt RHI automatically manages the compiled vertex shaders and fragment shaders for SPIR-V (Vulkan), HLSL (Direct3D) or GLSL (OpenGL ES) in time of compilation or startup.
