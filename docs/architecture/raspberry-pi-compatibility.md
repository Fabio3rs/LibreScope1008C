# Guia de Compatibilidade e Implantação para Raspberry Pi

Este guia fornece as instruções de compilação cruzada, dependências nativas, permissões de dispositivo USB e opções de execução para a família **Raspberry Pi (3B+, 4 e 5)**.

---

## 1. Matriz de Compatibilidade de Hardware

| Modelo | Processador / Arquitetura | GPU VideoCore | Backend Gráfico Recomendado | Plataforma QPA Recomendada |
|---|---|---|---|---|
| **Raspberry Pi 3B+** | Quad-core Cortex-A53 (arm64 / armhf) | VideoCore IV | **OpenGL ES 2.0** (`QSG_RHI_BACKEND=opengl`) | `eglfs` (Kiosk) ou `xcb` |
| **Raspberry Pi 4B** | Quad-core Cortex-A72 (arm64) | VideoCore VI | **Vulkan** (`v3dv`) ou **OpenGL ES 3.1** | `wayland` (Wayfire) ou `eglfs` |
| **Raspberry Pi 5** | Quad-core Cortex-A76 (arm64) | VideoCore VII | **Vulkan 1.3** (`v3dv`) | `wayland` (Labwc) ou `eglfs` |

---

## 2. Dependências do Sistema (Debian / Raspberry Pi OS Bookworm)

Para compilar e executar o `hantek_quick` nativamente no Raspberry Pi OS:

```bash
sudo apt update
sudo apt install -y \
    build-essential \
    cmake \
    ninja-build \
    libusb-1.0-0-dev \
    qt6-base-dev \
    qt6-declarative-dev \
    qt6-quickcontrols2-dev \
    libgl1-mesa-dev \
    libvulkan-dev \
    mesa-vulkan-drivers
```

---

## 3. Configuração de Permissões USB (`udev`)

O osciloscópio Hantek 1008C utiliza os identificadores USB oficiais **VID `0783`** e **PID `5725`**. Para permitir acesso sem privilégios de root (`sudo`):

1. Copie o arquivo de regra oficial fornecido no repositório:
   ```bash
   sudo cp udev/99-hantek1008c.rules /etc/udev/rules.d/
   ```
2. Conteúdo da regra:
   ```udev
   # Hantek 1008C USB Oscilloscope / DAQ
   SUBSYSTEM=="usb", ATTR{idVendor}=="0783", ATTR{idProduct}=="5725", MODE="0666", GROUP="plugdev"
   ```
3. Recarregue os serviços do udev:
   ```bash
   sudo udevadm control --reload-rules
   sudo udevadm trigger
   ```
4. Garanta que o usuário atual pertença ao grupo `plugdev`:
   ```bash
   sudo usermod -aG plugdev $USER
   ```

---

## 4. Compilação no Raspberry Pi

```bash
mkdir build_rpi && cd build_rpi
cmake .. -GNinja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_STANDARD=23 \
    -DHANTEK_BUILD_QUICK=ON \
    -DHANTEK_BUILD_WIDGETS=OFF
ninja
```

---

## 5. Modos de Execução no Raspberry Pi

### 5.1. Modo Kiosk / Display Dedicado (Sem Desktop / Sem X11)
Para osciloscópios automotivos embarcados ou bancadas de teste autônomas, a aplicação pode ser iniciada diretamente sobre o KMS/DRM:
```bash
./hantek_quick -platform eglfs
```
*Vantagens:* Consumo de CPU inferior a 8%, latência mínima de entrada, ausência de compositores de janela intermediários.

### 5.2. Modo Desktop (Wayland no Pi 4 / Pi 5)
```bash
export QSG_RHI_BACKEND=vulkan
./hantek_quick
```
Taxa de quadros estável em 60 FPS com buffer de decimação $O(W)$ da Scene Graph.
