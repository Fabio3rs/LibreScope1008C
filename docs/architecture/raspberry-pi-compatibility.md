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

Execute `sudo bash udev/install_udev.sh` a partir do checkout. Para uma instalação padrão em `/usr/local`, o script empacotado fica em `/usr/local/share/librescope/udev/install_udev.sh`. Ele cria o grupo `plugdev`, instala a regra e inclui o usuário que invocou o `sudo` no grupo. Inicie uma nova sessão para aplicar a associação ao grupo e reconecte o equipamento.

---

## 4. Compilação no Raspberry Pi

```bash
cmake -S . -B build_rpi -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DLIBRESCOPE_BUILD_GUI=ON
cmake --build build_rpi
```

Para uma instalação headless, configure com `-DLIBRESCOPE_BUILD_GUI=OFF`.

---

## 5. Modos de Execução no Raspberry Pi

### 5.1. Modo Kiosk / Display Dedicado (Sem Desktop / Sem X11)
Para osciloscópios automotivos embarcados ou bancadas de teste autônomas, a aplicação pode ser iniciada diretamente sobre o KMS/DRM:
```bash
./hantek_quick -platform eglfs
```
O `eglfs` permite testar a aplicação sem um compositor de desktop quando o Qt e o driver da imagem suportam KMS/DRM. A carga de CPU e a latência de entrada ainda precisam ser medidas no Pi.

### 5.2. Modo Desktop (Wayland no Pi 4 / Pi 5)
```bash
export QSG_RHI_BACKEND=vulkan
./hantek_quick
```
O item da Scene Graph decima a forma de onda para o número de colunas visíveis. Meça FPS e tempo de quadro no dispositivo, com a resolução, o backend gráfico e o número de canais registrados no ensaio.

## 6. Evidência ARM64 disponível

O pacote headless Ubuntu 24.04 executou os testes de instalação, gravação, recuperação e replay em QEMU. O benchmark sintético emulado mostra onde medir no hardware. Na maior janela testada, o P95 foi de 432,6 ms para 20 medidas em oito canais × 250 mil amostras, 49,5 ms para FFT Hann de 65.536 pontos e 8,5 ms para decimação de oito canais × 100 mil amostras. Os tempos incluem a tradução do QEMU e servem apenas para caracterizar essa execução. As metas do Raspberry Pi dependem de ensaios no dispositivo com a GUI, o driver gráfico e a captura ativos. [Registro dos ensaios ARM64](../goal/consolidation-evidence.md)
