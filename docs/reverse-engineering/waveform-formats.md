# Formatos de Arquivos de Forma de Onda (.amr)

A biblioteca de oscilogramas de referência automotiva do Hantek 1008C contém 87 arquivos na pasta `Auto/wfm/` com a extensão `.amr`.

## 1. Especificação Binária do Formato AMR

A função descompilada em `Scope.exe` (`FUN_00402fa0` em `0x00402fa0`) implementa o leitor e validador completo do formato:

### Layout de Cabeçalho (Header)

| Offset (bytes) | Tamanho | Tipo | Descrição |
| :--- | :--- | :--- | :--- |
| `0x00` | 20 bytes | `wchar_t[10]` (UTF-16LE) | Assinatura Mágica: `L"HTK-DSO-AM"` (tipo 0) ou `L"HTK-NEW-AM"` (tipo 1). |
| `0x14` | 2 bytes | `uint16_t` (little-endian) | Número de Canais gravados no arquivo (`num_channels`, ex: 1, 2, 4, 8). |
| `0x16` | 4 bytes | `uint32_t` (little-endian) | Número de Pontos por canal (`num_points`, ex: 1.467, 4.000, etc.). |

### Tabela de Metadados de Escala (Channel Scales)
Imediatamente após o cabeçalho (offset `0x1A` / 26 bytes), existem `num_channels` registros de 16 bytes:

| Campo | Tamanho | Tipo | Descrição |
| :--- | :--- | :--- | :--- |
| `d1` | 8 bytes | `double` (IEEE 754 float64) | Tensão máxima / escala superior do canal (ex: `20.0` para escala de 20V). |
| `d2` | 8 bytes | `double` (IEEE 754 float64) | Tensão mínima / escala inferior do canal (ex: `-20.0` para escala de -20V). |

### Bloco de Dados das Amostras (Sample Data)
Após os metadados de escala, vêm os blocos de amostras para cada canal sequencialmente:

1. **Formato Padrão (`HTK-DSO-AM` - 86 arquivos do dataset original):**
   - Cada canal possui `num_points` valores em ponto flutuante de precisão simples: `float32_t` (4 bytes cada).
   - Tamanho por canal: `num_points * 4` bytes.
   - Fórmula do tamanho total do arquivo:
     $$\text{Size} = 26 + (16 \times \text{num\_channels}) + (4 \times \text{num\_channels} \times \text{num\_points})$$
   - Exemplo verificado em `AM_ACTUATORS_CCSV.amr`:
     - 1 canal, 1.467 pontos.
     - Tamanho: $26 + 16 + (1467 \times 4) = 5.910$ bytes (exato!).

2. **Formato Compacto / Bruto (`HTK-NEW-AM`):**
   - Cada canal possui `num_points` valores inteiros de 16 bits (`uint16_t` / `int16_t`, 2 bytes cada) correspondentes às amostras ADC não escalonadas.
   - Tamanho por canal: `num_points * 2` bytes.
   - Fórmula do tamanho total:
     $$\text{Size} = 26 + (16 \times \text{num\_channels}) + (2 \times \text{num\_channels} \times \text{num\_points})$$

## 2. Casos Especiais Identificados
- Um único arquivo de backup chinês (`AM_IGNITION_P_P - ¸±±¾.amr`) possui cabeçalho `JWWD` de 32 bytes de formato proprietário legado, identificado e isolado da especificação principal.
