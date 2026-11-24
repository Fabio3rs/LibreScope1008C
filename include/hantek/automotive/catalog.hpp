#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <cstdint>
#include "hantek/core/types.hpp"
#include "hantek/calibration/probe_profile.hpp"
#include "hantek/automotive/preset_database.hpp"

namespace hantek::automotive {

struct DiagnosticProcedure {
    std::string id;
    DiagnosticCategory category{DiagnosticCategory::Ignition};
    std::string subcategory;
    std::string name_pt;
    std::string name_en;
    std::string objective;
    uint8_t channels_required{1};
    std::string recommended_probe;
    std::string test_conditions;
    std::string physical_quantities;
    std::string reference_amr_file;
    std::string help_guide_text;
    bool has_automated_analysis{false};
    std::string associated_preset_id; // Se não vazio, permite aplicar a configuração do hardware

    [[nodiscard]] bool has_reference() const noexcept {
        return !reference_amr_file.empty();
    }
};

struct CatalogSummary {
    size_t total_procedures{0};
    size_t ignition_count{0};
    size_t actuators_count{0};
    size_t sensors_count{0};
    size_t bus_count{0};
    size_t charging_starting_count{0};
    size_t with_preset_count{0};
    size_t with_automated_analysis_count{0};
    size_t with_reference_count{0};
};

class AutomotiveCatalog {
public:
    static const std::vector<DiagnosticProcedure>& get_all_procedures();
    static std::vector<DiagnosticProcedure> get_by_category(DiagnosticCategory cat);
    static std::vector<DiagnosticProcedure> search(std::string_view query);
    static std::optional<DiagnosticProcedure> find_by_id(std::string_view id);
    static CatalogSummary get_summary();
};

} // namespace hantek::automotive
