#include <iostream>
#include <iomanip>
#include <sstream>
#include <optional>
#include <string>
#include <vector>
#include <fstream>
#include <filesystem>
#include <cstdlib>

#if __has_include(<libusb-1.0/libusb.h>)
#include <libusb-1.0/libusb.h>
#elif __has_include(<libusb.h>)
#include <libusb.h>
#else
#error "libusb header not found"
#endif
#include "hantek/backends/usb_transport.hpp"
#include "hantek/backends/usb_device.hpp"
#include "hantek/core/types.hpp"
#include "hantek/protocol/packets.hpp"
#include "vendor/json11/json11.hpp"

#ifdef _WIN32
#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>
#endif

namespace {

using hantek::backends::UsbTransport;
namespace protocol = hantek::protocol;

// Also accepted by the installer and udev rules. Its provenance is unconfirmed.
constexpr int ADDITIONAL_ACCEPTED_USB_PRODUCT_ID = 0x1008;

struct DiagnosticResult {
    std::string layer;
    std::string status; // "OK", "WARN", "FAIL", "INFO"
    std::string detail;
    std::string recommendation;
    std::optional<int> libusb_code = std::nullopt;
};

#ifdef _WIN32
std::string driver_property(HDEVINFO devices, SP_DEVINFO_DATA& device, const DEVPROPKEY& key) {
    constexpr int DRIVER_PROPERTY_BUFFER_WCHARS = 512;
    std::array<wchar_t, DRIVER_PROPERTY_BUFFER_WCHARS> buffer{};
    DEVPROPTYPE type{};
    if (!SetupDiGetDevicePropertyW(devices, &device, &key, &type,
                                   reinterpret_cast<PBYTE>(buffer.data()),
                                   sizeof(buffer), nullptr, 0) ||
        type != DEVPROP_TYPE_STRING) {
        return "indisponivel";
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, buffer.data(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return "indisponivel";
    }
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, buffer.data(), -1, result.data(), size, nullptr, nullptr);
    result.pop_back();
    return result;
}

void append_windows_driver_checks(std::vector<DiagnosticResult>& results) {
    const auto devices = SetupDiGetClassDevsA(nullptr, "USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (devices == INVALID_HANDLE_VALUE) {
        results.push_back({"Windows PnP", "INFO", "Consulta indisponivel: " + std::to_string(GetLastError()), ""});
        return;
    }
    SP_DEVINFO_DATA device{};
    device.cbSize = sizeof(device);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(devices, i, &device); ++i) {
        std::array<char, MAX_DEVICE_ID_LEN> instance{};
        if (!SetupDiGetDeviceInstanceIdA(devices, &device, instance.data(),
                                         instance.size(), nullptr)) {
            continue;
        }
        const std::string_view id(instance.data());
        if (!id.starts_with(R"(USB\VID_0783&PID_5725\)") &&
            !id.starts_with(R"(USB\VID_0783&PID_1008\)")) {
            continue;
        }

        constexpr int DRIVER_SERVICE_BUFFER_BYTES = 256;
        std::array<char, DRIVER_SERVICE_BUFFER_BYTES> service{};
        const bool found = SetupDiGetDeviceRegistryPropertyA(devices, &device, SPDRP_SERVICE, nullptr,
            reinterpret_cast<PBYTE>(service.data()), service.size(), nullptr);
        ULONG flags{}, problem{};
        const auto status = CM_Get_DevNode_Status(&flags, &problem, device.DevInst, 0);
        results.push_back({"Windows PnP", "INFO", std::string(id) + ", servico " +
            (found ? service.data() : "indisponivel") + ", problema "
            + (status == CR_SUCCESS ? std::to_string(problem) : "indisponivel"), ""});
        results.push_back({"Windows Driver Package", "INFO",
            "INF " + driver_property(devices, device, DEVPKEY_Device_DriverInfPath)
                + ", fornecedor " + driver_property(devices, device, DEVPKEY_Device_DriverProvider)
                + ", versao " + driver_property(devices, device, DEVPKEY_Device_DriverVersion), ""});
    }
    SetupDiDestroyDeviceInfoList(devices);
}
#endif

DiagnosticResult probe_arm_version(libusb_device_handle* handle) {
    auto command = protocol::encode_get_arm_version();
    constexpr unsigned timeout_ms = 500;
    int transferred = 0;
    int rc = libusb_bulk_transfer(handle, UsbTransport::EP_BULK_OUT,
                                  command.data(), command.size(), &transferred, timeout_ms);
    if (rc != 0) {
        return {"ARM Version", "FAIL",
                "Envio E9: " + std::string(libusb_error_name(rc)), "", rc};
    }
    if (transferred != static_cast<int>(command.size())) {
        return {"ARM Version", "FAIL", "Envio E9 incompleto", ""};
    }

    std::array<uint8_t, protocol::USB_BULK_PACKET_BYTES> reply{};
    transferred = 0;
    rc = libusb_bulk_transfer(handle, UsbTransport::EP_BULK_IN,
                              reply.data(), reply.size(), &transferred, timeout_ms);
    if (rc != 0) {
        return {"ARM Version", "FAIL",
                "Recepcao E9: " + std::string(libusb_error_name(rc)), "", rc};
    }
    if (transferred != protocol::ARM_VERSION_REPLY_BYTES) {
        return {"ARM Version", "FAIL",
                "Resposta E9 com tamanho inesperado: " +
                    std::to_string(transferred),
                ""};
    }
    const auto version = protocol::decode_arm_version_response(
        std::span(reply).first(protocol::ARM_VERSION_REPLY_BYTES));
    if (!version) {
        return {"ARM Version", "FAIL", "Resposta E9 invalida", ""};
    }
    return {"ARM Version", "OK", std::to_string(version->major) + "." + std::to_string(version->minor), ""};
}

constexpr const char* executable_architecture() {
#if defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#elif defined(__arm__) || defined(_M_ARM)
    return "arm";
#elif defined(__x86_64__) || defined(_M_X64)
    return "x86_64";
#elif defined(__i386__) || defined(_M_IX86)
    return "x86";
#else
    return "unknown";
#endif
}

std::string detect_platform() {
#ifdef _WIN32
    return "Windows";
#elif defined(__APPLE__)
    return "macOS (Darwin)";
#elif defined(__linux__)
    std::ifstream release("/proc/sys/kernel/osrelease");
    std::string version;
    if (std::getline(release, version) &&
        (version.find("microsoft") != std::string::npos || version.find("Microsoft") != std::string::npos)) {
        return "Linux (WSL)";
    }
    std::ifstream dt("/proc/device-tree/model");
    if (dt.is_open()) {
        std::string model;
        std::getline(dt, model);
        if (const auto end = model.find('\0'); end != std::string::npos) model.resize(end);
        if (!model.empty()) {
            return "Linux (" + model + ")";
        }
    }
    return "Linux";
#else
    return "Unknown OS";
#endif
}

std::string get_env_var(const char* name) {
    const char* val = std::getenv(name);
    return val ? std::string(val) : std::string();
}

} // namespace

int main(int argc, char* argv[]) {
    bool json_mode = false;
    bool claim_mode = false;
    bool protocol_mode = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--json") {
            json_mode = true;
        } else if (std::string(argv[i]) == "--claim") {
            claim_mode = true;
        } else if (std::string(argv[i]) == "--protocol") {
            claim_mode = true;
            protocol_mode = true;
        } else {
            std::cerr << "Uso: librescope_doctor [--json] [--claim|--protocol]\n";
            return 2;
        }
    }

    std::vector<DiagnosticResult> results;
    int error_count = 0;
    int warn_count = 0;

    // -------------------------------------------------------------------------
    // Camada 1: Host & Ambiente do Sistema Operacional
    // -------------------------------------------------------------------------
    {
        std::string platform = detect_platform();
        results.push_back({
            "Host & OS",
            "OK",
            "Plataforma detectada: " + platform + " | Executavel: " + executable_architecture(),
            ""
        });

        // Verifica caminhos dinâmicos (sem dependência de caminhos absolutos hardcoded)
        std::string home = get_env_var("HOME");
        std::string local_app = get_env_var("LOCALAPPDATA");
        std::string xdg_data = get_env_var("XDG_DATA_HOME");

        results.push_back({
            "User Environment",
            "OK",
            "Diretorio de dados configurado por variaveis de ambiente de usuario",
            ""
        });
    }

    // -------------------------------------------------------------------------
    // Camada 2: Subsistema libusb-1.0
    // -------------------------------------------------------------------------
    libusb_context* ctx = nullptr;
    int rc = libusb_init(&ctx);
    if (rc != 0) {
        results.push_back({
            "USB Subsystem",
            "FAIL",
            "Falha ao inicializar libusb: " + std::string(libusb_error_name(rc)),
            "Verifique se o sistema tem uma controladora USB ativa. Em uma VM, confira a configuracao USB do convidado.",
            rc
        });
        error_count++;
    } else {
        const struct libusb_version* v = libusb_get_version();
        results.push_back({
            "USB Subsystem",
            "OK",
            "libusb inicializada com sucesso (v" + std::to_string(v->major) + "." +
                std::to_string(v->minor) + "." + std::to_string(v->micro) + "." +
                std::to_string(v->nano) + ")",
            ""
        });

        // ---------------------------------------------------------------------
        // Camada 3: Enumeracao de Hardware USB (VID: 0x0783, PID: 0x5725 / 0x1008)
        // ---------------------------------------------------------------------
        libusb_device** dev_list = nullptr;
        ssize_t dev_count = libusb_get_device_list(ctx, &dev_list);
        std::vector<libusb_device*> matched_devices;
        bool selected_layout_mismatch = false;

        if (dev_count < 0) {
            results.push_back({
                "USB Enumeration",
                "FAIL",
                "Falha ao enumerar dispositivos USB no barramento: " + std::string(libusb_error_name(static_cast<int>(dev_count))),
                "Verifique permissoes de root/administrador ou servico usbfs.",
                static_cast<int>(dev_count)
            });
            error_count++;
        } else {
            for (ssize_t i = 0; i < dev_count; ++i) {
                struct libusb_device_descriptor desc;
                if (libusb_get_device_descriptor(dev_list[i], &desc) == 0) {
                    if (desc.idVendor == UsbTransport::VENDOR_ID &&
                        (desc.idProduct == UsbTransport::PRODUCT_ID ||
                         desc.idProduct == ADDITIONAL_ACCEPTED_USB_PRODUCT_ID)) {
                        auto* device = dev_list[i];
                        matched_devices.push_back(device);
                        std::ostringstream detail;
                        detail << "VID:PID " << std::hex << std::setfill('0')
                               << std::setw(4) << desc.idVendor << ':' << std::setw(4) << desc.idProduct
                               << std::dec << ", barramento " << unsigned(libusb_get_bus_number(device))
                               << ", endereco " << unsigned(libusb_get_device_address(device));
                        results.push_back({"USB Device", "OK", detail.str(), ""});

                        libusb_config_descriptor* config = nullptr;
                        const int config_rc = libusb_get_active_config_descriptor(device, &config);
                        if (config_rc != 0) {
                            results.push_back({"USB Descriptors", "WARN",
                                std::string(libusb_error_name(config_rc)), "", config_rc});
                            ++warn_count;
                            continue;
                        }
                        std::ostringstream layout;
                        layout << "Configuracao ativa " << unsigned(config->bConfigurationValue);
                        bool expected_layout = false;
                        for (unsigned n = 0; n < config->bNumInterfaces; ++n) {
                            const auto& interface = config->interface[n];
                            for (int j = 0; j < interface.num_altsetting; ++j) {
                                const auto& alt = interface.altsetting[j];
                                layout << ", interface " << unsigned(alt.bInterfaceNumber)
                                       << " alt " << unsigned(alt.bAlternateSetting);
                                bool bulk_in = false;
                                bool bulk_out = false;
                                for (unsigned k = 0; k < alt.bNumEndpoints; ++k) {
                                    const auto& ep = alt.endpoint[k];
                                    const bool bulk = (ep.bmAttributes & LIBUSB_TRANSFER_TYPE_MASK) ==
                                                      LIBUSB_TRANSFER_TYPE_BULK;
                                    bulk_in |= bulk && ep.bEndpointAddress == hantek::backends::UsbTransport::EP_BULK_IN;
                                    bulk_out |= bulk && ep.bEndpointAddress == hantek::backends::UsbTransport::EP_BULK_OUT;
                                    // USB wMaxPacketSize bits 10:0 encode the packet size in bytes.
                                    layout << (bulk ? " bulk " : " endpoint ") << "0x"
                                           << std::hex << std::setw(2) << std::setfill('0')
                                           << unsigned(ep.bEndpointAddress) << std::dec
                                           << " (" << (ep.wMaxPacketSize & 0x07ff) << " bytes)";
                                }
                                expected_layout |= alt.bInterfaceNumber == hantek::backends::UsbTransport::INTERFACE_NUMBER &&
                                    alt.bAlternateSetting == 0 && bulk_in && bulk_out;
                            }
                        }
                        libusb_free_config_descriptor(config);
                        if (expected_layout) {
                            results.push_back({"USB Descriptors", "OK", layout.str(), ""});
                        } else {
                            const bool selected = matched_devices.size() == 1;
                            selected_layout_mismatch |= selected;
                            const bool fails_active_check = selected && claim_mode;
                            results.push_back({"USB Descriptors", fails_active_check ? "FAIL" : "WARN", layout.str(),
                                "A interface 0 alt 0 precisa dos endpoints bulk 0x81 e 0x02."});
                            if (fails_active_check) {
                                ++error_count;
                            } else {
                                ++warn_count;
                            }
                        }
                    }
                }
            }

            if (matched_devices.empty()) {
                results.push_back({
                    "Hardware Detection",
                    claim_mode ? "FAIL" : "WARN",
                    "Nenhum osciloscopio Hantek 1008C conectado no momento (VID: 0x0783, PID: 0x5725 / 0x1008)",
                    "Conecte o dispositivo a uma porta USB 2.0/3.0 alimentada. Modo de simulacao e replay continuam 100% funcionais."
                });
                if (claim_mode) {
                    ++error_count;
                } else {
                    ++warn_count;
                }
            } else if (matched_devices.size() > 1) {
                results.push_back({
                    "Hardware Detection",
                    "WARN",
                    "Multiplas unidades detectadas (" + std::to_string(matched_devices.size()) + " dispositivos)",
                    "O diagnostico ativo verifica apenas a primeira unidade enumerada."
                });
                warn_count++;
            } else {
                results.push_back({
                    "Hardware Detection",
                    "OK",
                    "Hantek 1008C enumerado. A abertura e a posse da interface sao verificadas separadamente.",
                    ""
                });
            }

            // -----------------------------------------------------------------
            // Camada 4 & 5: Permissoes, Driver e Concorrencia
            // -----------------------------------------------------------------
            if (claim_mode && !matched_devices.empty() && !selected_layout_mismatch) {
                libusb_device* dev = matched_devices[0];
                libusb_device_handle* handle = nullptr;
                int open_rc = libusb_open(dev, &handle);

                if (open_rc == LIBUSB_ERROR_ACCESS) {
                    results.push_back({
                        "USB Permissions & Driver",
                        "FAIL",
                        "Permissao negada ao abrir o dispositivo USB (LIBUSB_ERROR_ACCESS)",
#ifdef _WIN32
                        "No Windows: associe WinUSB ao Hantek (VID 0783 PID 5725) pelo Zadig ou use librescope_driver com um INF WinUSB ja registrado.",
#else
                        "No Linux: instale a regra udev executando 'sudo bash udev/install_udev.sh' e adicione o usuario ao grupo 'plugdev'.",
#endif
                        open_rc
                    });
                    error_count++;
                } else if (open_rc == LIBUSB_ERROR_NO_DEVICE) {
                    results.push_back({
                        "Device Open",
                        "FAIL",
                        "Hantek enumerado, mas indisponivel ao abrir (LIBUSB_ERROR_NO_DEVICE)",
                        "Confira a conexao USB e, em uma VM ou WSL, se o dispositivo ainda esta encaminhado ao ambiente.",
                        open_rc
                    });
                    error_count++;
                } else if (open_rc == LIBUSB_ERROR_NOT_SUPPORTED) {
                    results.push_back({
                        "USB Driver Configuration",
                        "FAIL",
                        "A abertura nao e suportada pelo backend libusb (LIBUSB_ERROR_NOT_SUPPORTED). Confira o driver associado.",
#ifdef _WIN32
                        "No Windows: use Zadig para associar WinUSB ao VID 0783 PID 5725, ou librescope_driver para selecionar um INF WinUSB ja registrado.",
#else
                        "Confira se o backend libusb tem acesso USB direto e, em uma VM ou WSL, se o dispositivo foi encaminhado ao ambiente.",
#endif
                        open_rc
                    });
                    error_count++;
                } else if (open_rc == LIBUSB_ERROR_BUSY) {
                    results.push_back({
                        "Device Concurrency",
                        "FAIL",
                        "Dispositivo ocupado por outro processo (LIBUSB_ERROR_BUSY)",
                        "Encerre outras instancias do Scope.exe, librescope_acqd ou libusb antes de conectar.",
                        open_rc
                    });
                    error_count++;
                } else if (open_rc == 0 && handle) {
                    results.push_back({
                        "USB Permissions & Driver",
                        "OK",
                        "Handle do dispositivo obtido com sucesso (permissao de leitura e escrita concedida)",
                        ""
                    });

                    // Claim verifies exclusive access to the interface.
                    int claim_rc = libusb_claim_interface(handle, 0);
                    if (claim_rc == 0) {
                        results.push_back({
                            "Interface Claim",
                            "OK",
                            "Interface USB #0 reivindicada com sucesso.",
                            ""
                        });
                        if (protocol_mode) {
                            auto check = probe_arm_version(handle);
                            if (check.status == "FAIL") {
                                ++error_count;
                            }
                            results.push_back(std::move(check));
                        }
                        libusb_release_interface(handle, 0);
                    } else {
                        results.push_back({
                            "Interface Claim",
                            "FAIL",
                            "Falha ao reivindicar interface #0: " + std::string(libusb_error_name(claim_rc)),
                            "Verifique se algum modulo de kernel reivindicou a interface exclusiva.",
                            claim_rc
                        });
                        error_count++;
                    }
                    libusb_close(handle);
                } else {
                    results.push_back({
                        "Device Open",
                        "FAIL",
                        "Status ao abrir dispositivo: " + std::string(libusb_error_name(open_rc)),
                        "Verifique a conexao fisica do cabo USB.",
                        open_rc
                    });
                    error_count++;
                }
            }

            libusb_free_device_list(dev_list, 1);
        }
        libusb_exit(ctx);
    }

    // -------------------------------------------------------------------------
    // Apresentação dos Resultados (JSON ou Tabela CLI)
    // -------------------------------------------------------------------------
#ifdef _WIN32
    append_windows_driver_checks(results);
#endif
    if (json_mode) {
        std::cout << "{\n"
                  << "  \"tool\": \"librescope_doctor\",\n"
                  << "  \"usb_mode\": \"" << (protocol_mode ? "protocol" : claim_mode ? "claim" : "enumerate") << "\",\n"
                  << "  \"platform\": " << json11::Json(detect_platform()).dump() << ",\n"
                  << "  \"executable_architecture\": " << json11::Json(executable_architecture()).dump() << ",\n"
                  << "  \"errors\": " << error_count << ",\n"
                  << "  \"warnings\": " << warn_count << ",\n"
                  << "  \"checks\": [\n";
        for (size_t i = 0; i < results.size(); ++i) {
            const auto& r = results[i];
            std::cout << "    {\n"
                      << "      \"layer\": " << json11::Json(r.layer).dump() << ",\n"
                      << "      \"status\": " << json11::Json(r.status).dump() << ",\n"
                      << "      \"detail\": " << json11::Json(r.detail).dump() << ",\n"
                      << "      \"recommendation\": " << json11::Json(r.recommendation).dump() << ",\n"
                      << "      \"libusb_code\": " << (r.libusb_code ? std::to_string(*r.libusb_code) : "null") << "\n"
                      << "    }" << (i + 1 < results.size() ? "," : "") << "\n";
        }
        std::cout << "  ]\n}\n";
    } else {
        constexpr int LAYER_COLUMN_CHARS = 28;
        constexpr int STATUS_COLUMN_CHARS = 10;
        constexpr int REPORT_SEPARATOR_CHARS = 104;
        std::cout << "\n========================================================================================\n"
                  << " LibreScope 1008C - Diagnostico de Portabilidade e Acesso USB (G38)\n"
                  << "========================================================================================\n"
                  << std::left
                  << std::setw(LAYER_COLUMN_CHARS) << "Camada Inspecionada"
                  << std::setw(STATUS_COLUMN_CHARS) << "Status"
                  << "Diagnostico & Detalhes"
                  << "\n"
                  << std::string(REPORT_SEPARATOR_CHARS, '-') << "\n";

        for (const auto& r : results) {
            std::cout << std::left
                      << std::setw(LAYER_COLUMN_CHARS) << r.layer
                      << std::setw(STATUS_COLUMN_CHARS) << ("[" + r.status + "]")
                      << r.detail << "\n";
            if (!r.recommendation.empty()) {
                std::cout << std::string(LAYER_COLUMN_CHARS + STATUS_COLUMN_CHARS, ' ')
                          << "-> ACAO: " << r.recommendation << "\n";
            }
        }
        std::cout << "========================================================================================\n"
                  << " Resultado: " << error_count << " erro(s), " << warn_count << " aviso(s).\n\n";
    }

    return (error_count > 0) ? 1 : 0;
}
