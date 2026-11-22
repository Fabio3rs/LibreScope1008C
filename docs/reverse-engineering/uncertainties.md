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
- **Estado Atual:** `dsoReadAmpCalData` e `_dsoReadCalData@12` lêem dados de calibração que são repassados a `FUN_00406910`.
- **Dúvida:** O Hantek 1008C armazena os coeficientes individuais de offset/ganho em uma EEPROM I2C interna lida via comandos USB ou o software utiliza uma calibração local gerada em runtime via auto-zero `dsoSetGND`?
- **Hipótese:** A rotina `FUN_00435020` executa auto-zero aterrando internamente os canais (`dsoSetGND`) para calcular os offsets dinâmicos em RAM, mas também lê parâmetros padrão da EEPROM.
- **Experimento Proposto:** Desmontar as funções `_dsoReadCalData@12` e `dsoReadAmpCalData` em `HTNTLVDll.dll`.

---

### Lacuna L-003: Sincronismo do Gerador de Sinais e Limitações Simultâneas
- **Estado Atual:** Protocolo de temporização `[0xB9]` e habilitação `[0xBB]` mapeados.
- **Dúvida:** O dispositivo suporta aquisição contínua de 8 canais em máxima taxa de amostragem simultaneamente com a geração de pulsos complexos no gerador de sinais, ou existe gargalo de barramento no microcontrolador Cypress/ARM interno?
- **Hipótese:** Em taxas elevadas, a CPU interna do osciloscópio prioriza buffers de amostragem.
- **Experimento Proposto:** Testar no backend de emulação e validar posteriormente em hardware físico com analisador de tráfego USB.
