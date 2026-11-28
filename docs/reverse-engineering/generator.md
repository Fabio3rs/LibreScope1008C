# Protocolo do Gerador de Sinais (Signal Generator)

O manual do Hantek 1008 descreve um gerador programável de ondas quadradas com oito saídas digitais D0–D7, nível LVTTL e faixa nominal de 0 a 250 kHz. O conector digital e a saída de compensação da ponta de prova aparecem separados na seção 1.9, p. 9. As especificações do gerador estão no apêndice, p. 43.

A seção 3.13, pp. 31–33, descreve padrões com 3, 5 ou 8 trilhas, número de pulsos, nível inicial alto ou baixo e largura editável por pulso. O manual apresenta essas funções do aplicativo. A correspondência com argumentos USB, unidades e limites de tabela vem da análise da DLL e dos PCAPs. Neste projeto, o gerador virtual continua disponível. Desde então, o backend USB passou a implementar configuração (B9/BF/B8), início, parada (B7/BB) e leitura BA (`UsbDevice::configure_generator`, `start_generator`, `stop_generator`). A troca de protocolo e a leitura da tabela foram confirmadas no aparelho; a saída elétrica D0–D7 não foi medida ([matriz](../parity/feature-matrix.md#6-gerador-digital-d0d7)).

Fonte local: `Hantek1008_Manual.pdf`, SHA-256 `66a921dd17dd17a5d06395007d63bbfd494564acf6231553ec929a48f562a577`. A numeração impressa começa duas páginas depois da abertura do PDF.

## Resultados e limites da evidência

| Questão | Resultado atual | Evidência |
| --- | --- | --- |
| Capacidade e maior transferência | 1.440 posições aceitas no slot 0 em 24 blocos com a saída desligada. Esse é também o limite do editor. A capacidade física total está em aberto. | PCAP e binário. |
| Unidade, bits e cabeçalhos | Uma posição em BF equivale a um byte em B8, com um bit por trilha. Cada B8 tem opcode, índice e 62 bytes reservados para estados. | Decompilado e comparação SQU/PCAP. |
| Duração, frequência e clock | O mesmo argumento B9 configura a tabela completa. A escala elétrica, o sincronismo entre pinos e o jitter ainda requerem medição. | Binário e ACKs; faixa nominal de até 250 kHz no manual. |
| Mudança de frequência | B9 foi de 50 para 100 µs sem reenvio da tabela, com ACK e saída habilitada no protocolo. | PCAP. |
| Repetição e autonomia | O host envia a tabela em blocos finitos. A repetição elétrica sem reenvio contínuo ainda requer observação dos pinos. | PCAP do Download; ensaio elétrico pendente. |
| Tipo de memória e persistência | EA tem ACK e está ligado a **Save Speed to device**. O conteúdo persistido e o meio de armazenamento ainda são desconhecidos. | Menu, binário e PCAP; leitura BA e ciclo de alimentação pendentes. |
| Revisões | A unidade testada tem firmware ARM 1.9 e `bcdDevice 0x0200`. As referências com resposta E9 também mostram 1.9. | PCAPs; comparação entre revisões pendente. |
| Aquisição simultânea | A4 e A5 responderam com a saída habilitada no protocolo a 100 µs. Falta observar a saída elétrica junto com a transferência de amostras. | PCAP e análise do ramo rápido no binário. |

## 1. Comandos de Hardware (`HTNTLVDll.dll`)

### 1.1. Ativação de Saída do Gerador (`dsoSetGeneratorOutput` - RVA `0x6AD0`)
A ativação envia dois comandos sequenciais ao dispositivo:
1. **Comando 1:**
   - Envia: `[0xB7, arg2]` (2 bytes)
   - Recebe confirmação.
2. **Comando 2:**
   - Envia: `[0xBB, arg4, arg3]` (3 bytes)
   - Recebe 1 byte de confirmação: `0xBB`.

### 1.2. Configuração de Temporização em Microsegundos (`dsoSetGeneratorTimeUS` - RVA `0x6B90`)
- **Comando Enviado:** `[0xB9, flag, t0, t1, t2, t3]` (6 bytes)
  - `0xB9`: Código da instrução.
  - `flag`: Modo de temporização (1 ou 2).
  - `t0..t3`: Contagem de 32 bits em little-endian, calculada a partir do argumento de tempo pela DLL. A seção 3 detalha as fórmulas.
- **Resposta Esperada:** `[0xB9]` (1 byte de confirmação).

### 1.3. Ajuste de Frequência (`dsoSetFrequency` - RVA `0x6630`)
Em `HTNTLVDll.dll:0x10006630`, a exportação `dsoSetFrequency` calcula a geometria de uma tabela de até 4.096 palavras. Grava o número de palavras e o número de ciclos no registro de 12 bytes por dispositivo em `DAT_1004FA60`, nos offsets +4 e +8. `dsoDownload` (`0x100035C0`) lê os mesmos campos e usa o quociente para calcular a fase do bit 12 de cada palavra A1.

A função envia um pacote de sete bytes iniciado por A0 e solicita 10 bytes de resposta. A palavra de divisor nos offsets 5–6 do pacote é zerada para frequência acima de 100.000. No ramo inferior, o cálculo usa `trunc(200.000.000 / frequência / 4.096)`, convertido para 16 bits. Os fatores numéricos documentam a aritmética da DLL. A frequência do clock físico requer medição.

O `Scope.exe` analisado importa `dsoSetGeneratorTimeUS` pelo IAT `0x00486258`, e **Set Speed** segue pelo evento `0x35` até B9. `dsoSetFrequency` não consta da tabela de importação do executável. O estado compartilhado vincula a exportação à família de transferência A1 no binário, com uso no instrumento e na interface ainda sem confirmação.

## 2. Padrões de Diagnóstico Automotivo
O editor representa padrões automotivos em uma grade de 0° a 720°. O Scope gera e transmite uma tabela de estados digitais. A implementação da reprodução no firmware, o sincronismo e a precisão nos pinos ainda precisam de evidência elétrica.

## 3. Referências cruzadas no Ghidra

- `HTNTLVDll.dll` (base `0x10000000`), SHA-256 `c4e15d775b9b8286473fa63cf0650321066825f3b4d1c18c28dda89809ac9117`.
- `Scope.exe` (base `0x00400000`), SHA-256 `aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9`.

| Símbolo | VA da DLL | RVA | IAT e chamadas em Scope.exe |
| --- | --- | --- | --- |
| `dsoSetGeneratorTimeUS` | `0x10006B90` | `0x6B90` | IAT `0x00486258`, chamadas `0x0043A000`, `0x0043A0D0` |
| `dsoSetGeneratorOutput` | `0x10006AD0` | `0x6AD0` | IAT `0x0048625C`, chamadas `0x0043A026`, `0x0043A070`, `0x0043BFA4`, `0x0043BFF8`, `0x0043C05A`, `0x0043C098` |
| `dsoSetIOEnableProgram` | `0x100072B0` | `0x72B0` | IAT `0x00486260`, chamada `0x0043C0D3` |
| `dsoSetFrequency` | `0x10006630` | `0x6630` | Exportada pela DLL, ausente da tabela de importação do Scope |
| `dsoDownload` | `0x100035C0` | `0x35C0` | Exportada pela DLL, ausente da tabela de importação do Scope |

Os auxiliares USB da DLL ficam em `0x10002D80` (escrita) e `0x10002A80` (leitura). A inicialização em `0x00439F90` configura tempo antes de saída. Os campos acessados no objeto de Scope ficam em `+0x17C70` (tempo), `+0x17C78` e `+0x1712C` (argumentos de saída) e `+0x17C94` (argumento associado ao número de trilhas).

A análise estática de `B9` mostrou que o campo de 32 bits contém uma contagem calculada. Para tempo de pelo menos 20 µs, o modo 1 trunca `24 × tempo`. Abaixo de 20 µs, o modo 2 trunca `12 × tempo − correção`, com piso zero e correções de 14,68 para três trilhas, 22 para cinco e 32,98 no ramo restante. A DLL lê uma resposta após `B7` e testa explicitamente o ACK de `BB` ao decidir o sucesso de `dsoSetGeneratorOutput`. A rotina de modo de programação envia `BC` com o bit menos significativo do argumento e verifica o ACK `BC`. As fórmulas e referências são evidência do binário. O efeito elétrico continua pendente. A seção 4 identifica a função usada pelo comando Download do editor.

## 4. Caminho do editor digital no aplicativo original

O evento interno `0x34` de `Scope.exe:0x0043B2A0` chama o wrapper `0x00439F60`, que invoca `dsoHTMiniFlash` no call site `0x00439F84` via IAT `0x00486254`. O wrapper passa o buffer em `this + 0x1712E`, a contagem em `this + 0x17C80`, o seletor em `this + 0x17C78` e o argumento de operação. O nome da função da DLL, por si só, não identifica o meio de armazenamento.

`HTNTLVDll.dll!dsoHTMiniFlash` fica em VA `0x10004630`, RVA `0x4630`. Exige seletor de até 19 e verifica o ACK de B7 antes de executar os ramos abaixo.

| Comando | Evidência estática no ramo do editor |
| --- | --- |
| B7 | OUT de dois bytes, com o seletor. A DLL exige resposta B7. |
| BF | No ramo de escrita (operação 1), OUT de três bytes com a parte de 16 bits da contagem em little-endian. A DLL exige resposta BF. |
| B8 | A DLL calcula o número de transferências como teto da contagem dividida por 62. Cada OUT tem 64 bytes, com opcode, índice começando em 1 e área de 62 bytes. Copia o byte baixo de cada palavra de 16 bits do objeto de Scope. Aguarda resposta B8 a cada bloco. |
| BA | No ramo de leitura (operação 0), solicita blocos de 64 bytes. Os primeiros dois bytes da resposta inicial fornecem a contagem. |

O código local de `hantek1008py` (`hantek1008.py`, métodos `get_generator_waveform_max_length` e `set_generator_waveform`) declara 1.440 posições, representa D0–D7 nos bits de um byte e limita o envio a 62 posições. A DLL original confirma a transferência em múltiplos blocos e a compactação de cada palavra em um byte. Para 1.440 posições, a fórmula resulta em 24 blocos B8, com 14 posições no último. Isso caracteriza a unidade e a fragmentação no software. A capacidade efetiva do dispositivo e a associação de cada bit com o pino físico ainda exigem evidência própria. A distância de 2.882 bytes entre o buffer `+0x1712E` e o campo de tempo `+0x17C70` é compatível com 1.440 palavras de 16 bits mais dois bytes, sem provar a extensão declarada do buffer.

O evento interno `0x38` no mesmo dispatcher chama `dsoSaveToDevice` (VA `0x10005AF0`, RVA `0x5AF0`), que envia EA e verifica ACK EA. Essa operação é distinta do envio BF/B8. Sua presença no binário não confirma o tipo de memória nem que os padrões sobrevivem à perda de alimentação. Nenhum comando foi enviado ao dispositivo nesta análise.

A exportação separada `dsoDownload` usa A1 e palavras de 16 bits com 12 bits de dados e bits de controle. A cadeia de chamadas acima identifica BF/B8 como caminho do editor digital no binário analisado. O objdump não listou importação nominal de dsoDownload nos EXEs e DLLs no diretório principal da instalação. Scope.exe importa dsoHTMiniFlash pelo IAT 0x00486254. A busca de chamadas e saltos diretos ao VA 0x100035C0 na DLL não encontrou ocorrências. A evidência cobre importações nominais e referências diretas, e deixa em aberto resolução dinâmica ou uso por outros clientes da DLL.

## 5. Cobertura das capturas USB existentes

As duas capturas do software original contêm três sequências completas de configuração, sempre com B9 em modo 1 e contagem little-endian de 1.200, seguida por B7 com seletor 0 e BB com argumentos 8 e 0. Cada comando recebeu ACK de um byte com o mesmo opcode. Na fórmula estática da DLL, 1.200 equivale a um argumento de 50 µs. A captura não mede a duração elétrica da saída.

| Arquivo | B9 OUT/IN | B7 OUT/IN | BB OUT/IN |
| --- | --- | --- | --- |
| `captura1.pcapng` | 25/28 | 29/32 | 33/36 |
| `captura1.pcapng` | 21185/21188 | 21189/21192 | 21193/21196 |
| `captura2.pcapng` | 13678/13681 | 13682/13685 | 13686/13689 |

A inspeção dos payloads OUT no endpoint 0x02 não encontrou A1, B8, BA, BC, BF ou EA nessas duas capturas. Portanto, os arquivos comprovam a configuração e os ACKs acima. Comprimento máximo aceito, preenchimento do último bloco e leitura de volta da tabela continuam sustentados apenas pela análise estática ou precisam de outra captura.

## 6. Limite e representação no Scope.exe

O construtor de CHard (`0x00434170`) inicializa exatamente `0xB40` bytes no buffer `+0x1712E` (call site `0x0043457B`) e escreve o comprimento inicial de 40 em `+0x17C80` (`0x00434597`). As rotinas de serialização `0x0043F5E0` e `0x00442FC0` também usam `0xB40` bytes para esse buffer e quatro bytes separados para o comprimento. São 2.880 bytes de armazenamento no aplicativo, suficientes para 1.440 palavras de 16 bits. A rotina em `0x0042ECB0` limita o campo local `+0x280` ao intervalo 1–1.440, com comparação em `0x0042ECC4`. O campo pertence a CDlgSetParameters e é copiado para o objeto que contém CHard, conforme a seção 10.

Em `0x0043A160`, Scope percorre as trilhas, lê o nível inicial de cada uma em `+0x17C84 + 2 × trilha` e alterna esse nível a cada posição ao inicializar a tabela. A trilha de índice zero usa o bit zero, a seguinte usa o bit um e assim por diante. A rotina usa a contagem `+0x17C80` para avançar pelas palavras de 16 bits em `+0x1712E`. Esse é o mesmo buffer passado a `dsoHTMiniFlash`, que transporta apenas o byte baixo por posição. Assim, 1.440 posições correspondem a 2.880 bytes no host e 1.440 bytes úteis em BF/B8. A capacidade de memória do hardware segue sem confirmação.

## 7. Serializador offline de BF/B8

O mesmo módulo codifica B9 a partir do argumento de tempo e da seleção de 3, 5 ou 8 trilhas. O teste de 50 µs reproduz os seis bytes das capturas da seção 5. Os limites de modo e os casos de saturação em zero foram derivados do decompilado. O codificador rejeita entradas não finitas, negativas ou fora do intervalo representável pela conversão da DLL. Essa validação aritmética não determina a faixa elétrica suportada.

`include/hantek/protocol/digital_pattern.hpp` representa cada posição por uma máscara de oito bits. O codificador usa o limite do editor e produz somente os pacotes de comprimento BF e dados B8. O fixture sintético de 63 posições anuncia `BF 3F 00`, gera um bloco iniciado em `B8 01` com 62 posições e outro iniciado em `B8 02` com uma posição e 61 bytes zerados. O preenchimento deriva do buffer limpo antes de cada ACK no decompilado de `dsoHTMiniFlash`. A origem do limite de 1.440 é o aplicativo. Os testes verificam os bytes via `MockTransport`; não há chamada pelo backend físico.

O decodificador offline de BA usa a contagem little-endian nos dois primeiros bytes da resposta inicial, seguida por até 62 posições. Nas respostas seguintes há até 64 posições a partir do byte zero. Para uma tabela de 1.440 posições, seriam 23 respostas BA, com 34 posições na última, pela aritmética do ramo de leitura em `dsoHTMiniFlash`. Os testes sintéticos verificam a transição em 62/63 e 126/127 posições, a rejeição de respostas ausentes ou excedentes e o recorte de bytes após a contagem declarada. A restrição a 1–1.440 posições é do editor. Falta confirmar a leitura de volta em uma captura USB independente.

## 8. Alteração de tempo e estado de saída

O dispatcher `Scope.exe:0x0043B2A0` trata a alteração de tempo no evento `0x35` (comparação em `0x0043C00D`). O bloco grava o novo valor em `+0x17C70` na instrução `0x0043C063` e chama `0x0043A0B0` em `0x0043C06B`. Esse wrapper só chama `dsoSetGeneratorTimeUS` (B9). Se a saída estava ativa e o tempo anterior era inferior a 20 µs, o dispatcher desativa a saída antes de B9 e restaura o estado depois, com chamadas em `0x0043C05A` e `0x0043C098`. O ramo não chama o wrapper de BF/B8. Portanto, o aplicativo suporta mudar o argumento de tempo sem reenviar a tabela nesse fluxo. Falta confirmar o efeito elétrico, inclusive continuidade de fase.

O evento `0x36` grava o estado em `+0x1712C` e chama o wrapper de saída; isso identifica o valor de habilitação no último byte de BB no caminho observado. O evento `0x37` chama `dsoSetIOEnableProgram` em `0x0043C0D3`. Os identificadores são eventos internos do dispatcher, ainda sem associação verificada com os IDs de menu.

## 9. Evidência de capacidade e ensaio pendente

O teardown do sigrok identifica um STM32F103C8T6 e um buffer HC244 nas saídas digitais da placa Mini DSO V1.00.14. O STM32F103C8 tem 64 KiB de flash e 20 KiB de SRAM. Uma tabela de 1.440 bytes caberia em qualquer uma das duas memórias em termos de capacidade bruta. A alocação pelo firmware e a revisão da placa da unidade do PCAP seguem desconhecidas. [Teardown do sigrok](https://sigrok.org/wiki/Hantek_1008C) · [Datasheet da STMicroelectronics](https://www.st.com/resource/en/datasheet/stm32f103c8.pdf)

A instalação local do Hantek não contém uma imagem de firmware separada entre os arquivos examinados por nome e extensão. Isso não exclui recursos embutidos ou um firmware entregue por outro instalador. As 21 capturas compactadas da referência local `hantek-1008c/evidence/windows-usbpcap` também não mostraram OUT de aquisição com enquadramento A1, B8, BA, BC, BF ou EA. A busca usou TShark no endpoint 0x02 e conferiu os comprimentos esperados de cada opcode. Essas fontes não fornecem confirmação de memória do instrumento.

Para medir capacidade acessível ao editor, o próximo ensaio deve capturar o aplicativo original com as saídas desabilitadas e usar um padrão que varie também nas fronteiras de blocos. Conferir a contagem BF, os índices e ACKs B8, depois comparar byte a byte com a leitura BA, se a interface oferecer essa operação. Preservar a captura original e identificar o firmware antes de comparar revisões. O ACK sozinho demonstra aceitação da transação. A leitura de volta compatível demonstra que o padrão ficou acessível naquela sessão.

| Posições na tabela | Blocos B8 esperados | Posições no último B8 |
| ---: | ---: | ---: |
| 8 | 1 | 8 |
| 16 | 1 | 16 |
| 40 | 1 | 40 |
| 62 | 1 | 62 |
| 63 | 2 | 1 |
| 64 | 2 | 2 |
| 128 | 3 | 4 |
| 256 | 5 | 8 |
| 720 | 12 | 38 |
| 1.440 | 24 | 14 |

Os números são previsões do ramo BF/B8, condicionadas aos tamanhos que a interface permitir. Uma leitura correta em 1.440 estabeleceria um limite inferior de 1.440 bytes para uma tabela acessível. Para distinguir a capacidade total da memória, persistência e tecnologia do armazenamento, seriam necessárias evidência de firmware, inspeção da placa ou medições posteriores autorizadas. Manter Save to Device e a ativação da saída fora desse ensaio.

### Critérios para os ensaios físicos restantes

| Pergunta | Observação necessária | O que o resultado estabelece |
| --- | --- | --- |
| Download com saída desligada | Confirmar `BB 08 00`, usar **Set Parameters → Download** e contar ACKs B8 sem novo BB de habilitação. Priorizar 63 e 1.440 posições. | Aceitação com saída desabilitada e verificação do limite do editor, com 2 ou 24 blocos. |
| Tabela acessível no slot | Em sessão de ensaio autorizada, obter respostas BA e comparar comprimento e todos os bytes úteis com o padrão conhecido. | Capacidade acessível naquele slot. Uma leitura de 1.440 bytes fornece um limite inferior, mesmo se a memória total for maior. |
| Repetição e autonomia | Em ensaio elétrico posterior, observar vários ciclos de uma tabela com marcador único por passagem e correlacionar com um trecho USB sem B8. | Repetição e independência de reenvio contínuo da tabela. |
| Intervalo, sincronismo e jitter | Medir as bordas de duas saídas identificadas com referência de tempo independente, usando um padrão com transições simultâneas e separações conhecidas. Repetir acima e abaixo de 20 µs. | Intervalo real, diferença entre canais, variação de período e efeito da troca de modo. |
| Geração e aquisição simultâneas | Registrar o sinal digital e confirmar transferências de amostras analógicas na mesma janela. Comparar modos B9. | Sobreposição entre reprodução e transferência de amostras, além do polling já observado. |
| Persistência e meio de memória | Em ensaio autorizado, comparar o conteúdo acessível antes e depois de um ciclo completo de alimentação. Para identificar o meio, correlacionar com firmware ou inspeção da placa. | Retenção da tabela após desligamento. O tipo de memória exige evidência adicional. |

Os ensaios com saídas ativas, acesso direto por BA ou ciclo de alimentação são etapas posteriores. Para o próximo PCAP pelo aplicativo original, o marco verificável é o Download com saída desabilitada. O menu inglês analisado não oferece a ação de leitura BA.

Os arquivos sintéticos `synthetic-63-positions.squ` e `synthetic-1440-positions.squ` estão em [patterns](evidence/generator/patterns) com a assinatura do arquivo original, oito trilhas e 100 µs. A palavra de índice `i` é `(73*i + 19*(i//256)) & 255`, para índices a partir de zero. As palavras reservadas além do comprimento são preenchidas com zeros. O conteúdo muda em todas as fronteiras de bloco. Para usar o padrão sintético, com a saída desligada, abrir **Load From File** e então **Download**. **Set Parameters** reconstruiria a tabela local.

| Arquivo | SHA-256 | BF esperado | Último B8 |
| --- | --- | --- | --- |
| `synthetic-63-positions.squ` | `7c59bfd56b15f3cd60f8198a43f4d5ddeff0c9aa746b35e1959d7f5e60a6c2f4` | `BF 3F 00` | Índice `02`, uma posição útil |
| `synthetic-1440-positions.squ` | `24366dca49b6bec03094ff8269197e2392fbdfd6ed79531605d3c2b731babaea` | `BF A0 05` | Índice `18` em hex, 14 posições úteis |

Para conferir uma nova captura, executar `python tools/usb_trace_analysis/generator.py ARQUIVO.pcapng --bus BUS --device ENDERECO` com o barramento e o endereço USB dessa sessão. Em um Download completo com a saída desligada desde BF, espera-se `output_enabled_at_bf: false`, a quantidade prevista de blocos e o hash abaixo no campo `payload_sha256`. Conferir também que nenhum BB de habilitação aparece entre BF e o último ACK B8.

| Posições | SHA-256 dos bytes úteis B8 |
| ---: | --- |
| 63 | `3b9826fb764226035205d6749222f3f8e33fb6f7badff037ac658a2440da4173` |
| 1.440 | `3c59f83eb9869e5bfba876cf75d707272521983dbb2b718712c774d3b88892f1` |

## 10. Da caixa Set Parameters ao comprimento BF

O construtor de `CDlgSetParameters` fica em `Scope.exe:0x0042EA80` (RVA `0x2EA80`) e usa o recurso de diálogo `0xE4`. O DDX em `0x0042EBF0` liga o campo inteiro `+0x280` ao controle `0x566`; o clamp em `0x0042ECB0` impõe 1–1.440. A rotina em `0x0042EF60` copia esse campo para `+0x17D58` do objeto pai (instrução `0x0042EF7F`). O manipulador em `0x00428AF0` passa o subobjeto CHard em `pai + 0xD8` para a rotina de montagem `0x0043A160`. Logo, `pai + 0x17D58` é o mesmo endereço que `CHard + 0x17C80`, a contagem usada para montar a tabela e passada à DLL no wrapper `0x00439F60`. Isso fecha a cadeia estática entre o campo limitado no diálogo e a contagem BF.

O construtor CHard grava zero em `+0x1712C` na instrução `0x004345C2`. O estado corresponde ao de saída desabilitada no caminho B7/BB documentado. É evidência do valor inicial em memória. A captura de uma operação concreta ainda deve confirmar o estado no tráfego.

### Conversão de RPM no aplicativo oficial

Em `Scope.exe:0x0042F2B0` (RVA `0x2F2B0`), o diálogo calcula o argumento para B9 como `min(30.000.000, 120.000.000 / N / RPM)` em microssegundos, onde `N` é a contagem em `pai + 0x17D58`. O valor de velocidade fica em `diálogo + 0x460`, e o tempo calculado em `diálogo + 0x470`. A comparação em `0x0042F40B` evita enfileirar `0x35` se o tempo calculado coincide com o armazenado em `pai + 0x17D48`. O caminho em `0x0040D140` usa a mesma fórmula com 6.000 no divisor de RPM e também compara o tempo antes de enfileirar `0x35`.

A conversão inversa aparece em `0x0042FBB5–0x0042FC0A` e `0x0042FC6C–0x0042FCBF`: `60.000.000 / (N × tempo_us × 0,5)`, com piso de 0,01 na velocidade calculada. O objdump confirma os doubles de `0x00490C58` (60.000.000), `0x0048C098` (0,5) e `0x0048C070` (0,01). O fator 0,5 implica que o aplicativo modela o padrão completo como duas voltas. Com 40 posições e 6.000 RPM, o cálculo dá 500 µs por posição, 20 ms por padrão e contagem B9 de 12.000 no modo 1. A inicialização em `0x00428BD0` grava 40 posições e 50 µs. Para essa contagem, 50 µs equivalem a 60.000 RPM na fórmula da interface. A captura de inicialização confirma o argumento de 50 µs no USB. A duração por posição, o período de repetição e o comportamento abaixo de 20 µs ainda dependem de medição elétrica.

### Seleção de trilhas e transição para o modo rápido

O diálogo Set Parameters usa `CB_GETCURSEL` (`0x147`) em `Scope.exe:0x0042EF60`. Os índices 0, 1 e seguintes selecionam 3, 5 e 8 trilhas, respectivamente, em `pai + 0x17D6C` (`CHard + 0x17C94`). Ao confirmar 5 ou 8 trilhas, `0x0042EFE0–0x0042EFF1` eleva o tempo armazenado para 2 µs se estiver abaixo desse valor. A seleção de 3 trilhas pula essa operação. O wrapper `0x0043A0B0` passa essa contagem de trilhas à DLL junto com o tempo. Em 2 µs, a DLL codifica contagem 2 para cinco trilhas e 0 para oito. Assim, a validação do diálogo e a saturação da contagem são etapas distintas. A inclinação dos dois modos equivale a incrementos de aproximadamente 41,67 ns e 83,33 ns no argumento para aumentar a contagem em uma unidade, em regiões fora da saturação. Esses valores descrevem o encoder e não medem o clock físico.

Ao cruzar de pelo menos 20 µs para menos de 20 µs, com a saída ativa, o diálogo de RPM (`0x0042F2B0`) pede confirmação. Se o usuário recusar, o diálogo recupera o tempo anterior. Com confirmação e aquisição ativa, chama `0x00464440`, que enfileira o evento `0x26`, e desabilita um controle antes de enfileirar a alteração de tempo. No dispatcher `0x0043B2A0`, `0x26` chama `0x00442D30`, que zera o estado de aquisição em `CHard + 0x11804` e ajusta flags auxiliares conforme o modo. Esse caminho mostra uma restrição aplicada pelo software original ao entrar no modo rápido. A coexistência elétrica de geração e aquisição em cada modo ainda requer verificação no instrumento.

### Download com saída desabilitada

O mapa de mensagens MFC de `Scope.exe` contém duas entradas `WM_COMMAND` (`0x111`) em `0x0048EBA8` e `0x0048EBC0`. O ID `0x80CC` chama `0x00428CD0`, que grava zero em `pai + 0x17D50` (seletor `CHard + 0x17C78`) e enfileira `0x34` com operação 1. O ID `0x80CD` chama `0x00428D50`, que pede confirmação e, se aceita, grava o seletor escolhido e enfileira `0x34` com operação 0.

O dispatcher executa `0x00439F60` incondicionalmente dentro do ramo `0x34` (call site `0x0043BFAB`). O estado de saída em `CHard + 0x1712C` só condiciona as chamadas que desativam e restauram uma saída já ativa com intervalo inferior a 20 µs. Assim, uma vez acionado o manipulador de escrita, com a saída desativada o aplicativo segue para B7/BF/B8 sem enviar BB para habilitá-la. Isso estabelece a condição no binário. A disponibilidade visual do item de menu e a aceitação da transferência pelo instrumento ainda podem ser verificadas na captura do aplicativo.

### Rótulos do menu e correlação com o PCAP

O recurso PE `RT_MENU` de ID `0xDB`, idioma `0x0409`, contém os rótulos abaixo. Os RVAs apontam para o texto UTF-16LE em `.rsrc`. Os endereços dos manipuladores vêm das entradas `WM_COMMAND` em `.rdata`.

| Rótulo | ID | RVA do rótulo | VA do manipulador | Operação observada no binário |
| --- | --- | --- | --- | --- |
| Load From File | `0x80DD` | `0x44AE64` | `0x00428E90` | Abre arquivo local `.squ`. |
| Save to File | `0x80DC` | `0x44AE86` | `0x004291C0` | Salva arquivo local `.squ`. |
| Edit On / Edit Off | `0x80CE` / `0x80CF` | `0x44AEB6` / `0x44AEEC` | `0x00428D40` / `0x00428D30` | Comandos de edição. |
| Set Parameters | `0x80DE` | `0x44AECA` | `0x00428AF0` | Atualiza a tabela local ao confirmar. |
| Default Set | `0x80DF` | `0x44AF08` | `0x00428BD0` | Gera o padrão de 40 posições, enfileira escrita e despacha `0x80D1` (Output ON). |
| Download | `0x80CC` | `0x44AF24` | `0x00428CD0` | Enfileira escrita B7/BF/B8 com seletor zero. |
| Output ON / OFF | `0x80D1` / `0x80D2` | `0x44AF5C` / `0x44AF66` | `0x00429010` / `0x00428FC0` | Comandos de estado da saída. |
| Set Speed | `0x80D0` | `0x44AF72` | `0x00429350` | Abre o ajuste de velocidade. |
| Save Speed to device | `0x80E0` | `0x44AF8A` | `0x00429170` | Enfileira `0x38`, que chama a exportação `dsoSaveToDevice` e envia EA. |

O manipulador de atualização de Download em `0x00429A80` é apenas `ret 4`. O recurso inclui Download, mas não inclui o ID `0x80CD` do manipulador de leitura. O nome **Save Speed to device** liga EA à velocidade na interface e não demonstra que EA grave a tabela. Para a captura com saída desligada, a ação identificada no recurso é **Download**. **Default Set** aciona Output ON após enfileirar a escrita e fica fora desse ensaio.

### Arquivo local de padrão `.squ`

`Scope.exe:0x004291C0` chama o escritor `0x00463FA0` e `0x00428E90` chama o leitor `0x00461730`. As operações de arquivo têm a mesma ordem de campos e totalizam 2.926 bytes, sem preenchimento entre eles. Os endereços abaixo são offsets em relação ao objeto pai no processo.

| Offset no arquivo | Bytes | Conteúdo | Origem em memória |
| --- | ---: | --- | --- |
| `0x00` | 16 | Assinatura `HTK-DSO` em UTF-16LE, terminada em zero | Buffer local |
| `0x10` | 8 | Intervalo em µs, double IEEE 754 little-endian | `+0x17D48` |
| `0x18` | 2 | Número de trilhas, inteiro little-endian | `+0x17D6C` |
| `0x1A` | 4 | Número de posições, inteiro little-endian | `+0x17D58` |
| `0x1E` | 16 | Oito níveis iniciais de 16 bits little-endian | `+0x17D5C` |
| `0x2E` | 2.880 | 1.440 palavras de 16 bits little-endian | `+0x17206` |

O arquivo local `scope-default-40-positions.squ` (SHA-256 `686f379547a499694de8ca54d0232759b5e0f9c57ad2577708ff01acff6efea9`) confirma assinatura, tamanho, 50 µs, oito trilhas, 40 posições e oito níveis iniciais iguais a zero. As 40 palavras ativas alternam `0x0000` e `0x00FF`. As 1.400 palavras restantes são zero nesta amostra. A regra de gravação do Scope salva toda a área reservada, independentemente da contagem. Para esse arquivo, a previsão do Download é `BF 28 00` seguido de um B8 de índice 1 com 40 bytes úteis alternando `00` e `FF`. Essa previsão combina evidência de arquivo com o decompilado. A captura da seção Download confirmado verifica essa previsão no barramento.

### Cobertura adicional das capturas do workspace

O analisador `tools/usb_trace_analysis/generator.py`, executado sobre `teste.pcap` com `--bus 1 --device 2`, confirmou mais duas sequências de inicialização. Os pares OUT/IN foram 25/28, 29/32 e 33/36 na primeira sequência, e 14509/14512, 14513/14516 e 14517/14520 na segunda. Os comandos foram `B9 01 B0 04 00 00`, `B7 00` e `BB 08 00`, todos com ACK do mesmo opcode.

A inspeção com TShark dos payloads OUT do endpoint `0x02` confirmou que `teste.pcap` só contém essas ocorrências entre A1, B7, B8, B9, BA, BB, BF e EA. O mesmo filtro não encontrou nenhum desses opcodes em `.work/profile-20261122-233423/hantek.pcap`. Assim, as capturas adicionais ainda deixam em aberto a primeira observação de uma tabela enviada ou lida pelo instrumento.

### ACKs, falhas e progresso parcial

Em `HTNTLVDll.dll:0x10004630`, seletor acima de 19, falha ao abrir o dispositivo ou resposta diferente do opcode em B7/BF encerram a operação. Para cada bloco B8, a DLL escreve uma vez em `0x100048A8` e repete a leitura de um byte em `0x100048C6`. O contador é testado depois de incrementar (`0x100048CF`). Se atingir 1.001 leituras, o ramo retorna falha antes de testar o byte dessa última leitura. O índice só avança após ACK B8. Esse laço repete leituras, sem retransmitir o bloco ou enviar rollback para os blocos anteriores.

O helper `0x10002A80` usa `ReadFile` com I/O sobreposto e uma espera de 1.000 ms. Esse valor é da espera no helper, e não uma medição do tempo total do Download. O wrapper de Scope em `0x00439F60` descarta o retorno de `dsoHTMiniFlash`. Pelo caminho analisado, uma interface que pareça ter concluído o Download é evidência insuficiente de sucesso. Para medir aceitação no PCAP, contar cada B8 confirmado e registrar em qual índice a conversa parou. Após falha parcial, o conteúdo que o dispositivo preserva continua desconhecido.

No ramo BA, após o ACK de B7, a DLL zera o buffer antes de cada leitura, ignora o retorno de `0x10002A80` e usa o comprimento da primeira resposta para controlar a cópia. Assim, uma leitura que não preencha o buffer pode ser interpretada como tabela vazia no primeiro bloco, ou como posições zeradas em uma continuação. O ramo marca sucesso em `0x100047AA`. Para validar uma leitura física, exigir respostas completas de 64 bytes e comparar o conteúdo com um padrão conhecido. O decodificador offline rejeita comprimento zero, contagem acima de 1.440 e listas com frames ausentes ou excedentes. A camada de leitura precisará confirmar o comprimento real antes de entregar cada array ao decodificador.

### Quantização do editor gráfico

O manipulador de movimento em `Scope.exe:0x00429410` (RVA `0x29410`, associado a `WM_MOUSEMOVE` na entrada `0x0048EBD8`) usa `PtInRect` para localizar a trilha sob o cursor. Dentro do retângulo, o índice é a divisão inteira `N × (x − esquerda) / (direita − esquerda)`, onde `N` vem de `pai + 0x17D58`. A rotina de edição pontual em `0x004284B0` também usa a escala horizontal em posições. O movimento de edição interpola preenchendo todas as posições entre o índice anterior (`editor + 0x5B94`) e o atual (`editor + 0x5B98`), inclusive, mesmo quando o cursor salta vários índices.

O nível vem da metade vertical da trilha. Acima ou sobre a linha média, a rotina faz OR com `1 << trilha`. Abaixo, limpa esse bit com AND. Em ambos os casos preserva os demais bits da palavra em `pai + 0x17206 + 2 × posição`. Por exemplo, em uma tabela de 40 posições com largura de 400 pixels, um arraste da coluna 30 à 52 em relação à borda esquerda cobre os índices 3 a 5. Uma sequência de três posições altas terá duração nominal de três vezes o argumento de tempo do padrão. O fluxo gráfico edita estados em uma grade compartilhada e essas rotinas não escrevem uma duração individual por posição. A conversão de largura pelo diálogo numérico ainda requer uma referência própria.

### Significado dos campos do diálogo Set Waveform Parameters

O recurso inglês `RT_DIALOG` de ID `0xE4` começa no RVA `0x4437D0` de Scope.exe. O DDX em `0x0042EBF0` e os manipuladores de inicialização (`0x0042ED00`) e confirmação (`0x0042EF60`) ligam os rótulos aos campos usados para montar a tabela.

| Rótulo | Controles | Significado no binário |
| --- | --- | --- |
| Pulse | Rótulo `0x560`, caixa de texto `0x566` | Contagem total de posições, de 1 a 1.440. O campo é `diálogo + 0x280` e segue para BF. |
| Wave Num. | Rótulo `0x567`, combo `0x568` | Quantidade de trilhas. A seleção é convertida em 3, 5 ou 8. |
| Start Level | Rótulo `0x562`, combo `0x563`, botões `0x565` e `0x564` | Seleção de trilha e nível inicial. `0x0042F080` consulta o bit da trilha na primeira palavra para atualizar o estado visual dos botões. A confirmação copia os níveis locais de `diálogo + 0x390` para o vetor em `pai + 0x17D5C`. |

Ao confirmar, `0x00428AF0` reconstrói o padrão alternado por meio de `0x0043A160`. Assim, Pulse define o comprimento da tabela. A largura de um pulso no desenho é dada pelas posições consecutivas no mesmo nível, conforme a quantização acima. O diálogo `0xE4` não contém um campo numérico de largura individual.

### Captura do aplicativo original com Download confirmado

O PCAP `scope-generator-40-and-300-positions.pcapng.gz` (SHA-256 `a9ccc9ac9540aeee82604251749473ae60f4c55bdaef0d5b15e96791bd72af35`) está arquivado com os padrões SQU em [evidence/generator](evidence/generator/README.md). O analisador foi executado com `--bus 1 --device 2`. Cada comando abaixo recebeu um ACK de um byte correspondente, três quadros após o OUT.

| Posições | B7 OUT | BF OUT | B8 OUT | Correspondência com arquivo |
| ---: | ---: | --- | --- | --- |
| 40 | 204812 | 204816 (`BF 28 00`) | 204820 | `scope-default-40-positions.squ` |
| 40 | 217704 | 217708 (`BF 28 00`) | 217712 | Mesmo padrão de 40 posições |
| 300 | 416048 | 416052 (`BF 2C 01`) | 416056, 416060, 416064, 416068, 416072 | `scope-edited-300-positions.squ` |

A concatenação das áreas úteis B8 coincide byte a byte com o byte baixo de cada palavra ativa nos arquivos indicados. Os últimos blocos dos três Downloads têm 22, 22 e 10 bytes de preenchimento zero, respectivamente. O padrão de 300 posições tem quatro blocos completos de 62 e um de 52 posições. `scope-edited-100-positions.squ` contém 100 posições e 100 µs, sem BF de 100 posições observado. A captura confirma aceitação no protocolo de pelo menos 300 bytes úteis no slot 0. As capturas de 1.440 posições estão nas seções finais. A leitura BA continua pendente.

O último BB confirmado anterior aos três Downloads indica saída habilitada (`BB 08 01`). Portanto, essa captura não verifica a transferência física com saída desligada. Também aparecem B9 em modo 1 com contagem 2.400 (100 µs), e EA com ACK nos quadros 414124/414127. O ACK de EA estabelece que o comando foi aceito e não determina a persistência ou o conteúdo gravado. As capturas de tela mostram oito trilhas, uma grade de 0° a 720° e os dois cursores angulares. Como o CH1 estava ligado ao sinal de calibração na configuração relatada, o traço analógico não foi usado como medição da saída digital.

### Latência do Download na captura USB

Os tempos abaixo foram calculados com `frame.time_relative` do TShark, nos pares OUT/IN da tabela anterior. São intervalos observados pelo USBPcap entre a submissão do comando e a conclusão da leitura do ACK.

| Posições | B7 OUT → último B8 ACK | B8 final OUT → ACK |
| ---: | ---: | ---: |
| 40, primeiro Download | 158,101 ms | 156,704 ms |
| 40, segundo Download | 148,831 ms | 147,404 ms |
| 300 | 159,487 ms | 156,832 ms |

No padrão de 300 posições, os quatro ACKs B8 intermediários levaram 0,255–0,347 ms cada. O último OUT (416072) teve conclusão USB após 0,143 ms (416073). O host submeteu a leitura do ACK 0,018 ms depois (416074), e ela ficou pendente por 156,671 ms até a conclusão (416075). A espera final concentra mais de 98% do tempo dos três Downloads. Isso localiza a demora na conclusão da transação de leitura observada pela pilha USB. A captura sozinha não separa processamento interno do instrumento, atraso do controlador USB e atraso de conclusão no driver, nem identifica o meio de memória.

### Aquisição com a saída habilitada no protocolo

No mesmo PCAP, o ACK de `BB 08 01` em 411403 (117,150363 s) precede o Download de 300 posições. O próximo comando de estado de saída é `BB 08 00` em 429680, confirmado em 429683 (131,529700 s). A janela observada entre os ACKs dura 14,379337 s. Entre eles, o último B8 é confirmado em 416075 e o aplicativo envia `A4 01` em 416088, 1,422 ms depois, com ACK em 416091. O poll `A5 5A` retorna `A5 01` em 416099 e `A5 02` em 416107. Filtrando de 416076 a 429675, há 340 respostas `A5 02` no barramento 1, dispositivo 2, endpoint `0x81`.

Isso demonstra que o instrumento continuou respondendo ao início e às consultas de aquisição com a saída configurada como ativa no modo B9 de 100 µs. Nesse trecho não aparecem cargas IN de amostras de 64 bytes ou mais no endereço filtrado. A correspondência elétrica com o padrão, a repetição sem tráfego USB e a simultaneidade com leitura de amostras ainda exigem medição com uma saída digital identificada.

### Alteração de temporização sem Download na captura

No barramento 1, dispositivo 2, o Scope configurou 50 µs em `B9 01 B0 04 00 00` (102024/102027), selecionou o slot 0 e habilitou oito saídas com `BB 08 01` (102032/102035). Em 130866 enviou `B9 01 60 09 00 00`, alterando a contagem de 1.200 para 2.400 (100 µs na fórmula do aplicativo). O ACK chegou em 130869, 0,552 ms após o OUT. Entre a habilitação e o início do Download em 204812, essa alteração aparece sem transações B7, BB, BF ou B8 associadas. O primeiro B7 do Download seguinte ocorre 18,134 s depois da alteração.

A captura confirma em modo 1 que o instrumento aceita alterar a temporização com a saída configurada como ativa, sem desligá-la no protocolo e sem retransmitir a tabela. A observação no USB ainda não determina o instante em que a alteração aparece nos pinos nem se o firmware preserva a fase.

### Identificação do instrumento na captura do gerador

O descritor USB do quadro 8 identifica `0783:5725` com `bcdDevice = 0x0200`. No mesmo barramento e endereço dos Downloads, o quadro 1849 envia `E9`, e o quadro 1852 retorna `01 09`. Pela exportação `dsoGetARMVersion` (`HTNTLVDll.dll:0x10003CE0`), esses bytes identificam o firmware ARM 1.9. Assim, a aceitação de 300 posições e o tempo do ACK final registrados acima se aplicam a essa combinação observada. O descritor USB não identifica por si só a revisão da placa. A comparação entre revisões continua pendente.

Das 21 capturas locais da referência independente `hantek-1008c/evidence/windows-usbpcap`, duas contêm, juntas, três respostas de dois bytes logo após E9 no mesmo barramento e endereço. Todas retornam `01 09`. Na captura `20260829_Hantek1008_Startup_Filtered_Dev15.pcapng.gz`, o descritor no quadro 2 traz `bcdDevice = 0x0200`, e E9 e sua resposta estão nos quadros 1763 e 1766. Assim, as capturas independentes com identificação disponível mostram a mesma versão ARM e não permitem delimitar diferenças de capacidade entre revisões.

### Enquadramento da exportação A1

Em `HTNTLVDll.dll:0x100035C0`, a contagem original `N` entra no cabeçalho como `N−1` em little-endian com o bit 15 ligado. A DLL arredonda a área de dados para um múltiplo de 64 **palavras**, preenchendo as palavras adicionais a partir do último valor de entrada. Cada palavra mantém 12 bits de valor, recebe o bit 12 conforme a fase calculada pela DLL e recebe o bit 13 até o penúltimo valor original, inclusive. A transmissão divide a área em blocos de 64 **bytes**, equivalentes a 32 palavras por bloco, sem índice B8. Ao final envia outro A1 com o bit 15 limpo.

O cabeçalho e cada bloco são seguidos de leitura de um byte. A rotina testa o retorno do helper de leitura para os blocos, sem comparar o conteúdo com o opcode A1. Após o A1 final, fecha o handle sem ler uma resposta nesse fluxo. Por exemplo, 63 palavras originais dão cabeçalhos `A1 3E 80` e `A1 3E 00`, com dois blocos de 64 bytes entre eles. Essa é uma previsão estática. O Download do editor de 63 posições usa `BF 3F 00` e dois blocos B8 indexados, com layout e confirmação distintos.

### Download de 1.440 posições confirmado

Em `scope-generator-1440-output-state-unknown.pcapng.gz` (SHA-256 `33b8519dec8137c24bc2122c35570945307f00cc17275205adada6710505aa27` do PCAPNG descompactado), o barramento 1 e dispositivo 2 confirmaram `BF A0 05` nos quadros 131697/131700. Os 24 blocos B8 receberam ACK. O último, com 14 posições úteis e 48 bytes de preenchimento zero, foi enviado no quadro 131793 e confirmado em 131796. O SHA-256 dos bytes úteis coincide com o do padrão sintético de 1.440 posições. A captura demonstra aceitação de pelo menos 1.440 posições pelo protocolo USB. O estado inicial de saída permanece indeterminado no PCAP, pois não há BB registrado para o dispositivo. A leitura de volta ainda é necessária para comprovar o conteúdo acessível após a transferência.

### Download de 1.440 posições com a saída desligada

Em `scope-generator-1440-output-off.pcapng.gz` (SHA-256 `0774a28a3f24d1705a3d7d73275c2efa1ac863e5f7cebd952965426dc95d880b`), o Hantek no barramento 1, endereço 2, confirma `BB 08 00` nos quadros 33/36 e `BF A0 05` nos quadros 30013/30016. Os 24 blocos B8 receberam ACK, inclusive o último em 30109/30112. Não há BB de habilitação nem solicitação BA para esse dispositivo na captura. Os bytes úteis coincidem com o padrão sintético de 1.440 posições. E9 retorna `01 09` no quadro 1800, identificando firmware ARM 1.9. O PCAPNG foi arquivado sem alteração dos quadros. Os hashes das capturas são do conteúdo descompactado.

## 11. Síntese das conclusões e respostas aos critérios da G08

Esta análise consolida as respostas formais exigidas pela tarefa **G08**:

### 11.1. Quanto cabe no padrão confirmado
- **Limite do editor e aplicação:** 1 a 1.440 posições. O aplicativo host aloca `0xB40` (2.880) bytes em `CHard+0x1712E` para até 1.440 palavras de 16 bits (cada palavra armazena a máscara de 8 bits D0..D7 no byte inferior e zero no byte superior).
- **Limite do protocolo USB:** O enquadramento `0xBF` aceita contagem little-endian de 16 bits. Os blocos `0xB8` transportam 62 posições úteis por bloco (com cabeçalho de opcode e índice sequencial de 1 a 24). O padrão de 1.440 posições consome exatamente 24 blocos `0xB8` ($23 \times 62 + 14 = 1.440$ posições úteis, com 48 bytes zerados de padding no último pacote de 64 bytes).
- **Evidência física USB:** Capturas com firmware ARM 1.9 comprovaram transferências bem-sucedidas com ACK completo para padrões de 40, 300 e 1.440 posições, tanto com a saída previamente habilitada quanto com a saída desabilitada (`BB 08 00`).
- **Memória física:** O teardown identifica um STM32F103C8T6 e um HC244 na revisão observada. A alocação da tabela pelo firmware permanece desconhecida.

### 11.2. Por quanto tempo toca e modelo de relógio
- **Duração do padrão:** $T_{\text{pattern}} = N \times t_{\text{pos}}$, onde $N \in [1, 1440]$ e $t_{\text{pos}}$ é a temporização por passo em microssegundos.
- **Faixa de temporização $t_{\text{pos}}$:** de $1\,\mu\text{s}$ a $30.000.000\,\mu\text{s}$ (30 segundos por passo).
- **Aritmética do timer de hardware (`0xB9`):**
  - **Modo normal ($t_{\text{pos}} \ge 20\,\mu\text{s}$):** Flag `1`, contagem de ticks de timer $T = \text{trunc}(24 \times t_{\text{pos}})$. Cada incremento de 1 tick corresponde a $\approx 41,67\,\text{ns}$ ($1 / 24\,\text{MHz}$).
  - **Modo rápido ($t_{\text{pos}} < 20\,\mu\text{s}$):** Flag `2`, contagem de ticks $T = \max(0, \text{trunc}(12 \times t_{\text{pos}} - \text{correção}))$, com correções de atraso de chaveamento:
    - 3 trilhas ativas: correção = $14,68$
    - 5 trilhas ativas: correção = $22,00$
    - 8 trilhas ativas: correção = $32,98$
- **Modelo automotivo (720° / ciclo de 4 tempos de 2 voltas):**
  $$t_{\text{pos}} = \min(30.000.000, 120.000.000 / (N \times \text{RPM}))$$
  $$\text{RPM} = \frac{60.000.000}{N \times t_{\text{pos}} \times 0,5}$$
- **Frequência resultante:** A frequência do ciclo completo é $f_{\text{pattern}} = 10^6 / (N \times t_{\text{pos}})\,\text{Hz}$. A frequência de emissão de passos é $f_{\text{step}} = 10^6 / t_{\text{pos}}\,\text{Hz}$.

### 11.3. Como repete e autonomia de streaming
- **Repetição:** BF/B8 carrega a tabela e BB solicita a ativação. A repetição elétrica, a autonomia sem reenvio e o mecanismo interno seguem pendentes de comprovação.
- **Concorrência com aquisição:** As capturas mostram comandos de aquisição durante a sessão do gerador. A coexistência elétrica permanece pendente.
- **Persistência (EA):** O original chama EA na operação de salvar velocidade. A persistência após ciclo de alimentação permanece desconhecida.
- **Readback (BA):** O caminho de leitura do original usa blocos de até 64 bytes, com a contagem nos primeiros dois bytes da resposta inicial.

### 11.4. Dúvidas restantes para verificação na bancada (G31)
- Medição instrumental de tempo de subida/descida (rise/fall time), atraso de propagação e skew entre as trilhas D0..D7 sob diferentes cargas elétricas.
- Jitter elétrico do timer interno do STM32 nos modos 1 e 2.
- Retenção do padrão após desligar a alimentação, em ensaio autorizado separadamente.

Os arquivos originais teste3.squ (SHA-256 884fabff438d1b914d1199ccfa4a32c5d1345389f4c2a954aec0b041d4d403c2) e teste4.squ (0a4a6c042a9e5a550e5e81b87b346b548c2cfc11cd5a8a7999c73d6841088db9) também têm 2.926 bytes e oito níveis iniciais zerados. O LibreScope preserva agora os oito valores do offset 0x1E na importação e gravação SQU. A regressão sintética verifica palavras não zero, ordem little-endian e preservação no modelo. O conteúdo enviado no protocolo permanece determinado pelas posições ativas. O efeito elétrico dos níveis iniciais não foi verificado.

Na revisão f11ac88, o caminho de produção DigitalPatternModel::load_squ_file e save_squ_file regravou as três amostras originais byte a byte no WSL2. hantek_save_generator_screen.squ tem 40 posições e passo de 50 µs. teste3.squ tem 100 posições e teste4.squ tem 300, ambos com passo de 100 µs. Os SHA-256 das cópias coincidiram com os originais. Probe local em .work/test-real-squ-roundtrip.cpp.

Na revisão b21f150, Windows x64 MinGW 13.1 / Qt 6.7 passou nos testes de formatos legados, padrão digital, backend do gerador e documento de sessão. O probe com a gravação atômica regravou os três SQU originais com SHA-256 idênticos também no Windows. O teste do backend usa simulação e transporte mock; a validação elétrica segue pendente.

### Leitura física do padrão de 1.440 posições

No WSL2 via USB/IP, uma sonda ligada ao backend LibreScope abriu o Hantek em duas sessões e chamou somente a leitura de padrão do gerador, que seleciona o slot 0 com B7 e lê via BA. A sonda não enviou BF, B8, B9, BB nem EA. As duas leituras retornaram os mesmos 1.440 bytes, SHA-256 3c59f83eb9869e5bfba876cf75d707272521983dbb2b718712c774d3b88892f1. A sequência inteira correspondeu à fórmula do padrão sintético de 1.440 posições publicado acima, incluindo todas as fronteiras de pacote. O ensaio confirma o conteúdo acessível no aparelho nesse momento. A origem temporal desse conteúdo e a persistência após desligamento não foram aferidas. Sonda e dumps em /var/tmp/librescope-generator-ba-J5qsyZ.

A instrumentação de libusb no mesmo Hantek mostrou 22 leituras passivas expirando, com 11,097 s acumulados, e 23 comandos BA. Depois de reaproveitar o modo solicitado para o restante da leitura, os mesmos 23 comandos BA retornaram os 1.440 bytes idênticos com uma única espera passiva de 505 ms. O backend ainda tenta aceitar continuações espontâneas ao iniciar cada readback. TestGeneratorBackend passou no WSL2. Traços em /var/tmp/librescope-generator-ba-J5qsyZ.

No WSL2 com o daemon atualizado, duas solicitações generator_readback pelo socket local retornaram 1.440 posições em 782 e 554 ms. As duas respostas coincidiram com a fórmula do padrão sintético e com o hash da sonda direta. O primeiro pedido inclui a abertura do dispositivo USB. O cliente enviou somente configure para selecionar o backend USB e generator_readback. Respostas e log em /var/tmp/librescope-generator-service-thLXAU. O ensaio valida o IPC usado pela GUI, sem interação visual.

O smoke Qt --exercise-service-generator-readback abriu o painel do gerador em modo Serviço e acionou Ler para o editor no WSL2 offscreen com Hantek físico. A interface recebeu estado device_reported e o editor apresentou as 1.440 posições do padrão conhecido, conferidas bit a bit nas oito trilhas. O teste não acionou a saída. Log do daemon em /var/tmp/librescope-generator-qt-DLpDVj.

Em nova sessão física no WSL2, a sonda conferiu o padrão existente de 1.440 posições, confirmou o desligamento da saída e reenviou exatamente a mesma tabela com passo de 100 µs. O backend confirmou os ACKs de BF, 24 comandos B8 e B9. A leitura BA posterior coincidiu byte a byte com a anterior. O traço registra um único BB, de desligamento, e nenhum EA. O passo anterior não é informado por BA. Fonte e traço em /var/tmp/librescope-generator-upload-WtTaWe.

Com o mesmo padrão físico e a saída desligada, a sonda alterou o passo de 100 para 125 µs, repetiu 125 µs e restaurou 100 µs. Cada mudança enviou um único B9 de seis bytes e recebeu ACK B9 de um byte, sem BF/B8. A repetição não enviou comandos do gerador; houve apenas um F3 de manutenção no intervalo marcado. A leitura BA final confirmou os 1.440 bytes. O ensaio verifica o tráfego e os ACKs, com período e fase elétricos ainda pendentes. Traço em /var/tmp/librescope-generator-b9-1egYob.
