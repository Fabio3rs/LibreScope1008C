#include "hantek/presentation/session_sections.hpp"

#include "hantek/dsp/measurements.hpp"
#include "hantek/presentation/cursor_engine.hpp"
#include "hantek/presentation/generator_output.hpp"
#include "hantek/presentation/interface_preferences.hpp"
#include "hantek/presentation/math_engine.hpp"
#include "hantek/presentation/reference_channel.hpp"
#include "hantek/presentation/spectrum_engine.hpp"
#include "hantek/presentation/xy_engine.hpp"

namespace hantek::presentation {

void save_analysis(const SpectrumEngine& spectrum, const MathEngine& math, const XyEngine& xy,
                   const CursorEngine& cursors, storage::SessionDocument& doc) {
    doc.fft.enabled = spectrum.enabled();
    doc.fft.channel = spectrum.channel();
    doc.fft.window = spectrum.window();
    doc.fft.scale = spectrum.scale();
    doc.fft.size = spectrum.size();

    // 5. Math
    doc.math.enabled = math.enabled();
    doc.math.op = math.op();
    doc.math.channel_a = math.channel_a();
    doc.math.channel_b = math.channel_b();
    doc.math.scalar_b = math.scalar_b();
    doc.math.use_scalar_b = math.use_scalar_b();

    // 6. X-Y
    doc.xy.enabled = xy.enabled();
    doc.xy.channel_x = xy.channel_x();
    doc.xy.channel_y = xy.channel_y();
    doc.xy.deskew_seconds = xy.deskew_seconds();

    // 7. Cursors
    doc.cursors.mode = cursors.mode();
    doc.cursors.source = cursors.source();
    doc.cursors.cursor1_time = cursors.time1();
    doc.cursors.cursor2_time = cursors.time2();
    doc.cursors.cursor1_voltage = cursors.voltage1();
    doc.cursors.cursor2_voltage = cursors.voltage2();
}

void restore_analysis(const storage::SessionDocument& doc, SpectrumEngine& spectrum, MathEngine& math, XyEngine& xy,
                      CursorEngine& cursors) {
    spectrum.set_enabled(doc.fft.enabled);
    spectrum.set_channel(doc.fft.channel);
    spectrum.set_window(doc.fft.window);
    spectrum.set_scale(doc.fft.scale);
    spectrum.set_size(doc.fft.size);

    math.set_enabled(doc.math.enabled);
    math.set_operator(doc.math.op);
    math.set_channel_a(doc.math.channel_a);
    math.set_channel_b(doc.math.channel_b);
    math.set_scalar_b(doc.math.scalar_b);
    math.set_use_scalar_b(doc.math.use_scalar_b);

    xy.set_enabled(doc.xy.enabled);
    xy.set_channel_x(doc.xy.channel_x);
    xy.set_channel_y(doc.xy.channel_y);
    xy.set_deskew_seconds(doc.xy.deskew_seconds);

    cursors.set_mode(doc.cursors.mode);
    cursors.set_source_index(doc.cursors.source);
    cursors.set_time1(doc.cursors.cursor1_time);
    cursors.set_time2(doc.cursors.cursor2_time);
    cursors.set_voltage1(doc.cursors.cursor1_voltage);
    cursors.set_voltage2(doc.cursors.cursor2_voltage);
}

void save_reference(const ReferenceChannel& reference, storage::SessionDocument& doc) {
    const auto ref = reference.snapshot();
    doc.reference.enabled = reference.enabled();
    doc.reference.name = ref.name;
    doc.reference.source_description = ref.source_description;
    doc.reference.volt_div = ref.display_volt_div;
    doc.reference.offset_volts = ref.display_offset_volts;
    doc.reference.unit = core::to_string(ref.unit);
    doc.reference.nominal_range = static_cast<int>(ref.nominal_range);
    doc.reference.probe_attenuation = ref.probe_attenuation;
    doc.reference.acquisition = ref.acquisition;
    doc.reference.timing = ref.timing;
    doc.reference.samples = ref.samples;
    doc.reference.sample_rate_hz = ref.sample_rate_hz;
}

void restore_reference(const storage::SessionDocument& doc, ReferenceChannel& reference) {
    dsp::ReferenceTrace ref;
    bool enabled = false;
    if (!doc.reference.samples.empty()) {
        ref.name = doc.reference.name;
        ref.source_description = doc.reference.source_description;
        ref.display_volt_div = doc.reference.volt_div;
        ref.display_offset_volts = doc.reference.offset_volts;
        for (int i = 0; i <= static_cast<int>(core::PhysicalUnit::VoltsSquared); ++i) {
            const auto unit = static_cast<core::PhysicalUnit>(i);
            if (core::to_string(unit) == doc.reference.unit) {
                ref.unit = unit;
                break;
            }
        }
        ref.nominal_range = static_cast<core::VoltageRange>(doc.reference.nominal_range);
        ref.probe_attenuation = static_cast<float>(doc.reference.probe_attenuation);
        ref.acquisition = doc.reference.acquisition;
        ref.timing = doc.reference.timing;
        ref.samples = doc.reference.samples;
        ref.sample_rate_hz = doc.reference.sample_rate_hz;
        ref.statistics = dsp::SignalProcessor::calculate_all_measurements(
            ref.samples, ref.sample_rate_hz);
        ref.visible = true;
        enabled = doc.reference.enabled;
    }
    reference.set(std::move(ref), enabled);
}

void save_generator(const GeneratorOutput& generator, storage::SessionDocument& doc) {
    const auto pattern = generator.editor().snapshot();
    doc.generator.configured = generator.configured();
    // REGRA DE SEGURANÇA G32: Salva sempre como running = false
    doc.generator.running = false;
    doc.generator.preset_name = pattern.name();
    doc.generator.step_us = pattern.step_us();
    doc.generator.point_count = static_cast<int>(pattern.point_count());
    doc.generator.track_count = static_cast<int>(pattern.track_count());
    doc.generator.pattern_bytes = pattern.to_byte_positions();
    doc.generator.initial_levels = pattern.initial_levels();
}

void restore_generator_pattern(const storage::SessionDocument& doc, generator::PatternEditor& editor) {
    editor.update([&](generator::DigitalPatternModel& pattern) {
        pattern.set_point_count(static_cast<size_t>(doc.generator.point_count));
        pattern.set_step_us(doc.generator.step_us);
        pattern.set_track_count(static_cast<uint16_t>(doc.generator.track_count));
        pattern.set_name(doc.generator.preset_name);
        pattern.set_initial_levels(doc.generator.initial_levels);
        for (size_t p = 0; p < doc.generator.pattern_bytes.size() &&
                           p < pattern.point_count();
             ++p) {
            pattern.set_point_mask(p, doc.generator.pattern_bytes[p]);
        }
    });
}

void save_preferences(const InterfacePreferences& preferences, storage::SessionDocument& doc) {
    doc.preferences.theme = preferences.theme().toStdString();
    doc.preferences.grid_style = preferences.grid_style().toStdString();
    doc.preferences.grid_intensity = preferences.grid_intensity();
    doc.preferences.show_grid = preferences.show_grid();
    doc.preferences.show_sidebar = preferences.show_sidebar();
    doc.preferences.show_measurements = preferences.show_measurements();
    doc.preferences.language = preferences.language().toStdString();
}

void restore_preferences(const storage::SessionDocument& doc, InterfacePreferences& preferences) {
    preferences.assign({QString::fromStdString(doc.preferences.theme),
                         QString::fromStdString(doc.preferences.grid_style), doc.preferences.grid_intensity,
                         doc.preferences.show_grid, doc.preferences.show_sidebar, doc.preferences.show_measurements,
                         QString::fromStdString(doc.preferences.language)});
}

} // namespace hantek::presentation
