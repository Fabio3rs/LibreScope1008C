# Exportação de Imagens, Impressão e Relatórios Técnicos (G33)

## 1. Visão Geral e Contexto

No software original do Hantek 1008C (`Scope.exe` v1.0.14), os recursos de exportação eram limitados a salvar capturas brutas ou arquivos de texto delimitados com extensões arbitrárias (`.doc`, `.xls`, `.txt`), que na realidade eram simples arquivos TSV/CSV com cabeçalhos `#CHANNEL:CHx` proprietários. A geração de imagens com qualidade de impressão, relatórios de diagnóstico estruturados em PDF e o suporte à exportação de intervalos temporais específicos não existiam.

A tarefa **G33** implementa um subsistema abrangente e unificado de renderização e emissão de laudos técnicos, relatórios de diagnóstico e exportação de dados analógicos em múltiplos formatos modernos e legados.

## 2. Arquitetura do Subsistema de Relatórios (`ReportGenerator`)

O motor de relatórios está estruturado no módulo `hantek::storage::ReportGenerator` (`include/hantek/storage/report_generator.hpp` e `src/storage/report_generator.cpp`), integrando dados de aquisição, apresentação e ferramentas analíticas:

```
[ OscilloscopeController / Session Telemetry ]
                     │
                     ▼
       WaveformExportData + ReportOptions
                     │
       ┌─────────────┴─────────────┐
       ▼                           ▼
[ Raster Engine ]          [ Document Engine ]
  QImage / QPainter          HTML5 / QPdfWriter / QTextDocument
       │                           │
       ├─► PNG (Print/Dark)        ├─► PDF A4 Técnico
       ├─► JPG / JPEG / BMP        ├─► HTML5 Auto-contido (Base64)
       └───────────────────────────┴─► CSV / TSV / XLS / DOC
```

## 3. Formatos Suportados e Compatibilidade

### Exportar o bloco exibido no replay

Com um manifesto de sessão aberto e a reprodução pausada, escolha **Exportar captura → Bloco exibido (índice de amostra)**. O CSV contém o bloco que está na tela, inclusive quando a interface mostra o bloco anterior a uma lacuna. O índice de cada amostra continua relativo ao início da sessão. O recorte reutiliza o índice carregado pelo replay. As demais opções do menu exportam a captura completa.

### Abrir um CSV nativo do Scope.exe

Em **Abrir captura**, escolha **CSV nativo do Scope.exe** para abrir um arquivo de um canal exportado pelo aplicativo original. O LibreScope exibe as amostras como um traço estático em CH1, com índice de amostra no eixo horizontal. O campo `#CLOCK` informa a configuração em segundos por divisão e o intervalo de amostragem fica desconhecido.

Sem Qt, execute `librescope_acqd --inspect-scope-csv arquivo.csv` para consultar a contagem, os extremos em volts e os metadados em JSON. O leitor aceita os CSVs nativos e os gerados pelo comando de compatibilidade abaixo.

Para reabrir um CSV nativo no Scope.exe 1.0.30 sem descartar as duas últimas amostras, use `librescope_acqd --convert-scope-csv entrada.csv saida.csv`. O comando exige duas ou mais amostras representáveis na escala do arquivo e cria um novo destino. Ele coloca os dois primeiros valores nas linhas que o importador original lê tanto como dados quanto como metadados. O Scope.exe em modo Demo importou as 4.000 amostras do CSV Demo convertido com esse comando.

Para exportar uma região LSREC diretamente para esse importador, use um CSV do Scope com a configuração de exibição desejada como modelo:

```text
librescope_export captura.lsrec -o scope.csv --format scope-csv --scope-template modelo.csv --channels 1 --start 0 --count 2048
```

O modelo fornece `CLOCK`, `PROBE` e `VOLTDIV`. Os dois comandos de escrita exigem uma base de tempo da tabela do Scope.exe. Escolha uma escala vertical apropriada para o sinal. A seleção precisa conter um canal em volts, pelo menos duas amostras finitas, taxa constante e nenhuma lacuna. O exportador escreve as amostras na ordem da captura, com precisão suficiente para reler como double o valor promovido de Float32. A opção `--precision` controla as casas decimais do CSV científico e do TSV. O Scope.exe quantiza os valores importados para palavras assinadas de 16 bits, e o exportador rejeita valores que excederiam essa faixa. O enquadramento do traço na tela depende da escala escolhida. Use o CSV científico quando precisar dos carimbos, das lacunas ou de mais de um canal.

Em modo Demo do Scope.exe 1.0.30, recortes simulados de 2, 3 e 4.097 amostras em 500 µs/div foram conferidos palavra por palavra no buffer de importação. Um recorte de 2.048 amostras de uma captura USB também foi aceito no mesmo importador. Os procedimentos e o alcance das verificações estão no [registro de evidências](../goal/consolidation-evidence.md).

### 3.1. Imagens de Formas de Onda (PNG, JPG, BMP)
- **Tema de Impressão (Print-Friendly):** Fundo branco (`#FFFFFF`), reticulado de alta legibilidade (`#EAECF0`) e traços com contraste calibrado (ex.: amarelo primário escurecido para ocre `#D98200` para perfeita visualização em papel e economia de tinta).
- **Tema Escuro (Dark Mode):** Fundo escuro nativo (`#0D1117`), reproduzindo exatamente a visualização de tela do instrumento.
- **Moldura Instrumental Completa:** Reticulado de 10x8 divisões, eixos centrais destacados, indicadores de base de tempo, taxa de amostragem, parâmetros de disparo e badges coloridos com a escala (V/div) de cada canal ativo.

### 3.2. Relatórios Técnicos em PDF e HTML5
- **Documento PDF A4:** Gerado via `QPdfWriter` a 300 DPI de resolução vetorial com paginação inteligente via `QTextDocument`.
- **Relatório HTML5 Auto-contido:** Permite abertura instantânea em qualquer navegador sem dependências externas, incorporando o gráfico de formas de onda em Base64 inline.
- **Conteúdo Estruturado do Laudo:**
  1. **Cabeçalho Corporativo:** Título, subtítulo, dados da oficina/empresa e técnico responsável.
  2. **Metadados do Ensaio:** Veículo/equipamento sob teste, data e hora, instrumento (Hantek 1008C), base de tempo, taxa e trigger.
  3. **Notas e Diagnóstico:** Campo para registro de falhas encontradas e conclusões técnicas com suporte integral a caracteres acentuados UTF-8.
  4. **Gráfico de Formas de Onda:** Renderizado em alta resolução com legendas.
  5. **Configuração dos Canais:** Tabela com canal, escala (V/div), offset (V), ponta/transdutor utilizado e polaridade.
  6. **Tabela de 20 Medições Físicas:** Tabela completa com Vpp, Vrms, Vmax, Vmin, Vtop, Vbase, Vamp, Vmean, Vcrms, Vmid, Frequência, Período, Rise Time, Fall Time, +Duty, -Duty, +Width, -Width, Overshoot e Preshoot, com formatação automática de unidades físicas ($V$, $mV$, $s$, $ms$, $\mu s$, $Hz$, $kHz$, etc.).

### 3.3. Exportação de Dados Tabulares (CSV, TXT, TSV, XLS, DOC)
- **CSV Científico (RFC 4180):** Coluna temporal absoluta/relativa (`Time_s`) seguida das tensões físicas de cada canal ativo (`CH1_V, CH2_V, ...`).
- **Formatos Legados (`.xls`, `.doc`, `.tsv`, `.txt`):** Conformidade com o formato original do `Scope.exe` v1.0.14, emitindo cabeçalhos de metadados (`#LIBRESCOPE_EXPORT:FORMAT=TABULAR`, `#SAMPLE_RATE=`, `#TIMEBASE_S=`, `#CHANNEL:CH...`) e separação por tabulação, permitindo que planilhas e softwares legados abram os arquivos diretamente.
- **Seleção de Região Temporal:** Parâmetros `start_time_s` e `end_time_s` permitem exportar apenas o trecho de interesse ou entre cursores $T_1$ e $T_2$.

## 4. Resiliência e Casos de Borda

1. **Relatório Vazio (Sem Dados):** Quando não há canais ativos ou amostras disponíveis, a imagem exibe a mensagem centralizada `"Nenhum sinal capturado no intervalo selecionado."` e o laudo emite `"---"` para as medidas, sem qualquer falha ou divisão por zero.
2. **Sinais Longos e Decimação Min-Max:** Sinais com centenas de milhares ou milhões de amostras utilizam decimação Min-Max por coluna de pixel, garantindo que picos rápidos (transientes de ignição, ruídos e pulsos curtos) sejam desenhados fielmente sem sobrecarga de memória.
3. **Caracteres Acentuados UTF-8:** Totalmente suportados em títulos, nomes de operadores e observações técnicas (ex.: `"Relatório de Diagnóstico de Ignição Automotiva"`, `"João da Silva"`, `"Atenuação 20:1"`).
4. **Erros de Escrita e I/O:** Tratamento seguro com `std::expected<void, std::string>`, retornando erros claros caso o disco esteja inacessível ou o caminho seja inválido.

## 5. Integração com a Interface (`OscilloscopeController`)

O controlador expõe os seguintes métodos invocáveis para uso direto pelo QML ou scripts:
- `bool exportImage(const QString& filePath, int width = 1280, int height = 720, bool printFriendly = true)`
- `bool exportPdfReport(const QString& filePath, const QVariantMap& reportOptions = {})`
- `bool exportHtmlReport(const QString& filePath, const QVariantMap& reportOptions = {})`
- `bool exportData(const QString& filePath, const QString& format = "csv", double startTime = 0.0, double endTime = -1.0)`
- `QVariantMap getExportCapabilities() const`

## 6. Evidências de Validação

A suite de testes automatizados `test_report_generator` cobre 9 cenários completos:
1. `test_render_waveform_image`: Verificação de imagem PNG/JPG/BMP em temas claro e escuro.
2. `test_empty_report`: Comportamento suave em relatório sem sinais.
3. `test_long_signals_min_max_decimation`: Decimação Min-Max com 100.000 amostras.
4. `test_multiple_channels_and_reference`: Coexistência de 8 canais e curva de referência REF.
5. `test_accented_utf8_characters`: Preservação de texto acentuado UTF-8 em HTML e PDF.
6. `test_pdf_report_generation`: Geração de arquivo PDF com cabeçalho `%PDF-` válido.
7. `test_data_table_exports`: Exportação em CSV, XLS e recorte de intervalo temporal.
8. `test_io_write_errors`: Resiliência contra caminhos de arquivo inválidos.
9. `test_controller_integration`: Validação fim a fim dos métodos invocáveis do controlador.

Resultado do CTest: **45/45 testes passando (100% de sucesso)**.
