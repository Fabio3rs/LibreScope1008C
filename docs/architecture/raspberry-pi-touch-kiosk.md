# Guia de Operação Touch-First e Modo Kiosk no Raspberry Pi
## LibreScope1008C — Osciloscópio Automotivo Qt Quick Scene Graph

Este guia documenta os procedimentos de configuração, calibração de entrada tátil, modos de execução dedicados e operação sem periféricos físicos (mouse/teclado) na plataforma **Raspberry Pi (3B+, 4 e 5)**.

---

## 1. Alvo de Hardware e Telas Suportadas

| Tipo de Tela | Resolução Típica | Barramento / Interface | Controlador Touch | Driver / QPA |
|---|---|---|---|---|
| **Display Touch Oficial Raspberry Pi (DSI 7")** | 800×480 | DSI + I2C | FT5406 (Capacitivo) | `vc4-kms-v3d` + `libinput` |
| **Display Waveshare / HDMI Touch 7"** | **1024×600** (Alvo Prioritário) | HDMI + USB | Goodix / Silicon Labs (Capacitivo) | DRM/KMS + `libinput` |
| **Display Resistivo Industrial (USB/SPI)** | 800×480 / 1024×600 | HDMI/SPI + ADS7846 | Single-touch resistivo | `tslib` / `libinput` com botões virtuais |
| **Monitor Desktop / Painel de Oficina** | 1280×720 / 1920×1080 | HDMI | Multitouch óptico/capacitivo | Wayland (`wayfire`/`labwc`) ou X11 |

---

## 2. Inicialização e Modos de Execução

### 2.1. Modo Kiosk Automotivo Dedicado (Sem Ambiente Desktop X11/Wayland)
Para instrumentos automotivos de bancada ou embutidos no painel de ferramentas, a aplicação inicia diretamente sobre o KMS/DRM via backend `eglfs`:

```bash
# Execução direta com aceleração OpenGL ES 2.0/3.x e cursor invisível:
./hantek_quick --kiosk --no-cursor -platform eglfs
```

- **Consumo de memória:** < 45 MB RSS.
- **Taxa de quadros:** 60 FPS estáveis na GPU VideoCore.
- **Latência de toque:** Direta pelo `libinput`, sem compositores intermediários.

### 2.2. Modo Desktop / Wayland (Raspberry Pi OS Bookworm)
```bash
# Execução acelerada em janela ou fullscreen:
./hantek_quick --kiosk
```

### 2.3. Opções de Linha de Comando Suportadas

```text
Uso: hantek_quick [opções]

Opções de interface e execução:
  --kiosk          Inicia em modo tela cheia dedicado (kiosk touch-first)
  --no-cursor      Oculta o cursor do mouse (para telas exclusivamente touch)
  --software       Força o backend de renderização por software do Scene Graph
  --help, -h       Exibe a mensagem de ajuda
```

---

## 3. Gestos Táteis e Controles de Bancada

### 3.1. Navegação na Forma de Onda
- **Pinch-to-Zoom (2 dedos):** Aproxima ou afasta a base de tempo de forma contínua e ancorada no centro do gesto.
- **Pan Horizontal (1 dedo / arrasto):** Desloca o sinal no tempo para inspecionar transitórios anteriores ou posteriores.
- **Duplo Toque (Double Tap):** Restaura instantaneamente o enquadramento ideal (Zoom 1.0 e Pan centralizado).
- **Botões Flutuantes (Single-Touch Fallback):** Para telas resistivas de toque único, os botões `+`, `−`, `◀`, `▶`, `1:1` e `✛` na lateral inferior garantem operação completa com alvos táteis mínimos de **48×48px**.

### 3.2. Painéis Retráteis e Otimização de Espaço Vertical
- Em resoluções compactas (**1024×600** e **800×480**), a barra lateral de canais e o painel de medições possuem botões de recolhimento de um toque:
  - Botão `[ ◀ / ▶ ]`: Recolhe os controles de canais, expandindo a largura útil da forma de onda.
  - Botão `[ ▲ / ▼ ]`: Recolhe a tabela de medições para apenas uma barra de status compacta de 28px, maximizando a área de leitura dos sinais de ignição.

### 3.3. Cursores de Precisão Touch (T1, T2, V1, V2)
- Ativação pelo botão `✛` na barra flutuante ou no menu.
- Alças táteis ampliadas com identificação visual por canal e cor.
- Medição em tempo real de $\Delta t$, frequência equivalente ($1/\Delta t$) e $\Delta V$.

### 3.4. Teclado Virtual Numérico Integrado (`TouchKeypad`)
- Campos de parametrização (ex: nível de disparo do trigger, frequência do gerador) possuem acionamento tátil do teclado numérico integrado (`⌨`), eliminando a necessidade de teclado físico ou dependências pesadas externas no Raspberry Pi.

---

## 4. Configuração Automática de Autostart (Systemd Kiosk)

Para configurar o LibreScope1008C para iniciar automaticamente ao ligar o Raspberry Pi:

1. Crie o arquivo `/etc/systemd/system/librescope-kiosk.service`:

```ini
[Unit]
Description=LibreScope1008C Automotive Oscilloscope Kiosk
After=network.target

[Service]
Type=simple
User=pi
WorkingDirectory=/home/pi/LibreScope1008C
Environment="QT_QPA_PLATFORM=eglfs"
Environment="QSG_RHI_BACKEND=opengl"
ExecStart=/home/pi/LibreScope1008C/build/hantek_quick --kiosk --no-cursor
Restart=always
RestartSec=3

[Install]
WantedBy=multi-user.target
```

2. Ative e inicie o serviço:
```bash
sudo systemctl daemon-reload
sudo systemctl enable librescope-kiosk.service
sudo systemctl start librescope-kiosk.service
```
