# Matriz de Paridade Funcional — LibreScope1008C vs Hantek 1008C

Este documento é a referência canônica do estado de paridade funcional entre o software original Hantek 1008C (v1.0.14) e o LibreScope1008C em C++23 e Qt Quick.

## Critérios e Vocabulário de Estados

| Dimensão | Estados Permitidos |
|---|---|
| **Comportamento original** | `Observado`, `Documentado`, `Divergente entre versões`, `A investigar` |
| **Implementação** | `Ausente`, `Parcial`, `Integrada` |
| **Verificação por software** | `Pendente`, `Passou`, `Falhou` |
| **Validação física** | `Não aplicável`, `Pendente`, `Passou`, `Falhou` |
| **Entrega** | `Pendente`, `Em execução`, `Em revisão`, `Bloqueada`, `Concluída` |

---

## 1. Aquisição, Canais e Hardware (M2 / G09–G13)

| ID | Funcionalidade / Comportamento | Caminho no Original | Comportamento Original | Implementação | Verificação Software | Validação Física | Entrega | Tarefa |
|---|---|---|---|---|---|---|---|---|
| **PAR-ACQ-01** | Amostragem 8 canais CH1..CH8 analógicos | Painel Vertical / Ch1-Ch8 | Observado | Integrada | Passou | Passou | Concluída | G09 |
| **PAR-ACQ-02** | Faixas de sensibilidade vertical (400mV, 2.5V, 20V) | Menu Vertical / Volts/Div | Observado | Integrada | Passou | Passou | Concluída | G09/G13 |
| **PAR-ACQ-03** | Fatores de atenuação de ponta (1X, 10X, 20:1, 100X, 1000X) | Probe dialog | Observado | Integrada | Passou | Pendente | Em revisão | G13 |
| **PAR-ACQ-04** | Pinças de corrente (CC-65, CC-650 com mV/A e zero) | Probe / Current Clamp | Documentado | Parcial | Passou | Pendente | Em execução | G13 |
| **PAR-ACQ-05** | Modo de aquisição Triggered (Normal) | Acquire / Normal | Observado | Integrada | Passou | Passou | Concluída | G09/G12 |
| **PAR-ACQ-06** | Modo de aquisição Scan (bases lentas >= 100ms/div) | Horizontal / Scan | Observado | Integrada | Passou | Passou | Concluída | G09/G12 |
| **PAR-ACQ-07** | Modo de aquisição Roll (fluxo contínuo contínuo) | Horizontal / Roll | Observado | Integrada | Passou | Passou | Concluída | G09/G12 |
| **PAR-ACQ-08** | Captura Single (disparo único com rearme) | Trigger / Single | Observado | Parcial | Pendente | Pendente | Em execução | G12 |
| **PAR-ACQ-09** | Trigger borda subida/descida (Rising/Falling) | Trigger / Slope | Observado | Integrada | Passou | Passou | Concluída | G09/G12 |
| **PAR-ACQ-10** | Nível de trigger ajustável (DAC 0xAB) | Trigger / Level | Observado | Integrada | Passou | Passou | Concluída | G09/G12 |
| **PAR-ACQ-11** | Modos de trigger (Auto, Normal, Single) | Trigger / Sweep | Observado | Parcial | Passou | Pendente | Em execução | G12 |
| **PAR-ACQ-12** | Calibração de Zero e Ganho (leitura de fábrica) | Utility / Calibration | Observado | Parcial | Passou | Pendente | Em execução | G07/G13 |
| **PAR-ACQ-13** | Inversão de canal (Invert ON/OFF) | Vertical / Invert | Observado | Integrada | Passou | Passou | Concluída | G09/G13 |
| **PAR-ACQ-14** | Acoplamento DC e GND (hardware 1008C é DC-only) | Vertical / Coupling | Observado | Integrada | Passou | Não aplicável | Concluída | G09 |
| **PAR-ACQ-15** | Autoescala (Autoset) | Acquire / Autoset | Observado | Ausente | Pendente | Pendente | Pendente | G12.1 |
| **PAR-ACQ-16** | Interpolação de exibição (Linear, Sin(x)/x, Degrau) | Acquire / Interpolation | Observado | Parcial | Passou | Não aplicável | Em execução | G11 |
| **PAR-ACQ-17** | Prévia fiel da janela completa (sem corte de 512 pt) | Engine gráfico / Preview | Divergente entre versões | Parcial | Pendente | Pendente | Em execução | G11 |

---

## 2. Medições Automáticas e Paramétricas (M4 / G20)

| ID | Medição Original (MeasDll.dll) | Tipo | Comportamento Original | Implementação | Verificação Software | Validação Física | Entrega | Tarefa |
|---|---|---|---|---|---|---|---|---|
| **PAR-DSP-01** | Vpp (Tensão pico a pico) | Tensão | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-02** | Vmax (Tensão máxima absoluta) | Tensão | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-03** | Vmin (Tensão mínima absoluta) | Tensão | Observado | Parcial (revisão rampa) | Passou | Pendente | Em execução | G10/G20 |
| **PAR-DSP-04** | Vmean (Tensão média aritmética total) | Tensão | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-05** | Vrms (True RMS em toda a janela) | Tensão | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-06** | Vcrms (RMS de ciclo / Cycle Mean) | Tensão | Observado | Parcial | Pendente | Pendente | Em execução | G20 |
| **PAR-DSP-07** | Vtop (Nível superior / teto do pulso) | Tensão | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-08** | Vbase (Nível inferior / base do pulso) | Tensão | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-09** | Vmid (Nível intermediário 50%) | Tensão | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-10** | Vamp (Amplitude = Vtop - Vbase) | Tensão | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-11** | Positive Overshoot (% de sobressinal positivo) | Tensão | Observado | Parcial | Pendente | Pendente | Em execução | G20 |
| **PAR-DSP-12** | Negative Overshoot (% de sobressinal negativo) | Tensão | Observado | Parcial | Pendente | Pendente | Em execução | G20 |
| **PAR-DSP-13** | Frequência (Hz) | Temporal | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-14** | Período (s) | Temporal | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-15** | Tempo de Subida (Rise Time 10% a 90%) | Temporal | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-16** | Tempo de Descida (Fall Time 90% a 10%) | Temporal | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-17** | +Duty Cycle (Razão cíclica positiva %) | Temporal | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-18** | -Duty Cycle (Razão cíclica negativa %) | Temporal | Observado | Parcial | Pendente | Pendente | Em execução | G20 |
| **PAR-DSP-19** | +Pulse Width (Largura de pulso positiva s) | Temporal | Observado | Integrada | Passou | Passou | Concluída | G20 |
| **PAR-DSP-20** | -Pulse Width (Largura de pulso negativa s) | Temporal | Observado | Integrada | Passou | Passou | Concluída | G20 |

---

## 3. FFT, Matemática, X-Y e Cursores (M4 / G21–G25)

| ID | Funcionalidade | Detalhes no Original | Comportamento Original | Implementação | Verificação Software | Validação Física | Entrega | Tarefa |
|---|---|---|---|---|---|---|---|---|
| **PAR-TOOL-01** | FFT - Transformada Rápida de Fourier | HTFFTDll.dll Radix-2 Cooley-Tukey | Observado | Integrada | Passou | Passou | Concluída | G21 |
| **PAR-TOOL-02** | Janelas FFT (Retangular, Hanning, Hamming, Blackman) | Menu FFT / Window | Observado | Integrada | Passou | Não aplicável | Concluída | G21 |
| **PAR-TOOL-03** | Escala FFT (Linear Vrms e Logarítmica dBV) | Menu FFT / Scale | Observado | Integrada | Passou | Não aplicável | Concluída | G21 |
| **PAR-TOOL-04** | Exibição de FFT na interface gráfica Qt Quick | View / FFT docking/panel | Observado | Parcial | Pendente | Não aplicável | Em execução | G21/G34 |
| **PAR-TOOL-05** | Operações Matemáticas: A + B, A - B | Menu MATH | Observado | Integrada | Passou | Não aplicável | Concluída | G22 |
| **PAR-TOOL-06** | Operações Matemáticas: A * B, A / B | Menu MATH | Observado | Parcial | Passou | Não aplicável | Em execução | G22 |
| **PAR-TOOL-07** | Modo X-Y com preservação de fase | Display / Format X-Y | Observado | Parcial | Passou | Pendente | Em execução | G23 |
| **PAR-TOOL-08** | Cursores Manuais: Cruzado, Horizontal, Vertical | Cursor / Type | Observado | Integrada | Passou | Não aplicável | Concluída | G24 |
| **PAR-TOOL-09** | Cursor de Rastreio (Trace / Track) | Cursor / Trace | Observado | Parcial | Pendente | Não aplicável | Em execução | G24 |
| **PAR-TOOL-10** | Captura e Sobreposição de REF nativa | Setup / REF | Observado | Integrada | Passou | Não aplicável | Concluída | G25 |
| **PAR-TOOL-11** | Intercâmbio de arquivos RFC de referência | File / Load REF | Observado | Parcial | Pendente | Não aplicável | Em execução | G06/G25 |

---

## 4. Datalogging e Formatos de Arquivos (M3 / G14–G19)

| ID | Funcionalidade | Detalhes no Original | Comportamento Original | Implementação | Verificação Software | Validação Física | Entrega | Tarefa |
|---|---|---|---|---|---|---|---|---|
| **PAR-REC-01** | Gravação Contínua Headless (LSREC) | Formato nativo LibreScope | Evolução identificada | Integrada | Passou | Passou | Concluída | G14/G15 |
| **PAR-REC-02** | Integridade LSREC v2 e Marcador Final | Encerramento com CRC32 e trailer | Evolução identificada | Parcial | Pendente | Pendente | Em execução | G14 |
| **PAR-REC-03** | Rotação de arquivos por tempo/tamanho | Segmentação e manifesto de sessão | Evolução identificada | Ausente | Pendente | Pendente | Pendente | G16 |
| **PAR-REC-04** | Replay eficiente por janela com índice | Leitura de sessões > RAM | Evolução identificada | Parcial | Passou | Não aplicável | Em execução | G18 |
| **PAR-REC-05** | Exportação de dados para CSV e TXT | File / Save Data As CSV | Observado | Integrada | Passou | Não aplicável | Concluída | G19 |
| **PAR-REC-06** | Leitura/Escrita de Arquivos AMR (`HTK-DSO-AM`) | Auto/wfm/ (86 arquivos float32) | Observado | Integrada | Passou | Não aplicável | Concluída | G06 |
| **PAR-REC-07** | Leitura de Arquivo AMR Compacto (`HTK-NEW-AM`) | Formato raw int16 | Observado | Integrada | Passou | Não aplicável | Concluída | G06 |
| **PAR-REC-08** | Leitura/Escrita de Configurações (`Default.set`) | File / Load Setup, Save Setup | Observado | Parcial | Pendente | Não aplicável | Em execução | G06/G32 |
| **PAR-REC-09** | Exportação de relatórios em imagem (PNG) e impressão | File / Save Image, Print | Observado | Integrada | Passou | Não aplicável | Concluída | G33 |

---

## 5. Aplicações Automotivas (M5 / G26–G28)

| ID | Domínio Automotivo | Procedimentos Originais | Comportamento Original | Implementação | Verificação Software | Validação Física | Entrega | Tarefa |
|---|---|---|---|---|---|---|---|---|
| **PAR-AUTO-01** | Ignição Primária e Secundária | 16 procedimentos no menu | Observado | Integrada | Passou | Pendente | Em revisão | G26/G28 |
| **PAR-AUTO-02** | Sensores de Injeção e Motor | 23 procedimentos no menu | Observado | Integrada | Passou | Pendente | Em revisão | G26/G27 |
| **PAR-AUTO-03** | Atuadores (Injetores, IAC, Canister, etc.) | 25 procedimentos no menu | Observado | Integrada | Passou | Pendente | Em revisão | G26/G27 |
| **PAR-AUTO-04** | Redes Veiculares (CAN-Bus, LIN, FlexRay, K-Line) | 6 procedimentos no menu | Observado | Integrada | Passou | Pendente | Em revisão | G26/G27 |
| **PAR-AUTO-05** | Carga e Partida (Ripple, queda de tensão) | 8 procedimentos no menu | Observado | Integrada | Passou | Pendente | Em revisão | G26/G27 |
| **PAR-AUTO-06** | Presets configuram hardware/simulador real | 15 presets auditados inicialmente | Divergente entre versões | Parcial | Passou | Pendente | Em execução | G26 |
| **PAR-AUTO-07** | Análise automatizada de Ignição Secundária | Tensão pico, queima, tempo de queima | Observado | Integrada (sem V/div) | Passou | Pendente | Em revisão | G10/G28 |
| **PAR-AUTO-08** | Catálogo completo de ajuda e procedimentos | DSOHelp-English.chm e ilustrações | Observado | Parcial | Pendente | Não aplicável | Em execução | G27 |

---

## 6. Gerador Digital Programável (M6 / G29–G31)

| ID | Funcionalidade | Detalhes de Protocolo / Original | Comportamento Original | Implementação | Verificação Software | Validação Física | Entrega | Tarefa |
|---|---|---|---|---|---|---|---|---|
| **PAR-GEN-01** | Editor de padrão digital de 8 saídas D0..D7 | Menu Generator / Editor | Observado | Integrada | Passou | Não aplicável | Concluída | G29 |
| **PAR-GEN-02** | Formato de arquivo SQU (2926 bytes, 1440 pts) | File / Load Waveform, Save Waveform | Observado | Integrada | Passou | Não aplicável | Concluída | G06/G29 |
| **PAR-GEN-03** | Configuração de temporização B9 (velocidade em µs) | `dsoSetGeneratorTimeUS` | Observado | Integrada | Passou | Passou | Concluída | G08/G30 |
| **PAR-GEN-04** | Habilitação de saída B7 e BB | `dsoSetGeneratorOutput` | Observado | Integrada | Passou | Passou | Concluída | G08/G30 |
| **PAR-GEN-05** | Upload de padrão na memória do dispositivo (BF / B8) | `dsoHTMiniFlash` em blocos de 62 bytes | Observado | Integrada | Passou | Passou | Concluída | G08/G30 |
| **PAR-GEN-06** | Acionamento e monitoramento pelo daemon de serviço | Operação via IPC `librescope_acqd` | Evolução identificada | Parcial | Pendente | Pendente | Em execução | G30 |
| **PAR-GEN-07** | Validação física de saída elétrica contínua | Medição em pinos D0..D7 de 0 a 250 kHz | Observado | Pendente | Pendente | Pendente | Bloqueada (Bancada) | G31 |

---

## 7. Interface de Usuário, Toque e Acessibilidade (M7 / G32–G35)

| ID | Funcionalidade | Requisitos Desktop e Toque | Comportamento Original | Implementação | Verificação Software | Validação Física | Entrega | Tarefa |
|---|---|---|---|---|---|---|---|---|
| **PAR-UI-01** | Interface responsiva Qt Quick (800x480, 1024x600, desktop) | Suporte a telas pequenas e kiosks | Evolução identificada | Integrada | Passou | Passou | Concluída | G34 |
| **PAR-UI-02** | Controles otimizados para toque (alvos >= 44px) | Botões, sliders e seletores com toque | Evolução identificada | Integrada | Passou | Passou | Concluída | G34 |
| **PAR-UI-03** | Gestos de pinça e pan no gráfico | Zoom e deslocamento multitoque | Evolução identificada | Integrada | Passou | Passou | Concluída | G34 |
| **PAR-UI-04** | Salvar e restaurar sessões e preferências (JSON) | Persistência de layout e parâmetros | Observado | Parcial | Pendente | Não aplicável | Em execução | G32 |
| **PAR-UI-05** | Internacionalização completa (pt_BR e en_US) | Troca dinâmica de idioma | Observado | Parcial | Pendente | Não aplicável | Em execução | G35 |
| **PAR-UI-06** | Modos de contraste e cores personalizadas de canal | Acessibilidade visual | Observado | Parcial | Pendente | Não aplicável | Em execução | G35 |

---

## 8. Desempenho, Portabilidade e Distribuição (M8 / G36–G39)

| ID | Requisito de Plataforma / Performance | Critério Numérico | Comportamento Original | Implementação | Verificação Software | Validação Física | Entrega | Tarefa |
|---|---|---|---|---|---|---|---|---|
| **PAR-SYS-01** | Suporte a Windows x64 nativo (WinUSB) | Operação estável sem driver proprietário | Observado | Integrada | Passou | Passou | Concluída | G38 |
| **PAR-SYS-02** | Suporte a Linux x64 e Raspberry Pi (udev + libusb) | Operação headless e gráfica | Evolução identificada | Integrada | Passou | Pendente (Pi) | Em revisão | G38 |
| **PAR-SYS-03** | Taxa de atualização gráfica >= 30 FPS (hardware limitado) | Medição estável do Scene Graph | Evolução identificada | Integrada | Passou | Passou | Concluída | G36/G37 |
| **PAR-SYS-04** | Tempo de resposta de interação P95 < 100 ms | Responsividade em zoom/pan | Evolução identificada | Integrada | Passou | Passou | Concluída | G36/G37 |
| **PAR-SYS-05** | Gravação contínua sem vazamento de memória (RSS plano) | Consumo estável em teste longo | Evolução identificada | Parcial | Passou | Pendente | Em execução | G16/G36 |
| **PAR-SYS-06** | Pacote e instalador autônomo por plataforma | CPack / executável independente | Documentado | Parcial | Pendente | Pendente | Em execução | G39 |
