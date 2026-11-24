#include <iostream>
#include <filesystem>
#include <string_view>
#include <iomanip>

#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/capture_reader.hpp"

using namespace hantek::recording;

void print_help(const char* prog) {
    std::cout << "LibreScope 1008C - Utilitario de Diagnostico e Recuperacao de Gravacoes LSREC (G17)\n"
              << "Uso:\n"
              << "  " << prog << " --audit <arquivo.lsrec>           Audita integridade e relata estado\n"
              << "  " << prog << " <origem.lsrec> <destino.lsrec>   Recupera blocos validos de forma nao-destrutiva\n"
              << "  " << prog << " --help                           Exibe esta ajuda\n";
}

int main(int argc, char** argv) {
    if (argc < 2) {
        print_help(argv[0]);
        return 1;
    }

    std::string_view arg1(argv[1]);
    if (arg1 == "--help" || arg1 == "-h") {
        print_help(argv[0]);
        return 0;
    }

    if (arg1 == "--audit") {
        if (argc < 3) {
            std::cerr << "[ERRO] Caminho ausente para --audit\n";
            return 1;
        }
        std::filesystem::path file_path = argv[2];
        if (!std::filesystem::exists(file_path)) {
            std::cerr << "[ERRO] Arquivo nao encontrado: " << file_path.string() << "\n";
            return 1;
        }

        CaptureReader reader;
        auto open_res = reader.open(file_path);
        if (!open_res) {
            std::cerr << "[ERRO] Falha ao abrir arquivo: " << to_string(open_res.error()) << "\n";
            return 1;
        }

        auto report = reader.audit_integrity();
        std::cout << "\n=== Relatorio de Auditoria LSREC ===\n"
                  << "Arquivo: " << file_path.string() << "\n"
                  << "Status de Integridade: " << to_string(report.status) << "\n"
                  << "Versao do Formato: " << reader.header().version << "\n"
                  << "Possui Trailer Formal: " << (report.has_completion_trailer ? "Sim (LSEND01)" : "Nao") << "\n"
                  << "Motivo de Encerramento: " << (report.closure_reason ? std::string(to_string(*report.closure_reason)) : "Nenhum (Interrompido)") << "\n"
                  << "Blocos Validados: " << report.total_blocks_found << "\n"
                  << "Blocos Corrompidos/Truncados: " << report.corrupted_blocks_count << "\n"
                  << "Amostras por Canal: " << report.total_samples_per_channel << "\n"
                  << "Diagnostico: " << report.diagnostic_message << "\n"
                  << "Garantias: " << report.demonstrated_guarantees << "\n\n";

        return (report.status == CaptureIntegrityStatus::Complete) ? 0 : 2;
    }

    if (argc >= 3) {
        std::filesystem::path in_path = argv[1];
        std::filesystem::path out_path = argv[2];

        if (!std::filesystem::exists(in_path)) {
            std::cerr << "[ERRO] Arquivo de origem nao encontrado: " << in_path.string() << "\n";
            return 1;
        }

        std::cout << "[INFO] Iniciando recuperacao nao-destrutiva de '" << in_path.string()
                  << "' para '" << out_path.string() << "'...\n";

        auto rec_res = recover_capture(in_path, out_path);
        if (!rec_res) {
            std::cerr << "[ERRO] Falha na recuperacao: " << to_string(rec_res.error()) << "\n";
            return 1;
        }

        const auto& rep = *rec_res;
        std::cout << "\n=== Relatorio de Recuperacao LSREC ===\n"
                  << "Origem: " << rep.input_path.string() << "\n"
                  << "Destino Recuperado: " << rep.output_path.string() << "\n"
                  << "Status Original: " << to_string(rep.original_status) << "\n"
                  << "Blocos Validos Recuperados: " << rep.valid_blocks_recovered << "\n"
                  << "Amostras Recuperadas por Canal: " << rep.total_samples_per_channel << "\n"
                  << "Blocos Descartados por Corrupcao: " << rep.corrupted_blocks_discarded << "\n"
                  << "Lacunas de Sequencia Detectadas: " << rep.gaps_detected << "\n"
                  << "Intervalo de Tempo Recuperado: " << std::fixed << std::setprecision(3)
                  << rep.time_span_seconds << " s (" << rep.start_timestamp_ns << " ns ate "
                  << rep.end_timestamp_ns << " ns)\n"
                  << "Resultado: " << rep.message << "\n\n";

        return rep.success ? 0 : 1;
    }

    print_help(argv[0]);
    return 1;
}
