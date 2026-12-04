# Incertezas, Lacunas e Hipóteses Pendentes

Este documento registra os pontos que ainda dependem de confirmação adicional, experimentos diferenciais ou testes de bancada.

---

### Lacuna L-001: Mapeamento Completo de Índices de Base de Tempo (`rate_code`)
- **Estado Atual:** Observado que `dsoSetSampleRate` envia `[0xA3, rate_code]`.
- **Dúvida:** Quais são os valores numéricos exatos de taxa de amostragem em Sa/s (ex: 440 kSa/s em 1 canal, 100 kSa/s, etc.) associados a cada código inteiro de 0 a 0x1F?
- **Hipótese:** Tabela de lookup em `Scope.exe` em `0x00491...` contém os divisores de clock e frequências correspondentes.
- **Experimento Proposto:** Extrair a tabela estática de strings e valores double em `Scope.exe` associados ao seletor de base de tempo da GUI.

---

### Lacuna L-002: Tabela de Calibração de Fábrica na EEPROM do Aparelho
O hardware devolveu cinco tabelas pelos comandos de leitura descritos em EV-013. O endereço físico e a tecnologia da memória ainda não foram verificados. Na faixa de ±20 V, a conversão genérica do CH1 mediu 2,21 Vpp para a referência nominal de 2,0 Vpp.

Em `Scope.exe:0x00406910`, o código subtrai um offset e chama `0x00406380`. Esta segunda função seleciona trechos de interpolação com base no sinal, na faixa e em pontos de calibração por canal. Aplicar um único fator ou assumir a ordem das faixas na tabela pode introduzir erro de escala. Na chamada em `0x0043E923`, o offset vem de `base+0x118AA+2*(8*faixa+canal)`. Na inicialização em `0x00435020`, o aplicativo comuta as entradas para GND, calcula médias por canal em três configurações e grava 24 valores a partir de `base+0x118BA`. O estado de GND é liberado antes de ler a tabela de amplitude em `base+0x17DF8`. O ganho linear inicial calculado em `0x004378D0` usa uma entrada da tabela em `base+0x118EA`; a correção posterior pode depender da polaridade e amplitude. Esses dados explicam por que ler B5/B6 por si só é insuficiente para reproduzir a conversão do Scope. A validação por faixa ainda requer sinais de amplitude e zero conhecidos. A conversão em volts do LibreScope permanece nominal.

No PE32 de SHA-256 `aada415a9b864592ce670bca061e23dd4e2ef46a319b03713a07e63d3903dab9`, o chamador em VA `0x0043E8DC` passa `base+0x17DF8` como ponteiro dos pontos de amplitude. Em `0x00406389`, a IAT `0x00486200` resolve `_dsoGetRealVoltDIV@4`. O caminho amostra a amostra subtrai o zero em 16 bits, passa o resultado à rotina por trechos em `0x00406380` e estende o retorno de 16 bits com sinal. Em `0x00406A39`, multiplica esse retorno pelo Float32 de `dsoGetVoltZoom` (IAT `0x004861FC`), trunca para inteiro e armazena a palavra de 16 bits. A variante em `0x004069DE` ainda nega a palavra antes de armazenar. O caminho observado chama a interpolação local. A exportação `dsoGetAmpCalData` analisada na DLL não consta na tabela de importações dessa cópia do Scope.exe.

Nos PCAPs do software oficial, três ciclos F5–F6 permitem medir o zero interno diretamente no barramento. Os comandos de início e fim estão nos frames 61–1773 e 21221–22869 de `captura1.pcapng` e 13714–15378 de `captura2.pcapng`. Em cada ciclo, AA habilitou oito canais, A3 selecionou 0x11 e A2 aplicou sucessivamente os códigos 1, 2 e 3 aos oito canais. Para reproduzir a média, concatene os dados A6 dos bancos 2 e 3 até o comprimento de cada C6 (big-endian), descartando o preenchimento do último pacote. Interprete os 8000 bytes como 4000 palavras little-endian e faça a média de cada oitava palavra a partir do índice do canal.

| Faixa CH1 | Primeiro ciclo | Segundo ciclo | Terceiro ciclo | Offset lido em B5 |
|---|---:|---:|---:|---:|
| ±400 mV | 1912,9 | 1913,2 | 1911,2 | 1909 |
| ±2,5 V | 1942,3 | 1942,3 | 1940,7 | 1939 |
| ±20 V | 2008,2 | 2008,1 | 2006,4 | 2005 |

Cada média resume 500 amostras físicas por canal. A equivalência numérica com a média calculada pelo Scope sobre seu buffer de 4000 pontos por canal ainda depende da reconstrução desse buffer. O resíduo também varia por canal. Em ±20 V, o terceiro ciclo deu 1989,8 no CH8 frente a 2014 em B5, diferença de −24,2 contagens. Esse ensaio verifica o zero interno nesta unidade. A escala em volts por contagem e a interpolação de ganho exigem referências externas de amplitude conhecida.

Uma leitura de diagnóstico no Windows, com o Hantek conectado via WinUSB, retornou firmware ARM 1.9 e palavra de temperatura de calibração 1764. Cinco consultas de temperatura em intervalos de aproximadamente 250 ms retornaram 21,686 na conversão atual do protocolo. A unidade física e a relação entre a palavra de calibração e o ganho/offset ainda precisam de validação independente. Fonte e log em `.work/calibration-temperature-current/`.

Como teste da hipótese de usar apenas o ganho linear de Scope.exe 0x004378D0, tomamos os valores B6 de CH1 para os códigos de faixa 2 e 3 (139 e 505). Multiplicar a escala nominal por 205,2/139 e 513/505, respectivamente, transforma os patamares físicos de 1685 e 196 contagens em 3,109 e 1,991 Vpp. Antes desses fatores, as escalas nominais deram 2,106 e 1,960 Vpp para o mesmo sinal. A razão entre as estimativas piora de 1,075 para 1,562 com a hipótese linear. O teste rejeita aplicar isoladamente esses fatores às escalas nominais. A correção por amplitude e polaridade e a escala usada pelo Scope ainda precisam ser reconstruídas e validadas. Amostras em `.work/relative-gain-20261123-085449/summary.txt`.

O caminho de exibição em Scope.exe 0x00406910 aplica `dsoGetVoltZoom` ao inteiro corrigido por 0x00406380 antes de armazená-lo como amostra de 16 bits, com inversão opcional. Na DLL, `dsoGetVoltZoom` (0x100045C0) devolve fatores de zoom por índice de V/div. Para os índices 2, 3 e 4, todos na faixa física A2=2, os fatores são 10, 5 e 2,5. Para os índices 5, 6, 7 e 8, todos na faixa física A2=3, são 10, 5, 2,5 e 1. O resultado dessa função varia com o zoom de exibição dentro da mesma faixa física. Para reconstruir volts, é necessário seguir o uso dessa amostra de 16 bits até o cálculo de medida ou exportação.

O cálculo de Vpp em Scope.exe 0x0044C500 chama `MeasDll.dll!CalVpp` (0x10001830). A DLL retorna a diferença entre máximo e mínimo de 16 bits multiplicada por `8 * Vdiv / 4095`. O chamador lê Vdiv da tabela de doubles em `base+0x11600+8*índice`, com o índice do canal obtido em 0x004380D0. Depois, 0x00437660 formata o resultado usando a configuração do canal lida em 0x00438010. Essa fórmula fornece a escala da rotina de Vpp. Ainda falta conferir os valores da tabela e a origem do par máximo/mínimo para reproduzir a medição de ponta a ponta.

O construtor CHard em 0x00434170 inicializa a tabela em 0x11600 com os valores 10, 20, 50, 100, 200, 500, 1000, 2000 e 5000 nos índices 0–8. A formatação em 0x004376C0 apresenta valores entre 1 e 1000 como mV e divide por 1000 ao passar para V. Para os índices 2–4, o produto da tabela com dsoGetVoltZoom é sempre 500 mV. Para 5–8, é sempre 5000 mV. Assim, antes do arredondamento para a amostra de exibição, a escala de Vpp por contagem já corrigida é aproximadamente 0,977 mV em A2=2 e 9,768 mV em A2=3 (sem fator adicional de sonda). Isso explica por que multiplicar a escala nominal pelo ganho linear isolado não reproduz o caminho do Scope. Ainda falta confirmar a origem do máximo e do mínimo usados na chamada.

O par usado por CalVpp vem de MeasDll.dll!PreMeas (0x10001240), chamado em Scope.exe 0x0044CDF8. Para cada canal ativo, PreMeas produz as listas de extremos em `medição+0xC8+10*canal` e `medição+0x122+10*canal`. CalVpp lê o primeiro elemento das duas listas. O ponteiro de entrada de PreMeas vem de `CHard+0x17EE0+0xA0*canal`. Na chamada de correção em 0x0043E923, o objeto do canal começa quatro bytes antes desse campo. O caminho direto de 0x00406910 grava no buffer apontado por esse campo após subtrair o zero, aplicar a correção por faixa e multiplicar por dsoGetVoltZoom. Assim, nesse caminho, os extremos de Vpp são calculados sobre as amostras corrigidas e convertidas para inteiros de 16 bits. A verificação numérica contra o Scope real continua pendente.

Uma aplicação offline dos trechos relevantes de 0x00406380 às medianas de patamar CH1 (1921/3606 e 1986/2182) estimou 2,173 Vpp em A2=2 e 1,934 Vpp em A2=3, usando os zeros B5 de 1939 e 2005. Em A2=2, as duas entradas após subtrair o zero caem nos trechos com ganhos −205/−124 e 820,8/623. Em A2=3, ambas usam 513/505. O cálculo trunca a contagem corrigida e aplica 4/4095 e 40/4095 V por contagem corrigida, respectivamente. Com os zeros de GND aproximados a 1942 e 2008, o resultado foi 2,174 e 1,934 Vpp. O desvio entre faixas segue perto de 12,4%. Esse ensaio usa patamares, sem reconstruir a interpolação do buffer ou reproduzir a medição de extremos do aplicativo. Ainda falta confronto com uma leitura direta do Scope e uma referência externa rastreável.

Nas capturas de tela 11, 12 e 13 fornecidas pelo usuário, o Scope aparece conectado, com CH1 a 5 V/div e sonda x1. A contagem de pixels amarelos encontrou os patamares dominantes em y=94 e y=155 nas três imagens. A altura de 1249 pixels para oito divisões implica aproximadamente 1,95 Vpp no desenho. A estimativa fica próxima dos 1,934 Vpp calculados offline para A2=3, mas os screenshots e os bancos pertencem a sessões diferentes. A comparação é de geometria da tela. Ainda falta uma leitura numérica simultânea do Scope e uma captura USB pareada para validar a reconstrução.

A captura de tela 13 foi salva às 18:26:43, durante captura1.pcapng, iniciada às 18:24:38 no mesmo fuso. Num intervalo de ±2 s em torno desse horário, extraímos 29 janelas completas de 8000 bytes dos bancos 2 e 3, entre os frames de término 223500 e 239452. A configuração era A0=08, A3=14 e A2=03 nos oito canais. Os patamares dominantes de CH1 foram 2007 e 2203 contagens (21 janelas). Com zero de 2005 ou 2008, ganho 513/505 e escala de 40/4095 V, a estimativa do patamar foi 1,944 Vpp, frente a 1,954 Vpp extraídos da geometria da tela. Esse pareamento por horário associa a imagem à sessão USB, mas não identifica o quadro exato renderizado nem substitui a leitura numérica de Vpp. A comparação vale para A2=3 e 5 V/div.

Nas mesmas 29 janelas do PCAP, usar os extremos de CH1 no banco bruto, em vez dos níveis medianos dos patamares, produz estimativas entre 2,100 e 2,159 Vpp, mediana 2,139 Vpp. O cálculo usa zero 2008, ganho 513/505 e escala de 40/4095 V por contagem corrigida. Os mínimos brutos variaram entre 1994 e 2002 e os máximos entre 2208 e 2216. A diferença em relação à estimativa visual de 1,954 Vpp separa a altura entre patamares do resultado esperado de uma medição sensível aos extremos. Para prever a leitura numérica do Scope ainda é preciso verificar os extremos após sua reconstrução de amostras.

Na DLL, dsoHTMiniReadNormalData (0x10004A60) lê 4000 palavras de transporte e separa canais copiando uma palavra a cada passo de largura física. A rotina substitui o primeiro zero após a amostra inicial pelo valor anterior, uma vez por canal, e troca palavras em pares no caso de um canal com A3 abaixo de 0x18. Ela não interpola nesse estágio. dsoSoftCopy (0x10007D70), chamado mais adiante no Scope, também copia inteiros de 16 bits de um trecho a partir de um deslocamento. Ainda é preciso conferir o comprimento e a seleção de janela entre esses dois estágios e PreMeas para saber quais extremos sobrevivem ao processamento.

No código de máquina da DLL, 0x10001679 inicializa o par de entradas 0x14/0x15 com 0x0EA6/0x0E77 e 0x100016BF lê a palavra indexada. Para A3=0x14 e oito canais, dsoHTMiniReadNormalData divide 3750 por 8 e copia 468 pontos por canal do buffer de 4000 palavras. Com o relógio estimado de 75 kSa/s agregados, esse prefixo contém 49,92 períodos da referência de 1 kHz, consistente com a janela de aproximadamente 50 períodos da imagem 13. Usar todos os 500 pontos por canal do transporte inclui amostras que a DLL descarta nesse caminho. A seleção subsequente do Scope ainda precisa ser verificada.

Repetindo o cálculo de extremos das 29 janelas sobre os primeiros 468 pontos de CH1, duas janelas mudaram. A maior diferença em relação aos 500 pontos foi 9,77 mV, equivalente a uma contagem corrigida. A mediana permaneceu em 2,139 Vpp. Para este sinal, o recorte da DLL sozinho não explica a diferença entre o cálculo pelos extremos e a altura dos patamares na tela.

No caminho normal de Scope.exe 0x0043E3A0, a chamada em 0x0043E443 passa à DLL o bloco CHard+0x170B0. O campo +0x44 preenchido pela DLL coincide com CHard+0x170F4. Para A3=0x14, o ramo a partir do teste de A3 mantém esse comprimento, copia-o para o campo por canal CHard+0x17EE4+0xA0*canal e chama a correção com a mesma contagem. A etapa dsoSoftCopy pertence ao ramo A3 abaixo de 0x10. PreMeas lê a contagem por canal por meio de 0x00438080. Essa cadeia confirma o comprimento de 468 pontos no caminho normal da captura pareada. A leitura numérica do Scope ainda não foi observada diretamente.

Para os primeiros 468 pontos das 29 janelas pareadas, todos os valores de CH1 ficaram acima do primeiro limiar não linear de A2=3 após subtrair qualquer zero inteiro entre 2005 e 2009. Repetir a correção linear e truncar cada amostra para inteiro antes de calcular os extremos produziu exatamente o mesmo Vpp em cada janela para os cinco zeros, com mediana de 2,139 Vpp. A incerteza de zero nesse intervalo não explica a diferença entre extremos e patamares.

Para reproduzir a comparação linear de A2=3 nos frames associados à imagem 13, execute `python tools/usb_trace_analysis/triggered_amplitude.py captura1.pcapng 222981 239457 --lanes 8 --points 468 --zero 2008 --gain 1.015841584158416 --volts-per-count 0.009768009768009768`. O CSV lista o frame final e as estimativas por patamar e extremos. O script usa bancos 2 e 3 completos do dispositivo 2 e recebe os parâmetros de calibração como entrada. Ele não implementa as correções não lineares do Scope.

---

### Interpolação no código de faixa 1

No mesmo PE32, o ramo `0x00406526–0x004066B9` usa seis pontos da tabela de amplitude. Para o canal de índice zero `ch`, os índices de palavra são `ch+4, ch+12, ch+20` no lado positivo e `ch+28, ch+36, ch+44` no negativo. As comparações e a extensão para a aritmética tratam cada ponto como Int16. As constantes Float32 em `0x00489B28`, `0x00489B34`, `0x00489B38`, `0x00489B40`, `0x00489B4C` e `0x00489B5C` valem, respectivamente, 308, 1026, 1642, −308, −1026 e −1642.

Para dois pontos adjacentes `p1, p2` com alvos `t1, t2`, o ramo comum em `0x00406598` interpola o ganho entre `t1/p1` e `t2/p2` em função da amostra centrada `x`. Em seguida, multiplica o ganho interpolado por `x` e trunca o resultado. Perto de zero e além do último ponto, o ramo usa o ganho do ponto mais próximo. Na leitura física mais recente, os seis pontos de CH1 foram `104, 408, 717, −93, −262, −360` quando interpretados como Int16. Esta é uma reconstrução estática do ramo de faixa 1. Ainda falta comparar a saída com a execução do Scope e validar as demais faixas.

### Interpolação no código de faixa 2

O ramo em VA `0x004066BA–0x004068EC` usa o divisor B6 `D` como limite do primeiro trecho positivo. Para amostra centrada `0 ≤ x ≤ D`, retorna `trunc(x * ganho_linear)`. No trecho seguinte, interpola entre `ganho_linear` em `D` e `513/p1` em `p1`. Os pontos positivos `p1,p2` vêm das palavras de amplitude `ch+68,ch+76`, com alvos 513 e 820,8. Para `x > p2`, mantém o ganho `820,8/p2`.

Os três pontos negativos vêm das palavras `ch+52,ch+60,ch+84`, interpretadas como Int16, com alvos Float32 −205, −615,6 e −1231,8. O ganho fica constante entre zero e o primeiro ponto negativo e além do terceiro. Nos intervalos intermediários, o código interpola o ganho e multiplica pela amostra centrada antes de truncar. Da leitura física de CH1, os pontos positivos foram 369 e 623, e os negativos foram −124, −317 e −481. Com `D=139`, o patamar alto do ensaio a 2,5 V ficou além de 623 após subtrair o zero registrado. Portanto, esse patamar cai no ramo de ganho `820,8/623` antes da etapa posterior de zoom. A análise estática ainda precisa de confirmação no Scope.exe com amostras conhecidas.

### Interpolação no código de faixa 3

O ramo `0x004063AC–0x00406525` usa os quatro primeiros pontos Int16 da tabela de amplitude, em offsets de byte 0, 2, 4 e 6. Nesse ramo o índice de canal não é somado ao ponteiro. Para pontos decrescentes `p0, p1, p2, p3`, o código mantém o ganho linear se `p0=0` ou `x>p0`. Para `p1<x≤p0`, interpola entre o ganho linear em `p0` e `−1024/p1`. Para `p2<x≤p1`, interpola entre `−1024/p1` e `−1229/p2`. Para `x≤p2`, interpola entre `−1229/p2` e `−1536/p3`, inclusive por extrapolação abaixo de `p3`. Pontos adjacentes iguais desviam para o ganho linear. Os alvos Float32 estão em VA `0x00489B48`, `0x00489B50` e `0x00489B58`.

Os pontos lidos do aparelho foram −728, −1078, −1315 e −1675. Os dois patamares medidos em CH1 a 20 V, centrados pelo zero de fábrica, ficaram em +3 e +200 contagens. Ambos cairiam no ramo linear de 20 V. Na faixa de 2,5 V, o patamar alto fica no trecho externo positivo descrito acima. Essa comparação combina código estático e dados capturados separadamente. Ainda falta validar os valores de zero e zoom efetivamente usados pelo Scope no mesmo ensaio.

### Seleção de faixa e zoom na DLL

Na `HTNTLVDll.dll` de SHA-256 `c4e15d775b9b8286473fa63cf0650321066825f3b4d1c18c28dda89809ac9117`, `_dsoGetRealVoltDIV@4` começa em RVA `0x4410` e `dsoGetVoltZoom` em RVA `0x45C0`. Ambas usam os 16 bits inferiores de `índice + 3`. Para os nove índices verticais 0–8, a primeira retorna os códigos `[1,1,2,2,2,3,3,3,3]` e a segunda os fatores `[5,2.5,10,5,2.5,10,5,2.5,1]`. Os três fatores não unitários estão em VA `0x100454B0` (5), `0x10045408` (2,5) e `0x10045538` (10). O índice 7 e o índice 8 usam o mesmo código físico 3, mas têm multiplicadores de saída distintos.

Em `Scope.exe:0x00406926`, o zoom recebe o mesmo índice passado ao seletor físico em `0x00406386`. Assim, a análise diferencial deve comparar as palavras corrigidas com o zoom do índice vertical específico. A faixa física sozinha não determina essas palavras nem sua escala final em volts.

Um probe x86 MinGW chamou as duas exportações e confirmou exatamente todos os pares de faixa e zoom para índices 0–8. O mesmo processo chamou `dsoGetAmpCalData` com tabela sintética: palavras 65000 e 65500 no grupo 0 deram 2,05599999, palavras 65000 e 100 no grupo 1 deram −0,0079044681, e palavras iguais deram 1. Os resultados coincidiram com as fórmulas Float32 e a extensão sem sinal dos operandos. Fonte e log local em `.work/vendor-cal-dc316a7f12a040319e44412a6805e451`. O probe executou a DLL original sem aquisição física. A interpolação local de Scope.exe continua sem comparação em execução.

### Comparação em emulação x86

O probe local em `.work/scope-cal-emulation` mapeou em Unicorn 2.1.4 os dois PE32 identificados acima pelos seus endereços preferidos. A única entrada de IAT usada pela rotina isolada foi ligada à implementação original de `_dsoGetRealVoltDIV@4`. Foram fornecidos os divisores e pontos Int16 lidos de CH1 e executada a rotina original em `0x00406380`, antes do zoom, para cada amostra centrada de −2048 a 2047 nos índices verticais 4 e 8.

No índice 4, os 4.096 retornos inteiros coincidiram com a reconstrução. No índice 8, 4.095 coincidiram com a fórmula em double. Em `x=−1826`, o retorno original foi −1660 e o modelo double deu −1661. Repetir as operações em Float32 na ordem da sequência SSE resultou em −1660,9998779296875 antes do truncamento e explicou a diferença. O ensaio isolou a interpolação. A origem do zero e o comportamento do fluxo completo de aquisição ainda requerem verificação em execução.

O probe também executou as 4.096 entradas do código de faixa 1 com índice vertical 1. O modelo double coincidiu em 4.094 casos. Nos pontos centrados −360 e 717, os retornos originais foram −1641 e 1641, enquanto o modelo double retornou −1642 e 1642. A ordem SSE Float32, que multiplica pela amostra antes de dividir pela distância entre os pontos nesse ramo, reproduziu −1641,99951171875 e 1641,9998779296875 antes do truncamento. Os três códigos físicos estão cobertos por essa comparação isolada com os pontos de CH1. Artefatos locais `probe-three-ranges.py` e `three-ranges.log`.

Para repetir os 12.288 casos, instale `pefile==2024.8.26` e `unicorn==2.1.4` em um ambiente Python e rode `python tools/reverse_engineering/compare_scope_calibration.py Scope.exe HTNTLVDll.dll` com os caminhos dos binários originais. O script verifica os SHA-256 antes de usar os endereços e exige exatamente as três diferenças de truncamento documentadas.

O mesmo comando verifica o chamador em VA `0x00406910` com buffer de saída pré-alocado e índices verticais 0–8. Para cada índice, fornece os 4.096 códigos ADC com inversão ligada e desligada, usando os zeros CH1 de 1892, 1921 e 1987 lidos na tabela. As 73.728 palavras de saída coincidiram com a composição independente de subtração do zero, retorno inteiro da interpolação isolada, zoom da DLL, truncamento e inversão. Esse ensaio controla os zeros e o ganho de entrada e verifica a sequência de conversão de palavras. A seleção desses parâmetros na inicialização física e a escala absoluta em volts permanecem abertas.

### Origem do zero no caminho de inicialização

Na rotina de inicialização de `Scope.exe` em VA `0x00435020`, `0x0043513B` aponta para `base+0x118BA`. O laço chama `dsoHTMiniReadNormalData` pela IAT `0x00486240`, depois `CalAverage` pela IAT `0x0048642C` para cada um dos oito canais. Em `0x0043527D`, o retorno da média passa pela conversão para inteiro em `0x0047A440`. A palavra é gravada em `0x00435282`. O ponteiro avança dois bytes por canal e continua no conjunto seguinte, por três conjuntos. Assim, essa sequência grava diretamente as palavras 8–31 da tabela baseada em `base+0x118AA`, que correspondem aos zeros consultados para os códigos físicos 1–3 em `0x0043E905`. A saída de GND ocorre depois do laço, em `0x004352CC`.

Esse caminho de inicialização preenche os zeros usados pelo chamador com médias de uma aquisição sob GND. O teste emulado que fornece a tabela lida por USB exercita a conversão com zeros controlados. Para comparar numericamente uma aquisição do original, capture também os zeros calculados nessa sessão. A leitura de EEPROM rotulada `_dsoReadCalData@12` aparece em outro ponto, VA `0x00439665`.

`CalAverage` em `MeasDll.dll` (SHA-256 `b082bf76496ceb78aaef167399d5c3d532857f7474e6986edf72fc9f0eef1365`, RVA `0x1040`) estende cada amostra Int16 com sinal, soma em um acumulador de 64 bits e divide pelo número de amostras em x87. Um probe x86 da DLL original retornou −0,25 para `[-32768, 32767, 0, 0]`, 1969,75 para `[0, 4095, 1892, 1892]` e 32767 para 140.000 amostras iguais a 32767, cuja soma excede 32 bits. O truncamento para a palavra de zero ocorre depois, no Scope.exe. Fonte e saída locais em `.work/scope-cal-emulation/zero-average.cpp` e `.work/scope-cal-emulation/zero-average.log`.

### Inicialização sob GND observada no USB

Em `nova_saida.pcapng` (SHA-256 `0774a28a3f24d1705a3d7d73275c2efa1ac863e5f7cebd952965426dc95d880b`), barramento 1 e endereço 2, B5/B6 e F7/F8/FA aparecem nos frames 37–57. F5 entra em GND no frame 61. Três A2 programam os oito canais com o mesmo código físico, 1 no frame 93, 2 no 657 e 3 no 1193. Cada configuração é seguida por captura A4 e leitura C6/A6 dos dois bancos. Os bancos foram remontados pelo leitor de janelas de `tools/usb_trace_analysis/triggered_amplitude.py`. Cada janela contém 4.000 palavras intercaladas, 500 por canal. Com máscara de 12 bits, as médias do CH1 foram 1893,120, 1922,538 e 1988,692, nas janelas concluídas nos frames 652, 1188 e 1724. F6 sai de GND no frame 1725 e F7/F8/FA relê os pontos nos frames 1733–1741.

O valor inicial de 4.000 em `[ebp−0x38]` é atualizado pela DLL. O Scope passa `&[ebp−0x7C]` como segundo argumento de `dsoHTMiniReadNormalData` em `0x0043525B`. A DLL (`HTNTLVDll.dll`, RVA `0x4A60`) divide a contagem agregada pela largura física da varredura em VA `0x10004AE1` e escreve o quociente no campo `+0x44` em `0x10004AE8`. Esse campo é exatamente `[ebp−0x38]`, lido depois em `0x00435270` para chamar `CalAverage`. A DLL escreve uma palavra por iteração, avançando pela largura da varredura, e termina no quociente.

Logo, nesse fluxo de oito canais, a média usa 500 amostras por canal. As três janelas do PCAP tinham somente códigos de 12 bits. Reproduzir a separação, a média e o truncamento sobre as amostras de CH1 resulta em zeros de 1893, 1922 e 1988. Esses valores são inferidos do tráfego e do código, sem leitura da memória da sessão original.

As respostas F7/F8/FA dos frames 52/56/60 coincidem byte a byte com as dos frames 1736/1740/1744, após sair de GND. As tabelas de offset (frames 40/44) e de amplitude também têm os mesmos SHA-256 das três leituras posteriores pelo LibreScope (`06bcd3f1a45964f626f2b82a1776cbf916b0ca49ef16c6ab7c8ab0610ea12ef2` e `db5878265ebf43d6f0ffd546faded9f10250ff867c216c62367a5955bd024d95`). A palavra de temperatura de calibração E5 foi 1731 antes e depois do GND.

Subtraindo dos zeros inferidos do GND os zeros correspondentes da EEPROM, os deltas por CH1–CH8 foram `[1,0,1,0,1,0,0,0]`, `[1,0,1,0,0,0,0,0]` e `[1,0,0,1,0,0,0,1]` para as faixas 1–3. Isso limita a diferença entre os dois zeros a uma contagem nessa inicialização. A concordância de zero nessa captura não estabelece a precisão do ganho nem a estabilidade sob outras temperaturas.

Para reproduzir a comparação, execute `python -B tools/usb_trace_analysis/startup_calibration.py nova_saida.pcapng --tshark <caminho-para-tshark>`. O script verifica o hash do PCAP e imprime em JSON os zeros por canal, os deltas e a comparação das tabelas.

### Comparação offline entre faixas com o caminho do Scope

Nas 12 capturas alternadas de CH1 em `/var/tmp/librescope-range-ab-5j55gc9g`, os códigos Raw16 foram recuperados dos CSVs pelo LSB nominal e verificados contra a grade de quantização. A conversão offline usou os zeros estimados do PCAP (1922 e 1988), os ganhos B6, a interpolação emulada, o zoom dos índices 4 e 8, o truncamento e a fórmula de volts do exportador Scope (VA `0x00442E00`, ponta 1×). A excursão entre decis de 20 V passou de 1,970 V nominal para 1,94230 V. A de 2,5 V passou de 2,10875–2,11000 V para 2,16128–2,16245 V. Nessa combinação, a diferença entre faixas aumentou de aproximadamente 0,139 V para 0,219–0,220 V. O ensaio combina zeros de outra sessão e capturas do LibreScope. Ele testa a hipótese de transpor a correção e ainda requer aferição independente de tensão.

### Autozero térmico e calibração pelo menu

O `Scope.exe` 1.0.30 usa a mesma rotina de zero em RAM na conexão e na compensação térmica. O caminho de conexão `0x00439F90` lê as tabelas e chama `0x00434D60 → 0x00435020`. A rotina aterra as entradas com `F5`, captura os oito canais nas faixas físicas 1, 2 e 3 e trunca a média de cada canal. No PCAP de partida, há 500 amostras por canal em cada faixa. `F6` devolve as entradas ao sinal externo. O chamador restaura os canais, faixas, taxa e trigger anteriores. Se a espera da captura excede 1.000 consultas, a rotina sai de GND e o chamador relê os coeficientes da EEPROM. Esse caminho lê os ganhos de fábrica e atualiza os zeros da sessão em RAM.

O caminho de compensação térmica `0x00436320`, chamado em `0x00460870`, compara a temperatura corrente (`+0x17CA8`) à referência anterior (`+0x17CB0`). Um delta absoluto de pelo menos 2 unidades da temperatura convertida dispara o zero. Um delta de pelo menos 1 unidade também dispara se passaram mais de 120.000 ms desde o último ajuste. O chamador condiciona a operação ao estado da aquisição; a unidade e a exatidão da leitura térmica ainda precisam de aferição independente. O mesmo wrapper restaura a configuração após a rotina.

O comando **Utility → Calibration** é `0x8004` no recurso `MENU 128`. A tabela de mensagens MFC o liga ao handler `0x0040D330` e ao atualizador `0x0040C4F0`, que só habilita a ação quando ambos os campos em `+0x118DC` e `+0x118E0` valem 1. Esse handler passa 0 ao diálogo `230`, cuja inicialização marca **Zero Calibration** e oculta **Amplitude Calibration**. O acelerador **Ctrl+Alt+Shift+C** (`0x80E1`, recurso 128) chama `0x0040D4C0`, que passa 1 e exibe a opção de amplitude. Depois do aceite, o diálogo `215` solicita o passo de zero na própria inicialização. O texto em inglês pede aquecimento e entradas aterradas. A confirmação veio dos recursos e do código. [Fluxo do assistente](../architecture/hantek-calibration-implementation-plan.md#3-calibração-comandada-pelo-menu).

O procedimento do menu segue por `0x00435B90`. O estado inicial mede zero sob GND nas três faixas. Os estados de amplitude capturam a referência externa, calculam a média, subtraem o zero da faixa e validam o intervalo esperado de cada ponto antes de atualizar as tabelas. O código do diálogo em `0x0042BA50` e o arquivo `language/Lan_English.lug` mostram que os passos 2–19 pedem referências DC de +50 mV, +200 mV, +5 V, −7 V, −10 V, −12 V, −15 V, +30 mV, +100 mV, +160 mV, −30 mV, −100 mV, −160 mV, −200 mV, −600 mV, +500 mV, +800 mV e −1,2 V. A saída quadrada de 1 kHz pode exercitar a aquisição, enquanto o assistente de amplitude requer patamares DC. O evento de resultado `0x24` passa por `0x00436550`. O caminho aceito chama `0x00439CC0`, que grava os coeficientes de zero e amplitude via `dsoWriteCalData` e `dsoWriteAmpCalData`. O ramo de erro relê as tabelas. A escrita pelo menu foi identificada estaticamente.

No PCAP de partida, os 427 pacotes OUT selecionados nos frames 37–1744 incluem `F5` no frame 61 e `F6` no 1725. Nenhum usa os opcodes de escrita das tabelas B1–B4, F1, F2 ou F9.

No LibreScope, `UsbDevice::read_factory_calibration()` lê B5/B6 e F7/F8/FA para diagnóstico. `calibration.hpp` contém decodificadores e encoders, e `packets.hpp` contém os comandos F5/F6. No fluxo de aquisição USB, `ChannelTransform::from_config()` inicializa o zero em 2048 e o ganho em 1. Os zeros e os ganhos da EEPROM, o autozero em RAM e a compensação térmica ainda não entram nesse fluxo. A tara atua em software sobre o sinal do canal. Os 15 testes de calibração, perfis e protocolo selecionados passaram no build Windows disponível.

Na VM, a consulta ao aparelho em 03/12/2026 retornou tabelas com os mesmos hashes do PCAP de partida. Na faixa de 20 V, os zeros de fábrica do CH1 e CH8 são 1987 e 1970. Com 10 mV por contagem no LibreScope, a diferença explica 0,17 V do deslocamento medido de 0,19 V entre os canais. Uma correção offline somente do zero deixa cerca de 0,02 V de diferença, com a excursão de 1,95 V preservada. Esse cálculo usa a conversão nominal e não aferiu o ganho ou a exatidão da referência. A consulta de USB foi somente leitura.

### Lacuna L-003: Sincronismo do Gerador de Sinais e Limitações Simultâneas
- **Estado Atual:** Protocolo de temporização `[0xB9]` e habilitação `[0xBB]` mapeados.
- **Dúvida:** O dispositivo suporta aquisição contínua de 8 canais em máxima taxa de amostragem simultaneamente com a geração de pulsos complexos no gerador de sinais, ou existe gargalo de barramento no microcontrolador Cypress/ARM interno?
- **Hipótese:** Em taxas elevadas, a CPU interna do osciloscópio prioriza buffers de amostragem.
- **Experimento Proposto:** Testar no backend de emulação e validar posteriormente em hardware físico com analisador de tráfego USB.

---

### Lacuna L-004: Palavras da volta anterior no fim da janela Triggered
- **Estado atual:** Em janelas completas com A3=0x12 e 0x13, as últimas palavras do buffer podem trazer uma conversão do instante anterior à linha 0 ou o código 0. A região cobre as duas últimas varreduras completas com seis e oito vias e a última com quatro vias. Com uma ou duas vias, não aparece. O backend descarta as varreduras que cobrem essa região ([protocolo](usb-protocol.md#palavras-da-volta-anterior-no-fim-da-janela-a30x12-e-0x13), [ensaios](../goal/consolidation-evidence.md#palavras-da-volta-anterior-no-fim-da-janela-triggered-28112026)).
- **Hipótese:** O aparelho grava a janela num buffer circular de 4.000 palavras e encerra a captura antes de reescrever as últimas posições. Essas posições ficam com o conteúdo da volta anterior, uma varredura antes da linha 0. Quando nada foi gravado nelas, aparece `0x0000`. Três observações sustentam essa hipótese:
  - O valor da última linha nos canais com ruído da rede coincide com o início da janela, não com o fim.
  - Não é cópia da linha 0, porque o ruído difere.
  - A probabilidade cresce ao longo da ordem de varredura e muda em degraus de duas a quatro palavras, como se a escrita final ocorresse em blocos.
- **Dúvidas:**
  - Por que só 0x12 e 0x13 são afetadas, e 0x11 e 0x14–0x16 não?
  - O que acontece em 0x0F, 0x10, 0x18 e 0x19, que não foram medidas?
  - Os campos AC influem?
  - O fenômeno tem relação com as amostras da captura anterior descritas em [Temporização e integridade de uma aquisição Triggered](usb-protocol.md#temporização-e-integridade-de-uma-aquisição-triggered)?
- **Experimentos propostos:**
  1. Ligar uma saída do gerador a um canal, com frequência sem relação com a referência do CH1. A fase muda a cada janela, então dá para datar a amostra de cada palavra final.
  2. Repetir com o tempo pós-disparo do AC alongado em 1 a 2%.
  3. Medir 0x0F, 0x18 e 0x19 com o mesmo método de ruído da rede.
