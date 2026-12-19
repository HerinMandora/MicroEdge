#pragma once
#include "microedge/research.hpp"
#include <filesystem>
#include <fstream>
namespace edge {
Event read_event(std::string_view line);
void write_event(std::ostream &, const Event &);
void csv_text(std::ostream &, std::string_view);
void feature_values(std::ostream &, const Indicators &);
struct Archive {
    std::filesystem::path dir;
    std::ofstream raw, indicators, predictions, evaluations;
    explicit Archive(const std::filesystem::path &, bool record);
    void observe(const std::string &, const Event &, std::string_view exchange, const Indicators &);
    void prediction(const std::string &, const Prediction &, Ns, std::optional<Direction>,
                    std::string_view, const Indicators *observed);
    void flush();
};
void write_scores(std::ostream &, const std::string &, const Research &, bool header);
} // namespace edge
