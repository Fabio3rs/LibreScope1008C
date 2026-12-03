#pragma once

#include <string>
#include <vector>
#include <iostream>
#include <sstream>
#include <iomanip>
#include <span>

namespace hantek::storage {

enum class ExportFormat {
    Txt,
    Csv,
    Xls, // Legado: arquivo texto com separação por tabulação (.tsv)
    Doc  // Legado: arquivo texto com cabeçalhos de metadados e tabulação
};

struct ChannelExportData {
    static constexpr double DEFAULT_CLOCK_INTERVAL_S = 1e-6;

    int channel_id{1}; // 1..8
    double clock_interval_s{DEFAULT_CLOCK_INTERVAL_S};
    size_t size{0};
    int probe_attenuation{1}; // 1, 10, 20
    double volt_div{1.0}; // V/div
    std::string unit{"V"};
    std::vector<double> samples{}; // Amostras já convertidas para unidade física (ex: Volts)
};

class LegacyTsvExporter {
public:
    static void export_single_channel(std::ostream& os, const ChannelExportData& ch, ExportFormat /*fmt*/ = ExportFormat::Txt) {
        constexpr int CLOCK_DECIMAL_PLACES = 9;
        // Cabeçalhos de metadados estritamente compatíveis com Scope.exe
        os << "#CHANNEL:CH" << ch.channel_id << "\n";
        os << std::fixed << std::setprecision(CLOCK_DECIMAL_PLACES);
        os << "#CLOCK=" << ch.clock_interval_s << "\n";
        os << "#SIZE=" << ch.samples.size() << "\n";
        os << "#PROBE=" << ch.probe_attenuation << "\n";
        os << std::setprecision(4);
        os << "#VOLTDIV=" << ch.volt_div << "\n";
        os << "#UNITS:" << ch.unit << "\n\n";

        // Linhas de dados
        for (double v : ch.samples) {
            os << std::fixed << std::setprecision(4) << v << "\n";
        }
    }

    static void export_multi_channel(std::ostream& os, std::span<const ChannelExportData> channels, ExportFormat fmt) {
        if (channels.empty()) {
            return;
        }

        char sep = (fmt == ExportFormat::Csv) ? ',' : '\t';

        // Cabeçalho unificado com nomes de canais
        for (size_t i = 0; i < channels.size(); ++i) {
            os << "CH" << channels[i].channel_id;
            if (i + 1 < channels.size()) {
                os << sep;
            }
        }
        os << "\n";

        // Encontra o tamanho máximo
        size_t max_rows = 0;
        for (const auto& ch : channels) {
            if (ch.samples.size() > max_rows) {
                max_rows = ch.samples.size();
            }
        }

        os << std::fixed << std::setprecision(4);
        for (size_t row = 0; row < max_rows; ++row) {
            for (size_t ch_idx = 0; ch_idx < channels.size(); ++ch_idx) {
                if (row < channels[ch_idx].samples.size()) {
                    os << channels[ch_idx].samples[row];
                } else {
                    os << "0.0000";
                }
                if (ch_idx + 1 < channels.size()) {
                    os << sep;
                }
            }
            os << "\n";
        }
    }
};

} // namespace hantek::storage
