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

## 5. Métricas de Desempenho e Benchmarks Aferidos

Resultados reais de processamento de nós de renderização obtidos pelo binário `benchmark_renderer` (C++23, decimação adaptativa Min/Max do Scene Graph vs. polyline do QPainter):

| Canais Ativos | Amostras / Canal | QPainter Médio | QPainter P95 | QSG Scene Graph Médio | QSG P95 | Vértices GPU | Ganho CPU |
|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| 1 | 10.000 | 0,006 ms | 0,008 ms | **0,007 ms** | 0,007 ms | 3.840 | 0,96× |
| 1 | 100.000 | 0,077 ms | 0,098 ms | **0,069 ms** | 0,091 ms | 3.840 | 1,10× |
| 1 | 1.000.000 | 0,722 ms | 0,835 ms | **0,454 ms** | 0,467 ms | 3.840 | 1,58× |
| 4 | 10.000 | 0,026 ms | 0,033 ms | **0,028 ms** | 0,035 ms | 15.360 | 0,91× |
| 4 | 100.000 | 0,265 ms | 0,273 ms | **0,237 ms** | 0,401 ms | 15.360 | 1,11× |
| 4 | 1.000.000 | 2,808 ms | 3,356 ms | **1,853 ms** | 2,080 ms | 15.360 | 1,51× |
| 8 | 10.000 | 0,053 ms | 0,058 ms | **0,058 ms** | 0,065 ms | 30.720 | 0,91× |
| 8 | 100.000 | 0,542 ms | 0,653 ms | **0,462 ms** | 0,500 ms | 30.720 | 1,17× |
| 8 | 1.000.000 | 5,436 ms | 6,429 ms | **3,653 ms** | 3,823 ms | 30.720 | **1,48×** |

> [!NOTE]
> Para 8 canais simultâneos com 1.000.000 de amostras cada (8 milhões de pontos), a preparação geométrica do Scene Graph consome apenas **3,65 ms** por frame, operando com folga dentro do orçamento de 16,6 ms necessário para 60 FPS estáveis na GPU do Raspberry Pi.

