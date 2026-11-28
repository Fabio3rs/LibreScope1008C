// json11 must read and write numbers in the JSON format under any C locale:
// Qt applies the user's locale with setlocale(LC_ALL, "") on Unix, and a
// decimal-comma LC_NUMERIC made snprintf/strtod write "1,5" and read "1.5" as 1.
#include "vendor/json11/json11.hpp"

#include <clocale>
#include <cstdio>
#include <iostream>
#include <string>

namespace {

bool use_decimal_comma_locale() {
    for (const char* name : {"pt_BR.UTF-8", "pt_BR.utf8", "de_DE.UTF-8", "de_DE.utf8", "fr_FR.UTF-8",
                             "German_Germany.1252", "Portuguese_Brazil.1252", "de-DE", "pt-BR"}) {
        if (!std::setlocale(LC_ALL, name)) continue;
        char buf[16];
        std::snprintf(buf, sizeof buf, "%.1f", 1.5);
        if (std::string(buf) == "1,5") return true;
    }
    return false;
}

int fail(const std::string& detail) {
    std::cerr << detail << '\n';
    return 1;
}

} // namespace

int main() {
    if (!use_decimal_comma_locale()) {
        std::cout << "No decimal-comma locale available; skipping.\n";
        return 77;
    }
    const json11::Json values = json11::Json::object{
        {"half", 1.5}, {"small", 0.00201}, {"tiny", -2.5e-300}, {"big", 6.02214076e23}, {"third", 1.0 / 3.0}};
    const auto text = values.dump();
    if (text.find("\"half\": 1.5,") == std::string::npos)
        return fail("unexpected number text: " + text);

    std::string error;
    const auto parsed = json11::Json::parse(text, error);
    if (!error.empty()) return fail("dump is not valid JSON under the locale: " + error + "\n" + text);
    for (const auto& [key, value] : values.object_items())
        if (parsed[key].number_value() != value.number_value())
            return fail("round trip changed " + key + ": " + text);

    // Numbers written elsewhere in the "C" format, as in older session files.
    const auto legacy = json11::Json::parse(R"({"volt_div": 0.10000000000000001, "level": -1.25e-3})", error);
    if (!error.empty() || legacy["volt_div"].number_value() != 0.1 || legacy["level"].number_value() != -1.25e-3)
        return fail("C-format numbers misread under the locale");

    // Out of range for a double: rejected instead of silently becoming inf or 0.
    json11::Json::parse(R"({"x": 1e400})", error);
    if (error.empty()) return fail("out-of-range number accepted");
    return 0;
}
