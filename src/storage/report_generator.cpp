#include "hantek/storage/report_generator.hpp"
#include "hantek/dsp/measurements.hpp"
#include "hantek/core/staged_output.hpp"
#include "hantek/presentation/waveform_grid.hpp"
#include <fstream>
#include <sstream>
#include <iomanip>
#include <chrono>
#include <filesystem>
#include <cmath>
#include <algorithm>
#include <tuple>

#include <QPainter>
#include <QPdfWriter>
#include <QTextDocument>
#include <QPageSize>
#include <QPageLayout>
#include <QBuffer>
#include <QByteArray>
#include <QFile>
#include <QSaveFile>
#include <QPen>
#include <QBrush>
#include <QFont>
#include <QFontMetrics>
#include <QFileInfo>
#include <QDir>
#include <functional>

namespace hantek::storage {

namespace {

constexpr int MIN_CHART_WIDTH_PX = 640;
constexpr int MIN_CHART_HEIGHT_PX = 360;

bool has_time_selection(double start, double end) {
    return start > 0.0 || end > start;
}

bool has_known_sample_rate(const WaveformExportData& data) {
    return std::isfinite(data.sample_rate_hz) && data.sample_rate_hz > 0.0;
}

// Half-open time interval [start, end), with one ULP of tolerance at sample boundaries.
std::pair<size_t, size_t> sample_bounds(size_t count, double rate, double start, double end) {
    if (!has_time_selection(start, end)) {
        return {0, count};
    }
    if (!std::isfinite(rate) || rate <= 0.0 || !std::isfinite(start) ||
        !std::isfinite(end)) {
        return {0, 0};
    }
    const auto index = [count, rate](double time) {
        const double position = std::clamp(time * rate, 0.0, static_cast<double>(count));
        return static_cast<size_t>(std::ceil(std::nextafter(position, 0.0)));
    };
    return {start > 0.0 ? index(start) : 0, end > start ? index(end) : count};
}

std::expected<void, std::string> validate_time_selection(
    const WaveformExportData& data, double start, double end) {
    if (!std::isfinite(start) || !std::isfinite(end)) {
        return std::unexpected("Intervalo de tempo inválido.");
    }
    if (!has_time_selection(start, end)) {
        return {};
    }
    if (!has_known_sample_rate(data)) {
        return std::unexpected(
            "O recorte por tempo exige uma taxa de amostragem conhecida.");
    }
    for (const auto& channel : data.channels) {
        if (!channel.active) {
            continue;
        }
        const auto [begin, stop] = sample_bounds(channel.samples.size(), data.sample_rate_hz, start, end);
        if (stop > begin) {
            return {};
        }
    }
    return std::unexpected("O intervalo selecionado não contém amostras.");
}

QString path_text(const std::filesystem::path& path) {
#ifdef _WIN32
    return QString::fromStdWString(path.native());
#else
    return QFile::decodeName(path.native().c_str());
#endif
}

std::string get_current_timestamp_iso() {
    auto now = std::chrono::system_clock::now();
    auto in_time_t = std::chrono::system_clock::to_time_t(now);
    std::stringstream ss;
    ss << std::put_time(std::localtime(&in_time_t), "%Y-%m-%d %H:%M:%S");
    return ss.str();
}

QString format_time_value(double t_sec) {
    constexpr double SECONDS_PER_MILLISECOND = 1e-3;
    constexpr double SECONDS_PER_MICROSECOND = 1e-6;
    constexpr double MILLISECONDS_PER_SECOND = 1e3;
    constexpr double MICROSECONDS_PER_SECOND = 1e6;
    constexpr double NANOSECONDS_PER_SECOND = 1e9;
    if (t_sec <= 0.0) {
        return "0.0 s";
    }
    if (t_sec >= 1.0) {
        return QString::number(t_sec, 'f', 3) + " s";
    }
    if (t_sec >= SECONDS_PER_MILLISECOND) {
        return QString::number(t_sec * MILLISECONDS_PER_SECOND, 'f', 3) + " ms";
    }
    if (t_sec >= SECONDS_PER_MICROSECOND) {
        return QString::number(t_sec * MICROSECONDS_PER_SECOND, 'f', 3) + " \xC2\xB5s";
    }
    return QString::number(t_sec * NANOSECONDS_PER_SECOND, 'f', 2) + " ns";
}

QString format_frequency(double hz) {
    constexpr double HZ_PER_MEGAHERTZ = 1e6;
    constexpr double HZ_PER_KILOHERTZ = 1e3;
    if (!std::isfinite(hz) || hz <= 0.0) {
        return "Desconhecida";
    }
    if (hz >= HZ_PER_MEGAHERTZ) {
        return QString::number(hz / HZ_PER_MEGAHERTZ, 'f', 3) + " MHz";
    }
    if (hz >= HZ_PER_KILOHERTZ) {
        return QString::number(hz / HZ_PER_KILOHERTZ, 'f', 3) + " kHz";
    }
    return QString::number(hz, 'f', 2) + " Hz";
}

QString format_voltage_value(double v, const std::string& unit) {
    if (!std::isfinite(v)) {
        return "---";
    }
    const QString suffix = unit.empty() ? QString{} : " " + QString::fromStdString(unit);
    constexpr double ZERO_DISPLAY_THRESHOLD = 1e-9;
    if (std::abs(v) < ZERO_DISPLAY_THRESHOLD) {
        return "0.00" + suffix;
    }
    constexpr double MILLIVOLT_DISPLAY_THRESHOLD_V = 0.1;
    constexpr double MILLIVOLTS_PER_VOLT = 1000.0;
    if (std::abs(v) < MILLIVOLT_DISPLAY_THRESHOLD_V && unit == "V") {
        return QString::number(v * MILLIVOLTS_PER_VOLT, 'f', 2) + " mV";
    }
    return QString::number(v, 'f', 3) + suffix;
}

} // namespace

// ============================================================================
// ReportOptions
// ============================================================================

ReportOptions ReportOptions::from_variant_map(const QVariantMap& map) {
    ReportOptions opt;
    if (map.contains("title")) {
        opt.title = map.value("title").toString().toStdString();
    }
    if (map.contains("subtitle")) {
        opt.subtitle = map.value("subtitle").toString().toStdString();
    }
    if (map.contains("vehicle_or_equipment")) {
        opt.vehicle_or_equipment =
            map.value("vehicle_or_equipment").toString().toStdString();
    }
    if (map.contains("technician_name")) {
        opt.technician_name =
            map.value("technician_name").toString().toStdString();
    }
    if (map.contains("company_name")) {
        opt.company_name = map.value("company_name").toString().toStdString();
    }
    if (map.contains("notes")) {
        opt.notes = map.value("notes").toString().toStdString();
    }
    if (map.contains("timestamp")) {
        opt.timestamp = map.value("timestamp").toString().toStdString();
    }

    if (map.contains("print_friendly")) {
        opt.print_friendly = map.value("print_friendly").toBool();
    }
    if (map.contains("include_waveform_image")) {
        opt.include_waveform_image =
            map.value("include_waveform_image").toBool();
    }
    if (map.contains("include_measurements_table")) {
        opt.include_measurements_table =
            map.value("include_measurements_table").toBool();
    }
    if (map.contains("include_channel_configs")) {
        opt.include_channel_configs =
            map.value("include_channel_configs").toBool();
    }
    if (map.contains("include_analysis_summary")) {
        opt.include_analysis_summary =
            map.value("include_analysis_summary").toBool();
    }
    if (map.contains("include_generator_info")) {
        opt.include_generator_info =
            map.value("include_generator_info").toBool();
    }

    if (map.contains("start_time_s")) {
        opt.start_time_s = map.value("start_time_s").toDouble();
    }
    if (map.contains("end_time_s")) {
        opt.end_time_s = map.value("end_time_s").toDouble();
    }
    if (map.contains("chart_width")) {
        opt.chart_width = std::max(MIN_CHART_WIDTH_PX, map.value("chart_width").toInt());
    }
    if (map.contains("chart_height")) {
        opt.chart_height = std::max(MIN_CHART_HEIGHT_PX, map.value("chart_height").toInt());
    }

    return opt;
}

QVariantMap ReportOptions::to_variant_map() const {
    QVariantMap map;
    map["title"] = QString::fromStdString(title);
    map["subtitle"] = QString::fromStdString(subtitle);
    map["vehicle_or_equipment"] = QString::fromStdString(vehicle_or_equipment);
    map["technician_name"] = QString::fromStdString(technician_name);
    map["company_name"] = QString::fromStdString(company_name);
    map["notes"] = QString::fromStdString(notes);
    map["timestamp"] = QString::fromStdString(timestamp);

    map["print_friendly"] = print_friendly;
    map["include_waveform_image"] = include_waveform_image;
    map["include_measurements_table"] = include_measurements_table;
    map["include_channel_configs"] = include_channel_configs;
    map["include_analysis_summary"] = include_analysis_summary;
    map["include_generator_info"] = include_generator_info;

    map["start_time_s"] = start_time_s;
    map["end_time_s"] = end_time_s;
    map["chart_width"] = chart_width;
    map["chart_height"] = chart_height;
    return map;
}

// ============================================================================
// ReportGenerator: Renderização do Gráfico (QImage)
// ============================================================================

QImage ReportGenerator::render_waveform_image(
    const WaveformExportData& data,
    const ReportOptions& options)
{
    const int w = std::max(MIN_CHART_WIDTH_PX, options.chart_width);
    const int h = std::max(MIN_CHART_HEIGHT_PX, options.chart_height);
    QImage image(w, h, QImage::Format_ARGB32_Premultiplied);

    // Esquema de cores: Impressão clara (fundo branco) ou Tema Escuro
    const QColor bg_color = options.print_friendly ? QColor(0xFF, 0xFF, 0xFF) : QColor(0x0D, 0x11, 0x17);
    const QColor grid_color = options.print_friendly ? QColor(0xEA, 0xEC, 0xF0) : QColor(0x21, 0x26, 0x2D);
    const QColor center_axis_color = options.print_friendly ? QColor(0xD0, 0xD5, 0xDD) : QColor(0x30, 0x36, 0x3D);
    const QColor border_color = options.print_friendly ? QColor(0x98, 0xA2, 0xB3) : QColor(0x48, 0x4F, 0x58);
    const QColor text_color = options.print_friendly ? QColor(0x1D, 0x29, 0x39) : QColor(0xF0, 0xF6, 0xFC);
    const QColor muted_text = options.print_friendly ? QColor(0x66, 0x70, 0x85) : QColor(0x8B, 0x94, 0x9E);

    image.fill(bg_color);

    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    // Margens da área útil de plotagem
    const int margin_left = 60;
    const int margin_top = 40;
    const int margin_right = 30;
    const int margin_bottom = 50;

    const QRect plot_rect(margin_left, margin_top, w - margin_left - margin_right, h - margin_top - margin_bottom);

    // 1. Fundo da grade
    constexpr QColor PRINT_PLOT_BACKGROUND{0xFA, 0xFA, 0xFB};
    constexpr QColor DARK_PLOT_BACKGROUND{0x08, 0x0B, 0x10};
    p.fillRect(plot_rect, options.print_friendly ? PRINT_PLOT_BACKGROUND : DARK_PLOT_BACKGROUND);

    // 2. Desenho do reticulado padrão (10 divisões horizontais x 8 divisões verticais)
    constexpr int num_div_x = presentation::WAVEFORM_HORIZONTAL_DIVISIONS;
    constexpr int num_div_y = presentation::WAVEFORM_VERTICAL_DIVISIONS;

    p.setPen(QPen(grid_color, 1.0, Qt::DashLine));
    for (int i = 1; i < num_div_x; ++i) {
        int x = plot_rect.left() + (i * plot_rect.width()) / num_div_x;
        p.drawLine(x, plot_rect.top(), x, plot_rect.bottom());
    }
    for (int j = 1; j < num_div_y; ++j) {
        int y = plot_rect.top() + (j * plot_rect.height()) / num_div_y;
        p.drawLine(plot_rect.left(), y, plot_rect.right(), y);
    }

    // Eixos centrais mais destacados
    constexpr double CENTER_AXIS_WIDTH_PX = 1.5;
    p.setPen(QPen(center_axis_color, CENTER_AXIS_WIDTH_PX, Qt::SolidLine));
    const int center_x = plot_rect.left() + plot_rect.width() / 2;
    const int center_y = plot_rect.top() + plot_rect.height() / 2;
    p.drawLine(center_x, plot_rect.top(), center_x, plot_rect.bottom());
    p.drawLine(plot_rect.left(), center_y, plot_rect.right(), center_y);

    // Borda do osciloscópio
    constexpr double PLOT_BORDER_WIDTH_PX = 1.5;
    p.setPen(QPen(border_color, PLOT_BORDER_WIDTH_PX));
    p.drawRect(plot_rect);

    // 3. Renderização das Formas de Onda
    p.setClipRect(plot_rect);
    constexpr int BRIGHT_RGB_COMPONENT_THRESHOLD = 200;
    constexpr int DIM_RGB_COMPONENT_THRESHOLD = 50;
    constexpr QColor PRINT_YELLOW_TRACE{0xD9, 0x82, 0x00};
    constexpr auto is_bright_yellow = [](const QColor& color) {
        return color.red() > BRIGHT_RGB_COMPONENT_THRESHOLD &&
               color.green() > BRIGHT_RGB_COMPONENT_THRESHOLD && color.blue() < DIM_RGB_COMPONENT_THRESHOLD;
    };

    bool any_channel_rendered = false;
    size_t acquisition_points = 0;
    for (const auto& ch : data.channels) {
        if (!ch.active) {
            continue;
        }
        const auto [begin, end] = sample_bounds(
            ch.samples.size(), data.sample_rate_hz, options.start_time_s, options.end_time_s);
        if (end > begin) {
            acquisition_points = std::max(acquisition_points, end - begin);
        }
    }

    for (const auto& ch : data.channels) {
        if (!ch.active || ch.samples.empty()) {
            continue;
        }

        QColor trace_color(QString::fromStdString(ch.color));
        if (options.print_friendly) {
            // Em fundo branco, escurecer amarelo e ciano muito claros para melhorar a legibilidade.
            constexpr QColor PRINT_CYAN_TRACE{0x00, 0x8A, 0x99};
            if (is_bright_yellow(trace_color)) {
                trace_color = PRINT_YELLOW_TRACE;
            } else if (trace_color.green() > BRIGHT_RGB_COMPONENT_THRESHOLD &&
                       trace_color.blue() > BRIGHT_RGB_COMPONENT_THRESHOLD && trace_color.red() < DIM_RGB_COMPONENT_THRESHOLD) {
                trace_color = PRINT_CYAN_TRACE;
            }
        }

        const auto [start_idx, end_idx] = sample_bounds(
            ch.samples.size(), data.sample_rate_hz, options.start_time_s, options.end_time_s);

        if (end_idx <= start_idx) {
            continue;
        }

        const double v_per_div = (ch.volt_div > 0.0) ? ch.volt_div : 1.0;
        const double total_v_span = v_per_div * num_div_y;
        const double mid_y = plot_rect.top() + plot_rect.height() / 2.0;

        // Min-Max decimation por pixel horizontal para suportar sinais massivos
        const int px_count = plot_rect.width();
        QVector<QPointF> points;
        points.reserve(px_count * 2);
        constexpr double CHANNEL_TRACE_WIDTH_PX = 1.8;
        p.setPen(QPen(trace_color, CHANNEL_TRACE_WIDTH_PX, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const auto draw_segment = [&] {
            if (points.empty()) {
                return;
            }
            if (points.size() == 1) {
                p.drawPoint(points.front());
            } else {
                p.drawPolyline(points.data(), points.size());
            }
            any_channel_rendered = true;
            points.clear();
        };

        for (int px = 0; px < px_count; ++px) {
            double frac_start = static_cast<double>(px) / px_count;
            double frac_end = static_cast<double>(px + 1) / px_count;

            size_t s_from = start_idx + static_cast<size_t>(frac_start * acquisition_points);
            if (s_from >= end_idx) {
                break;
            }
            size_t s_to = start_idx + static_cast<size_t>(frac_end * acquisition_points);
            s_to = std::clamp(s_to, s_from + 1, end_idx);

            float min_val = ch.samples[s_from];
            float max_val = ch.samples[s_from];

            for (size_t s = s_from + 1; s < s_to; ++s) {
                float val = ch.samples[s];
                if (!std::isfinite(val)) {
                    min_val = val;
                    break;
                }
                if (val < min_val) {
                    min_val = val;
                }
                if (val > max_val) {
                    max_val = val;
                }
            }
            if (!std::isfinite(min_val) || !std::isfinite(max_val)) {
                draw_segment();
                continue;
            }

            double px_x = plot_rect.left() + px;
            double y_min = mid_y - ((static_cast<double>(max_val) - ch.offset_volts) / total_v_span) * plot_rect.height();
            double y_max = mid_y - ((static_cast<double>(min_val) - ch.offset_volts) / total_v_span) * plot_rect.height();

            points.append(QPointF(px_x, y_min));
            if (std::abs(y_max - y_min) > 1.0) {
                points.append(QPointF(px_x, y_max));
            }
        }

        draw_segment();
    }

    // A referência independente não compartilha o intervalo dos cursores da aquisição.
    const bool known_ref_rate = std::isfinite(data.reference_sample_rate_hz) &&
        data.reference_sample_rate_hz > 0;
    const bool show_reference = !has_time_selection(options.start_time_s, options.end_time_s) &&
        data.reference_trace.has_value() && !data.reference_trace->samples.empty() &&
        (!acquisition_points || known_ref_rate == has_known_sample_rate(data));
    if (show_reference) {
        const auto& ref = *data.reference_trace;
        constexpr QColor PRINT_REFERENCE_TRACE{0x7F, 0x56, 0xD9};
        constexpr QColor DARK_REFERENCE_TRACE{0xEE, 0xEE, 0xEE};
        const QColor ref_color = options.print_friendly ? PRINT_REFERENCE_TRACE : DARK_REFERENCE_TRACE;

        const size_t n_ref = ref.samples.size();
        double reference_span = static_cast<double>(acquisition_points ? acquisition_points : n_ref);
        if (acquisition_points && known_ref_rate) {
            reference_span *=
                data.reference_sample_rate_hz / data.sample_rate_hz;
        }
        const double v_per_div = (ref.volt_div > 0.0) ? ref.volt_div : 1.0;
        const double total_v_span = v_per_div * num_div_y;
        const double mid_y = plot_rect.top() + plot_rect.height() / 2.0;

        QVector<QPointF> ref_points;
        const int px_count = plot_rect.width();
        ref_points.reserve(px_count);
        constexpr double REFERENCE_TRACE_WIDTH_PX = 2.0;
        p.setPen(QPen(ref_color, REFERENCE_TRACE_WIDTH_PX, Qt::DashLine));
        const auto draw_reference_segment = [&] {
            if (ref_points.empty()) {
                return;
            }
            if (ref_points.size() == 1) {
                p.drawPoint(ref_points.front());
            } else {
                p.drawPolyline(ref_points.data(), ref_points.size());
            }
            any_channel_rendered = true;
            ref_points.clear();
        };

        for (int px = 0; px < px_count; ++px) {
            const double position = (static_cast<double>(px) / px_count) * reference_span;
            if (!std::isfinite(position) ||
                position >= static_cast<double>(n_ref)) {
                break;
            }
            const auto idx = static_cast<size_t>(position);
            if (!std::isfinite(ref.samples[idx])) {
                draw_reference_segment();
                continue;
            }
            double px_x = plot_rect.left() + px;
            double y = mid_y - ((static_cast<double>(ref.samples[idx]) - ref.offset_volts) / total_v_span) * plot_rect.height();
            ref_points.append(QPointF(px_x, y));
        }

        draw_reference_segment();
    }

    p.setClipping(false);

    // 4. Mensagem para relatório vazio (Critério G33)
    if (!any_channel_rendered) {
        p.setPen(QPen(muted_text));
        constexpr int EMPTY_MESSAGE_FONT_PT = 13;
        QFont empty_font("Segoe UI, Arial, sans-serif", EMPTY_MESSAGE_FONT_PT, QFont::Bold);
        p.setFont(empty_font);
        p.drawText(plot_rect, Qt::AlignCenter, "Nenhum sinal capturado no intervalo selecionado.");
    }

    // 5. Cabeçalho e Legendas na moldura
    constexpr int CHART_LABEL_FONT_PT = 9;
    QFont label_font("Segoe UI, Arial, sans-serif", CHART_LABEL_FONT_PT);
    p.setFont(label_font);

    // Linha superior: Base de Tempo e Disparo
    p.setPen(QPen(text_color));
    const bool reference_only = show_reference && !acquisition_points;
    const double axis_rate = reference_only ? data.reference_sample_rate_hz : data.sample_rate_hz;
    const QString horizontal_info = reference_only && known_ref_rate
        ? "Eixo temporal da referência"
        : has_known_sample_rate(data) && !reference_only
            ? "Base configurada: " + format_time_value(data.timebase_s_per_div) + "/div"
            : "Eixo horizontal por índice de amostra";
    const QString timebase_info = horizontal_info + "  |  Taxa: " + format_frequency(axis_rate) +
                                  "  |  " + QString::fromStdString(data.trigger_description);
    constexpr int TIMEBASE_BASELINE_ABOVE_PLOT_PX = 12;
    p.drawText(plot_rect.left(), margin_top - TIMEBASE_BASELINE_ABOVE_PLOT_PX, timebase_info);

    // Linha inferior: Badges de canais ativos e suas escalas
    constexpr int BADGE_HORIZONTAL_PADDING_PX = 8;
    constexpr int BADGE_HEIGHT_PX = 20;
    constexpr int BADGE_ROW_END_RESERVE_PX = 80;
    int badge_x = plot_rect.left();
    const int badge_y = plot_rect.bottom() + 18;

    const auto draw_badge = [&](const WaveformExportData::ChannelData& ch) {
        QColor ch_color(QString::fromStdString(ch.color));
        if (options.print_friendly && is_bright_yellow(ch_color)) {
            ch_color = PRINT_YELLOW_TRACE;
        }

        const QString suffix = ch.unit.empty() ? QString{} : " " + QString::fromStdString(ch.unit);
        const QString badge_text = QString::fromStdString(ch.name) + ": " +
                                   QString::number(ch.volt_div, 'g', 3) + suffix + "/div";

        QFontMetrics fm(label_font);
        int badge_w = fm.horizontalAdvance(badge_text) + 2 * BADGE_HORIZONTAL_PADDING_PX;

        // Caixa colorida
        constexpr int BADGE_FILL_ALPHA = 40;
        constexpr double BADGE_BORDER_WIDTH_PX = 1.5;
        p.fillRect(badge_x, badge_y, badge_w, BADGE_HEIGHT_PX,
                   QColor(ch_color.red(), ch_color.green(), ch_color.blue(), BADGE_FILL_ALPHA));
        p.setPen(QPen(ch_color, BADGE_BORDER_WIDTH_PX));
        p.drawRect(badge_x, badge_y, badge_w, BADGE_HEIGHT_PX);

        p.setPen(QPen(text_color));
        constexpr int BADGE_TEXT_BASELINE_PX = 14;
        p.drawText(badge_x + BADGE_HORIZONTAL_PADDING_PX, badge_y + BADGE_TEXT_BASELINE_PX, badge_text);

        constexpr int BADGE_GAP_PX = 10;
        badge_x += badge_w + BADGE_GAP_PX;
    };
    for (const auto& ch : data.channels) {
        if (ch.active) {
            draw_badge(ch);
        }
        if (badge_x > plot_rect.right() - BADGE_ROW_END_RESERVE_PX) {
            break;
        }
    }
    if (show_reference && badge_x <= plot_rect.right() - BADGE_ROW_END_RESERVE_PX) {
        draw_badge(*data.reference_trace);
    }

    return image;
}

std::expected<void, std::string> ReportGenerator::export_waveform_image_file(
    const std::filesystem::path& filepath,
    const WaveformExportData& data,
    const ReportOptions& options)
{
    if (filepath.empty()) {
        return std::unexpected(
            "Caminho de arquivo para exportação de imagem vazio.");
    }
    if (auto selection = validate_time_selection(data, options.start_time_s,
                                                 options.end_time_s);
        !selection) {
        return selection;
    }

    QImage img = render_waveform_image(data, options);
    if (img.isNull()) {
        return std::unexpected("Falha ao alocar buffer gráfico de imagem.");
    }

    QString q_path = path_text(filepath);
    QFileInfo fi(q_path);
    QString dir_path = fi.absolutePath();

    if (!QDir().mkpath(dir_path)) {
        return std::unexpected("Não foi possível criar o diretório de destino: " + dir_path.toStdString());
    }

    QSaveFile out(q_path);
    const auto format = fi.suffix().toLatin1();
    if (!out.open(QIODevice::WriteOnly) || !img.save(&out, format.constData()) || !out.commit()) {
        return std::unexpected("Falha de I/O ao gravar imagem no disco: " + path_text(filepath).toStdString());
    }

    return {};
}

// ============================================================================
// ReportGenerator: Geração de Relatório Técnico em HTML5
// ============================================================================

static std::expected<std::string, std::string> build_report_html(
    const WaveformExportData& data,
    const ReportOptions& options)
{
    if (auto selection = validate_time_selection(data, options.start_time_s,
                                                 options.end_time_s);
        !selection) {
        return std::unexpected(selection.error());
    }

    // 1. Converter gráfico para imagem Base64 PNG
    std::string base64_image;
    if (options.include_waveform_image) {
        QImage chart = ReportGenerator::render_waveform_image(data, options);
        QByteArray ba;
        QBuffer buf(&ba);
        buf.open(QIODevice::WriteOnly);
        chart.save(&buf, "PNG");
        base64_image = ba.toBase64().toStdString();
    }

    const auto escape_html = [](const std::string& text) {
        return QString::fromStdString(text).toHtmlEscaped().toStdString();
    };
    std::stringstream html;
    html << "<!DOCTYPE html>\n";
    html << "<html lang=\"pt-BR\">\n<head>\n";
    html << "  <meta charset=\"UTF-8\">\n";
    html << "  <title>" << escape_html(options.title) << "</title>\n";
    html << "  <style>\n";
    html << "    body { font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, Helvetica, Arial, sans-serif; margin: 30px; color: #1D2939; background: #FFF; }\n";
    html << "    .header-box { border-bottom: 2px solid #0284C7; padding-bottom: 12px; margin-bottom: 24px; }\n";
    html << "    h1 { color: #0F172A; margin: 0 0 6px 0; font-size: 24px; }\n";
    html << "    .subtitle { color: #64748B; margin: 0; font-size: 14px; }\n";
    html << "    .meta-grid { display: grid; grid-template-columns: repeat(4, 1fr); gap: 12px; background: #F8FAFC; border: 1px solid #E2E8F0; border-radius: 6px; padding: 16px; margin-bottom: 24px; font-size: 13px; }\n";
    html << "    .meta-item { display: flex; flex-direction: column; }\n";
    html << "    .meta-label { font-weight: bold; color: #475569; font-size: 11px; text-transform: uppercase; margin-bottom: 2px; }\n";
    html << "    .meta-value { color: #0F172A; font-size: 13px; }\n";
    html << "    .chart-container { text-align: center; margin-bottom: 24px; border: 1px solid #CBD5E1; border-radius: 6px; padding: 8px; background: #FFF; }\n";
    html << "    .chart-container img { max-width: 100%; height: auto; border-radius: 4px; }\n";
    html << "    .section-title { font-size: 16px; font-weight: bold; color: #0F172A; border-left: 4px solid #0284C7; padding-left: 8px; margin: 24px 0 12px 0; }\n";
    html << "    table { width: 100%; border-collapse: collapse; margin-bottom: 24px; font-size: 12px; }\n";
    html << "    th, td { border: 1px solid #E2E8F0; padding: 8px 10px; text-align: left; }\n";
    html << "    th { background: #F1F5F9; color: #334155; font-weight: bold; }\n";
    html << "    tr:nth-child(even) { background: #F8FAFC; }\n";
    html << "    .notes-box { background: #EFF6FF; border: 1px solid #BFDBFE; border-radius: 6px; padding: 14px; margin-bottom: 24px; font-size: 13px; line-height: 1.5; color: #1E3A8A; }\n";
    html << "    .footer { text-align: center; color: #94A3B8; font-size: 11px; margin-top: 40px; border-top: 1px solid #E2E8F0; padding-top: 12px; }\n";
    html << "  </style>\n</head>\n<body>\n";

    // Cabeçalho
    html << "  <div class=\"header-box\">\n";
    html << "    <h1>" << escape_html(options.title) << "</h1>\n";
    html << "    <p class=\"subtitle\">" << escape_html(options.subtitle) << "</p>\n";
    html << "  </div>\n";

    // Metadados do Ensaio
    std::string ts = options.timestamp.empty() ? get_current_timestamp_iso() : options.timestamp;
    html << "  <div class=\"meta-grid\">\n";
    html << "    <div class=\"meta-item\"><span class=\"meta-label\">Veículo / Equipamento</span><span class=\"meta-value\">" << escape_html(options.vehicle_or_equipment) << "</span></div>\n";
    html << "    <div class=\"meta-item\"><span class=\"meta-label\">Técnico / Operador</span><span class=\"meta-value\">" << escape_html(options.technician_name) << "</span></div>\n";
    html << "    <div class=\"meta-item\"><span class=\"meta-label\">Data e Hora</span><span class=\"meta-value\">" << escape_html(ts) << "</span></div>\n";
    html << "    <div class=\"meta-item\"><span class=\"meta-label\">Instrumento</span><span class=\"meta-value\">Hantek 1008C (LibreScope)</span></div>\n";
    html << "    <div class=\"meta-item\"><span class=\"meta-label\">Origem dos dados</span><span class=\"meta-value\">"
         << (data.source ? core::to_string(*data.source) : "Desconhecida") << "</span></div>\n";
    if (data.gap_before) {
        html << "    <div class=\"meta-item\"><span class=\"meta-label\">Lacuna antes do lote</span>"
             << "<span class=\"meta-value\">";
        if (data.gap_duration_ns) {
            html << data.gap_duration_ns << " ns (estimativa)";
        } else {
            html << "Duração desconhecida";
        }
        html << "</span></div>\n";
    }
    if (has_known_sample_rate(data)) {
        html << "    <div class=\"meta-item\"><span class=\"meta-label\">Base de tempo configurada</span><span class=\"meta-value\">"
             << format_time_value(data.timebase_s_per_div).toStdString() << "/div</span></div>\n";
    } else {
        html << "    <div class=\"meta-item\"><span class=\"meta-label\">Eixo horizontal</span>"
             << "<span class=\"meta-value\">Índice de amostra</span></div>\n";
    }
    html << "    <div class=\"meta-item\"><span class=\"meta-label\">Taxa de Amostragem</span><span class=\"meta-value\">" << format_frequency(data.sample_rate_hz).toStdString() << "</span></div>\n";
    if (data.time_quality) {
        html << "    <div class=\"meta-item\"><span class=\"meta-label\">Origem do relógio das amostras</span>"
             << "<span class=\"meta-value\">"
             << core::to_string(*data.time_quality) << "</span></div>\n";
    }
    if (data.reference_trace) {
        html << "    <div class=\"meta-item\"><span class=\"meta-label\">Taxa da referência</span><span class=\"meta-value\">"
             << format_frequency(data.reference_sample_rate_hz).toStdString()
             << "</span></div>\n";
    }
    if (has_time_selection(options.start_time_s, options.end_time_s)) {
        const auto start = format_time_value(std::max(0.0, options.start_time_s)).toStdString();
        const auto end = options.end_time_s > options.start_time_s
            ? format_time_value(options.end_time_s).toStdString() : "fim do lote";
        html << "    <div class=\"meta-item\"><span class=\"meta-label\">Intervalo solicitado</span>"
             << "<span class=\"meta-value\">" << start << " a " << end << "</span></div>\n";
    }
    html << "    <div class=\"meta-item\"><span class=\"meta-label\">Modo de Aquisição</span><span class=\"meta-value\">" << escape_html(data.acquisition_mode) << "</span></div>\n";
    html << "    <div class=\"meta-item\"><span class=\"meta-label\">Disparo (Trigger)</span><span class=\"meta-value\">" << escape_html(data.trigger_description) << "</span></div>\n";
    html << "  </div>\n";

    // Observações
    if (!options.notes.empty()) {
        html << "  <div class=\"notes-box\">\n";
        html << "    <strong>Observações Técnicas e Diagnóstico:</strong><br/>\n";
        html << "    " << escape_html(options.notes) << "\n";
        html << "  </div>\n";
    }

    // Gráfico de Forma de Onda
    if (options.include_waveform_image && !base64_image.empty()) {
        html << "  <div class=\"section-title\">Formas de Onda Capturadas</div>\n";
        html << "  <div class=\"chart-container\">\n";
        html << "    <img src=\"data:image/png;base64," << base64_image << "\" alt=\"Forma de Onda do Osciloscópio\" />\n";
        html << "  </div>\n";
    }

    // Tabela de Configuração dos Canais
    if (options.include_channel_configs) {
        html << "  <div class=\"section-title\">Configuração dos Canais Analógicos</div>\n";
        html << "  <table>\n";
        html << "    <thead><tr><th>Canal</th><th>Status</th><th>Escala</th><th>Offset</th><th>Ponta / Transdutor</th><th>Invertido</th><th>Amostras</th></tr></thead>\n";
        html << "    <tbody>\n";
        for (const auto& ch : data.channels) {
            html << "      <tr>\n";
            html << "        <td><strong>" << escape_html(ch.name) << "</strong></td>\n";
            html << "        <td>" << (ch.active ? "<span style=\"color:#16A34A;font-weight:bold;\">Ativo</span>" : "<span style=\"color:#94A3B8;\">Inativo</span>") << "</td>\n";
            const auto suffix = ch.unit.empty() ? std::string{} : " " + escape_html(ch.unit);
            html << "        <td>" << ch.volt_div << suffix << "/div</td>\n";
            html << "        <td>" << ch.offset_volts << suffix << "</td>\n";
            html << "        <td>" << escape_html(ch.probe_name) << "</td>\n";
            html << "        <td>" << (ch.inverted ? "Sim" : "Não") << "</td>\n";
            const auto [begin, end] = sample_bounds(
                ch.samples.size(), data.sample_rate_hz, options.start_time_s, options.end_time_s);
            html << "        <td>" << end - begin << "</td>\n";
            html << "      </tr>\n";
        }
        html << "    </tbody>\n  </table>\n";
    }

    // Tabela de 20 Medições Físicas
    if (options.include_measurements_table) {
        std::array<core::ChannelStatistics, std::tuple_size_v<decltype(data.channels)>> selection_stats{};
        for (size_t i = 0; i < data.channels.size(); ++i) {
            const auto& channel = data.channels[i];
            if (!channel.active || channel.samples.empty()) {
                continue;
            }
            const auto count = channel.samples.size();
            const auto [begin, end] = sample_bounds(
                count, data.sample_rate_hz, options.start_time_s, options.end_time_s);
            if (end > begin) {
                selection_stats[i] = begin == 0 && end == count ? channel.stats
                    : dsp::SignalProcessor::calculate_all_measurements(
                        std::span(channel.samples).subspan(begin, end - begin), data.sample_rate_hz);
            }
        }
        html << "  <div class=\"section-title\">Medições Físicas Automáticas</div>\n";
        html << "  <table>\n";
        html << "    <thead>\n      <tr><th>Parâmetro de Medição</th>";
        for (const auto& ch : data.channels) {
            if (ch.active) {
                html << "<th>" << escape_html(ch.name) << "</th>";
            }
        }
        html << "</tr>\n    </thead>\n    <tbody>\n";

        using FormatterFunc = QString(*)(const core::ChannelStatistics&, const std::string&);
        struct MeasRow {
            std::string name;
            FormatterFunc formatter;
            bool core::ChannelStatistics::*validity = &core::ChannelStatistics::valid;
        };

        const std::vector<MeasRow> rows = {
            {"Vpp (Pico a Pico)", [](const core::ChannelStatistics& s, const std::string& u) -> QString { return format_voltage_value(s.vpp_volts, u); }},
            {"Vrms (Valor Eficaz)", [](const core::ChannelStatistics& s, const std::string& u) -> QString { return format_voltage_value(s.rms_volts, u); }},
            {"Vmax (Máximo)", [](const core::ChannelStatistics& s, const std::string& u) -> QString { return format_voltage_value(s.max_volts, u); }},
            {"Vmin (Mínimo)", [](const core::ChannelStatistics& s, const std::string& u) -> QString { return format_voltage_value(s.min_volts, u); }},
            {"Vtop (Nível Alto)", [](const core::ChannelStatistics& s, const std::string& u) -> QString { return format_voltage_value(s.top_volts, u); }},
            {"Vbase (Nível Baixo)", [](const core::ChannelStatistics& s, const std::string& u) -> QString { return format_voltage_value(s.base_volts, u); }},
            {"Vamp (Amplitude)", [](const core::ChannelStatistics& s, const std::string& u) -> QString { return format_voltage_value(s.vamp_volts, u); }},
            {"Vmean (Média)", [](const core::ChannelStatistics& s, const std::string& u) -> QString { return format_voltage_value(s.mean_volts, u); }},
            {"Vcrms (RMS de Ciclo)", [](const core::ChannelStatistics& s, const std::string& u) -> QString { return format_voltage_value(s.cycle_rms_volts, u); }, &core::ChannelStatistics::cycle_rms_valid},
            {"Vmid (Ponto Médio)", [](const core::ChannelStatistics& s, const std::string& u) -> QString { return format_voltage_value(s.mid_volts, u); }},
            {"Frequência", [](const core::ChannelStatistics& s, const std::string&) -> QString { return format_frequency(s.estimated_freq_hz); }, &core::ChannelStatistics::freq_valid},
            {"Período", [](const core::ChannelStatistics& s, const std::string&) -> QString { return format_time_value(s.period_sec); }, &core::ChannelStatistics::freq_valid},
            {"Tempo de Subida (Rise)", [](const core::ChannelStatistics& s, const std::string&) -> QString { return format_time_value(s.rise_time_sec); }, &core::ChannelStatistics::rise_valid},
            {"Tempo de Descida (Fall)", [](const core::ChannelStatistics& s, const std::string&) -> QString { return format_time_value(s.fall_time_sec); }, &core::ChannelStatistics::fall_valid},
            {"+Duty Cycle", [](const core::ChannelStatistics& s, const std::string&) -> QString { return QString::number(s.pos_duty_cycle, 'f', 1) + " %"; }, &core::ChannelStatistics::pulse_valid},
            {"-Duty Cycle", [](const core::ChannelStatistics& s, const std::string&) -> QString { return QString::number(s.neg_duty_cycle, 'f', 1) + " %"; }, &core::ChannelStatistics::pulse_valid},
            {"+Largura de Pulso", [](const core::ChannelStatistics& s, const std::string&) -> QString { return format_time_value(s.pos_width_sec); }, &core::ChannelStatistics::pulse_valid},
            {"-Largura de Pulso", [](const core::ChannelStatistics& s, const std::string&) -> QString { return format_time_value(s.neg_width_sec); }, &core::ChannelStatistics::pulse_valid},
            {"Overshoot", [](const core::ChannelStatistics& s, const std::string&) -> QString { return QString::number(s.overshoot_percent, 'f', 1) + " %"; }, &core::ChannelStatistics::overshoot_valid},
            {"Preshoot", [](const core::ChannelStatistics& s, const std::string&) -> QString { return QString::number(s.preshoot_percent, 'f', 1) + " %"; }, &core::ChannelStatistics::overshoot_valid}
        };

        for (const auto& r : rows) {
            html << "      <tr><td><strong>" << r.name << "</strong></td>";
            for (size_t i = 0; i < data.channels.size(); ++i) {
                const auto& ch = data.channels[i];
                if (!ch.active) {
                    continue;
                }
                if (!selection_stats[i].valid || !(selection_stats[i].*r.validity)) {
                    html << "<td><span style=\"color:#94A3B8;\">---</span></td>";
                } else {
                    html << "<td>" << r.formatter(selection_stats[i], ch.unit).toHtmlEscaped().toStdString() << "</td>";
                }
            }
            html << "</tr>\n";
        }
        html << "    </tbody>\n  </table>\n";
    }

    // Rodapé
    html << "  <div class=\"footer\">\n";
    html << "    " << escape_html(options.company_name) << " | Emitido via LibreScope 1008C Native | Relatório em Conformidade com G33\n";
    html << "  </div>\n";
    html << "</body>\n</html>\n";

    return std::move(html).str();
}

std::expected<void, std::string> ReportGenerator::generate_html_report(
    const std::filesystem::path& filepath,
    const WaveformExportData& data,
    const ReportOptions& options)
{
    if (filepath.empty()) {
        return std::unexpected("Caminho de arquivo para relatório HTML vazio.");
    }
    auto html = build_report_html(data, options);
    if (!html) {
        return std::unexpected(html.error());
    }
    QSaveFile out(path_text(filepath));
    const auto size = static_cast<qint64>(html->size());
    if (!out.open(QIODevice::WriteOnly) ||
        out.write(html->data(), size) != size || !out.commit()) {
        return std::unexpected("Falha de I/O ao gravar relatório HTML: " +
                               out.errorString().toStdString());
    }
    return {};
}

// ============================================================================
// ReportGenerator: Geração de Relatório Técnico em PDF
// ============================================================================

std::expected<void, std::string> ReportGenerator::generate_pdf_report(
    const std::filesystem::path& filepath,
    const WaveformExportData& data,
    const ReportOptions& options)
{
    if (filepath.empty()) {
        return std::unexpected("Caminho de arquivo para relatório PDF vazio.");
    }

    auto html = build_report_html(data, options);
    if (!html) {
        return std::unexpected(html.error());
    }
    QTextDocument doc;
    doc.setHtml(QString::fromStdString(*html));
    QSaveFile out(path_text(filepath));
    if (!out.open(QIODevice::WriteOnly)) {
        return std::unexpected("Falha ao abrir relatório PDF: " +
                               out.errorString().toStdString());
    }
    {
        QPdfWriter writer(&out);
        writer.setPageSize(QPageSize(QPageSize::A4));
        constexpr int PDF_PAGE_MARGIN_MM = 12;
        constexpr int PDF_RESOLUTION_DPI = 300;
        writer.setPageMargins(QMarginsF(PDF_PAGE_MARGIN_MM, PDF_PAGE_MARGIN_MM,
                                        PDF_PAGE_MARGIN_MM, PDF_PAGE_MARGIN_MM), QPageLayout::Millimeter);
        writer.setResolution(PDF_RESOLUTION_DPI);
        doc.print(&writer);
    }
    if (out.size() <= 0 || out.error() != QFileDevice::NoError ||
        !out.commit()) {
        return std::unexpected("Falha ao gravar relatório PDF: " +
                               out.errorString().toStdString());
    }

    return {};
}

// ============================================================================
// ReportGenerator: Exportação de Dados Tabulares (CSV, TXT, TSV, XLS, DOC)
// ============================================================================

std::expected<void, std::string> ReportGenerator::export_data_table(
    const std::filesystem::path& filepath,
    const WaveformExportData& data,
    const std::string& format,
    double start_time_s,
    double end_time_s)
{
    if (filepath.empty()) {
        return std::unexpected(
            "Caminho de arquivo para exportação de dados vazio.");
    }

    // Contar canais ativos e determinar número máximo de pontos
    size_t max_points = 0;
    std::vector<const WaveformExportData::ChannelData*> active_chs;
    for (const auto& ch : data.channels) {
        if (ch.active && !ch.samples.empty()) {
            active_chs.push_back(&ch);
            max_points = std::max(max_points, ch.samples.size());
        }
    }

    if (max_points == 0) {
        return std::unexpected("Nenhum dado analógico disponível para exportação na sessão.");
    }

    if (auto selection =
            validate_time_selection(data, start_time_s, end_time_s);
        !selection) {
        return selection;
    }
    const bool known_rate = has_known_sample_rate(data);
    const double dt = known_rate ? 1.0 / data.sample_rate_hz : 0.0;

    const auto [s_start, s_end] = sample_bounds(max_points, data.sample_rate_hz, start_time_s, end_time_s);

    core::StagedOutput staging;
    if (!staging.prepare(filepath, true)) {
        return std::unexpected(
            "Falha ao preparar arquivo temporário para a tabela exportada");
    }
    std::ofstream out(staging.file(), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return std::unexpected("Não foi possível abrir o arquivo para escrita: " + path_text(filepath).toStdString());
    }

    const std::string &fmt = format;
    const bool is_csv = (fmt == "csv");
    const char sep = is_csv ? ',' : '\t';

    // Para formatos legados do Scope.exe (.xls, .doc, .txt), emitir cabeçalhos com metadados
    if (fmt == "xls" || fmt == "doc" || fmt == "txt" || fmt == "tsv") {
        out << "#LIBRESCOPE_EXPORT:FORMAT=TABULAR\n";
        out << "#SAMPLE_RATE=" << std::fixed << std::setprecision(2) << data.sample_rate_hz << "\n";
        out << "#TIMEBASE_S=" << std::scientific << data.timebase_s_per_div << "\n";
        out << "#TRIGGER=" << data.trigger_description << "\n";
        out << "#CHANNELS_COUNT=" << active_chs.size() << "\n";
        for (const auto* ch : active_chs) {
            out << "#CHANNEL:CH" << ch->channel_id << ";VOLTDIV=" << ch->volt_div
                << ";OFFSET=" << ch->offset_volts << ";UNIT=" << ch->unit << "\n";
        }
        out << "\n";
    }

    // Linha de Cabeçalho das Colunas
    out << (known_rate ? "Time_s" : "SampleIndex");
    for (const auto* ch : active_chs) {
        out << sep << ch->name << "_" << ch->unit;
    }
    out << "\n";

    // Linhas de Dados
    constexpr int TABLE_VOLTAGE_DECIMALS = 6;
    constexpr int TABLE_TIME_DECIMALS = 9;
    out << std::fixed << std::setprecision(TABLE_VOLTAGE_DECIMALS);
    for (size_t i = s_start; i < s_end; ++i) {
        if (known_rate) {
            out << std::setprecision(TABLE_TIME_DECIMALS) << static_cast<double>(i) * dt
                << std::setprecision(TABLE_VOLTAGE_DECIMALS);
        } else {
            out << i;
        }
        for (const auto* ch : active_chs) {
            out << sep;
            if (i < ch->samples.size() && std::isfinite(ch->samples[i])) {
                out << ch->samples[i];
            }
        }
        out << "\n";
    }

    out.close();
    if (!out) {
        return std::unexpected("Falha de I/O ao gravar dados exportados");
    }
    if (!staging.publish(filepath, true)) {
        return std::unexpected("Falha ao substituir a tabela exportada");
    }
    return {};
}

} // namespace hantek::storage
