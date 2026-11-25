# Estruturas de Dados e Contratos Binários

## 1. Convenções de Chamada e Assinaturas Reconstruídas

### 1.1. `HTNTLVDll.dll` (Exportações em `stdcall` / x86 cdecl 32-bit)

```c
// Retorna a quantidade de dispositivos conectados (0 a 32)
uint16_t __stdcall dsoSearch(uint32_t reserved);

// Verifica o estado de um dispositivo indexado (0 a 31). Retorna 1 se OK.
int32_t __stdcall dsoCheck(uint32_t dev_index);

// Inicializa a conexão com o dispositivo e efetua o handshake [0xB0]. Retorna 1 se sucesso.
int32_t __stdcall dsoInitDevice(uint32_t dev_index);

// Define a quantidade de canais que serão amostrados (1 a 8).
int32_t __stdcall dsoSetCHNum(uint32_t dev_index, uint16_t num_channels, uint16_t sample_rate_code);

// Habilita ou desabilita canais individuais.
// ch_mask aponta para array de 8 inteiros (ou bytes) onde != 0 ativa o canal.
int32_t __stdcall dsoSetCHOpen(uint32_t dev_index, const int32_t* ch_mask);

// Define as escalas de tensão (ganho analógico frontal) para até 8 canais.
int32_t __stdcall dsoSetCHVolt(uint32_t dev_index, const uint16_t* volt_div_codes, uint16_t count);

// Configura o divisor de amostragem no hardware.
int32_t __stdcall dsoSetSampleRate(uint32_t dev_index, uint16_t sample_rate_code);

// Inicia a captura em hardware. mode: 0, 1 ou 2.
int32_t __stdcall dsoStartCaptureData(uint32_t dev_index, uint16_t mode);

// Consulta se a captura física foi concluída. Retorna 2 quando pronta.
int16_t __stdcall dsoCaptureFinish(uint32_t dev_index);

// Lê e desentrelaça as amostras normais de 8 canais em buffers de saída.
// p_desc contém informações de canais ativos e ponteiros para os 8 buffers de destino (8000 bytes cada).
int16_t __stdcall dsoHTMiniReadNormalData(uint32_t dev_index, void* p_channel_descriptors);
```

### 1.2. `MeasDll.dll` (exportações `__stdcall`, amostras em contagens int16)

Verificado no Ghidra em 25/11/2026 sobre `MeasDll.dll` SHA-256 `b082bf76496ceb78aaef167399d5c3d532857f7474e6986edf72fc9f0eef1365`, base `0x10000000`. A convenção é `__stdcall`, comprovada pelas instruções `RET n` de cada export. A versão anterior desta seção descrevia `cdecl` e funções que recebiam o buffer inteiro; isso não corresponde ao binário. As funções de nível operam sobre os vetores de cinco extremos preenchidos por `PreMeas`, não sobre as amostras.

```c
// 0x10001240, RET 0x10. Inicializa max5 com 0x8001 e min5 com 0x7fff.
// Cada amostra é comparada em cascata com max5[0..4]; somente se não superar
// nenhuma posição passa a ser candidata a min5[0..4]. Não há deslocamento:
// cada posição é sobrescrita. max5[0] é o máximo global; min5 pode ficar com o
// sentinela 32767 (rampa crescente) ou perder um mínimo que ocorra enquanto
// max5 ainda contém o valor inicial (primeiras amostras).
void __stdcall PreMeas(int16_t max5[5], int16_t min5[5], const int16_t* data, int32_t count);

// 0x10001800, RET 0x10. CalMaxVolt e CalMinVolt são o mesmo endereço:
// extreme[0] * volts_per_div * 8 / divisor. O chamador passa max5 ou min5.
double __stdcall CalMaxVolt(const int16_t* extreme, double volts_per_div, int16_t divisor);

// 0x10001870, RET 0x10. CalTopVolt e CalBaseVolt são o mesmo endereço e usam extreme[4].
double __stdcall CalTopVolt(const int16_t* extreme, double volts_per_div, int16_t divisor);

// 0x10001830, RET 0x14. volts_per_div * 8 / divisor * (max5[0] - min5[0]).
double __stdcall CalVpp(const int16_t* max5, const int16_t* min5, double volts_per_div, int16_t divisor);

// 0x10001040, RET 0x08. Soma int64 das contagens dividida por count.
double __stdcall CalAverage(const int16_t* data, uint32_t count);

// 0x10001140. Limiar (max5[4] + min5[4]) / 2 com histerese de 6 contagens,
// examinando somente uma amostra a cada duas a partir do índice 1. Registra
// subida, descida e a subida seguinte em edges[0..2]; zera tudo se não achar
// o terceiro cruzamento.
void __stdcall FindPeriod(uint32_t edges[3], const int16_t* max5, const int16_t* min5,
                          const int16_t* data, uint32_t count);

// 0x10001300, RET 0x0C. 1 / ((edges[2] - edges[0]) * sample_interval); -1 se inválido.
double __stdcall CalFrequency(const uint32_t edges[3], double sample_interval);
```

Resultados diferenciais reais da DLL estão em `behavior-corpus.md`, seção «Observação direta da MeasDll». `AMCalSecondaryIgnitionPlugLead` (0x10001D00) ainda não teve a assinatura verificada.

## 2. Estrutura em Memória da Forma de Onda (`HantekWaveform`)

Em C++23 nativo:

```cpp
namespace hantek::core {

enum class WaveformType : uint16_t {
    StandardFloat = 0, // HTK-DSO-AM
    RawAdc = 1         // HTK-NEW-AM
};

struct ChannelScale {
    double max_voltage{0.0};
    double min_voltage{0.0};
};

struct WaveformChannel {
    ChannelScale scale;
    std::vector<float> samples; // Amostras já convertidas em Volts
};

struct WaveformDocument {
    WaveformType type{WaveformType::StandardFloat};
    uint16_t channel_count{0};
    uint32_t points_per_channel{0};
    std::vector<WaveformChannel> channels;
};

} // namespace hantek::core
```
