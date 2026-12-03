#include <gtest/gtest.h>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cassert>
#include <charconv>
#include <iostream>
#include <limits>
#include <string>
#include <cmath>
#include <vector>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <QGuiApplication>
#include <QTemporaryDir>
#include <QFileInfo>
#include <QUrl>
#include "hantek/storage/report_generator.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"

using namespace hantek;


namespace {
namespace {

constexpr int DEFAULT_FIXTURE_POINTS = 2000;
constexpr double DEFAULT_FIXTURE_RATE_HZ = 100'000.0;

// The CSV is written in the "C" format; std::stod would follow the locale Qt applied.
double first_column(const std::string& line) {
    double value = std::numeric_limits<double>::quiet_NaN();
    const auto comma = line.find(',');
    assert(comma != std::string::npos);
    const auto end = line.data() + comma;
    const auto result = std::from_chars(line.data(), end, value);
    assert(result.ec == std::errc{} && result.ptr == end);
    return value;
}

storage::WaveformExportData make_sample_data(size_t n_points = DEFAULT_FIXTURE_POINTS,
                                            double sample_rate = DEFAULT_FIXTURE_RATE_HZ) {
    constexpr double SINE_AMPLITUDE_V = 2.5;
    constexpr double SINE_FREQUENCY_HZ = 1000.0;
    constexpr double SQUARE_FREQUENCY_HZ = 500.0;
    constexpr double SQUARE_DUTY_FRACTION = 0.5;
    constexpr float SQUARE_HIGH_V = 3.3F;
    storage::WaveformExportData d;
    d.sample_rate_hz = sample_rate;
    d.timebase_s_per_div = 0.001;
    d.timebase_index = 3;
    d.trigger_description = "CH1 Borda de Subida @ 1.50 V";
    d.acquisition_mode = "Triggered (Bloco de 4000 Amostras)";

    // CH1: Senoide 1 kHz 5Vpp
    d.channels[0].channel_id = 1;
    d.channels[0].active = true;
    d.channels[0].name = "CH1";
    d.channels[0].volt_div = 1.0;
    d.channels[0].offset_volts = 0.0;
    d.channels[0].color = "#FFE600";
    d.channels[0].probe_name = "1X (Direta)";
    d.channels[0].unit = "V";
    d.channels[0].samples.resize(n_points);

    for (size_t i = 0; i < n_points; ++i) {
        double t = static_cast<double>(i) / sample_rate;
        d.channels[0].samples[i] = static_cast<float>(SINE_AMPLITUDE_V * std::sin(2.0 * M_PI * SINE_FREQUENCY_HZ * t));
    }
    d.channels[0].stats.valid = true;
    d.channels[0].stats.vpp_volts = 5.0F;
    d.channels[0].stats.rms_volts = 1.76F;
    d.channels[0].stats.max_volts = 2.5F;
    d.channels[0].stats.min_volts = -2.5F;
    d.channels[0].stats.top_volts = 2.45F;
    d.channels[0].stats.base_volts = -2.45F;
    d.channels[0].stats.vamp_volts = 4.9F;
    d.channels[0].stats.mean_volts = 0.0F;
    d.channels[0].stats.estimated_freq_hz = 1000.0F;
    d.channels[0].stats.period_sec = 0.001F;
    d.channels[0].stats.rise_time_sec = 0.0002F;
    d.channels[0].stats.fall_time_sec = 0.0002F;
    d.channels[0].stats.pos_duty_cycle = 50.0F;
    d.channels[0].stats.neg_duty_cycle = 50.0F;
    d.channels[0].stats.pos_width_sec = 0.0005F;
    d.channels[0].stats.neg_width_sec = 0.0005F;
    d.channels[0].stats.overshoot_percent = 2.0F;
    d.channels[0].stats.preshoot_percent = 1.0F;

    // CH2: Onda Quadrada 500 Hz 3.3V
    d.channels[1].channel_id = 2;
    d.channels[1].active = true;
    d.channels[1].name = "CH2";
    d.channels[1].volt_div = 1.0;
    d.channels[1].offset_volts = 0.0;
    d.channels[1].color = "#00E5FF";
    d.channels[1].probe_name = "1X (Direta)";
    d.channels[1].unit = "V";
    d.channels[1].samples.resize(n_points);

    for (size_t i = 0; i < n_points; ++i) {
        double t = static_cast<double>(i) / sample_rate;
        double phase = std::fmod(t * SQUARE_FREQUENCY_HZ, 1.0);
        d.channels[1].samples[i] = (phase < SQUARE_DUTY_FRACTION) ? SQUARE_HIGH_V : 0.0F;
    }
    d.channels[1].stats.valid = true;
    d.channels[1].stats.vpp_volts = 3.3F;
    d.channels[1].stats.estimated_freq_hz = 500.0F;

    // Demais canais inativos por padrão
    for (size_t ch = 2; ch < 8; ++ch) {
        d.channels[ch].channel_id = static_cast<int>(ch + 1);
        d.channels[ch].active = false;
        d.channels[ch].name = "CH" + std::to_string(ch + 1);
    }

    return d;
}

} // namespace

void test_report_measurements_follow_selection() {
    auto data = make_sample_data(100, 1000.0);
    for (size_t i = 1; i < data.channels.size(); ++i) {
        data.channels[i].active = false;
    }
    auto& channel = data.channels[0];
    channel.unit.clear();
    channel.samples.assign(100, 20.0F);
    std::fill_n(channel.samples.begin(), 25, 2.0F);
    channel.stats.valid = true;
    channel.stats.max_volts = 20.0F;
    storage::ReportOptions options;
    options.start_time_s = 0.005;
    options.end_time_s = 0.020;
    options.include_waveform_image = false;
    const QTemporaryDir directory;
    assert(directory.isValid());
    const auto path = directory.filePath("selection.html").toStdString();
    assert(storage::ReportGenerator::generate_html_report(path, data, options));
    std::ifstream report(path, std::ios::binary);
    std::ostringstream content;
    content << report.rdbuf();
    report.close();
    assert(content.str().find("Intervalo solicitado") != std::string::npos);
    assert(content.str().find("Vmax (Máximo)</strong></td><td>2.000</td>") != std::string::npos);
    assert(content.str().find("Frequência</strong></td><td><span style=\"color:#94A3B8;\">---</span></td>") != std::string::npos);
    assert(content.str().find("+Duty Cycle</strong></td><td><span style=\"color:#94A3B8;\">---</span></td>") != std::string::npos);

    auto extreme_data = data;
    auto& extreme = extreme_data.channels[0].samples;
    const auto limit = std::numeric_limits<float>::max();
    std::ranges::fill(extreme, limit);
    extreme[10] = -limit;
    const auto extreme_path = directory.filePath("extreme.html").toStdString();
    assert(storage::ReportGenerator::generate_html_report(extreme_path, extreme_data, options));
    std::ifstream extreme_report(extreme_path, std::ios::binary);
    std::ostringstream extreme_content;
    extreme_content << extreme_report.rdbuf();
    const auto expected_vpp = QString::number(2.0 * limit, 'f', 3).toStdString();
    assert(extreme_content.str().find("Vpp (Pico a Pico)</strong></td><td>" + expected_vpp + "</td>") !=
           std::string::npos);

    options.start_time_s = 0.200;
    options.end_time_s = 0.300;
    assert(!storage::ReportGenerator::generate_html_report(path, data, options));
    std::ifstream previous_report(path, std::ios::binary);
    std::ostringstream previous_content;
    previous_content << previous_report.rdbuf();
    assert(previous_content.str() == content.str());
    const auto image_path = directory.filePath("empty-selection.png").toStdString();
    assert(!storage::ReportGenerator::export_waveform_image_file(image_path, data, options));
    assert(!std::filesystem::exists(image_path));
}

void test_report_plot_breaks_at_gap() {
    constexpr int TRACE_SAMPLES = 300;
    constexpr int GAP_START_INDEX = 100;
    constexpr int GAP_END_INDEX = 200;
    constexpr int SCAN_TOP_PX = 60;
    constexpr int SCAN_BOTTOM_EXCLUSIVE_PX = 340;
    storage::WaveformExportData data;
    for (auto &channel : data.channels) {
        channel.active = false;
    }
    auto& channel = data.channels[0];
    channel.active = true;
    channel.color = "#FF0000";
    channel.samples.assign(TRACE_SAMPLES, 1.0F);
    std::fill(channel.samples.begin() + GAP_START_INDEX, channel.samples.begin() + GAP_END_INDEX,
              std::numeric_limits<float>::quiet_NaN());
    storage::ReportOptions options;
    options.chart_width = 600;
    options.chart_height = 400;
    const auto image = storage::ReportGenerator::render_waveform_image(data, options);
    const auto has_red = [&](int left, int right) {
        for (int y = SCAN_TOP_PX; y < SCAN_BOTTOM_EXCLUSIVE_PX; ++y) {
            for (int x = left; x < right; ++x) {
                const auto color = image.pixelColor(x, y);
                if (color.red() > 180 && color.green() < 70 &&
                    color.blue() < 70) {
                    return true;
                }
            }
        }
        return false;
    };
    assert(has_red(115, 170));
    assert(!has_red(270, 340));
    assert(has_red(450, 510));
}

void test_render_waveform_image() {
    std::cout << "[TEST] test_render_waveform_image..." << std::endl;

    auto data = make_sample_data();
    storage::ReportOptions opt;
    opt.chart_width = 800;
    opt.chart_height = 450;
    opt.print_friendly = true;

    QImage img = storage::ReportGenerator::render_waveform_image(data, opt);
    assert(!img.isNull());
    assert(img.width() == 800);
    assert(img.height() == 450);

    // Salvar e verificar arquivo PNG
    std::string test_dir = "test_export_output";
    std::filesystem::create_directories(test_dir);
    std::string png_path = test_dir + "/waveform_print.png";

    auto res = storage::ReportGenerator::export_waveform_image_file(png_path, data, opt);
    assert(res.has_value());
    assert(std::filesystem::exists(png_path));

    // Validar assinatura mágica PNG: 0x89 'P' 'N' 'G'
    std::ifstream in(png_path, std::ios::binary);
    assert(in.is_open());
    char magic[4];
    in.read(magic, 4);
    in.close();
    assert(magic[0] == '\x89' && magic[1] == 'P' && magic[2] == 'N' && magic[3] == 'G');

    // Testar versão escura (dark theme)
    opt.print_friendly = false;
    std::string dark_png_path = test_dir + "/waveform_dark.png";
    auto dark_res = storage::ReportGenerator::export_waveform_image_file(dark_png_path, data, opt);
    assert(dark_res.has_value());
    assert(std::filesystem::exists(dark_png_path));

    std::filesystem::remove_all(test_dir);
    std::cout << " -> OK" << std::endl;
}

void test_empty_report() {
    std::cout << "[TEST] test_empty_report..." << std::endl;

    storage::WaveformExportData empty_data;
    for (size_t ch = 0; ch < 8; ++ch) {
        empty_data.channels[ch].channel_id = static_cast<int>(ch + 1);
        empty_data.channels[ch].active = false;
        empty_data.channels[ch].samples.clear();
    }

    storage::ReportOptions opt;
    opt.title = "Relatório Vazio de Teste";

    // A renderização de imagem para relatório vazio deve desenhar aviso sem travar
    QImage img = storage::ReportGenerator::render_waveform_image(empty_data, opt);
    assert(!img.isNull());

    std::string test_dir = "test_export_empty";
    std::filesystem::create_directories(test_dir);
    std::string html_path = test_dir + "/empty_report.html";
    std::string pdf_path = test_dir + "/empty_report.pdf";

    auto html_res = storage::ReportGenerator::generate_html_report(html_path, empty_data, opt);
    assert(html_res.has_value());
    assert(std::filesystem::exists(html_path));

    auto pdf_res = storage::ReportGenerator::generate_pdf_report(pdf_path, empty_data, opt);
    assert(pdf_res.has_value());
    assert(std::filesystem::exists(pdf_path));

    std::filesystem::remove_all(test_dir);
    std::cout << " -> OK (Relatório vazio gerado com aviso sem travamentos)" << std::endl;
}

void test_long_signals_min_max_decimation() {
    std::cout << "[TEST] test_long_signals_min_max_decimation..." << std::endl;

    // 100.000 amostras
    auto data = make_sample_data(100'000, 1'000'000.0);
    storage::ReportOptions opt;
    opt.chart_width = 1200;
    opt.chart_height = 600;

    QImage img = storage::ReportGenerator::render_waveform_image(data, opt);
    assert(!img.isNull());
    assert(img.width() == 1200);
    assert(img.height() == 600);

    std::cout << " -> OK (Sinal longo de 100k pontos decimado com sucesso)" << std::endl;
}

void test_multiple_channels_and_reference() {
    std::cout << "[TEST] test_multiple_channels_and_reference..." << std::endl;

    constexpr int PLOT_LEFT_MARGIN_PX = 60;
    constexpr int PLOT_RIGHT_MARGIN_PX = 30;
    constexpr int PLOT_TOP_MARGIN_PX = 40;
    constexpr int PLOT_BOTTOM_MARGIN_PX = 50;
    constexpr int PLOT_BORDER_INSET_PX = 4;
    constexpr int MIDPOINT_EXCLUSION_PX = 8;
    auto data = make_sample_data();
    data.source = core::SignalSource::RecordingReplay;
    data.gap_before = true;
    data.gap_duration_ns = 123'456;
    // Ativar todos os 8 canais com traços distintos
    for (size_t ch = 2; ch < 8; ++ch) {
        data.channels[ch].active = true;
        data.channels[ch].volt_div = 2.0;
        data.channels[ch].offset_volts = static_cast<double>(ch - 4);
        data.channels[ch].color = "#FF9100";
        data.channels[ch].samples.resize(DEFAULT_FIXTURE_POINTS, static_cast<float>(ch));
    }

    // Adicionar curva de referência REF
    storage::WaveformExportData::ChannelData ref;
    ref.name = "REF_SINAL_PADRAO";
    ref.volt_div = 1.0;
    ref.offset_volts = 0.0;
    ref.unit = "V";
    ref.samples.resize(DEFAULT_FIXTURE_POINTS, 1.25F);
    data.reference_trace = ref;
    data.reference_sample_rate_hz = data.sample_rate_hz;

    storage::ReportOptions opt;
    opt.include_waveform_image = true;
    opt.include_measurements_table = true;

    QImage img = storage::ReportGenerator::render_waveform_image(data, opt);
    assert(!img.isNull());

    // A reference with twice the sample rate spans half the acquisition chart.
    data.reference_sample_rate_hz = 2 * data.sample_rate_hz;
    const auto aligned = storage::ReportGenerator::render_waveform_image(data, opt);
    int left_reference_pixels = 0, right_reference_pixels = 0;
    constexpr QRgb reference_color = qRgb(0x7F, 0x56, 0xD9);
    const int midpoint = (PLOT_LEFT_MARGIN_PX + aligned.width() - PLOT_RIGHT_MARGIN_PX) / 2;
    for (int y = PLOT_TOP_MARGIN_PX + PLOT_BORDER_INSET_PX;
         y < aligned.height() - (PLOT_BOTTOM_MARGIN_PX + PLOT_BORDER_INSET_PX); ++y) {
        for (int x = PLOT_LEFT_MARGIN_PX + PLOT_BORDER_INSET_PX;
             x < aligned.width() - (PLOT_RIGHT_MARGIN_PX + PLOT_BORDER_INSET_PX); ++x) {
            if (aligned.pixel(x, y) == reference_color) {
                if (x < midpoint - MIDPOINT_EXCLUSION_PX) {
                    ++left_reference_pixels;
                }
                if (x > midpoint + MIDPOINT_EXCLUSION_PX) {
                    ++right_reference_pixels;
                }
            }
        }
    }
    assert(left_reference_pixels > 0 && right_reference_pixels == 0);

    std::string test_dir = "test_export_multich";
    std::filesystem::create_directories(test_dir);
    std::string html_path = test_dir + "/multich_report.html";

    auto res = storage::ReportGenerator::generate_html_report(html_path, data, opt);
    assert(res.has_value());
    assert(std::filesystem::exists(html_path));
    {
        std::ifstream report(html_path, std::ios::binary);
        std::ostringstream content;
        content << report.rdbuf();
        assert(content.str().find("RecordingReplay") != std::string::npos);
        assert(content.str().find("Lacuna antes do lote") != std::string::npos);
        assert(content.str().find("123456 ns (estimativa)") != std::string::npos);
    }

    std::filesystem::remove_all(test_dir);
    std::cout << " -> OK" << std::endl;
}

void test_accented_utf8_characters() {
    std::cout << "[TEST] test_accented_utf8_characters..." << std::endl;

    auto data = make_sample_data();
    storage::ReportOptions opt;
    opt.title = "Relatório de Diagnóstico de Ignição Automotiva";
    opt.subtitle = "Análise de Tensão e Corrente no Primário da Bobina";
    opt.vehicle_or_equipment = "Volkswagen Gol 1.6 MSI Flex - Injeção ME17.5.24";
    opt.technician_name = "João da Silva & José Gonçalves";
    opt.notes = "Veículo apresentava falha intermitente na ignição. Tensão < 3 V & sinal instável.";

    std::string test_dir = "test_export_utf8";
    std::filesystem::create_directories(test_dir);
    std::string html_path = test_dir + "/utf8_report.html";
    std::string pdf_path = test_dir + "/utf8_report.pdf";

    auto html_res = storage::ReportGenerator::generate_html_report(html_path, data, opt);
    assert(html_res.has_value());

    // Validar conteúdo UTF-8 do arquivo HTML
    std::ifstream in(html_path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    in.close();
    std::string content = buffer.str();

    assert(content.find("Relatório de Diagnóstico") != std::string::npos);
    assert(content.find("Volkswagen Gol 1.6 MSI Flex") != std::string::npos);
    assert(content.find("João da Silva &amp; José Gonçalves") != std::string::npos);
    assert(content.find("Tensão &lt; 3 V &amp; sinal instável.") != std::string::npos);
    assert(content.find("falha intermitente na ignição") != std::string::npos);

    // Gerar PDF com acentuação
    auto pdf_res = storage::ReportGenerator::generate_pdf_report(pdf_path, data, opt);
    assert(pdf_res.has_value());
    assert(std::filesystem::exists(pdf_path));
    assert(std::filesystem::file_size(pdf_path) > 1000);

    std::filesystem::remove_all(test_dir);
    std::cout << " -> OK (Caracteres acentuados preservados em HTML e PDF)" << std::endl;
}

void test_pdf_report_generation() {
    std::cout << "[TEST] test_pdf_report_generation..." << std::endl;

    auto data = make_sample_data();
    storage::ReportOptions opt;
    opt.title = "Laudo Técnico Pericial de Equipamento";
    opt.technician_name = "Perito Engenharia";

    std::string test_dir = "test_export_pdf";
    std::filesystem::create_directories(test_dir);
    std::string pdf_path = test_dir + "/relatorio_pericial.pdf";
    const auto nearby_html = pdf_path + ".tmp.html";
    { std::ofstream file(nearby_html); file << "existing file"; }

    auto res = storage::ReportGenerator::generate_pdf_report(pdf_path, data, opt);
    assert(res.has_value());
    assert(std::filesystem::exists(pdf_path));
    {
        std::ifstream file(nearby_html);
        std::string contents;
        std::getline(file, contents);
        assert(contents == "existing file");
    }

    // Validar cabeçalho PDF oficial: %PDF-1.
    std::ifstream in(pdf_path, std::ios::binary);
    assert(in.is_open());
    char header[5];
    in.read(header, 5);
    in.close();
    assert(header[0] == '%' && header[1] == 'P' && header[2] == 'D' && header[3] == 'F' && header[4] == '-');

    std::filesystem::remove_all(test_dir);
    std::cout << " -> OK (Arquivo PDF válido gerado com cabeçalho %PDF-)" << std::endl;
}

void test_data_table_exports() {
    std::cout << "[TEST] test_data_table_exports..." << std::endl;

    constexpr int TABLE_SAMPLES = 1000;
    constexpr double CROP_START_S = 0.002003;
    constexpr double CROP_END_S = 0.005005;
    constexpr double FAST_TABLE_RATE_HZ = 2'400'000.0;
    auto data = make_sample_data(TABLE_SAMPLES, DEFAULT_FIXTURE_RATE_HZ);
    std::string test_dir = "test_export_tables";
    std::filesystem::create_directories(test_dir);

    // 1. Exportação CSV científico
    std::string csv_path = test_dir + "/data.csv";
    auto csv_res = storage::ReportGenerator::export_data_table(csv_path, data, "csv");
    assert(csv_res.has_value());
    assert(std::filesystem::exists(csv_path));

    std::ifstream csv_in(csv_path);
    std::string line;
    std::getline(csv_in, line);
    assert(line == "Time_s,CH1_V,CH2_V");
    std::getline(csv_in, line);
    assert(line.starts_with("0.000000000,"));
    csv_in.close();

    // 2. Exportação XLS / DOC / TSV compatível com Scope.exe
    std::string xls_path = test_dir + "/data.xls";
    auto xls_res = storage::ReportGenerator::export_data_table(xls_path, data, "xls");
    assert(xls_res.has_value());
    assert(std::filesystem::exists(xls_path));

    std::ifstream xls_in(xls_path);
    std::string xls_line;
    std::getline(xls_in, xls_line);
    assert(xls_line.find("#LIBRESCOPE_EXPORT:FORMAT=TABULAR") != std::string::npos);
    std::getline(xls_in, xls_line);
    assert(xls_line.find("#SAMPLE_RATE=") != std::string::npos);
    xls_in.close();

    // 3. Recorte de região temporal (start_time e end_time)
    std::string crop_path = test_dir + "/cropped.csv";
    // Limites entre amostras a 100 kSa/s.
    auto crop_res = storage::ReportGenerator::export_data_table(crop_path, data, "csv", CROP_START_S, CROP_END_S);
    assert(crop_res.has_value());

    std::ifstream crop_in(crop_path);
    std::getline(crop_in, line); // cabeçalho
    std::getline(crop_in, line); // primeira linha
    double t_first = first_column(line);
    assert(std::abs(t_first - 0.00201) < 1e-9);

    std::string last_line;
    while (std::getline(crop_in, line)) {
        if (!line.empty()) {
            last_line = line;
        }
    }
    double t_last = first_column(last_line);
    assert(std::abs(t_last - 0.005) < 1e-9);
    crop_in.close();
    assert(!storage::ReportGenerator::export_data_table(crop_path, data, "csv", 0.002001, 0.002003));

    data.channels[0].samples[1] = std::numeric_limits<float>::quiet_NaN();
    data.channels[1].samples.resize(1);
    const auto gaps_path = test_dir + "/gaps.csv";
    assert(storage::ReportGenerator::export_data_table(gaps_path, data, "csv"));
    std::ifstream gaps(gaps_path);
    std::getline(gaps, line);
    std::getline(gaps, line);
    std::getline(gaps, line);
    assert(line == "0.000010000,,");
    std::getline(gaps, line);
    assert(line.back() == ',' && line.find(",,") == std::string::npos);
    gaps.close();

    data.sample_rate_hz = FAST_TABLE_RATE_HZ;
    const auto fast_path = test_dir + "/fast.csv";
    assert(storage::ReportGenerator::export_data_table(fast_path, data, "csv"));
    std::ifstream fast(fast_path);
    std::getline(fast, line);
    std::getline(fast, line);
    assert(line.starts_with("0.000000000,"));
    std::getline(fast, line);
    assert(line.starts_with("0.000000417,"));
    std::getline(fast, line);
    assert(line.starts_with("0.000000833,"));
    fast.close();

    data.sample_rate_hz = 0.0;
    const auto untimed_path = test_dir + "/untimed.csv";
    assert(!storage::ReportGenerator::export_data_table(untimed_path, data, "csv", 0.001, 0.002));
    assert(!std::filesystem::exists(untimed_path));
    assert(storage::ReportGenerator::export_data_table(untimed_path, data, "csv"));
    std::ifstream untimed(untimed_path);
    std::getline(untimed, line);
    assert(line.starts_with("SampleIndex,"));
    std::getline(untimed, line);
    std::getline(untimed, line);
    assert(line == "1,,");
    untimed.close();

    storage::ReportOptions untimed_options;
    untimed_options.include_waveform_image = false;
    const auto report_path = test_dir + "/untimed.html";
    assert(storage::ReportGenerator::generate_html_report(report_path, data, untimed_options));
    {
        std::ifstream report(report_path);
        std::ostringstream content;
        content << report.rdbuf();
        assert(content.str().find("Taxa de Amostragem</span><span class=\"meta-value\">Desconhecida") != std::string::npos);
        assert(content.str().find("Eixo horizontal</span><span class=\"meta-value\">Índice de amostra") != std::string::npos);
    }

    std::filesystem::remove_all(test_dir);
    std::cout << " -> OK" << std::endl;
}

void test_io_write_errors() {
    std::cout << "[TEST] test_io_write_errors..." << std::endl;

    auto data = make_sample_data();
    storage::ReportOptions opt;
    const QTemporaryDir temporary;
    assert(temporary.isValid());
    const auto invalid_image = QFileInfo(temporary.filePath("existing.unsupported")).filesystemFilePath();
    { std::ofstream output(invalid_image); output << "existing image contents"; }
    assert(!storage::ReportGenerator::export_waveform_image_file(invalid_image, data, opt));
    std::ifstream existing(invalid_image);
    std::string original;
    std::getline(existing, original);
    assert(original == "existing image contents");

    // Caminho inválido em diretório inexistente que não pode ser criado
    std::string bad_path = "Z:/caminho_impossivel_nao_existente_987654321/relatorio.pdf";
    auto res = storage::ReportGenerator::generate_pdf_report(bad_path, data, opt);
    // Deve retornar erro em expected sem crash
    assert(!res.has_value());
    assert(!res.error().empty());

    std::cout << " -> OK (Erro de I/O tratado graciosamente sem exceções)" << std::endl;
}

void test_controller_integration() {
    std::cout << "[TEST] test_controller_integration..." << std::endl;

    presentation::OscilloscopeController ctrl;

    // Verificar capacidades de exportação expostas
    QVariantMap caps = ctrl.getExportCapabilities();
    assert(caps.contains("imageFormats"));
    assert(caps.contains("reportFormats"));
    const QStringList expected_table_formats{"csv", "txt", "tsv"};
    assert(caps.value("tableFormats").toStringList() == expected_table_formats);
    assert(caps.value("supportsRegionSelection").toBool());
    assert(caps.value("supportsPrintFriendly").toBool());

    const QTemporaryDir test_dir;
    assert(test_dir.isValid());
    const auto url = [](const QString& path) { return QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded); };
    const auto image_path = test_dir.filePath(QStringLiteral("sinal 測試 #%.png"));
    const auto pdf_path = test_dir.filePath(QStringLiteral("relatório 測試 #%.pdf"));
    const auto html_path = test_dir.filePath(QStringLiteral("relatório 測試 #%.html"));
    const auto csv_path = test_dir.filePath(QStringLiteral("dados 測試 #%.csv"));

    // Testar exportação de imagem
    bool img_ok = ctrl.exportImage(url(image_path), 800, 450, true);
    assert(img_ok);
    assert(QFileInfo::exists(image_path));

    core::SampleBatch batch;
    batch.sample_rate_hz = 1000.0;
    batch.channels[0] = {0.0F, 0.0F, 0.0F, 0.0F, 2.0F, 2.0F, 2.0F, 2.0F};
    ctrl.update_channel_measurements(batch);
    const auto full_image_path = test_dir.filePath("full.png");
    const auto cropped_image_path = test_dir.filePath("cropped.png");
    const auto jpeg_path = test_dir.filePath("cropped.jpg");
    assert(ctrl.exportImage(url(full_image_path), 800, 450, true));
    assert(ctrl.exportImage(url(cropped_image_path), 800, 450, true, 0.004, 0.008));
    assert(ctrl.exportImage(url(jpeg_path), 800, 450, true, 0.004, 0.008));
    const QImage full_image(full_image_path);
    const QImage cropped_image(cropped_image_path);
    assert(!full_image.isNull() && !cropped_image.isNull());
    assert(full_image != cropped_image);
    assert(!QImage(jpeg_path).isNull());

    batch.time_quality = core::TimeQuality::Unknown;
    ctrl.update_channel_measurements(batch);
    assert(!ctrl.exportImage(url(cropped_image_path), 800, 450, true, 0.004, 0.008));
    assert(ctrl.lastReportExportError().contains("taxa de amostragem conhecida"));
    assert(QImage(cropped_image_path) == cropped_image);

    // Testar exportação de relatório PDF
    QVariantMap rep_opt;
    rep_opt["title"] = "Relatório de Teste Controller";
    rep_opt["technician_name"] = "Operador Bancada";
    rep_opt["notes"] = "Ensaio realizado através dos métodos Q_INVOKABLE do OscilloscopeController";

    bool pdf_ok = ctrl.exportPdfReport(url(pdf_path), rep_opt);
    assert(pdf_ok);
    assert(ctrl.lastReportExportError().isEmpty());
    assert(QFileInfo::exists(pdf_path));

    // Testar exportação de relatório HTML
    bool html_ok = ctrl.exportHtmlReport(url(html_path), rep_opt);
    assert(html_ok);
    assert(QFileInfo::exists(html_path));

    // Testar exportação de dados CSV
    bool csv_ok = ctrl.exportData(url(csv_path), "csv");
    assert(csv_ok);
    assert(QFileInfo::exists(csv_path));
    std::cout << " -> OK" << std::endl;
}

} // namespace

TEST(ReportGeneratorTest, RenderWaveformImage) {
    test_render_waveform_image();
}

TEST(ReportGeneratorTest, ReportPlotBreaksAtGap) {
    test_report_plot_breaks_at_gap();
}

TEST(ReportGeneratorTest, ReportMeasurementsFollowSelection) {
    test_report_measurements_follow_selection();
}

TEST(ReportGeneratorTest, EmptyReport) {
    test_empty_report();
}

TEST(ReportGeneratorTest, LongSignalsMinMaxDecimation) {
    test_long_signals_min_max_decimation();
}

TEST(ReportGeneratorTest, MultipleChannelsAndReference) {
    test_multiple_channels_and_reference();
}

TEST(ReportGeneratorTest, AccentedUtf8Characters) {
    test_accented_utf8_characters();
}

TEST(ReportGeneratorTest, PdfReportGeneration) {
    test_pdf_report_generation();
}

TEST(ReportGeneratorTest, DataTableExports) {
    test_data_table_exports();
}

TEST(ReportGeneratorTest, IoWriteErrors) {
    test_io_write_errors();
}

TEST(ReportGeneratorTest, ControllerIntegration) {
    test_controller_integration();
}
