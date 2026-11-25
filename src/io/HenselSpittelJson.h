#pragma once
#include <nlohmann/json.hpp>
#include <cmath>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>
namespace hsjson {
using json=nlohmann::json;
inline bool readPair(const json& obj, const char* key, double lo, double hi,
                     bool positive, std::pair<double, double>& out,
                     std::string& error) {
  out = {lo, hi};
  if (!obj.contains(key)) return true;
  const auto& range = obj[key];
  if (!range.is_array() || range.size() != 2 || !range[0].is_number() || !range[1].is_number()) {
    error = std::string("invalid HenselSpittel1 range: ") + key;
    return false;
  }
  double lower = range[0].get<double>();
  const double upper = range[1].get<double>();
  if (!std::isfinite(lower) || !std::isfinite(upper) || upper < lower) {
    error = std::string("invalid HenselSpittel1 range: ") + key;
    return false;
  }
  if (positive) {
    lower = std::max(lower, 1.0e-8);
    if (lower > upper) {
      error = std::string("invalid HenselSpittel1 range: ") + key;
      return false;
    }
  }
  out = {lower, upper};
  return true;
}
}
