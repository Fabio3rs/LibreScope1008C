#include <algorithm>
#include <iostream>
#include <fstream>
#include <iterator>
#include <filesystem>
#include <string_view>
#include <charconv>
#include <map>
#include <sstream>

#include "hantek/recording/capture_recovery.hpp"
#include "hantek/recording/capture_reader.hpp"
#include "hantek/recording/indexed_capture_reader.hpp"
#include "vendor/json11/json11.hpp"
#include "src/recording/segment_checksum.hpp"

using namespace hantek::recording;

static std::string utf8_path(const std::filesystem::path& path) {
    const auto utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

static int rebuild_manifest(const std::filesystem::path& base, bool skip_damaged) {
    using json11::Json;
    const auto directory = base.has_parent_path() ? base.parent_path() : std::filesystem::path(".");
    const auto prefix = base.stem().native() + std::filesystem::path("_part").native();
    const auto extension = base.extension().native();
    std::map<uint32_t, std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (!entry.is_regular_file() ||
            entry.path().extension().native() != extension) {
            continue;
        }
        const auto stem = entry.path().stem().native();
        if (!stem.starts_with(prefix)) {
            continue;
        }
        const auto suffix = stem.substr(prefix.size());
        if (suffix.size() < 4 ||
            suffix.find_first_not_of(
                std::filesystem::path("0123456789").native()) !=
                decltype(suffix)::npos) {
            continue;
        }
        const std::string digits(suffix.begin(), suffix.end());
        uint32_t index{};
        if (std::from_chars(digits.data(), digits.data() + digits.size(), index).ec != std::errc{} ||
            index == 0 || !paths.emplace(index, entry.path()).second) {
            std::cerr << "[ERRO] Numeracao de segmentos invalida ou duplicada\n";
            return 1;
        }
    }
    if (paths.empty()) {
        std::cerr << "[ERRO] Nenhum segmento encontrado\n";
        return 1;
    }

    Json::array segments;
    Json::array omitted;
    uint64_t blocks = 0, samples = 0;
    uint64_t expected_index = 1;
    std::optional<uint64_t> preceding_sequence;
    std::optional<std::array<uint8_t, CAPTURE_SESSION_UUID_BYTES>> session_uuid;
    bool legacy_segments = false;
    for (const auto& [index, path] : paths) {
        Json::object segment{{"index", static_cast<double>(index)},
                             {"file_name", utf8_path(path.filename())}};
        if (index != expected_index) {
            segment["missing_segments_before"] =
                static_cast<double>(index - expected_index);
        }
        if (const auto checksum = segment_checksum(path)) {
            std::ostringstream crc;
            crc << MANIFEST_CRC32_PREFIX << std::hex << std::setfill('0')
                << std::setw(MANIFEST_CRC32_HEX_DIGITS) << checksum->crc32;
            segment["file_size_bytes"] = std::to_string(checksum->bytes);
            segment["file_crc32"] = crc.str();
        } else {
            segment["checksum_error"] = true;
            if (skip_damaged) {
                omitted.push_back(std::move(segment));
                continue;
            }
        }
        CaptureReader reader;
        if (const auto opened = reader.open(path); !opened) {
            segment["integrity"] = "Unreadable";
            segment["diagnostic"] = std::string(to_string(opened.error()));
            if (skip_damaged) {
                omitted.push_back(std::move(segment));
                continue;
            }
            preceding_sequence.reset();
        } else {
            if (const auto& identity = reader.segment_identity()) {
                if (identity->index != index || legacy_segments ||
                    (session_uuid && *session_uuid != identity->session_uuid)) {
                    std::cerr << "[ERRO] Identidade de sessao ou indice de segmento divergente\n";
                    return 1;
                }
                session_uuid = identity->session_uuid;
            } else {
                if (session_uuid) {
                    std::cerr << "[ERRO] Sessao contem segmentos com e sem UUID\n";
                    return 1;
                }
                legacy_segments = true;
            }
            const auto report = reader.audit_integrity();
            if (report.corrupted_blocks_count != 0) {
                std::cerr << "[AVISO] Segmento " << index << " com blocos corrompidos: "
                          << report.diagnostic_message << '\n';
            }
            segment["integrity"] = std::string(to_string(report.status));
            segment["total_blocks"] = std::to_string(report.total_blocks_found);
            segment["total_samples_per_channel"] = std::to_string(report.total_samples_per_channel);
            segment["gaps"] = std::to_string(report.gaps_detected);
            if (skip_damaged) {
                bool playable = report.total_blocks_found != 0;
                if (playable && report.status != CaptureIntegrityStatus::Complete &&
                    report.status != CaptureIntegrityStatus::InterruptedRecoverable) {
                    // Ask the replay reader whether any usable blocks remain.
                    IndexedCaptureReader probe;
                    playable = probe.open_file(path).has_value();
                }
                if (!playable) {
                    segment["diagnostic"] = report.diagnostic_message;
                    omitted.push_back(std::move(segment));
                    continue;
                }
            }
            if (report.first_verified_sequence) {
                const auto first = *report.first_verified_sequence;
                segment["first_verified_sequence"] = std::to_string(first);
                if (preceding_sequence && first != *preceding_sequence + 1) {
                    segment["sequence_discontinuity_before"] = true;
                }
            }
            if (report.last_verified_sequence) {
                segment["last_verified_sequence"] =
                    std::to_string(*report.last_verified_sequence);
            }
            if (report.first_verified_timestamp_ns) {
                segment["start_timestamp_ns"] =
                    std::to_string(*report.first_verified_timestamp_ns);
            }
            if (report.last_verified_timestamp_ns) {
                segment["end_timestamp_ns"] =
                    std::to_string(*report.last_verified_timestamp_ns);
            }
            preceding_sequence = report.last_verified_sequence;
            const auto& header = reader.header();
            segment["capture_version"] = static_cast<double>(header.version);
            segment["channel_mask"] = static_cast<int>(header.active_channels_mask);
            segment["sample_rate_hz"] = header.sample_rate_hz;
            segment["sample_format"] = header.sample_format == static_cast<uint8_t>(SampleStorageFormat::RawAdc12_Int16)
                ? "RawAdc12_Int16" : "Float32_Volts";
            segment["file_start_timestamp_ns"] = std::to_string(header.start_timestamp_ns);
            if (has_extended_capture_header(header.version)) {
                if (header.reserved_flags & HAS_FIRST_SEQUENCE) {
                    segment["first_sequence"] =
                        std::to_string(header.first_sequence);
                }
                if (header.reserved_flags & HAS_CHANNEL_RATE) {
                    segment["channel_rate_hz"] = header.channel_rate_hz;
                }
            }
            segment["has_completion_trailer"] = report.has_completion_trailer;
            if (report.closure_reason) {
                segment["closure_reason"] =
                    std::string(to_string(*report.closure_reason));
            }
            blocks += report.total_blocks_found;
            samples += report.total_samples_per_channel;
        }
        expected_index = static_cast<uint64_t>(index) + 1;
        segments.push_back(std::move(segment));
    }
    if (segments.empty()) {
        std::cerr << "[ERRO] Nenhum segmento utilizavel\n";
        return 1;
    }
    const auto trailing = static_cast<uint64_t>(paths.rbegin()->first) + 1 - expected_index;
    if (!omitted.empty()) {
        std::cerr << "[AVISO] Segmentos excluidos do manifesto recuperado: " << omitted.size() << '\n';
    }
    Json::object manifest{
        {"manifest_version", session_uuid ? 2 : 1}, {"reconstructed", true}, {"final", false},
        {"closure_reason", "Recovered"}, {"total_segments", static_cast<double>(segments.size())},
        {"total_blocks", std::to_string(blocks)}, {"total_samples_per_channel", std::to_string(samples)},
        {"trailing_omitted_segments", static_cast<double>(trailing)},
        {"omitted_segments", std::move(omitted)}, {"segments", std::move(segments)}
    };
    if (session_uuid) {
        manifest["session_uuid"] = format_session_uuid(*session_uuid);
    }
    std::cout << Json(std::move(manifest)).dump() << '\n';
    return 0;
}

static int inspect_capture(const std::filesystem::path& path) {
    using json11::Json;
    Json::object result;
    const bool manifest_path = std::ranges::equal(path.extension().u8string(), std::u8string_view(u8".json"),
        [](char8_t actual, char8_t expected) {
            return actual == expected || (actual >= u8'A' && actual <= u8'Z' &&
                                          actual - u8'A' + u8'a' == expected);
        });
    if (manifest_path) {
        IndexedCaptureReader reader(IndexedCaptureReader::EnvelopeMode::Skip);
        if (const auto opened = reader.open_session(path); !opened) {
            std::cerr << "Falha ao verificar a sessão: " << hantek::core::to_string(opened.error()) << '\n';
            return 1;
        }
        std::ifstream manifest(path);
        const std::string contents((std::istreambuf_iterator<char>(manifest)), {});
        std::string error;
        const auto json = Json::parse(contents, error);
        if (!manifest.is_open() || manifest.bad() || !error.empty() ||
            !json.is_object()) {
            return 1;
        }
        auto gaps = reader.terminal_gap_offsets().size();
        for (size_t i = 0; i < reader.total_blocks(); ++i) {
            if (reader.index_entry(i).gap_before) {
                ++gaps;
            }
        }
        const auto& segments = json["segments"].array_items();
        const bool checksums_present = !segments.empty() && std::ranges::all_of(segments, [](const Json& segment) {
            return segment["file_crc32"].is_string() && segment["file_size_bytes"].is_string();
        });
        const bool final = json["final"].bool_value();
        const bool totals_match = json["total_blocks"].string_value() == std::to_string(reader.total_blocks()) &&
            json["total_samples_per_channel"].string_value() == std::to_string(reader.total_samples_per_channel());
        if (final && checksums_present && !totals_match) {
            result["status"] = "Corrupted";
        } else if (gaps) {
            result["status"] = "RecordedGaps";
        } else {
            result["status"] = final && checksums_present
                                   ? "Complete"
                                   : "InterruptedRecoverable";
        }
        result["blocks"] = std::to_string(reader.total_blocks());
        result["gaps"] = std::to_string(gaps);
    } else {
        CaptureReader reader(CaptureReader::sequential_buffer_bytes);
        if (const auto opened = reader.open(path); !opened) {
            std::cerr << "Falha ao verificar a captura: " << to_string(opened.error()) << '\n';
            return 1;
        }
        const auto report = reader.audit_integrity();
        result["status"] = std::string(to_string(report.status));
        result["blocks"] = std::to_string(report.total_blocks_found);
        result["gaps"] = std::to_string(report.gaps_detected);
        result["diagnostic"] = report.diagnostic_message;
    }
    std::cout << Json(std::move(result)).dump() << '\n';
    return 0;
}

void print_help(const char* prog) {
    std::cout << "LibreScope 1008C - Utilitario de Diagnostico e Recuperacao de Gravacoes LSREC (G17)\n"
              << "Uso:\n"
              << "  " << prog << " --inspect <captura>               Emite auditoria de LSREC ou manifesto em JSON\n"
              << "  " << prog << " --audit <arquivo.lsrec>           Audita integridade e relata estado\n"
              << "  " << prog << " --rebuild-manifest <base.lsrec> [--skip-damaged]  Reconstrui manifesto parcial em JSON\n"
              << "  " << prog << " <origem.lsrec> <destino.lsrec>   Recupera blocos validos de forma nao-destrutiva\n"
              << "  " << prog << " --help                           Exibe esta ajuda\n"
              << "\nO manifesto reconstruido sai em JSON UTF-8. Salve-o em um novo arquivo ao lado dos segmentos.\n"
              << "Use --skip-damaged para abrir os segmentos legiveis e registrar os omitidos e as lacunas.\n";
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    const auto program = utf8_path(argv[0]);
    if (argc < 2) {
        print_help(program.c_str());
        return 1;
    }

    const std::filesystem::path arg1(argv[1]);
    if (arg1 == "--rebuild-manifest") {
        const bool skip_damaged = argc == 4 && std::filesystem::path(argv[3]) == "--skip-damaged";
        if (argc != 3 && !skip_damaged) {
            print_help(program.c_str());
            return 1;
        }
        try {
            return rebuild_manifest(argv[2], skip_damaged);
        } catch (const std::filesystem::filesystem_error& error) {
            std::cerr << "[ERRO] " << error.what() << '\n';
            return 1;
        }
    }
    if (arg1 == "--help" || arg1 == "-h") {
        print_help(program.c_str());
        return 0;
    }

    if (arg1 == "--inspect" && argc == 3) {
        return inspect_capture(argv[2]);
    }

    if (arg1 == "--audit") {
        if (argc < 3) {
            std::cerr << "[ERRO] Caminho ausente para --audit\n";
            return 1;
        }
        std::filesystem::path file_path = argv[2];
        if (!std::filesystem::exists(file_path)) {
            std::cerr << "[ERRO] Arquivo nao encontrado: " << utf8_path(file_path) << "\n";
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
                  << "Arquivo: " << utf8_path(file_path) << "\n"
                  << "Status de Integridade: " << to_string(report.status) << "\n"
                  << "Versao do Formato: " << reader.header().version << "\n"
                  << "Possui Trailer Formal: " << (report.has_completion_trailer ? "Sim (LSEND01)" : "Nao") << "\n"
                  << "Motivo de Encerramento: " << (report.closure_reason ? std::string(to_string(*report.closure_reason)) : "Nenhum (Interrompido)") << "\n"
                  << "Blocos Validados: " << report.total_blocks_found << "\n"
                  << "Blocos Corrompidos/Truncados: " << report.corrupted_blocks_count << "\n"
                  << "Lacunas Detectadas: " << report.gaps_detected << "\n"
                  << "Amostras por Canal: " << report.total_samples_per_channel << "\n"
                  << "Diagnostico: " << report.diagnostic_message << "\n"
                  << "Garantias: " << report.demonstrated_guarantees << "\n\n";

        return (report.status == CaptureIntegrityStatus::Complete) ? 0 : 2;
    }

    if (argc >= 3) {
        std::filesystem::path in_path = argv[1];
        std::filesystem::path out_path = argv[2];

        if (!std::filesystem::exists(in_path)) {
            std::cerr << "[ERRO] Arquivo de origem nao encontrado: " << utf8_path(in_path) << "\n";
            return 1;
        }

        std::cout << "[INFO] Iniciando recuperacao nao-destrutiva de '" << utf8_path(in_path)
                  << "' para '" << utf8_path(out_path) << "'...\n";

        auto rec_res = recover_capture(in_path, out_path);
        if (!rec_res) {
            std::cerr << "[ERRO] Falha na recuperacao: " << to_string(rec_res.error()) << "\n";
            return 1;
        }

        const auto& rep = *rec_res;
        std::cout << "\n=== Relatorio de Recuperacao LSREC ===\n"
                  << "Origem: " << utf8_path(rep.input_path) << "\n"
                  << "Destino Recuperado: " << utf8_path(rep.output_path) << "\n"
                  << "Status Original: " << to_string(rep.original_status) << "\n"
                  << "Blocos Validos Recuperados: " << rep.valid_blocks_recovered << "\n"
                  << "Amostras Recuperadas por Canal: " << rep.total_samples_per_channel << "\n"
                  << "Blocos Descartados por Corrupcao: " << rep.corrupted_blocks_discarded << "\n"
                  << "Lacunas de Sequencia Detectadas: " << rep.gaps_detected << "\n"
                  << "Carimbos do host nos blocos recuperados: " << rep.start_timestamp_ns << " ns ate "
                  << rep.end_timestamp_ns << " ns\n";
        if (rep.gaps_detected != 0) {
            std::cout << "Duracao das lacunas: desconhecida\n";
        }
        std::cout << "Resultado: " << rep.message << "\n\n";

        return rep.success ? 0 : 1;
    }

    print_help(program.c_str());
    return 1;
}
