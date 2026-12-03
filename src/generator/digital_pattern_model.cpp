#include "hantek/generator/digital_pattern_model.hpp"
#include "hantek/core/staged_output.hpp"

#include <cerrno>
#include <system_error>
#include <fstream>
#include <cmath>
#include <algorithm>
#include <sstream>
#include <iterator>

namespace hantek::generator {

namespace {

constexpr int DIGITAL_TRACK_SLOTS = protocol::DigitalPattern::TRACK_SLOTS;
constexpr double MICROSECONDS_PER_SECOND = 1'000'000.0;
constexpr double MICROSECONDS_PER_MINUTE = 60.0 * MICROSECONDS_PER_SECOND;
constexpr int FOUR_STROKE_REVOLUTIONS = 2;
constexpr double DEGREES_PER_REVOLUTION = 360.0;
constexpr double CMP_PULSE_WIDTH_DEGREES = 30.0;
constexpr double CKP_TOOTH_HIGH_DUTY_CYCLE = 0.5;

} // namespace

DigitalPatternModel::DigitalPatternModel()
    : DigitalPatternModel(kDefaultPoints, kDefaultSpeedUs, kDefaultTracks) {}

DigitalPatternModel::DigitalPatternModel(size_t num_points, double speed_us, uint16_t num_tracks)
    : speed_us_(speed_us), num_tracks_(num_tracks), num_points_(static_cast<uint32_t>(std::clamp(num_points, size_t(1), kMaxPoints)))
{
    words_.fill(0);
}

double DigitalPatternModel::frequency_hz() const noexcept {
    if (speed_us_ <= 0.0 || num_points_ == 0) {
        return 0.0;
    }
    const double period_us = speed_us_ * static_cast<double>(num_points_);
    return MICROSECONDS_PER_SECOND / period_us;
}

double DigitalPatternModel::rpm(bool degrees_720) const noexcept {
    if (speed_us_ <= 0.0 || num_points_ == 0) {
        return 0.0;
    }
    const double mult = degrees_720 ? FOUR_STROKE_REVOLUTIONS * MICROSECONDS_PER_MINUTE : MICROSECONDS_PER_MINUTE;
    return mult / (speed_us_ * static_cast<double>(num_points_));
}

bool DigitalPatternModel::set_point_count(size_t points) {
    if (points == 0 || points > kMaxPoints) {
        return false;
    }
    num_points_ = static_cast<uint32_t>(points);
    return true;
}

bool DigitalPatternModel::set_track_count(uint16_t tracks) {
    if (!protocol::supports_generator_track_count(tracks)) {
        return false;
    }
    num_tracks_ = tracks;
    return true;
}

bool DigitalPatternModel::set_step_us(double step_us) {
    if (!std::isfinite(step_us) || step_us < kMinSpeedUs ||
        step_us > kMaxSpeedUs) {
        return false;
    }
    speed_us_ = step_us;
    return true;
}

bool DigitalPatternModel::set_frequency_hz(double freq_hz) {
    if (!std::isfinite(freq_hz) || freq_hz <= 0.0 || num_points_ == 0) {
        return false;
    }
    const double period_us = MICROSECONDS_PER_SECOND / freq_hz;
    const double step_us = period_us / static_cast<double>(num_points_);
    return set_step_us(step_us);
}

bool DigitalPatternModel::set_rpm(double engine_rpm, bool degrees_720) {
    if (!std::isfinite(engine_rpm) || engine_rpm <= 0.0 || num_points_ == 0) {
        return false;
    }
    const double mult = degrees_720 ? FOUR_STROKE_REVOLUTIONS * MICROSECONDS_PER_MINUTE : MICROSECONDS_PER_MINUTE;
    const double step_us = mult / (static_cast<double>(num_points_) * engine_rpm);
    return set_step_us(step_us);
}

bool DigitalPatternModel::get_bit(size_t point, size_t track) const {
    if (point >= num_points_ || track >= DIGITAL_TRACK_SLOTS) {
        return false;
    }
    return (words_[point] & (1 << track)) != 0;
}

bool DigitalPatternModel::set_bit(size_t point, size_t track, bool high) {
    if (point >= num_points_ || track >= DIGITAL_TRACK_SLOTS) {
        return false;
    }
    if (high) {
        words_[point] |= static_cast<uint16_t>(1 << track);
    } else {
        words_[point] &= static_cast<uint16_t>(~(1 << track));
    }
    return true;
}

bool DigitalPatternModel::toggle_bit(size_t point, size_t track) {
    if (point >= num_points_ || track >= DIGITAL_TRACK_SLOTS) {
        return false;
    }
    words_[point] ^= static_cast<uint16_t>(1 << track);
    return true;
}

uint8_t DigitalPatternModel::get_point_mask(size_t point) const {
    if (point >= num_points_) {
        return 0;
    }
    return static_cast<uint8_t>(words_[point] & 0xFF);
}

bool DigitalPatternModel::set_point_mask(size_t point, uint8_t mask) {
    if (point >= num_points_) {
        return false;
    }
    words_[point] = static_cast<uint16_t>(mask);
    return true;
}

void DigitalPatternModel::invert_track(size_t track) {
    if (track >= DIGITAL_TRACK_SLOTS) {
        return;
    }
    const uint16_t mask = static_cast<uint16_t>(1 << track);
    for (size_t i = 0; i < num_points_; ++i) {
        words_[i] ^= mask;
    }
}

void DigitalPatternModel::set_track_level(size_t track, bool high) {
    if (track >= DIGITAL_TRACK_SLOTS) {
        return;
    }
    const uint16_t mask = static_cast<uint16_t>(1 << track);
    for (size_t i = 0; i < num_points_; ++i) {
        if (high) {
            words_[i] |= mask;
        } else {
            words_[i] &= static_cast<uint16_t>(~mask);
        }
    }
}

void DigitalPatternModel::set_track_pulse(size_t track, size_t start_point, size_t pulse_width, bool high) {
    if (track >= DIGITAL_TRACK_SLOTS || start_point >= num_points_) {
        return;
    }
    const size_t end_point = std::min(static_cast<size_t>(num_points_), start_point + pulse_width);
    for (size_t i = start_point; i < end_point; ++i) {
        set_bit(i, track, high);
    }
}

void DigitalPatternModel::clear_all() {
    words_.fill(0);
}

std::vector<uint8_t> DigitalPatternModel::get_track_samples(size_t track) const {
    std::vector<uint8_t> result(num_points_, 0);
    if (track >= DIGITAL_TRACK_SLOTS) {
        return result;
    }
    const uint16_t mask = static_cast<uint16_t>(1 << track);
    for (size_t i = 0; i < num_points_; ++i) {
        result[i] = (words_[i] & mask) ? 1 : 0;
    }
    return result;
}

bool DigitalPatternModel::is_valid() const noexcept {
    return num_points_ >= 1 && num_points_ <= kMaxPoints &&
           std::isfinite(speed_us_) && speed_us_ >= kMinSpeedUs && speed_us_ <= kMaxSpeedUs &&
           protocol::supports_generator_track_count(num_tracks_);
}

std::string DigitalPatternModel::validation_error() const {
    if (num_points_ == 0) {
        return "Quantidade de pontos não pode ser zero";
    }
    if (num_points_ > kMaxPoints) {
        return "Quantidade de pontos excede limite de 1440";
    }
    if (!std::isfinite(speed_us_) || speed_us_ < kMinSpeedUs) {
        return "Passo de tempo (step_us) inferior ao limite mínimo (1 µs)";
    }
    if (speed_us_ > kMaxSpeedUs) {
        return "Passo de tempo (step_us) superior ao limite máximo (30 s)";
    }
    if (!protocol::supports_generator_track_count(num_tracks_)) {
        return "Trilhas ativas devem ser 3, 5 ou 8";
    }
    return "";
}

DigitalPatternModel DigitalPatternModel::make_default() {
    DigitalPatternModel model(kDefaultPoints, kDefaultSpeedUs, kDefaultTracks);
    model.set_name("Padrão Inicial Hantek (40 posições)");

    // Padrão de inicialização clássico do Scope.exe (níveis alternados)
    for (size_t track = 0; track < DIGITAL_TRACK_SLOTS; ++track) {
        bool state = (track % 2 == 0);
        for (size_t pt = 0; pt < kDefaultPoints; ++pt) {
            model.set_bit(pt, track, state);
            if ((pt + 1) % (track + 2) == 0) {
                state = !state;
            }
        }
    }
    return model;
}

DigitalPatternModel DigitalPatternModel::make_square_wave(double freq_hz, size_t points, double duty_cycle) {
    DigitalPatternModel model(points, kDefaultSpeedUs, kDefaultTracks);
    model.set_name("Onda Quadrada");
    model.set_frequency_hz(freq_hz);

    constexpr double MIN_SQUARE_DUTY_CYCLE = 0.05;
    constexpr double MAX_SQUARE_DUTY_CYCLE = 0.95;
    duty_cycle = std::clamp(duty_cycle, MIN_SQUARE_DUTY_CYCLE, MAX_SQUARE_DUTY_CYCLE);
    const size_t high_pts = static_cast<size_t>(std::round(static_cast<double>(model.point_count()) * duty_cycle));

    for (size_t i = 0; i < model.point_count(); ++i) {
        bool high = (i < high_pts);
        model.set_bit(i, 0, high); // D0: Onda quadrada com duty configurado
        model.set_bit(i, 1, !high); // D1: Sinal invertido complementar
    }
    return model;
}

DigitalPatternModel DigitalPatternModel::make_ckp_60_2(
    double rpm,
    size_t points,
    bool degrees_720,
    size_t cmp_track,
    double cmp_phase_deg)
{
    DigitalPatternModel model(points, kDefaultSpeedUs, kDefaultTracks);
    model.set_name("Roda Fônica CKP 60-2");
    model.set_rpm(rpm, degrees_720);

    const size_t total_pts = model.point_count();
    const size_t num_revs = degrees_720 ? FOUR_STROKE_REVOLUTIONS : 1;
    const double pts_per_rev = static_cast<double>(total_pts) / static_cast<double>(num_revs);
    constexpr double TOOTH_POSITIONS = 60.0;
    constexpr int MISSING_TEETH = 2;
    const double pts_per_tooth = pts_per_rev / TOOTH_POSITIONS;

    for (size_t pt = 0; pt < total_pts; ++pt) {
        const double pos_in_rev = std::fmod(static_cast<double>(pt), pts_per_rev);
        const double tooth_idx = pos_in_rev / pts_per_tooth;

        if (tooth_idx < TOOTH_POSITIONS - MISSING_TEETH) {
            // Dente normal: metade alto, metade baixo
            const double frac = tooth_idx - std::floor(tooth_idx);
            model.set_bit(pt, 0, frac < CKP_TOOTH_HIGH_DUTY_CYCLE);
        } else {
            // Falha de sincronismo (2 dentes ausentes em nível baixo)
            model.set_bit(pt, 0, false);
        }
    }

    // Sinal de comando CMP em trilha dedicada (se solicitado)
    if (cmp_track < DIGITAL_TRACK_SLOTS) {
        const double total_deg = degrees_720 ? FOUR_STROKE_REVOLUTIONS * DEGREES_PER_REVOLUTION : DEGREES_PER_REVOLUTION;
        const double deg_per_pt = total_deg / static_cast<double>(total_pts);

        for (size_t pt = 0; pt < total_pts; ++pt) {
            double angle = static_cast<double>(pt) * deg_per_pt;
            while (angle >= total_deg) {
                angle -= total_deg;
            }

            double diff = angle - cmp_phase_deg;
            while (diff < 0.0) {
                diff += total_deg;
            }
            while (diff >= total_deg) {
                diff -= total_deg;
            }

            if (diff <= CMP_PULSE_WIDTH_DEGREES) {
                model.set_bit(pt, cmp_track, true);
            }
        }
    }

    return model;
}

DigitalPatternModel DigitalPatternModel::make_ckp_36_1(
    double rpm,
    size_t points,
    bool degrees_720,
    size_t cmp_track,
    double cmp_phase_deg)
{
    DigitalPatternModel model(points, kDefaultSpeedUs, kDefaultTracks);
    model.set_name("Roda Fônica CKP 36-1");
    model.set_rpm(rpm, degrees_720);

    const size_t total_pts = model.point_count();
    const size_t num_revs = degrees_720 ? FOUR_STROKE_REVOLUTIONS : 1;
    const double pts_per_rev = static_cast<double>(total_pts) / static_cast<double>(num_revs);
    constexpr double TOOTH_POSITIONS = 36.0;
    constexpr int MISSING_TEETH = 1;
    const double pts_per_tooth = pts_per_rev / TOOTH_POSITIONS;

    for (size_t pt = 0; pt < total_pts; ++pt) {
        const double pos_in_rev = std::fmod(static_cast<double>(pt), pts_per_rev);
        const double tooth_idx = pos_in_rev / pts_per_tooth;

        if (tooth_idx < TOOTH_POSITIONS - MISSING_TEETH) {
            // 35 dentes ativos
            const double frac = tooth_idx - std::floor(tooth_idx);
            model.set_bit(pt, 0, frac < CKP_TOOTH_HIGH_DUTY_CYCLE);
        } else {
            // 1 dente ausente em nível baixo
            model.set_bit(pt, 0, false);
        }
    }

    if (cmp_track < DIGITAL_TRACK_SLOTS) {
        const double total_deg = degrees_720 ? FOUR_STROKE_REVOLUTIONS * DEGREES_PER_REVOLUTION : DEGREES_PER_REVOLUTION;
        const double deg_per_pt = total_deg / static_cast<double>(total_pts);

        for (size_t pt = 0; pt < total_pts; ++pt) {
            double angle = static_cast<double>(pt) * deg_per_pt;
            while (angle >= total_deg) {
                angle -= total_deg;
            }

            double diff = angle - cmp_phase_deg;
            while (diff < 0.0) {
                diff += total_deg;
            }
            while (diff >= total_deg) {
                diff -= total_deg;
            }

            if (diff <= CMP_PULSE_WIDTH_DEGREES) {
                model.set_bit(pt, cmp_track, true);
            }
        }
    }

    return model;
}

DigitalPatternModel DigitalPatternModel::make_stepper_motor(
    double step_rate_hz,
    StepperMode mode,
    size_t cycles)
{
    cycles = std::max(size_t(1), cycles);
    // Tabela de sequências para 4 saídas D0..D3 (Fases A, B, /A, /B)
    static constexpr uint8_t kFullStepSeq[4] = { 0b0011, 0b0110, 0b1100, 0b1001 };
    static constexpr uint8_t kWaveSeq[4]     = { 0b0001, 0b0010, 0b0100, 0b1000 };
    static constexpr uint8_t kHalfStepSeq[8] = { 0b0001, 0b0011, 0b0010, 0b0110, 0b0100, 0b1100, 0b1000, 0b1001 };

    static_assert(std::size(kFullStepSeq) == std::size(kWaveSeq));
    const size_t steps_per_cycle = mode == StepperMode::HalfStep ? std::size(kHalfStepSeq) : std::size(kFullStepSeq);
    size_t total_pts = std::min(kMaxPoints, steps_per_cycle * cycles);
    constexpr double FALLBACK_STEPPER_STEP_US = 1000.0;
    DigitalPatternModel model(total_pts, FALLBACK_STEPPER_STEP_US, kDefaultTracks);
    model.set_name("Motor de Passo 4 Fases");

    const double step_us = (step_rate_hz > 0.0) ? (MICROSECONDS_PER_SECOND / step_rate_hz) : FALLBACK_STEPPER_STEP_US;
    model.set_step_us(step_us);

    for (size_t pt = 0; pt < total_pts; ++pt) {
        size_t step_idx = pt % steps_per_cycle;
        uint8_t mask = 0;
        if (mode == StepperMode::FullStep) {
            mask = kFullStepSeq[step_idx];
        } else if (mode == StepperMode::WaveDrive) {
            mask = kWaveSeq[step_idx];
        } else {
            mask = kHalfStepSeq[step_idx];
        }
        model.set_point_mask(pt, mask);
    }

    return model;
}

std::expected<DigitalPatternModel, std::string> DigitalPatternModel::load_squ_file(const std::filesystem::path& path) {
    std::ifstream is(path, std::ios::binary);
    if (!is.is_open()) {
        const std::error_code error(errno, std::generic_category());
        const auto name = path.u8string();
        return std::unexpected("Não foi possível abrir o arquivo SQU " +
                               std::string(name.begin(), name.end()) + " (" + error.message() + ")");
    }
    auto read_res = storage::SquFormat::read(is);
    if (!read_res.has_value()) {
        return std::unexpected("Falha ao decodificar formato SQU binário");
    }
    auto pattern = from_squ_pattern(*read_res);
    if (!pattern.is_valid()) {
        return std::unexpected(pattern.validation_error());
    }
    return pattern;
}

std::expected<void, std::string> DigitalPatternModel::save_squ_file(const std::filesystem::path& path) const {
    if (!is_valid()) {
        return std::unexpected(validation_error());
    }
    core::StagedOutput staging;
    if (!staging.prepare(path, true)) {
        return std::unexpected("Falha ao preparar arquivo temporário para SQU");
    }
    std::ofstream os(staging.file(), std::ios::binary);
    if (!os.is_open()) {
        const std::error_code error(errno, std::generic_category());
        const auto name = path.u8string();
        return std::unexpected("Não foi possível criar o arquivo SQU " +
                               std::string(name.begin(), name.end()) + " (" + error.message() + ")");
    }
    auto squ = to_squ_pattern();
    auto write_res = storage::SquFormat::write(os, squ);
    if (!write_res.has_value()) {
        return std::unexpected("Erro de I/O ao gravar padrão SQU");
    }
    os.close();
    if (!os) {
        return std::unexpected("Falha de I/O ao fechar o arquivo SQU");
    }
    if (!staging.publish(path, true)) {
        return std::unexpected("Falha ao substituir o arquivo SQU");
    }
    return {};
}

storage::SquPattern DigitalPatternModel::to_squ_pattern() const {
    storage::SquPattern squ{};
    squ.speed_us = speed_us_;
    squ.num_tracks = num_tracks_;
    squ.num_points = num_points_;
    squ.initial_levels = initial_levels_;
    squ.words = words_;
    return squ;
}

DigitalPatternModel DigitalPatternModel::from_squ_pattern(const storage::SquPattern& squ) {
    DigitalPatternModel model(squ.num_points, squ.speed_us, squ.num_tracks);
    model.initial_levels_ = squ.initial_levels;
    model.words_ = squ.words;
    return model;
}

std::vector<uint8_t> DigitalPatternModel::to_protocol_bytes() const {
    std::vector<uint8_t> bytes(num_points_, 0);
    for (size_t i = 0; i < num_points_; ++i) {
        bytes[i] = static_cast<uint8_t>(words_[i] & 0xFF);
    }
    return bytes;
}

std::expected<protocol::DigitalPatternPackets, core::DeviceError> DigitalPatternModel::encode_packets() const {
    if (!is_valid()) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    auto bytes = to_protocol_bytes();
    protocol::DigitalPattern pat{ std::span<const uint8_t>(bytes.data(), bytes.size()) };
    return protocol::encode_digital_pattern(pat);
}

std::expected<std::array<uint8_t, protocol::GENERATOR_TIME_COMMAND_BYTES>, core::DeviceError>
DigitalPatternModel::encode_time_packet() const {
    if (!is_valid()) {
        return std::unexpected(core::DeviceError::InvalidParameter);
    }
    return protocol::encode_generator_time(speed_us_, static_cast<uint8_t>(num_tracks_));
}

} // namespace hantek::generator
