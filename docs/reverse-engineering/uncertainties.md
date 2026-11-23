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

---

### Lacuna L-003: Sincronismo do Gerador de Sinais e Limitações Simultâneas
- **Estado Atual:** Protocolo de temporização `[0xB9]` e habilitação `[0xBB]` mapeados.
- **Dúvida:** O dispositivo suporta aquisição contínua de 8 canais em máxima taxa de amostragem simultaneamente com a geração de pulsos complexos no gerador de sinais, ou existe gargalo de barramento no microcontrolador Cypress/ARM interno?
- **Hipótese:** Em taxas elevadas, a CPU interna do osciloscópio prioriza buffers de amostragem.
- **Experimento Proposto:** Testar no backend de emulação e validar posteriormente em hardware físico com analisador de tráfego USB.
