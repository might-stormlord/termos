#include "web/text/sniff.hpp"

#include <algorithm>
#include <string>

namespace sshos::web::text {
namespace {

[[nodiscard]] bool ws_or_slash(char c) {
  return c == 0x09 || c == 0x0A || c == 0x0C || c == 0x0D || c == 0x20 || c == '/';
}

[[nodiscard]] char bas(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; }

[[nodiscard]] bool ci_equals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (bas(a[i]) != bas(b[i])) return false;
  }
  return true;
}

[[nodiscard]] bool ci_prefix(std::string_view s, std::string_view p) {
  return s.size() >= p.size() && ci_equals(s.substr(0, p.size()), p);
}

// LE PARAMÈTRE `charset=` D'UNE VALEUR DE content-type. Guillemets simples ou
// doubles acceptés ; sans guillemets, la valeur s'arrête au premier `;` ou
// blanc. C'est ce que la norme appelle « extracting an encoding from a meta
// element », réduit à ce que le J2 peut atteindre.
[[nodiscard]] std::string_view charset_param(std::string_view v) {
  for (size_t i = 0; i + 7 <= v.size(); ++i) {
    if (!ci_prefix(v.substr(i), "charset")) continue;
    size_t j = i + 7;
    while (j < v.size() && (v[j] == ' ' || v[j] == '\t')) ++j;
    if (j >= v.size() || v[j] != '=') continue;
    ++j;
    while (j < v.size() && (v[j] == ' ' || v[j] == '\t')) ++j;
    if (j < v.size() && (v[j] == '"' || v[j] == '\'')) {
      const char q = v[j++];
      const size_t fin = v.find(q, j);
      return fin == std::string_view::npos ? std::string_view() : v.substr(j, fin - j);
    }
    size_t fin = j;
    while (fin < v.size() && v[fin] != ';' && v[fin] != ' ' && v[fin] != '\t') ++fin;
    return v.substr(j, fin - j);
  }
  return {};
}

// Lit un attribut à partir de `i` (qui pointe dans le contenu de la balise) et
// avance `i`. Rend faux quand il n'y a plus d'attribut avant le `>`.
[[nodiscard]] bool read_attribute(std::string_view s, size_t& i,
                                  std::string& name, std::string& value) {
  while (i < s.size() && ws_or_slash(s[i])) ++i;
  if (i >= s.size() || s[i] == '>') return false;
  name.clear();
  value.clear();
  while (i < s.size() && !ws_or_slash(s[i]) && s[i] != '=' && s[i] != '>') name += bas(s[i++]);
  while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
  if (i >= s.size() || s[i] != '=') return !name.empty();
  ++i;
  while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
  if (i < s.size() && (s[i] == '"' || s[i] == '\'')) {
    const char q = s[i++];
    while (i < s.size() && s[i] != q) value += s[i++];
    if (i < s.size()) ++i;
    return true;
  }
  while (i < s.size() && !ws_or_slash(s[i]) && s[i] != '>') value += s[i++];
  return true;
}

}  // namespace

std::optional<Encoding> bom(std::string_view head) {
  if (head.size() >= 3 && static_cast<unsigned char>(head[0]) == 0xEF &&
      static_cast<unsigned char>(head[1]) == 0xBB &&
      static_cast<unsigned char>(head[2]) == 0xBF) {
    return Encoding::Utf8;
  }
  return std::nullopt;
}

std::optional<Encoding> encoding_of_meta(
    const std::function<std::string_view(std::string_view)>& attr) {
  if (const std::string_view cs = attr("charset"); !cs.empty()) {
    return encoding_from_label(cs);
  }
  if (const std::string_view he = attr("http-equiv"); ci_equals(he, "content-type")) {
    if (const std::string_view v = charset_param(attr("content")); !v.empty()) {
      return encoding_from_label(v);
    }
  }
  return std::nullopt;
}

Encoding decide(std::string_view head, std::string_view transport_label) {
  if (const auto b = bom(head)) return *b;                            // 1
  if (const auto t = encoding_from_label(transport_label)) return *t;  // 2
  const std::string_view zone = head.substr(0, std::min(head.size(), kSniffBytes));
  for (size_t i = 0; i + 5 < zone.size(); ++i) {
    // ⚠️ LES COMMENTAIRES SONT CONSOMMÉS D'ABORD, ET C'EST L'ÉTAPE 1 DU
    // « prescan a byte stream to determine its encoding » du WHATWG. Sans ce
    // saut, un `<meta charset>` mis EN COMMENTAIRE est lu comme s'il était
    // vivant : mesuré, `decide("<!-- <meta charset=windows-1252> -->", "")`
    // rendait windows-1252. Le motif est réel -- une page qui laisse son
    // ancien <meta> commenté au-dessus du vrai :
    //     <!-- <meta charset="iso-8859-1"> -->
    //     <meta charset="utf-8">
    // est alors décodée en windows-1252, et CHAQUE accent d'une page
    // française devient du mojibake. Chemin de production : html_page.cpp.
    if (zone.compare(i, 4, "<!--") == 0) {
      const size_t fin = zone.find("-->", i + 4);
      if (fin == std::string_view::npos) break;   // commentaire non clos : rien après
      i = fin + 2;                                // +1 par la boucle -> après le '>'
      continue;
    }
    if (zone[i] != '<' || !ci_prefix(zone.substr(i + 1), "meta") || !ws_or_slash(zone[i + 5])) {
      continue;
    }
    size_t j = i + 5;
    std::string name, value, charset, http_equiv, content;
    while (read_attribute(zone, j, name, value)) {
      if (name == "charset") charset = value;
      else if (name == "http-equiv") http_equiv = value;
      else if (name == "content") content = value;
    }
    const auto e = encoding_of_meta([&](std::string_view n) -> std::string_view {
      if (n == "charset") return charset;
      if (n == "http-equiv") return http_equiv;
      if (n == "content") return content;
      return {};
    });
    if (e) return *e;                                                  // 3
  }
  return Encoding::Utf8;                                               // 4
}

}  // namespace sshos::web::text
