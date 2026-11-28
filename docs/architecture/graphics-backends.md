# Backends Gráficos e Seleção RHI (Rendering Hardware Interface)

O Qt 6 desacoplou o Qt Quick Scene Graph de APIs gráficas específicas através da camada **Qt RHI (Rendering Hardware Interface)**. Este documento orienta a seleção, o diagnóstico e a configuração dos backends no **Hantek 1008C Native**.

---

## 1. Visão Geral da Arquitetura RHI

O RHI traduz primitivas de geometria (`QSGGeometry`), estados de pipeline e shaders para a API gráfica de baixo nível da plataforma hospedeira:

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

## 2. Seleção e Variáveis de Ambiente

A seleção do backend gráfico pode ser forçada antes da inicialização do executável via variável de ambiente `QSG_RHI_BACKEND`:

### 2.1. Windows
- **Direct3D 11 (Padrão no Windows Desktop):**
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

As variáveis abaixo são do Qt. As combinações para Raspberry Pi não foram executadas em um Pi ([estado](raspberry-pi-compatibility.md)).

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

## 3. Diagnóstico e Inspeção em Tempo de Execução

Para habilitar telemetria detalhada sobre o pipeline gráfico, adaptador de vídeo, limites de GPU e extensões ativas, utilize:

```bash
export QSG_INFO=1
```

A saída reportará:
```text
rhi backend set to Vulkan
Physical device: Broadcom VideoCore VII
Driver version: Mesa 24.1.0
Supported formats: R8G8B8A8_UNORM, ...
Swapchain buffer count: 3
```

---

## 4. Diretrizes para Shaders e Geometria Portável

1. **Evitar Shaders Modernos Exclusivos:** Não utilizar tessellation ou geometry shaders, que não são suportados em OpenGL ES 2.0 (Raspberry Pi 3B+).
2. **Topologias Simples:** Utilizar `QSGGeometry::DrawLines` e `QSGGeometry::DrawLineStrip`.
3. **Materiais Padrão:** O uso de `QSGFlatColorMaterial` garante que o Qt RHI gere automaticamente os vertex shaders e fragment shaders compilados para SPIR-V (Vulkan), HLSL (Direct3D) ou GLSL (OpenGL ES) em tempo de compilação ou inicialização.
