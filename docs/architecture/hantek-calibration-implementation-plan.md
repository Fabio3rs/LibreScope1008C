# Plano de implementação da calibração do Hantek 1008C

Alvo de produção: Linux com libusb. Referência: Scope.exe 1.0.30, PE32 x86. Os endereços deste documento são VAs das imagens originais. A análise foi feita no projeto `hantek1008C` pelo GhidrAssistMCP. O plano cobre USB, zero, amplitude, compensação térmica e persistência.

## Evidência e limites

| Evidência | O que confirma |
|---|---|
| Scope.exe SHA-256 `aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9` | Inicialização, controle térmico, menu, laço de captura, cálculo dos pontos, faixas e despacho de gravação |
| HTNTLVDll.dll SHA-256 `c4e15d775b9b8286473fa63cf0650321066825f3b4d1c18c28dda89809ac9117` | Conversão de índice vertical em faixa física, protocolos de terra, temperatura e gravação |
| MeasDll.dll SHA-256 `b082bf76496ceb78aaef167399d5c3d532857f7474e6986edf72fc9f0eef1365` | `CalAverage` em `0x10001040` soma Int16 com sinal em acumulador de 64 bits e divide pela quantidade |
| `nova_saida.pcapng` SHA-256 `0774a28a3f24d1705a3d7d73275c2efa1ac863e5f7cebd952965426dc95d880b` | Autocalibração de partida em hardware, com três janelas de oito canais e nenhum comando de gravação de calibração nos frames 37–1744 |
| Recurso MENU 128, diálogos 230 e 215, `language/Lan_English.lug` | Identidade do comando, opções de calibração e valores DC exibidos em cada etapa |

A rotina de partida foi cruzada com o tráfego USB. O assistente, o acionamento térmico e a gravação foram reconstruídos a partir do código e dos recursos. A instância em Demo não forneceu confirmação visual do assistente. O ensaio físico desses caminhos continua pendente. [Evidências e análise da conversão](../reverse-engineering/uncertainties.md#origem-do-zero-no-caminho-de-inicialização).

### Saída quadrada CAL

A ajuda distribuída em `Hantek1008C/DSOHelp-English.chm` documenta a saída **CAL** como compensador de ponta. `FunctionalCheck.htm` indica aproximadamente 1 kHz e 2 Vpp para o teste funcional. `ProbeCompensation.htm` orienta conectar a ponta a CAL, usar AUTOSET para visualizar a forma de onda e ajustar manualmente o trimmer. `Calibration.htm` orienta desconectar as pontas antes da autocalibração do caminho de sinal. Esses usos são coerentes com o binário. O autozero mede GND e o assistente de amplitude pede referências DC. A captura de CH1 e CH8 com CAL verificou frequência, duty cycle e repetibilidade relativa do sinal, sem uma referência independente de amplitude ou de relógio.

O comando separado **ETS Calibration** (`0x805D`) abre o diálogo `CDlgETSCal` em `0x0040D6A0`. O despachante `0x0043B2A0` encaminha o evento `0x0A` para as rotinas `0x0043AE10` e `0x00438630`, que selecionam o TDC por meio de `HTETSDll.dll:dsoHTSetTDCSel` e disparam capturas. Esse caminho diz respeito à amostragem em tempo equivalente. A ajuda `Acquire.htm` indica que o 1008 não oferece ETS. A inspeção estática desse caminho não mostrou dependência da saída CAL.

## 1. Autozero de partida

1. `0x00439F90` inicializa o aparelho, prepara o watchdog e carrega as tabelas via `0x00439610`. `0x00434D60` chama a rotina de zero em `0x00435020`.
2. O original envia `F5` para aterrar as entradas internamente, seleciona oito canais (`A0 08`), abre os oito (`AA`), configura `A3 11` e programa o trigger. No PCAP a posição enviada foi `AC 01 F4 00 09 C5 00 09 C5`.
3. Para cada código físico 1, 2 e 3, envia `A2` com o mesmo código nos oito canais, arma com `A4 01`, habilita pelo `C0` e força pelo `C2`. Consulta `A5` até estado 2 e drena `C6/A6` nos bancos 2 e 3. O EXE chama `Sleep(5)` antes do `C0` e do `C2` nesse caminho. O PCAP deve servir de referência para o tempo real e os ACKs.
4. A DLL entrega 500 amostras por canal a partir das 4.000 palavras de cada janela. O host calcula a média inteira truncada de cada canal e escreve os 24 resultados em RAM. Com `ch` de 0 a 7 e `faixa` de 1 a 3, o índice de palavra é `faixa * 8 + ch` na tabela baseada em `CHard+0x118AA`.
5. `F6` restaura o sinal das entradas. O host atualiza a referência térmica, lê os pontos de amplitude e restaura canais, faixas, taxa, posição e configuração de disparo. O laço original limita a espera a 1.001 consultas. No ramo de timeout observado em assembly, ele envia `F6` e retorna 0; o wrapper relê os coeficientes de fábrica.

No PCAP, `F5` aparece no frame 61, as janelas terminam nos frames 652, 1188 e 1724, e `F6` aparece no 1725. As 24 médias truncadas ficaram a 0 ou 1 contagem das palavras de zero de fábrica. CH1/CH8 na faixa de 20 V tiveram médias de 1988/1971, frente a 1987/1970 na EEPROM. A temperatura de calibração registrada pela leitura `E5` foi 1731 antes e depois. Para repetir o cálculo, use `tools/usb_trace_analysis/startup_calibration.py`. [Script de reprodução](../../tools/usb_trace_analysis/startup_calibration.py).

## 2. Compensação térmica

`0x00460870` chama `0x00436320` num ramo condicionado ao estado da aquisição. `0x00439F30` atualiza a leitura corrente através de `dsoGetNowT`, que usa `E4 01` e `E6 01`. A DLL calcula a média inteira das primeiras cinco palavras little-endian e converte o resultado por `(1,42 − média × 3,3 / 4095) / 0,00435 + 15`. `E5` é a leitura separada da referência de fábrica.

`0x00436320` compara a leitura atual (`CHard+0x17CA8`) com a referência da última operação (`+0x17CB0`). O delta absoluto de pelo menos 2 unidades aciona o zero. Um delta de pelo menos 1 unidade também aciona se o relógio monotônico do original indicar mais de 120 s desde o ajuste anterior. O caminho retorna ao mesmo wrapper de autozero da partida. A resposta efetiva de `E6` e a estabilidade térmica precisam de validação no Linux.

## 3. Calibração comandada pelo menu

O comando **Utility → Calibration** é `0x8004`. O handler `0x0040D330` abre **Calibration Mode** (recurso 230) com argumento 0. A inicialização em `0x004200A0` marca **Zero Calibration** e, com esse argumento, oculta o controle **Amplitude Calibration** (ID 1389, associado a `+0x180` em `0x0041FFA0`). O atualizador `0x0040C4F0` habilita o item apenas quando dois campos de estado valem 1. O texto em inglês pede aquecimento e entradas aterradas no passo de zero.

Depois que o usuário confirma o modo em **OK**, o programa abre o diálogo do procedimento (215). A inicialização em `0x0042B870` mostra **Step 1**, despacha o evento `0x23` e desabilita **OK** enquanto o zero é medido. O primeiro passo começa ao abrir esse diálogo. O botão `0x0042B9C0` é usado para prosseguir nos passos seguintes.

O recurso de aceleradores 128 contém **Ctrl+Alt+Shift+C** (`0x80E1`, tecla virtual `0x43`, flags `0x1F`). Esse comando segue por `0x0040D4C0`, que passa 1 ao mesmo diálogo e deixa visível a opção **Amplitude Calibration**. Os recursos e o código comprovam os dois caminhos. Nenhum assistente foi iniciado no instrumento nesta inspeção.

| Rotina em Scope.exe | Responsabilidade observada |
|---|---|
| `0x0042B870` ou `0x0042B9C0` → `0x0043B2A0` → `0x0043D730` | O primeiro passo é solicitado na inicialização do diálogo. O botão envia o mesmo evento `0x23` nos próximos passos. O consumidor seleciona a etapa, habilita os oito canais e configura a faixa e a taxa `0x11`. |
| `0x00435B90`, etapa 1 | Submete a captura sob GND. Calcula oito médias por faixa. Avança pelas três faixas, depois sai de GND e publica o resultado. |
| `0x00435B90 → 0x0043B0A0`, etapas 2–19 | Antes da leitura externa, o helper atualiza os zeros daquela faixa com uma captura aterrada e reconecta as entradas. O passo externo mede o canal selecionado, trunca e limita a média a 0–4095 e subtrai o zero da faixa. |
| `0x0043B2A0 → 0x00436550` | O evento `0x24` trata o resultado. Em sucesso, avança o canal ou a etapa e chama a escrita. O ramo de rejeição relê as tabelas. Na modalidade apenas zero, a etapa 1 pode avançar diretamente ao estado de conclusão, 20. |
| `0x0042BA50` | Atualiza o texto de referência DC, libera o próximo passo e trata a conclusão. |

### Pontos, faixas e critérios internos

O despachante `0x0043D730` indexa os seletores verticais inicializados em `0x004344B1/0x004344BB` como `[1, 3, 6, 6]`. `dsoGetRealVoltDIV` (VA `0x10004410`) traduz os três seletores usados em faixas físicas 1, 2 e 3. A tabela abaixo reúne os textos do diálogo, os ramos de validação em `0x00435B90` e os índices de destino. `ch` é o índice físico 0–7. Os intervalos são inclusivos. Nas etapas 2–4, a validação usa a **média bruta**; nas etapas 5–19 usa a **média centrada no zero**.

| Passo | Referência | Faixa física | Faixa de aceitação em contagens | Destino em palavras |
|---:|---:|---:|---:|---|
| 1 | GND | 1, 2, 3 | Média por canal | B5/B6, `8+ch`, `16+ch`, `24+ch` |
| 2 | +50 mV | 1 | 1951 a 2999, bruto | B5/B6, `40+ch` |
| 3 | +200 mV | 2 | 1951 a 2999, bruto | B5/B6, `48+ch` |
| 4 | +5 V | 3 | 1951 a 2999, bruto | B5/B6, `56+ch` |
| 5 | −7 V | 3 | −1368 a −370 | F7/F8/FA, `0` |
| 6 | −10 V | 3 | −1740 a −742 | F7/F8/FA, `1` |
| 7 | −12 V | 3 | −1988 a −990 | F7/F8/FA, `2` |
| 8 | −15 V | 3 | −2361 a −1363 | F7/F8/FA, `3` |
| 9 | +30 mV | 1 | 51 a 174 | F7/F8/FA, `4+ch` |
| 10 | +100 mV | 1 | 251 a 599 | F7/F8/FA, `12+ch` |
| 11 | +160 mV | 1 | 441 a 1039 | F7/F8/FA, `20+ch` |
| 12 | −30 mV | 1 | −199 a −51 | F7/F8/FA, `28+ch` |
| 13 | −100 mV | 1 | −449 a −151 | F7/F8/FA, `36+ch` |
| 14 | −160 mV | 1 | −619 a −221 | F7/F8/FA, `44+ch` |
| 15 | −200 mV | 2 | −249 a −51 | F7/F8/FA, `52+ch` |
| 16 | −600 mV | 2 | −599 a −201 | F7/F8/FA, `60+ch` |
| 17 | +500 mV | 2 | 201 a 499 | F7/F8/FA, `68+ch` |
| 18 | +800 mV | 2 | 301 a 749 | F7/F8/FA, `76+ch` |
| 19 | −1,2 V | 2 | −991 a −401 | F7/F8/FA, `84+ch` |
| 20 | Conclusão | — | — | Fecha o procedimento |

Nas etapas 2–4, o valor gravado também é o valor centrado, apesar de o teste ser sobre a média bruta. A escrita dos passos 5–8 usa quatro palavras compartilhadas, sem somar o canal. O resultado aceito avança pelos canais conforme `0x00436550`; como o endereço é compartilhado, aceites sucessivos para o mesmo passo escrevem na mesma palavra. Confirmar no instrumento como o assistente orienta a conexão da fonte nesses passos antes de replicar esse comportamento. O código usa pontos com sinal na interpolação local, embora o buffer de transporte seja little-endian.

## 4. Persistência observada e integração proposta

`0x00439CC0` chama `dsoWriteCalData` (`0x10008360`), atualiza a temperatura de referência e chama `dsoWriteAmpCalData` (`0x10008200`). A primeira envia `B1–B4` com 32 bytes de dados e testa o eco do opcode de cada bloco. A segunda envia `F1` e `F2` com 63 bytes cada, e `F9` com os 58 bytes restantes. O binário compara o último byte de resposta com `F1` após enviar `F9`. Esse comportamento é evidência estática e precisa de verificação no firmware. As leituras de volta usam B5/B6 para 128 bytes e F7/F8/FA para 184 bytes; as fronteiras dos bancos de leitura diferem das fronteiras da escrita.

| Entrega | Integração no LibreScope | Critério de aceite |
|---|---|---|
| **1. Autozero volátil** | Criar operação exclusiva no backend USB. Reusar captura Triggered e leitura de bancos numa janela privada. Publicar os 24 zeros juntos após validar todas as faixas. Confirmar `F6` e a restauração da configuração inclusive em cancelamento e timeout. Se houver perda de sincronismo, marcar a sessão como indisponível até recuperação confirmada. | Replay reproduz as 24 médias do PCAP. Exercitar ACK errado, falta de dados, tentativa concorrente, erro de `F6`, timeout, cancelamento e reabertura. Em Linux, repetir com entradas aterradas e confirmar a retomada de Triggered, Roll e Scan. |
| **2. Aplicação na aquisição** | Construir uma transformação efetiva por aparelho, canal e faixa em `UsbDevice`. Usá-la na publicação de amostras, no cálculo inverso do nível de disparo e no cabeçalho Raw16. Fixar a transformação por segmento. Preservar a identidade do aparelho durante a recuperação e sinalizar lacuna se a transformação mudar. | Mesmo valor físico na prévia, no replay e no CSV da captura nova. Arquivos antigos mantêm a interpretação original. Verificar polaridade, ponta e trigger com o sinal quadrado em CH1 e CH8. |
| **3. Repetição térmica** | Inicialmente agendar o autozero com a aquisição parada. Usar relógio monotônico, armazenar a referência atual após sucesso e expor o resultado no daemon. Recalibrar durante gravação exige interrupção coordenada e novo segmento se os coeficientes mudarem. | Replay verifica os limiares e os 120 s. Bancada verifica repetibilidade no aquecimento e preservação de sessões ativas. |
| **4. Assistente de amplitude** | Implementar as etapas e validações no daemon. CLI e Qt consomem o mesmo progresso e as operações de repetir e cancelar. Guardar primeiro um perfil no host. A curva por trechos precisa de representação versionada para Raw16; o formato atual guarda uma transformação afim. Reusar como oráculo o teste de emulação da função de interpolação original. | Fonte DC aferida, pontos dentro e fora de cada limite, comparação de código corrigido com o original e verificação em Linux de conversão, replay e exportação. |
| **5. Escrita explícita no aparelho** | Exportar as duas tabelas originais antes de gravar. Validar resposta por firmware, reler os dois blocos completos, conferir byte a byte e prever recuperação de interrupção entre bancos. Manter separados o cálculo do perfil e a autorização de gravá-lo. | Ensaio físico controlado confirma ACK de `F9`, releitura e restauração após falha parcial. |

Pontos de entrada existentes: [backend USB, trigger e publicação](../../src/backends/usb_device.cpp), [abertura do gravador](../../src/service/acquisition_run.cpp), [metadados Raw16](../../include/hantek/recording/capture_format.hpp), [contratos de serviço](../../include/hantek/service/rpc_contracts.hpp) e [comparação por emulação](../../tools/reverse_engineering/compare_scope_calibration.py).

Os testes de integração devem usar [replay USB](../../tests/usb/usb_replay_test.cpp), [rotação de captura](../../tests/recording/capture_rotation_test.cpp) e [serviço local](../../tests/presentation/local_service_test.cpp). A onda quadrada de 1 kHz do Hantek cobre aquisição e disparo. A validação de zero usa entradas aterradas, e os níveis de amplitude usam fonte DC aferida.

## 5. Conversão multiponto, compensação em operação e trigger

### Curva aplicada pelo executável

`Scope.exe:0x00406910` subtrai o zero da sessão antes de chamar `0x00406380`. Para as regiões interpoladas, a rotina interpola **o ganho**. Dados dois pontos centrados `a` e `b`, os ganhos nos extremos são `gₐ = yₐ/a` e `gᵦ = yᵦ/b`, em que `y` é a contagem corrigida de referência. O resultado intermediário é `x × [gₐ + (x − a)/(b − a) × (gᵦ − gₐ)]`. Isso produz um termo quadrático entre os pontos quando os ganhos diferem. Uma interpolação linear da tensão entre as duas referências coincide nos extremos e pode divergir dentro do segmento.

Os casos fora dos pontos dependem da faixa e da polaridade. Por exemplo, a faixa física 1 prolonga o ganho do extremo mais próximo. No lado negativo da faixa 3, o último ramo continua interpolando o ganho dos dois pontos finais mesmo além do último ponto. O caminho original também trunca para inteiro e aplica o zoom vertical em uma etapa posterior. A sequência de operações Float32 deve ser preservada quando a meta for paridade de contagens.

O [oráculo x86](../../tools/reverse_engineering/compare_scope_calibration.py) foi reexecutado com os dois binários verificados por SHA-256. A reconstrução em `double` coincidiu em 12.285 de 12.288 entradas centradas de CH1 nas três faixas. As três diferenças foram de uma contagem, nos casos de truncamento já identificados. O ensaio separado do chamador coincidiu nas 73.728 palavras de saída dos nove índices verticais, com e sem inversão. Esses ensaios verificam a conversão digital com parâmetros controlados. A curva em volts do aparelho requer uma varredura DC independente.

### Autozero no ciclo de aquisição

Em `Scope.exe:0x00460810`, a rotina lê o indicador de processamento pendente em `+0x118EC` do objeto externo. A conclusão de uma janela normal em `0x004609B0` chama `0x0043E3A0` e volta a armar esse indicador em `0x004609B5`. Quando o indicador está ativo e o modo interno em `CHard+0x114` vale 0, `0x00460857` chama a leitura de temperatura. O ramo em `0x00460870` só chama a compensação quando `CHard+0x1187C` e `CHard+0x17EB0` valem zero. O primeiro campo também protege a leitura `dsoGetNowT` em `0x00439F30`. O modo interno 1 consulta a temperatura em outro ramo, mas a chamada seguinte, `0x00435A80`, retorna imediatamente nesta versão.

Se o delta térmico satisfizer os limiares da seção 2, `0x00436320` grava o tick e chama o mesmo wrapper de autozero da partida. O wrapper restaura a configuração e reenvia o limiar do trigger usando o zero atualizado. O binário sustenta um autozero disparado pela rotina de aquisição, com aterramento e captura próprios. A cadência e o efeito no tempo entre janelas ainda precisam ser medidos no aparelho. O fluxo normal deve ser observado com uma captura USB que correlacione `E4/E6`, `F5/F6`, as três janelas e o primeiro `AB` após a restauração.

No tráfego de saída do endpoint `0x02`, os seis PCAPNG locais contêm 10.257 pedidos `E6 01` e dez pares `F5/F6`. Todos os `F5` começam entre 6 e 11 ms depois do último `B0` do mesmo aparelho, o padrão de inicialização observado. Em `nova_Captura.pcapng`, há 642 pares de consulta `E4/E6` e nenhum `F5/F6`. As capturas confirmam que o original consulta o sensor durante sessões reais, e ainda deixam em aberto a ocorrência de um autozero térmico fora da inicialização.

Na sessão de `hantekOndaQuadrada.pcapng` iniciada pelo frame 5997, foram decodificadas 2.080 respostas `E6` de cinco palavras em 165,17 s. A fórmula da DLL fornece 17,796 unidades na primeira leitura e extremos entre 17,055 e 18,537. A excursão máxima frente à primeira leitura foi 0,741 unidade. A primeira leitura do PCAP após iniciar essa sessão não estabelece o valor guardado em `CHard+0x17CB0`. O manual público recomenda aquecer por 20 minutos e repetir a calibração manual após uma mudança ambiente de pelo menos 5 °C. A rotina interna compara a leitura do sensor com sua referência em RAM. [Manual Hantek V1.0.5, seção 1.7](https://www.hantek.com/Product/Hantek1008/Hantek1008_Manual.pdf#page=8).

### Conversão do limiar de trigger

O ajuste do limiar em `Scope.exe:0x00439C19` e a restauração após autozero em `0x00435011` entregam à DLL o nível em unidades internas de tela, o índice vertical, o zero do canal/faixa e o ganho linear de `0x004378D0`. Em `HTNTLVDll.dll:0x10007A60`, a sequência SSE calcula `trunc(Float32(zero + nível / zoom / ganho))`, com as divisões nessa ordem. A DLL envia os 12 bits inferiores em `AB`, sem saturação nesse trecho. O caminho da curva multiponto permanece na conversão das amostras exibidas.

Um ensaio isolado da DLL em Unicorn executou a aritmética original em seis vetores. Zero elétrico deu o próprio código de zero. Para CH1 no índice vertical 4, um nível interno de `1250` deu código ADC `2259`. Na conversão de exibição, o delta `2259 − 1921` deu `473` contagens corrigidas antes do zoom `2,5`. O valor de tela composto foi `1182` após truncamento, diferente do nível solicitado `1250`. Outro vetor produziu `6019` na aritmética do limiar e seus 12 bits inferiores equivalem a `1923`. Esses são resultados da aritmética isolada, sem verificação de que a interface aceite níveis fora de faixa.

Para o LibreScope, uma curva multiponto precisa de um teste de monotonicidade no domínio útil antes de oferecer uma inversa para o trigger. Uma LUT de 4.096 entradas por canal/faixa permite verificar monotonicidade e comparar a conversão direta com a inversa antes de escolher a estratégia de execução no Raspberry Pi. O perfil afim atual continua representável no Raw16. Uma curva multiponto exige registrar a versão da transformação para replay e exportação consistentes.

### Evidência independente e ensaio físico

O PR de libsigrok foi submetido em 6 de setembro de 2026 e estava aberto na consulta. Ele usa zero e um fator de volts por contagem por canal/faixa, com seleção de limiar em volts. Na unidade de desenvolvimento, a deriva semelhante em contagens nas três faixas ocorreu depois de dias energizada. É compatível com um deslocamento comum. Sua causa e a capacidade de correção pelo autozero térmico ainda estão em aberto. Os resultados com a saída CAL são relativos à sua amplitude nominal. [PR libsigrok #301](https://github.com/sigrokproject/libsigrok/pull/301) e [ensaio independente de zero e escala](https://github.com/vk4tmz/hantek-1008c/blob/main/docs/a2-range-calibration.md).

Para caracterizar o exemplar do LibreScope, registrar primeiro a distribuição dos zeros externos e internos ao longo do aquecimento. Na varredura DC, medir a tensão no BNC sob carga, salvar Raw16 e registrar temperatura, faixa, canal e sentido da varredura. Reservar tensões entre os pontos do assistente para validar o ganho afim, a reconstrução do Scope e a interpolação direta em volts. Medir saturação, trechos sem monotonicidade e repetibilidade por canal. Os passos 5–8 usam palavras compartilhadas no binário. A orientação de conexão e o efeito em cada canal ainda precisam de confirmação física.

## 6. Primeira entrega e investigações restantes

### Uso manual no LibreScope

O fluxo afim permanece disponível na CLI. Para ajustar a amplitude em um ponto, use um perfil de zero do mesmo aparelho e informe o canal, a faixa e a tensão DC medida. A seção seguinte descreve o assistente multiponto do Qt Quick.

```sh
librescope_acqd --calibrate-zero zero.json
librescope_acqd --calibrate-amplitude zero.json calibrado.json 1 20V 5.0
librescope_acqd --device usb --usb-calibration calibrado.json --storage raw --output captura.lsrec
```

O comando de zero mede três janelas aterradas internamente. O comando de amplitude calcula um ganho afim a partir do zero anterior e de um ponto DC. Os coeficientes ficam em um arquivo do host vinculado ao aparelho pelo número de série ou pelas tabelas de fábrica. A curva por trechos do Scope.exe e a escrita da EEPROM permanecem etapas futuras. O campo `cal_gain` do LSREC guarda o ganho efetivo incluso no perfil. A calibração só é executada em resposta a um comando ou clique explícito.

Ao selecionar um perfil no serviço, seus coeficientes são lidos de um arquivo regular e mantidos em memória para as próximas aquisições. A validação do trigger usa esses mesmos coeficientes antes de criar a gravação. Se o serviço do Qt ainda mantém a interface USB aberta pelo gerador, o botão de calibração solicita sua liberação. O gerador precisa estar parado e sua configuração anterior precisa ser carregada novamente após a liberação. Na abertura de uma sessão física de aquisição, o backend confirma `F6` antes de publicar amostras. O Ghidra mostra que a DLL original verifica o eco de `F6` separadamente do handshake `B0`.

Na bancada de 03/12/2026, o autozero gerou os 24 coeficientes com o aparelho aterrado. Os três arquivos Raw16 da rodada Windows guardaram exatamente os zeros e ganhos do perfil. Nas exportações CSV, o maior valor absoluto entre as medianas dos canais ficou em uma contagem nominal em cada faixa. Na faixa de 20 V, o primeiro ensaio de 2 s com limiar em 0 V terminou sem blocos. As repetições de 4 s entregaram seis blocos válidos a 0,5 V e 41 a 0 V. Pelo Linux no WSL2, o mesmo aparelho gerou um perfil e gravou 58 blocos válidos em Roll com o perfil aplicado, sem lacunas ou overruns. O ganho linear e o retorno após falha de captura foram exercitados por replay. A validação física de amplitude aguarda uma fonte DC aferida.

O PCAP do Scope.exe fornece a sequência de autozero de partida, as três janelas aterradas e os 24 resultados de referência para replay. No LibreScope, o perfil gerado pelo autozero fica no host. A verificação física da retomada no Linux está registrada para Roll. Triggered e Scan ainda precisam do mesmo ensaio.

### Perfil multiponto personalizado

Em **Funções → Calibração USB**, execute **Ajustar zero** com os sinais desconectados e a aquisição e o gerador parados. Depois escolha **Calibrar amplitude**, a faixa e o canal. Conecte a fonte DC ao canal escolhido e meça a tensão no BNC com o multímetro em paralelo. Selecione V ou mV e informe a leitura efetiva, inclusive o sinal. O serviço mede o zero interno da faixa antes da leitura da fonte. Uma referência repetida substitui o ponto anterior de mesma tensão. Após medir pelo menos um ponto de cada lado de 0 V, a curva desse canal e dessa faixa fica disponível ao clicar em **Usar perfil**.

O Qt Quick salva cada resultado na pasta de perfis da aplicação e lembra o último perfil salvo. Use **Abrir perfil** para selecionar outro arquivo, **Exportar perfil** para guardar uma cópia ou **Usar valores nominais** para desativar o perfil no daemon. Enquanto a medição está em andamento, **Cancelar** solicita a restauração das entradas e descarta a medição pendente. **Conferir temperatura** compara a leitura interna com a registrada no zero e mostra quando vale repetir o ajuste. O usuário inicia cada ajuste.

```sh
librescope_acqd --calibrate-zero zero.json
librescope_acqd --calibrate-point zero.json negativo.json 1 2.5V -0.201
librescope_acqd --calibrate-point negativo.json curva.json 1 2.5V 0.498
librescope_acqd --device usb --usb-calibration curva.json --storage raw --output captura.lsrec
librescope_acqd --calibrate-zero curva-zero-novo.json curva.json
librescope_acqd --inspect-usb --calibration > tabelas-de-fabrica.json
```

O perfil JSON v2 guarda, para cada uma das três faixas físicas e cada um dos oito canais, até oito pares de contagem centrada e tensão mais a origem. Valores devem ter o mesmo sinal que o delta e crescer estritamente em ambos os eixos. Um conjunto incompleto preserva a escala afim da combinação. O modelo personalizado liga os pontos por segmentos e prolonga a inclinação do extremo para exibição fora da cobertura. O trigger usa a curva dentro dos pontos medidos, com tratamento distinto para as bordas de subida e descida. Para verificar a escala, meça tensões intermediárias que ficaram fora do ajuste e compare os valores do LibreScope com a leitura no BNC.

O Raw16 multiponto usa LSREC v6 com os pontos da curva no segmento. A construção compatível com os ganhos interpolados do Scope.exe, a aplicação direta das tabelas de fábrica e a sequência original dos passos 5–8 permanecem em investigação. O comando de inspeção permite exportar uma cópia das tabelas originais para análise.

Em 03/12/2026, o LibreScope na VM Windows registrou três janelas Triggered de 500 amostras por canal em cada faixa, com os oito canais aterrados externamente. As medianas ficaram de 7 a 16 contagens abaixo das palavras de fábrica. A repetição de ±400 mV manteve a mediana do CH6 em 1855 e registrou até 26 contagens pico a pico numa janela. Usar a captura externa como linha de base do exemplar atual, comparada no mesmo ensaio Linux com o autozero `F5`/`F6`. A captura de partida antiga foi obtida sob GND interno e em outra sessão. O desvio atual, sozinho, não estabelece a causa nem permite escolher uma tolerância absoluta.

| Entrega futura | O que ainda extrair ou observar no Scope.exe original |
|---|---|
| Compensação térmica | Traçar o estado que permite a chamada durante aquecimento e a cadência de `E4/E6`. Confirmar quando ela interrompe a aquisição e como retoma. A primeira versão do LibreScope pode adiar a operação até ociosidade. |
| Assistente de amplitude | Observar as instruções e a sequência de conexões dos passos 5–8, cujas quatro palavras são compartilhadas entre canais. Capturar aquisição e resultado com uma fonte DC aferida para validar o caminho completo de escala e interpolação. |
| Gravação no aparelho | Reservar um ensaio específico para o ACK do `F9`, releitura das duas tabelas e recuperação após escrita parcial. O original pode gravar já após uma etapa aceita; uma observação em bancada desse caminho precisa tratar a EEPROM como parte do ensaio. |
