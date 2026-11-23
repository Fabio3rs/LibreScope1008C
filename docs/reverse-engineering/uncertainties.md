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

---

### Lacuna L-003: Sincronismo do Gerador de Sinais e Limitações Simultâneas
- **Estado Atual:** Protocolo de temporização `[0xB9]` e habilitação `[0xBB]` mapeados.
- **Dúvida:** O dispositivo suporta aquisição contínua de 8 canais em máxima taxa de amostragem simultaneamente com a geração de pulsos complexos no gerador de sinais, ou existe gargalo de barramento no microcontrolador Cypress/ARM interno?
- **Hipótese:** Em taxas elevadas, a CPU interna do osciloscópio prioriza buffers de amostragem.
- **Experimento Proposto:** Testar no backend de emulação e validar posteriormente em hardware físico com analisador de tráfego USB.
