# Guia de Operação Touch-First e Modo Kiosk no Raspberry Pi
## LibreScope1008C — Osciloscópio Automotivo Qt Quick Scene Graph

Este guia descreve a interface touch-first, o modo kiosk e a configuração de entrada tátil pensados para o **Raspberry Pi 3B+ e 4**.

> **Estado em 28/11/2026.** Nenhum item deste guia foi executado em Raspberry Pi ou em tela tátil física. Os gestos e layouts foram exercitados com entrada sintetizada pelo Qt Test, offscreen e no WSLg ([evidência C14](../goal/consolidation-evidence.md)). As configurações de sistema (udev, systemd, `eglfs`) são exemplos a validar. O estado geral do Pi está em [`raspberry-pi-compatibility.md`](raspberry-pi-compatibility.md).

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

Consumo de memória, cadência de quadros e latência de toque nesse modo ainda não foram medidos no Pi.

### 2.2. Modo Desktop / Wayland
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
- Validação automática de limites (`minimumValue`, `maximumValue`) e normalização de entradas vazias ou incompletas.

### 3.5. Alternância do Modo Kiosk em Tempo de Execução (Runtime Toggle)
- **Botão na Barra Superior (`TouchButton`):** Exibe `⛶ Kiosk` quando em janela normal e `🗗 Janela` quando em tela cheia.
- **Menu de Funções (`FunctionSelectorDialog`):** Cartão dedicado `⛶ Modo Kiosk` acessível em qualquer resolução.
- **Atalhos de Teclado de Conveniência:**
  - `F11`: Alterna entre tela cheia kiosk e modo em janela.
  - `Esc`: Sai do modo fullscreen/kiosk retornando ao enquadramento em janela.

---

## 4. Configuração do Sistema e Entrada Tátil (Raspberry Pi OS)

### 4.1. Calibração e Rotação Touch via `udev` e `libinput`
Para telas touch USB ou I2C que apresentem eixos invertidos ou precisem de rotação 180°:

Crie `/etc/udev/rules.d/99-touchscreen.rules`:
```udev
# Rotação de 180 graus para touchscreen Goodix/Waveshare:
ENV{ID_INPUT_TOUCHSCREEN}=="1", ENV{LIBINPUT_CALIBRATION_MATRIX}="-1 0 1 0 -1 1"
```

Para testar eventos táteis em modo texto sem X11:
```bash
sudo libinput debug-events
```

### 4.2. Configuração Automática de Autostart (Systemd Kiosk)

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

---

## 5. Desempenho

Não há medição de desempenho em Raspberry Pi. A versão anterior desta seção reproduzia uma tabela do `benchmark_renderer` obtida em PC x86-64 (MinGW GCC 13.1, Qt 6.7) e concluía que o Pi teria folga para 60 quadros/s. Essa conclusão não tinha medição no Pi e foi removida. Os resultados do PC estão em [`performance-benchmarks.md`](performance-benchmarks.md), com o ambiente registrado. O benchmark mede a preparação de geometria na CPU, sem tempo de GPU nem cadência de apresentação.
