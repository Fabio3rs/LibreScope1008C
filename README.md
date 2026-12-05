# LibreScope1008C

[![CI](https://github.com/Fabio3rs/LibreScope1008C/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/Fabio3rs/LibreScope1008C/actions/workflows/ci.yml)

Osciloscópio automotivo e gravador de dados open-source em C++23 para o **Hantek 1008C** de oito canais. O serviço headless pode gravar continuamente em um Raspberry Pi. A interface opcional Qt Quick permite observar, analisar e reproduzir as capturas.

> [!WARNING]
> Este é um projeto pessoal e, até o momento, foi pouco testado em condições reais de uso.

![LibreScope em tema escuro com oito canais simulados e medições](docs/screenshots/LibreScope-Live.png)

## Funcionalidades

- Aquisição física em Triggered, Roll, Scan e Single, com máscara de canais e configuração de faixa, ponta e trigger.
- Gravação Float32 em volts ou Raw16 com as contagens do ADC, rotação por tempo ou tamanho, auditoria por CRC32 e recuperação de arquivos interrompidos.
- Preview pelo serviço local, aquisição com ou sem gravação, navegação em sessões indexadas e exportação de trechos.
- Medições, FFT, MATH, X–Y, cursores, referências e presets automotivos.
- Calibração USB manual de zero e amplitude, com perfis locais afins ou multiponto.

## Plataformas

| Plataforma | Estado |
|---|---|
| Raspberry Pi 4 ARM64 | Alvo principal. Validação física no Raspberry Pi OS Bookworm com Clang 22.1.8, Qt 6.4.2, Hantek e tela de 1024×600. Em uma sessão Roll de oito canais por 1 h, o manifesto foi auditado com zero lacunas. A rodada confirmou a interface na tela física. O toque foi exercitado com eventos sintetizados. [Rodada 2](docs/goal/raspberry-pi4-production-validation-round2.md) |
| Raspberry Pi 3B+ | Alvo secundário. Builds ARM32 com GCC 13.3 e testes em QEMU. Ensaio na placa com o Hantek pendente. [Compatibilidade](docs/architecture/raspberry-pi-compatibility.md) |
| Linux x86-64 | O CI usa Ubuntu 24.04, GCC 14 e Qt 6.4.2. Há também ensaios em WSL2, incluindo USB/IP. [Workflow](.github/workflows/ci.yml) |
| Windows x64 | O CI usa MinGW GCC 13.1 e Qt 6.7. A aquisição física usa WinUSB. [Instalação e USB](docs/setup/portable-installation-and-usb-guide.md) |

## Instalação e primeira captura

Use CMake ≥ 3.20, Ninja, libusb-1.0 e um compilador C++23 compatível. No Linux, instale as dependências e selecione um compilador disponível na sua distribuição. O exemplo usa o preset headless.

```sh
sudo apt install build-essential cmake ninja-build pkg-config libusb-1.0-0-dev git
git clone --recurse-submodules https://github.com/Fabio3rs/LibreScope1008C.git
cd LibreScope1008C
cmake --preset headless-release
cmake --build --preset headless-release
ctest --preset headless-release

mkdir -p "$HOME/gravacoes"
./build/headless-release/librescope_acqd --device sim --channels 2 --duration 3 \
    --rotate-seconds 1 --output "$HOME/gravacoes/teste.lsrec" --verify
```

A captura simulada gera segmentos e o manifesto `teste.lsrec.manifest.json`. Para compilar a GUI, instale Qt 6 com Qt Quick, Qml e Quick Controls, execute `cmake --preset qt-release` e `cmake --build --preset qt-release`, e abra `build/qt-release/hantek_quick`. Consulte o guia para a lista de pacotes, instalação no Pi, permissões udev e SDK WinUSB. [Guia de instalação](docs/setup/portable-installation-and-usb-guide.md)

As suítes usam Google Test e CTest. A distribuição padrão é a incluída em `vendor/googletest`. Para usar Google Test instalado, configure `-DLIBRESCOPE_USE_SYSTEM_GTEST=ON`. No Linux sem tela, use `xvfb-run -a ctest --test-dir build/qt-release --output-on-failure`.

## Gravação headless

Configure o acesso USB e confira o aparelho com `librescope_doctor`. Com o Hantek livre, este comando inicia uma sessão Roll Raw16 de oito canais e sincroniza segmentos de cinco minutos.

```sh
./build/headless-release/librescope_acqd --device usb --mode roll --channel-mask 255 \
    --storage raw --duration 0 --rotate-seconds 300 --sync-on-close \
    --output "$HOME/gravacoes/sessao.lsrec"
```

Encerre com **Ctrl+C** ou `SIGTERM` para drenar a fila e publicar o manifesto final. A fila padrão tem 4.096 slots e um teto de RAM calculado para a sessão. Com `--sync-on-close`, a sincronização dos segmentos rotacionados ocorre em segundo plano. O manifesto só recebe `final: true` após a conclusão das sincronizações exigidas. A fila e os segmentos ainda pendentes podem conter dados em caso de queda de energia. [Fila e memória](docs/architecture/queue-and-memory-budget.md) · [Durabilidade](docs/architecture/capture-durability-and-recovery.md)

Os leitores aceitam **LSREC01–06**. A gravação atual usa v3 como base, v4 para transformação afim em Raw16, v5 para identidade de rotação e v6 quando há uma curva multiponto Raw16. Float32 armazena os valores físicos já convertidos. Raw16 preserva os códigos e os metadados de faixa e transformação disponíveis para reconversão. Use `librescope_recovery --audit`, `librescope_acqd --verify-file` ou `librescope_export` para conferir e exportar a gravação. [Formato LSREC](docs/architecture/recording-format.md) · [Exportação](docs/architecture/streaming-export.md)

## Interface, análise e replay

No Qt Quick, use **Simulador** para experimentar a interface. Para aquisição física, selecione **Serviço local** e conecte-se a uma instância do daemon. Inicie o serviço pelo botão da interface quando disponível ou rode `librescope_acqd --serve librescope "$HOME/gravacoes"`. O painel de aquisição permite iniciar o preview sem gravar ou selecionar uma pasta de destino para a sessão. O daemon mantém uma gravação ativa se a GUI desconectar. [Serviço local](docs/architecture/local-service.md)

![Análise de canais simulados com formas de onda, MATH e cursores](docs/screenshots/LibreScope-Analysis.png)

Abra um LSREC ou manifesto para navegar pela captura e exportar intervalos. Os controles da interface também permitem recuperar segmentos e reconstruir manifestos, preservando os originais. A interface oferece leitura de AMR, CSV e sessões DRC/DFR do Scope.exe. [Interface](docs/architecture/consolidated-instrument-ui.md) · [Replay indexado](docs/architecture/indexed-capture-replay.md)

![Replay de uma gravação do simulador na interface de 1024 por 600 pixels](docs/screenshots/LibreScope-Replay-1024x600.png)

As imagens mostram a interface atual, com dados do simulador e uma gravação sintética em replay.

## Calibração

Em **Funções → Calibração USB**, com o Hantek ocioso e os sinais desconectados, solicite **Ajustar zero**. Para amplitude, conecte uma fonte DC aferida e informe a tensão medida no BNC. Um ponto positivo e um negativo habilitam a curva multiponto para a faixa e o canal escolhidos. A CLI oferece `--calibrate-zero`, `--calibrate-amplitude` e `--calibrate-point`.

O serviço usa valores nominais ou aplica o perfil selecionado, que pode ter ganho afim e curvas por trechos. Os perfis ficam no host. As tabelas de fábrica podem ser lidas para inspeção e a aplicação direta dessas tabelas permanece em investigação. A calibração de amplitude ainda requer validação metrológica independente. [Procedimento e evidência de calibração](docs/architecture/hantek-calibration-implementation-plan.md)

## Desempenho e compressão

No ensaio físico anterior no Pi 4, a captura Roll de oito canais por uma hora entregou **88,82 Sa/s por canal**, com 117.015 blocos válidos. Essa é a vazão entregue ao host na configuração ensaiada. Em Triggered, a taxa nominal descreve os pontos dentro da janela. [Resultados físicos no Pi 4](docs/goal/raspberry-pi4-production-validation-round2.md)

No benchmark sintético de oito canais Raw16 com sincronização no fechamento, em WSL2 com GCC 14, a mediana de CPU caiu de **1,49 s para 1,38 s** em cinco pares de execuções. Os protótipos de compressão lossless são opcionais e a gravação normal usa LSREC. Para experimentar, habilite `LIBRESCOPE_BUILD_BENCHMARKS` e instale Zstd e LZ4. [Estudo de desempenho](docs/benchmarks/performance-optimization-study.md) · [Compressão e política em tempo real](docs/benchmarks/lsrec-compression-realtime-policy.md)

## Limitações e documentação

- A saída elétrica do gerador digital D0–D7 precisa de medição em bancada. Upload, leitura de volta e comandos foram verificados no protocolo.
- Os recursos automotivos foram exercitados com sinais de teste. A validação com sensores e veículo permanece pendente.
- O roteiro do Pi 4 registra os ensaios pendentes de toque real, reconexão por retirada de cabo e operação física de oito horas.

[Matriz de funcionalidades](docs/parity/feature-matrix.md) · [Guia de toque e kiosk](docs/architecture/raspberry-pi-touch-kiosk.md) · [Protocolo e formatos legados](docs/reverse-engineering/) · [Inventário de licenças](docs/licenses/license-inventory.md)

## TODO

- [ ] Migrar as traduções da interface Qt Quick para o Qt Linguist. Marcar textos com `qsTr()` no QML e `tr()` no C++, atualizar os catálogos `.ts` com `lupdate` e gerar os arquivos `.qm` com `lrelease` no build CMake da GUI.
- [ ] Carregar os catálogos com `QTranslator` e testar a troca de idioma, os textos sem tradução e a formatação numérica na interface. Preservar as unidades e os formatos de exportação.
- [ ] Traduzir o README e a documentação do projeto para inglês, começando pelo guia de instalação e uso.

## Licença

Código do projeto sob a [licença MIT](LICENSE). Projeto independente, sem vínculo com a Hantek.
