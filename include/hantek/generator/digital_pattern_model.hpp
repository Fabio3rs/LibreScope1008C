#pragma once

#include <filesystem>

#include <cstdint>
#include <vector>
#include <array>
#include <string>
#include <expected>
#include <span>
#include <memory>
#include "hantek/storage/squ_format.hpp"
#include "hantek/protocol/digital_pattern.hpp"
#include "hantek/core/errors.hpp"

namespace hantek::generator {

/// Modo de acionamento do motor de passo
enum class StepperMode : uint8_t {
    FullStep  = 0, ///< 4 passos bipolares (dois enrolamentos energizados: 1100, 0110, 0011, 1001)
    WaveDrive = 1, ///< 4 passos onda (um enrolamento energizado: 1000, 0100, 0010, 0001)
    HalfStep  = 2  ///< 8 passos meio-passo: 1000, 1100, 0100, 0110, 0010, 0011, 0001, 1001
};

class DigitalPatternModel {
    static constexpr double DEFAULT_SQUARE_FREQUENCY_HZ = 1000.0;
    static constexpr size_t DEFAULT_SQUARE_POINTS = 40;
    static constexpr double DEFAULT_SQUARE_DUTY_CYCLE = 0.5;
    static constexpr double DEFAULT_CKP_RPM = 1000.0;
    static constexpr size_t DEFAULT_CKP_POINTS = 720;
    static constexpr double DEFAULT_CMP_PHASE_DEGREES = 90.0;
    static constexpr size_t DEFAULT_STEPPER_CYCLES = 10;

public:
    static constexpr size_t kMaxPoints = protocol::DigitalPattern::editor_position_limit;
    static constexpr size_t kDefaultPoints = 40;
    static constexpr double kDefaultSpeedUs = 50.0;
    static constexpr uint16_t kDefaultTracks = protocol::DigitalPattern::TRACK_SLOTS;
    static constexpr double kMinSpeedUs = 1.0;
    static constexpr double kMaxSpeedUs = protocol::DigitalPattern::MAX_EDITOR_POSITION_US;
    static constexpr double DEFAULT_STEPPER_RATE_HZ = 200.0;

    DigitalPatternModel();
    explicit DigitalPatternModel(size_t num_points, double speed_us = kDefaultSpeedUs, uint16_t num_tracks = kDefaultTracks);

    // Getters fundamentais
    [[nodiscard]] size_t point_count() const noexcept { return num_points_; }
    [[nodiscard]] uint16_t track_count() const noexcept { return num_tracks_; }
    [[nodiscard]] double step_us() const noexcept { return speed_us_; }
    [[nodiscard]] double total_period_us() const noexcept { return speed_us_ * static_cast<double>(num_points_); }
    [[nodiscard]] double frequency_hz() const noexcept;
    [[nodiscard]] double rpm(bool degrees_720 = true) const noexcept;
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    void set_name(const std::string& name) { name_ = name; }

    // Setters e conversão de temporização
    bool set_point_count(size_t points);
    bool set_track_count(uint16_t tracks);
    bool set_step_us(double step_us);
    bool set_frequency_hz(double freq_hz);
    bool set_rpm(double engine_rpm, bool degrees_720 = true);

    // Edição de bits e trilhas D0..D7
    [[nodiscard]] bool get_bit(size_t point, size_t track) const;
    bool set_bit(size_t point, size_t track, bool high);
    bool toggle_bit(size_t point, size_t track);
    [[nodiscard]] uint8_t get_point_mask(size_t point) const;
    bool set_point_mask(size_t point, uint8_t mask);

    void invert_track(size_t track);
    void set_track_level(size_t track, bool high);
    void set_track_pulse(size_t track, size_t start_point, size_t pulse_width, bool high = true);
    void clear_all();

    // Exportação de amostras para visualização (QML / UI) e transmissão
    [[nodiscard]] std::vector<uint8_t> get_track_samples(size_t track) const;
    [[nodiscard]] std::span<const uint16_t> words() const noexcept { return std::span<const uint16_t>(words_.data(), num_points_); }
    [[nodiscard]] std::vector<uint8_t> to_byte_positions() const {
        std::vector<uint8_t> result(num_points_);
        for (size_t i = 0; i < num_points_; ++i) {
            result[i] = static_cast<uint8_t>(words_[i] & 0xFF);
        }
        return result;
    }

    // Validação estrita
    [[nodiscard]] bool is_valid() const noexcept;
    [[nodiscard]] std::string validation_error() const;

    // Presets canônicos (G29)
    [[nodiscard]] static DigitalPatternModel make_default();
    [[nodiscard]] static DigitalPatternModel make_square_wave(double freq_hz = DEFAULT_SQUARE_FREQUENCY_HZ,
        size_t points = DEFAULT_SQUARE_POINTS, double duty_cycle = DEFAULT_SQUARE_DUTY_CYCLE);
    [[nodiscard]] static DigitalPatternModel make_ckp_60_2(double rpm = DEFAULT_CKP_RPM,
        size_t points = DEFAULT_CKP_POINTS, bool degrees_720 = true, size_t cmp_track = 1,
        double cmp_phase_deg = DEFAULT_CMP_PHASE_DEGREES);
    [[nodiscard]] static DigitalPatternModel make_ckp_36_1(double rpm = DEFAULT_CKP_RPM,
        size_t points = DEFAULT_CKP_POINTS, bool degrees_720 = true, size_t cmp_track = 1,
        double cmp_phase_deg = DEFAULT_CMP_PHASE_DEGREES);
    [[nodiscard]] static DigitalPatternModel make_stepper_motor(double step_rate_hz = DEFAULT_STEPPER_RATE_HZ,
        StepperMode mode = StepperMode::FullStep, size_t cycles = DEFAULT_STEPPER_CYCLES);

    // Intercâmbio de arquivos .squ
    [[nodiscard]] static std::expected<DigitalPatternModel, std::string> load_squ_file(const std::filesystem::path& path);
    [[nodiscard]] std::expected<void, std::string> save_squ_file(const std::filesystem::path& path) const;
    [[nodiscard]] storage::SquPattern to_squ_pattern() const;
    [[nodiscard]] static DigitalPatternModel from_squ_pattern(const storage::SquPattern& squ);
    [[nodiscard]] const std::array<uint16_t, storage::SquPattern::INITIAL_LEVEL_WORDS>& initial_levels() const noexcept {
        return initial_levels_;
    }
    void set_initial_levels(const std::array<uint16_t, storage::SquPattern::INITIAL_LEVEL_WORDS>& levels) noexcept {
        initial_levels_ = levels;
    }

    // Protocolo e Hardware USB (G08 / G30)
    [[nodiscard]] std::vector<uint8_t> to_protocol_bytes() const;
    [[nodiscard]] std::expected<protocol::DigitalPatternPackets, core::DeviceError> encode_packets() const;
    [[nodiscard]] std::expected<std::array<uint8_t, protocol::GENERATOR_TIME_COMMAND_BYTES>, core::DeviceError>
        encode_time_packet() const;

private:
    std::string name_{"Padrão Personalizado"};
    double speed_us_{kDefaultSpeedUs};
    uint16_t num_tracks_{kDefaultTracks};
    uint32_t num_points_{kDefaultPoints};
    std::array<uint16_t, storage::SquPattern::INITIAL_LEVEL_WORDS> initial_levels_{};
    std::array<uint16_t, kMaxPoints> words_{};
};

} // namespace hantek::generator
