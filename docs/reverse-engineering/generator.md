# Protocolo do Gerador de Sinais (Signal Generator)

O Hantek 1008C possui saídas para geração de sinais analógicos e simulação de sensores automotivos (virabrequim/CKP, comando de válvulas/CMP, sinal de rotação, etc.).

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
  - `t0..t3`: Inteiro de 32 bits em little-endian representando o período em microssegundos (ou ticks de clock base calculados a partir de fórmulas de calibração em ponto flutuante).
- **Resposta Esperada:** `[0xB9]` (1 byte de confirmação).

### 1.3. Ajuste de Frequência (`dsoSetFrequency` - RVA `0x6630`)
- Configura a frequência padrão para formas de onda convencionais (onda quadrada, senoidal, dente de serra) e sinais PWM de teste.

## 2. Padrões de Diagnóstico Automotivo
Os sinais de simulação de sensores utilizam tabelas de pulsos pré-calculadas enviadas ao microcontrolador ou alternadas via temporizador em hardware, garantindo sincronismo adequado para testes de bancada de centrais de injeção eletrônica (ECU).
