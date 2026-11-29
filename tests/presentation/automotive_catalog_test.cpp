#include <gtest/gtest.h>
#include <cassert>
#include <iostream>
#include <vector>
#include <QCoreApplication>
#include "hantek/automotive/catalog.hpp"
#include "hantek/presentation/oscilloscope_controller.hpp"

using namespace hantek;
using namespace hantek::automotive;


namespace {
void test_catalog_completeness_and_summary() {
    std::cout << "[TEST] test_catalog_completeness_and_summary..." << std::endl;

    auto summary = AutomotiveCatalog::get_summary();
    (void)summary;
    assert(summary.total_procedures == 47);
    assert(summary.ignition_count == 10);
    assert(summary.actuators_count == 12);
    assert(summary.sensors_count == 15);
    assert(summary.bus_count == 4);
    assert(summary.charging_starting_count == 6);
    assert(summary.with_preset_count >= 15);
    assert(summary.with_automated_analysis_count >= 5);

    const auto& all = AutomotiveCatalog::get_all_procedures();
    assert(all.size() == summary.total_procedures);

    for (const auto& proc : all) {
        (void)proc;
        assert(!proc.id.empty());
        assert(!proc.name_pt.empty());
        assert(!proc.name_en.empty());
        assert(!proc.objective.empty());
        assert(!proc.recommended_probe.empty());
        assert(!proc.test_conditions.empty());
        assert(!proc.physical_quantities.empty());
        assert(!proc.help_guide_text.empty());
        assert(proc.channels_required >= 1 && proc.channels_required <= 8);
    }

    std::cout << "  -> PASSED: 47 procedures mapped with full technical guide" << std::endl;
}

void test_category_filtering() {
    std::cout << "[TEST] test_category_filtering..." << std::endl;

    auto ign = AutomotiveCatalog::get_by_category(DiagnosticCategory::Ignition);
    assert(ign.size() == 10);
    for (const auto& p : ign) { (void)p; assert(p.category == DiagnosticCategory::Ignition); }

    auto act = AutomotiveCatalog::get_by_category(DiagnosticCategory::Actuators);
    assert(act.size() == 12);
    for (const auto& p : act) { (void)p; assert(p.category == DiagnosticCategory::Actuators); }

    auto sen = AutomotiveCatalog::get_by_category(DiagnosticCategory::Sensors);
    assert(sen.size() == 15);
    for (const auto& p : sen) { (void)p; assert(p.category == DiagnosticCategory::Sensors); }

    auto bus = AutomotiveCatalog::get_by_category(DiagnosticCategory::CommunicationBus);
    assert(bus.size() == 4);
    for (const auto& p : bus) { (void)p; assert(p.category == DiagnosticCategory::CommunicationBus); }

    auto cs = AutomotiveCatalog::get_by_category(DiagnosticCategory::ChargingStarting);
    assert(cs.size() == 6);
    for (const auto& p : cs) { (void)p; assert(p.category == DiagnosticCategory::ChargingStarting); }

    std::cout << "  -> PASSED" << std::endl;
}

void test_catalog_search() {
    std::cout << "[TEST] test_catalog_search..." << std::endl;

    // Busca vazia retorna todos
    assert(AutomotiveCatalog::search("").size() == 47);

    // Busca por termo pt
    auto ign_results = AutomotiveCatalog::search("ignição");
    assert(ign_results.size() >= 8);

    // Busca por termo en
    auto can_results = AutomotiveCatalog::search("CAN Bus");
    assert(can_results.size() >= 3);

    // Busca por sensor específico
    auto lambda_results = AutomotiveCatalog::search("lambda");
    assert(lambda_results.size() >= 3);

    // Busca por partida
    auto crank_results = AutomotiveCatalog::search("cranking");
    assert(!crank_results.empty());

    // Termo inexistente
    auto none = AutomotiveCatalog::search("termo_inexistente_xyz_12345");
    assert(none.empty());

    std::cout << "  -> PASSED" << std::endl;
}

void test_procedure_details_lookup() {
    std::cout << "[TEST] test_procedure_details_lookup..." << std::endl;

    auto proc = AutomotiveCatalog::find_by_id("PROC_IGN_SEC_PL");
    assert(proc.has_value());
    assert(proc->id == "PROC_IGN_SEC_PL");
    assert(proc->name_en == "Secondary Ignition Distributor Type (Plug Lead)");
    assert(proc->has_automated_analysis);
    assert(proc->associated_preset_id == "IGN_SECONDARY_PL");

    auto bad = AutomotiveCatalog::find_by_id("PROC_NON_EXISTENT");
    assert(!bad.has_value());

    std::cout << "  -> PASSED" << std::endl;
}

void test_controller_catalog_integration() {
    std::cout << "[TEST] test_controller_catalog_integration..." << std::endl;

    int argc = 1;
    char* argv[] = { (char*)"test_catalog_app" };
    (void)0;

    presentation::OscilloscopeController controller;

    // Sumário no controller
    auto summary = controller.automotive().getCatalogSummary();
    assert(summary["total_procedures"].toULongLong() == 47);
    assert(summary["ignition_count"].toULongLong() == 10);

    // Listagem filtrada por busca
    auto can_list = controller.automotive().getDiagnosticCatalog("", "CAN");
    assert(!can_list.empty());

    // Detalhes da procedura
    auto details = controller.automotive().getProcedureDetails("PROC_IGN_PRI_VI");
    assert(details.contains("name_pt"));
    assert(details.contains("help_guide_text"));
    assert(details["associated_preset_id"].toString() == "IGN_PRI_VOLT_CURR");

    // Aplicação da procedura vinculada a preset
    assert(controller.applyProcedure("PROC_IGN_PRI_VI"));
    assert(controller.current_preset_name().contains("Primária"));
    assert(controller.isChannelActive(0));
    assert(controller.isChannelActive(1));
    assert(!controller.isChannelActive(2));
    assert(controller.getChannelProbe(0).contains("20:1"));
    assert(controller.getChannelProbe(1).contains("CC-65"));

    // Aplicação de procedura guia (sem preset de 8 canais)
    assert(controller.applyProcedure("PROC_SEN_LAMBDA_CAT"));
    assert(controller.current_preset_name() == "Sondas Lambda Pré & Pós-Catalisador");
    assert(controller.diagnostic_text().contains("catalisador"));

    std::cout << "  -> PASSED" << std::endl;
}

} // namespace

TEST(AutomotiveCatalogTest, CatalogCompletenessAndSummary) {
    test_catalog_completeness_and_summary();
}

TEST(AutomotiveCatalogTest, CategoryFiltering) {
    test_category_filtering();
}

TEST(AutomotiveCatalogTest, CatalogSearch) {
    test_catalog_search();
}

TEST(AutomotiveCatalogTest, ProcedureDetailsLookup) {
    test_procedure_details_lookup();
}

TEST(AutomotiveCatalogTest, ControllerCatalogIntegration) {
    test_controller_catalog_integration();
}
