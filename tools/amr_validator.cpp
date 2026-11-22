#include "hantek/core/amr_parser.hpp"
#include <iostream>
#include <filesystem>
#include <vector>
#include <algorithm>
#include <iomanip>

namespace fs = std::filesystem;
using namespace hantek::core;

int main(int argc, char* argv[]) {
    std::cout << "========================================================\n";
    std::cout << "   Hantek 1008C - C++23 AMR Waveform Parser & Validator \n";
    std::cout << "========================================================\n\n";

    fs::path target_dir = "Hantek1008C/Auto/wfm";
    if (argc > 1) {
        target_dir = argv[1];
    }

    if (!fs::exists(target_dir)) {
        std::cerr << "Erro: Diretorio de arquivos AMR nao encontrado: " << target_dir << "\n";
        return 1;
    }

    size_t total_files = 0;
    size_t successful_parses = 0;
    size_t legacy_skipped = 0;
    size_t failed_parses = 0;

    for (const auto& entry : fs::directory_iterator(target_dir)) {
        if (entry.path().extension() == ".amr") {
            total_files++;
            auto result = AmrParser::parse_file(entry.path());

            if (result.has_value()) {
                successful_parses++;
                const auto& doc = result.value();
                std::cout << "[OK] " << std::left << std::setw(35) << entry.path().filename().string()
                          << " | Ch: " << doc.channel_count
                          << " | Pts: " << std::setw(6) << doc.points_per_channel
                          << " | Range: [" << doc.channels[0].calibration.min_voltage << "V .. "
                          << doc.channels[0].calibration.max_voltage << "V]\n";
            } else {
                if (result.error() == ParseError::InvalidMagic) {
                    legacy_skipped++;
                    std::cout << "[SKIP-LEGACY] " << entry.path().filename().string() << " (Cabecalho nao-padrao JWWD)\n";
                } else {
                    failed_parses++;
                    std::cout << "[FAIL] " << entry.path().filename().string() << " (Cod: " << static_cast<int>(result.error()) << ")\n";
                }
            }
        }
    }

    std::cout << "\n------------------ RESUMO DA VALIDACAO ------------------\n";
    std::cout << "Total de arquivos AMR avaliados: " << total_files << "\n";
    std::cout << "Parseados com sucesso:           " << successful_parses << " ("
              << (total_files > 0 ? (successful_parses * 100.0 / total_files) : 0.0) << "%)\n";
    std::cout << "Ignorados (legado/backup JWWD):  " << legacy_skipped << "\n";
    std::cout << "Falhas reais:                    " << failed_parses << "\n";
    std::cout << "---------------------------------------------------------\n";

    return (failed_parses == 0) ? 0 : 2;
}
