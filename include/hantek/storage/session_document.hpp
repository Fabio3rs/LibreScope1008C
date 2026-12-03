#pragma once
#include <filesystem>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <array>
#include <optional>
#include <expected>
#include <limits>
#include <utility>
#include "hantek/core/types.hpp"
#include "hantek/core/samples.hpp"
#include "hantek/calibration/probe_profile.hpp"
#include "hantek/dsp/cursor_system.hpp"
#include "hantek/dsp/fft_processor.hpp"
#include "hantek/dsp/reference_trace.hpp"
#include "hantek/presentation/waveform_grid.hpp"
#include "hantek/storage/squ_format.hpp"
#include "vendor/json11/json11.hpp"

namespace hantek::storage {

/// Configuração persistida de um canal analógico individual (G32)
struct ChannelSessionConfig {
    bool active{true};
    core::VoltageRange range{core::VoltageRange::Range_20V};
    double volt_div{1.0};
    double offset_volts{0.0};
    bool inverted{false};
    std::string color{"#FFE600"};
    calibration::ProbeType probe_type{calibration::ProbeType::Voltage1X};
    calibration::ProbeSpec probe{calibration::get_standard_probe(calibration::ProbeType::Voltage1X)};
    calibration::CalibrationProfile profile{};

    [[nodiscard]] json11::Json to_json() const;
    [[nodiscard]] static ChannelSessionConfig from_json(const json11::Json& json, int ch_idx, std::vector<std::string>& warnings);
};

/// Configuração do sistema de disparo (Trigger)
struct TriggerSessionConfig {
    int channel{0};                 ///< Canal de disparo (0..7)
    int slope{0};                   ///< 0 = Rising, 1 = Falling
    double level_volts{0.0};        ///< Nível de disparo na escala física
    int pre_trigger_percent{core::TriggerConfig::DEFAULT_PRE_TRIGGER_PERCENT}; ///< Posição horizontal do trigger (0..100%)
    bool auto_trigger{true};        ///< Disparo por timeout automático

    [[nodiscard]] json11::Json to_json() const;
    [[nodiscard]] static TriggerSessionConfig from_json(const json11::Json& json, std::vector<std::string>& warnings);
};

/// Configuração da base de tempo e motor de aquisição
struct AcquisitionSessionConfig {
    static constexpr int DEFAULT_TIMEBASE_INDEX = 3;
    static constexpr int LAST_TIMEBASE_INDEX = 10;
    static constexpr int DEFAULT_CHANNEL_MASK = 0x0F;
    static constexpr int MAX_CHANNEL_MASK = std::numeric_limits<uint8_t>::max();

    std::string device{"sim"};       ///< "sim" ou "usb"
    std::string mode{"triggered"};   ///< "triggered", "roll", "scan"
    int sample_rate_code{static_cast<int>(core::SampleRateCode::Rate_200kSa)};
    int timebase_index{DEFAULT_TIMEBASE_INDEX}; ///< Índice da base de tempo selecionada
    int channel_mask{DEFAULT_CHANNEL_MASK};     ///< Máscara de canais ativos (bits 0..7)

    [[nodiscard]] json11::Json to_json() const;
    [[nodiscard]] static AcquisitionSessionConfig from_json(const json11::Json& json, std::vector<std::string>& warnings);
};

/// Configuração do analisador espectral FFT (G21)
struct FftSessionConfig {
    bool enabled{false};
    int channel{0};                  ///< Canal fonte (0..7)
    int window{static_cast<int>(dsp::FftWindowType::Hanning)};
    int scale{static_cast<int>(dsp::FftScaleType::Decibels)};
    int size{dsp::FftProcessor::DEFAULT_FFT_SAMPLES}; ///< Tamanho do buffer FFT em amostras

    [[nodiscard]] json11::Json to_json() const;
    [[nodiscard]] static FftSessionConfig from_json(const json11::Json& json, std::vector<std::string>& warnings);
};

/// Configuração do canal matemático (G22)
struct MathSessionConfig {
    bool enabled{false};
    int op{0};                       ///< 0=Add, 1=Subtract, 2=Multiply, 3=Divide, 4=Invert
    int channel_a{0};                ///< Canal fonte A (0..7)
    int channel_b{1};                ///< Canal fonte B (0..7)
    double scalar_b{0.0};            ///< Escalar alternativo para operação com constante
    bool use_scalar_b{false};        ///< Se true, opera com escalar ao invés de channel_b
    double filter_cutoff_hz{0.0};    ///< Frequência de corte para filtro passa-baixas (opcional)

    [[nodiscard]] json11::Json to_json() const;
    [[nodiscard]] static MathSessionConfig from_json(const json11::Json& json, std::vector<std::string>& warnings);
};

/// Configuração da plotagem de figuras de Lissajous no modo X-Y (G23)
struct XySessionConfig {
    bool enabled{false};
    int channel_x{0};                ///< Canal para eixo X (0..7)
    int channel_y{1};                ///< Canal para eixo Y (0..7)
    double deskew_seconds{0.0};      ///< Compensação temporal entre canais

    [[nodiscard]] json11::Json to_json() const;
    [[nodiscard]] static XySessionConfig from_json(const json11::Json& json, std::vector<std::string>& warnings);
};

/// Configuração do sistema de cursores e medições manuais (G24)
struct CursorSessionConfig {
    static constexpr int REFERENCE_SOURCE_ID = 9;

    int mode{0};                     ///< 0=Off, 1=Vertical, 2=Horizontal, 3=Crosshair, 4=Tracking
    int source{0};                   ///< 0..7 canais analógicos, 8=Math, 9=REF
    double cursor1_time{0.0};
    double cursor2_time{dsp::CursorSystem::DEFAULT_SECOND_CURSOR_TIME_S};
    double cursor1_voltage{0.0};
    double cursor2_voltage{1.0};

    [[nodiscard]] json11::Json to_json() const;
    [[nodiscard]] static CursorSessionConfig from_json(const json11::Json& json, std::vector<std::string>& warnings);
};

/// Configuração e dados de curva de referência estática (G25)
struct ReferenceSessionConfig {
    bool enabled{false};
    std::string name{"REF"};
    std::string source_description;
    double volt_div{1.0};
    double offset_volts{0.0};
    std::string unit{"V"};
    double sample_rate_hz{0.0};
    int nominal_range{3};
    double probe_attenuation{1.0};
    std::optional<dsp::ReferenceAcquisition> acquisition;
    std::optional<dsp::ReferenceTiming> timing;
    std::vector<float> samples;

    [[nodiscard]] json11::Json to_json() const;
    [[nodiscard]] static ReferenceSessionConfig from_json(const json11::Json& json, std::vector<std::string>& warnings);
};

/// Configuração do gerador e editor digital D0..D7 (G29/G30)
struct GeneratorSessionConfig {
    static constexpr double DEFAULT_POSITION_DURATION_US = 50.0;
    static constexpr int DEFAULT_POSITION_COUNT = 40;
    static constexpr int DEFAULT_TRACK_COUNT = 8;

    bool configured{false};
    bool running{false};             ///< IMPORTANTE: Sempre restaurado como false para segurança do operador!
    std::string preset_name{"Padrão (Onda Quadrada 1 kHz)"};
    double step_us{DEFAULT_POSITION_DURATION_US};
    int point_count{DEFAULT_POSITION_COUNT};
    int track_count{DEFAULT_TRACK_COUNT};
    std::vector<uint8_t> pattern_bytes;
    std::array<uint16_t, SquPattern::INITIAL_LEVEL_WORDS> initial_levels{};

    [[nodiscard]] json11::Json to_json() const;
    [[nodiscard]] static GeneratorSessionConfig from_json(const json11::Json& json, std::vector<std::string>& warnings);
};

/// Preferências globais do operador, layout e interface gráfica
struct PreferencesSessionConfig {
    static constexpr int DEFAULT_WINDOW_WIDTH_PX = 1240;
    static constexpr int DEFAULT_WINDOW_HEIGHT_PX = 780;

    std::string theme{"dark"};       ///< "dark" ou "light"
    std::string grid_style{"full"};  ///< "full", "cross", "dots"
    double grid_intensity{presentation::DEFAULT_GRID_INTENSITY};
    bool show_grid{true};
    bool show_sidebar{true};
    bool show_measurements{true};
    std::string language{"pt-BR"};   ///< "pt-BR", "en-US" ou "es-ES"
    int window_width{DEFAULT_WINDOW_WIDTH_PX};
    int window_height{DEFAULT_WINDOW_HEIGHT_PX};

    [[nodiscard]] json11::Json to_json() const;
    [[nodiscard]] static PreferencesSessionConfig from_json(const json11::Json& json, std::vector<std::string>& warnings);
};

/// Resultado estruturado do carregamento e migração de uma sessão
struct SessionRestoreResult {
    bool success{false};
    std::string error;
    std::vector<std::string> warnings;
    std::vector<std::string> sections_restored;
};

/// Documento de Sessão Versionado e Auditável (G32)
struct SessionDocument {
    static constexpr int kCurrentSchemaVersion = 2;
    static constexpr std::string_view kCurrentAppVersion = "1.0.0";
    static constexpr int ANALOG_CHANNEL_COUNT = static_cast<int>(core::SampleBatch::CHANNEL_SLOTS);

    int schema_version{kCurrentSchemaVersion};
    std::string app_version{kCurrentAppVersion};
    std::string timestamp;
    std::string session_name{"Sessão Padrão"};
    std::string notes;

    AcquisitionSessionConfig acquisition;
    TriggerSessionConfig trigger;
    std::array<ChannelSessionConfig, ANALOG_CHANNEL_COUNT> channels;
    std::array<std::vector<std::string>, ANALOG_CHANNEL_COUNT> channel_measurements;
    FftSessionConfig fft;
    MathSessionConfig math;
    XySessionConfig xy;
    CursorSessionConfig cursors;
    ReferenceSessionConfig reference;
    GeneratorSessionConfig generator;
    PreferencesSessionConfig preferences;

    /// Cria um documento com todos os parâmetros restaurados para valores padrão de fábrica
    [[nodiscard]] static SessionDocument create_default();

    /// Converte o documento completo para representação em árvore JSON
    [[nodiscard]] json11::Json to_json() const;

    /// Formata a representação em texto JSON (com indentação se pretty=true)
    [[nodiscard]] std::string to_json_string(bool pretty = true) const;

    /// Salva o documento de forma atômica e consistente em arquivo
    [[nodiscard]] std::expected<void, std::string> save_to_file(const std::filesystem::path& path) const;

    /// Desserializa e migra a partir de string JSON com tolerância a falhas
    [[nodiscard]] static std::pair<std::optional<SessionDocument>, SessionRestoreResult>
        from_json_string(const std::string& json_str);

    /// Carrega e migra a partir de arquivo em disco
    [[nodiscard]] static std::pair<std::optional<SessionDocument>, SessionRestoreResult>
        load_from_file(const std::filesystem::path& path);
};

} // namespace hantek::storage
