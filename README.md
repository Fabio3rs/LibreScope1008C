# LibreScope 1008C

> **Osciloscópio Automotivo de 8 Canais, Datalogger de Alta Precisão e Gerador de Sinais em C++23 e Qt Quick**

O **LibreScope1008C** é uma implementação nativa, modular e de alto desempenho desenvolvida em C++23 para o hardware **Hantek 1008C** (VID: `0x0783`, PID: `0x5725` / `0x1008`). Substitui o software legado original para Windows (`Scope.exe`) por uma arquitetura moderna e multiplataforma (Linux, Raspberry Pi OS e Windows 10/11) com interface Qt Quick baseada em Scene Graph aceleração por hardware, suporte a toque, persistência segura de dados e análise automotiva avançada.

---

## 1. Destaques e Funcionalidades

### 1.1. Aquisição e Visualização em Tempo Real
- **8 Canais Analógicos Simultâneos:** CH1 a CH8 com calibração individual, escalas de tensão configuráveis, e atenuadores de ponta de prova (1X, 10X, 20X automotivo).
- **Modos de Aquisição Completos:**
  - *Scan / Roll:* Varredura lenta contínua para sinais de baixa frequência e monitoramento de sensores.
  - *Triggered:* Disparo contínuo com detecção de borda (subida/descida), nível e canal configuráveis.
  - *Single-shot:* Disparo único com captura garantida de eventos transitórios raros.
- **Renderização Scene Graph a 60 FPS:** Decimação adaptativa Min/Max com uso de CPU inferior a 0,5 ms por quadro, transferindo a rasterização para a GPU via Vulkan, OpenGL ou Direct3D.

### 1.2. Análise Técnica e Matemática em Unidades Físicas
- **20 Medições Automáticas (Norma IEEE 181):**
  - *Tensão (12 medidas):* Vpp, Vmax, Vmin, Vmean, Vamp, Vtop, Vbase, Vmid, Vrms, Vcrms (RMS de ciclo), Overshoot, Preshoot.
  - *Tempo/Frequência (8 medidas):* Frequência, Período, Tempo de Subida (Rise Time), Tempo de Descida (Fall Time), +Width, -Width, +Duty, -Duty.
- **Espectro FFT (Transformada Rápida de Fourier):** Cooley-Tukey Radix-2 com janelas Retangular, Hanning, Hamming, Blackman e Flat-Top, escalas Linear e dBV, tamanhos de 256 a 4096 pontos.
- **Canal Matemático (MATH):** Operações vetoriais $A+B, A-B, A\times B, A/B$ e multiplicação por escalar, com derivação dimensional de unidades físicas e auto-vetorização SIMD.
- **Modo X-Y (Figuras de Lissajous):** Análise de defasagem angular entre canais com compensação de deskew temporal.
- **Curva de Referência (REF):** Captura e persistência de curvas de referência em formato `.rfc`.
- **Sistema de Cursores:** Cursores Cruzado, Rastreio, Horizontal e Vertical com leitura diferencial instantânea ($\Delta V, \Delta t, 1/\Delta t$).

### 1.3. Diagnóstico e Ensaios Automotivos
- **Presets Especializados:** Mais de 20 procedimentos integrados com carregamento de guias técnicos e formas de onda padrão (arquivos `.amr`).
- **Analisador de Ignição Primária e Secundária:** Medição automática de tempo de queima (*burn time*), tensão de queima (*burn voltage*), pico de disparo (*spark peak*) e oscilações da bobina.
- **Analisador de Injetores de Combustível:** Medição de tempo de injeção e tensão de pico indutivo.

### 1.4. Gerador Digital de Funções e Editor D0..D7
- **8 Trilhas Digitais Independentes (D0..D7):** Padrões de até 1440 pontos para simulação de rotação e fase (CKP 60-2, CKP 36-1, motor de passo, ondas quadradas).
- **Controle de Rotação (RPM):** Cálculo automático de base de tempo para motores a 4 tempos ($720^\circ$) e 2 tempos ($360^\circ$).
- **Reprodução Autônoma no Hardware:** O firmware do Hantek 1008C continua executando o sinal ciclicamente mesmo se o host suspender a comunicação.
- **Compatibilidade:** Importação e exportação de tabelas no formato `.squ`.

### 1.5. Gravações Longas e Resilientes (Datalogging LSREC v2)
- **Formato Binário LSREC v2:** Checksums CRC32 IEEE 802.3 por bloco, gravação particionada e rotação automática de arquivos.
- **Recuperação de Falhas:** Ferramenta `librescope_recovery` para restaurar gravações interrompidas abruptamente por queda de energia ou remoção do cabo.
- **Busca Indexada de Alta Velocidade:** `IndexedCaptureReader` para leitura de fatias e envelopes sem carregar o arquivo inteiro na memória RAM.
- **Exportação Multiformato:** Relatórios em PDF técnico A4 (300 DPI), páginas web HTML5 autocontidas, imagens PNG/JPG e dados tabulares CSV/TXT (RFC 4180).

### 1.6. Interface Moderna para Desktop e Telas Táteis
- **Ergonomia Tátil:** Alvos de toque confortáveis ($\ge 44\,\text{px}$) ideais para oficinas mecânicas e tablets industriais.
- **Temas Adaptativos:** *Automotive Dark* (bancada), *Light* (alta luminosidade sob luz solar) e *High Contrast* (acessibilidade WCAG AAA).
- **Retículos Configuráveis:** Retículo analógico *Crosshairs* com marcas CRT, grade sólida, tracejada e pontilhada com intensidade de 10% a 100%.
- **Idiomas:** Português do Brasil (`pt-BR`), Inglês (`en-US`) e Espanhol (`es-ES`).
- **Atalhos Rápidos:** `Space` (Run/Stop), `S` (Single), `C` (Cursores), `Ctrl+P` (Relatórios), `Ctrl+M` (Análise), `Ctrl+D` (Diagnóstico), `Ctrl+G` (Gerador), `F11` (Modo Kiosk).

---

## 2. Estrutura dos Utilitários

| Executável | Função |
| :--- | :--- |
| **`hantek_quick`** | Interface gráfica principal em Qt Quick Scene Graph |
| **`librescope_acqd`** | Daemon headless de aquisição de alta velocidade e gravação contínua |
| **`hantek_cli`** | Utilitário de linha de comando para ensaios, diagnósticos e testes de bancada |
| **`librescope_doctor`** | Diagnóstico portátil multi-camadas (SO, driver, permissões, hardware USB, protocolo) |
| **`librescope_export`** | Exportador de capturas `.lsrec` para CSV, TXT, PNG e relatórios |
| **`librescope_recovery`** | Ferramenta de recuperação e reconstrução de arquivos `.lsrec` corrompidos |

---

## 3. Compilação e Instalação

### 3.1. Requisitos
- Compilador C++23: GCC $\ge 13$ ou Clang $\ge 17$
- CMake $\ge 3.22$ e Ninja
- Qt 6 ($\ge 6.5$) com módulos `Quick`, `Gui`, `Core`
- libusb-1.0 ($\ge 1.0.24$)

### 3.2. Compilação no Windows (MinGW64)
```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build
```

### 3.3. Compilação no Linux / Raspberry Pi
```bash
sudo apt-get update && sudo apt-get install -y \
    build-essential cmake ninja-build g++-14 \
    libusb-1.0-0-dev qt6-base-dev qt6-declarative-dev \
    qml6-module-qtquick qml6-module-qtquick-controls \
    qml6-module-qtquick-dialogs qml6-module-qt-labs-folderlistmodel

cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build
```

---

## 4. Configuração de Acesso USB e Diagnóstico

### 4.1. Diagnóstico Rápido com o Doctor
Para validar se o seu sistema operacional, driver e dispositivo estão prontos para conexão:
```bash
./build/librescope_doctor
```

### 4.2. Linux e Raspberry Pi (Regras udev)
Instale a regra de permissões para permitir acesso sem necessidade de `sudo`:
```bash
sudo bash udev/install_udev.sh
```

### 4.3. Windows (Driver WinUSB)
Instale o driver estável WinUSB executando o script PowerShell como Administrador:
```powershell
powershell -ExecutionPolicy Bypass -File installer\windows\install_driver_win.ps1
```

---

## 5. Validação e Testes Automatizados

O projeto conta com suíte integral de testes automatizados via CTest cobrindo 100% dos fluxos funcionais:
```bash
ctest --test-dir build --parallel 4 --output-on-failure
```
Cada teste usa diretório temporário e endpoint IPC próprios, então a suíte roda em paralelo e em ordem aleatória (`--schedule-random`). `LIBRESCOPE_TEST_KEEP_ARTIFACTS=1` preserva os diretórios dos testes (o caminho é impresso) para investigar falhas. Os benchmarks só validam correção; para medir tempos sem contenção use `ctest -L benchmark --parallel 1`.

---

## 6. Licença e Direitos Autorais

Distribuído sob a licença **MIT**. Consulte o arquivo [`LICENSE`](LICENSE) e o [inventário de licenças de terceiros](docs/licenses/license-inventory.md) para detalhes de conformidade.
