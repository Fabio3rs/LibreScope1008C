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

### 1.2. `MeasDll.dll` (Exportações Cdecl)

```c
// Calcula a média aritmética das amostras
double __cdecl CalAverage(const void* sample_buffer, uint32_t count);

// Calcula tensão de pico a pico (Vpp)
double __cdecl CalVpp(const void* sample_buffer, uint32_t count);

// Calcula tensão máxima absoluta
double __cdecl CalMaxVolt(const void* sample_buffer, uint32_t count);

// Calcula tensão mínima absoluta
double __cdecl CalMinVolt(const void* sample_buffer, uint32_t count);

// Calcula frequência fundamental
double __cdecl CalFrequency(const void* sample_buffer, uint32_t count, double sample_rate);

// Medição especializada de cabo de vela de ignição secundária automotiva
int32_t __cdecl AMCalSecondaryIgnitionPlugLead(const void* sample_buffer, uint32_t count, void* out_results);
```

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
