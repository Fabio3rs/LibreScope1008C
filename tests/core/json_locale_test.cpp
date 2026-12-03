// json11 must read and write numbers in the JSON format under any C locale:
// Qt applies the user's locale with setlocale(LC_ALL, "") on Unix, and a
// decimal-comma LC_NUMERIC made snprintf/strtod write "1,5" and read "1.5" as 1.
#include <gtest/gtest.h>
#include <clocale>
#include <cstdio>
#include <string>

#include "vendor/json11/json11.hpp"

namespace {

class LocaleGuard {
public:
    LocaleGuard() {
        if (const char* current = std::setlocale(LC_ALL, nullptr)) {
            previous_ = current;
        }
    }
    ~LocaleGuard() {
        if (!previous_.empty()) {
            std::setlocale(LC_ALL, previous_.c_str());
        }
    }
private:
    std::string previous_;
};

bool use_decimal_comma_locale() {
    constexpr int LOCALE_PROBE_BUFFER_BYTES = 16;
    constexpr double LOCALE_PROBE_VALUE = 1.5;
    for (const char* name : {"pt_BR.UTF-8", "pt_BR.utf8", "de_DE.UTF-8", "de_DE.utf8", "fr_FR.UTF-8",
                             "German_Germany.1252", "Portuguese_Brazil.1252", "de-DE", "pt-BR"}) {
        if (!std::setlocale(LC_ALL, name)) {
            continue;
        }
        char buf[LOCALE_PROBE_BUFFER_BYTES];
        std::snprintf(buf, sizeof buf, "%.1f", LOCALE_PROBE_VALUE);
        if (std::string(buf) == "1,5") {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(JsonLocaleTest, RoundTripsNumbersUnderDecimalCommaLocale) {
    LocaleGuard restore_locale;
    if (!use_decimal_comma_locale()) {
        GTEST_SKIP() << "No decimal-comma locale available";
    }

    const json11::Json values = json11::Json::object{
        {"half", 1.5}, {"small", 0.00201}, {"tiny", -2.5e-300}, {"big", 6.02214076e23}, {"third", 1.0 / 3.0}};
    const auto text = values.dump();
    EXPECT_NE(text.find("\"half\": 1.5,"), std::string::npos) << text;

    std::string error;
    const auto parsed = json11::Json::parse(text, error);
    ASSERT_TRUE(error.empty()) << error << "\n" << text;
    for (const auto& [key, value] : values.object_items()) {
        EXPECT_EQ(parsed[key].number_value(), value.number_value()) << key << ": " << text;
    }

    const auto legacy = json11::Json::parse(R"({"volt_div": 0.10000000000000001, "level": -1.25e-3})", error);
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(legacy["volt_div"].number_value(), 0.1);
    EXPECT_EQ(legacy["level"].number_value(), -1.25e-3);

    json11::Json::parse(R"({"x": 1e400})", error);
    EXPECT_FALSE(error.empty());
}
