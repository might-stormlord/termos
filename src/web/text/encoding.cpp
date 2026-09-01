#include "web/text/encoding.hpp"

#include <string>

namespace sshos::web::text {
namespace {

// ⚠️ `inline constexpr`, JAMAIS une std::map construite au chargement :
// CMakeLists.txt:17 globe src/**/*.cpp en RÉCURSIF dans sshos_core, donc tout
// constructeur global non trivial écrit sous src/web/ s'exécute DANS LE
// DÉMON, à chaque démarrage du bureau, y compris quand aucun navigateur n'est
// ouvert. Vérifiable : nm libsshos_core.a | grep _GLOBAL__sub_I_ | grep web
inline constexpr char32_t kHigh[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

struct Label {
  std::string_view name;
  Encoding enc;
};

// LES ÉTIQUETTES DE LA NORME ENCODING POUR LES DEUX SEULS ENCODAGES DE CE
// MOTEUR. Triées : la recherche est linéaire sur 23 entrées, ce qui est plus
// rapide qu'une dichotomie et se lit mieux ; c'est la TABLE DES ENTITÉS
// (2 231 entrées, tâche 5) qui exige une dichotomie, pas celle-ci.
inline constexpr Label kLabels[] = {
    {"ansi_x3.4-1968", Encoding::Windows1252}, {"ascii", Encoding::Windows1252},
    {"cp1252", Encoding::Windows1252},         {"cp819", Encoding::Windows1252},
    {"csisolatin1", Encoding::Windows1252},    {"ibm819", Encoding::Windows1252},
    {"iso-8859-1", Encoding::Windows1252},     {"iso-ir-100", Encoding::Windows1252},
    {"iso8859-1", Encoding::Windows1252},      {"iso88591", Encoding::Windows1252},
    {"iso_8859-1", Encoding::Windows1252},     {"iso_8859-1:1987", Encoding::Windows1252},
    {"l1", Encoding::Windows1252},             {"latin1", Encoding::Windows1252},
    {"us-ascii", Encoding::Windows1252},       {"windows-1252", Encoding::Windows1252},
    {"x-cp1252", Encoding::Windows1252},
    {"unicode-1-1-utf-8", Encoding::Utf8},     {"unicode11utf8", Encoding::Utf8},
    {"unicode20utf8", Encoding::Utf8},         {"utf-8", Encoding::Utf8},
    {"utf8", Encoding::Utf8},                  {"x-unicode20utf8", Encoding::Utf8},
};

[[nodiscard]] bool ascii_ws(char c) {
  return c == 0x09 || c == 0x0A || c == 0x0C || c == 0x0D || c == 0x20;
}

}  // namespace

char32_t windows1252_high(uint8_t byte) {
  if (byte < 0x80 || byte > 0x9F) return static_cast<char32_t>(byte);
  return kHigh[byte - 0x80];
}

std::optional<Encoding> encoding_from_label(std::string_view label) {
  while (!label.empty() && ascii_ws(label.front())) label.remove_prefix(1);
  while (!label.empty() && ascii_ws(label.back())) label.remove_suffix(1);
  if (label.empty()) return std::nullopt;
  std::string bas;
  bas.reserve(label.size());
  for (const char c : label) {
    bas += (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
  }
  for (const Label& l : kLabels) {
    if (l.name == bas) return l.enc;
  }
  return std::nullopt;
}

std::string_view label_of(Encoding e) {
  return e == Encoding::Utf8 ? "UTF-8" : "windows-1252";
}

}  // namespace sshos::web::text
