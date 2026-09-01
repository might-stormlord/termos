#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "common/utf8.hpp"
#include "harness.hpp"
#include "render/width.hpp"
#include "web/engine/html_page.hpp"
#include "web/engine/interrupt.hpp"
#include "web/url/url.hpp"
#include "web/wire/wire.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

constexpr uint16_t kCols = 60;
constexpr uint16_t kRows = 20;

// TERMOS_GOLDEN_DIR / TERMOS_VECTORS_DIR d'abord, __FILE__ ensuite -- même
// raisonnement que tests/test_golden.cpp:38-56.
std::string dir_of(const char* var, const char* sous) {
  if (const char* d = std::getenv(var)) {
    std::string p = d;
    if (!p.empty()) { if (p.back() != '/') p.push_back('/'); return p; }
  }
  std::string p = __FILE__;
  p.resize(p.rfind('/') + 1);
  return p + sous;
}

std::string read_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::string dump_text(const Grid& g) {
  std::string out;
  for (uint16_t y = 0; y < kRows; ++y) {
    for (const WireRow& row : g.rows_data) {
      if (row.y != y) continue;
      for (const WireRun& run : row.runs)
        for (uint16_t k = 0; k < run.count; ++k) out += encode_utf8(run.ch);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    out += '\n';
  }
  return out;
}

// LA COUCHE DE STYLE, DANS UN FICHIER SÉPARÉ DU TEXTE (§16.2) : un chiffre en
// base 32 par colonne, valeur de (attrs & 0x1F) -- Bold 1, Dim 2, Italic 4,
// Underline 8, Reverse 16 (render/cell.hpp:46-51). Un seul caractère par
// colonne, donc un diff qui s'aligne sur le fichier de texte, ET une valeur
// EXACTE plutôt qu'un « ? » sur les combinaisons.
// ⚠️ LES COULEURS N'Y SONT PAS, et c'est vérifié SÉPARÉMENT par une assertion
// du cas : au J2 le mode lecture n'en pose aucune. Le jour où il en posera,
// ce fichier gagne une seconde couche -- et ce paragraphe doit être retiré.
char base32(uint16_t v) {
  const uint16_t k = v & 0x1F;
  return k < 10 ? char('0' + k) : char('a' + (k - 10));
}

std::string dump_style(const Grid& g, const char* file, int line) {
  std::string out = "# attrs & 0x1F en base 32 : Bold 1, Dim 2, Italic 4, Underline 8, Reverse 16\n";
  for (uint16_t y = 0; y < kRows; ++y) {
    std::string ligne;
    for (const WireRow& row : g.rows_data) {
      if (row.y != y) continue;
      for (const WireRun& run : row.runs) {
        if (run.fg != Color::def() || run.bg != Color::def()) {
          th::fail(file, line, "le mode lecture a pose une couleur : la couche"
                               " de style du golden ne la porte pas");
        }
        const int w = char_width(run.ch) == 0 ? 1 : char_width(run.ch);
        for (uint16_t k = 0; k < run.count; ++k)
          for (int c = 0; c < w; ++c) ligne += base32(run.attrs);
      }
    }
    while (!ligne.empty() && ligne.back() == '0') ligne.pop_back();
    out += ligne;
    out += '\n';
  }
  return out;
}

// Imprime la différence AVANT de régénérer : une régénération silencieuse
// transforme n'importe quelle régression en nouvelle vérité.
void compare(const std::string& name, const char* suffix, const std::string& got,
             const char* file, int line) {
  const std::string path = dir_of("TERMOS_GOLDEN_DIR", "golden/") + name + suffix;
  const std::string want = read_file(path);
  if (want == got) return;
  std::vector<std::string> a, b;
  std::istringstream ia(want), ib(got);
  std::string l;
  while (std::getline(ia, l)) a.push_back(l);
  while (std::getline(ib, l)) b.push_back(l);
  std::printf("  golden %s :\n", path.c_str());
  const size_t n = a.size() > b.size() ? a.size() : b.size();
  for (size_t i = 0; i < n; ++i) {
    const std::string av = i < a.size() ? a[i] : std::string("<absente>");
    const std::string bv = i < b.size() ? b[i] : std::string("<absente>");
    if (av == bv) continue;
    std::printf("    %zu - |%s|\n", i, av.c_str());
    std::printf("    %zu + |%s|\n", i, bv.c_str());
  }
  if (std::getenv("UPDATE_GOLDEN") != nullptr) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << got;
    return;
  }
  th::fail(file, line, "golden " + path);
}

void run(const char* fixture, const char* name, const char* file, int line) {
  const std::string src =
      read_file(dir_of("TERMOS_VECTORS_DIR", "vectors/") + "lecture/" + fixture);
  // ⚠️ LA FIXTURE DOIT EXISTER : un golden bâti sur un fichier vide est un
  // golden de rien, et il passe au vert pour toujours.
  if (src.empty()) {
    th::fail(file, line, std::string("fixture vide ou absente : ") + fixture);
    return;
  }
  HtmlPage page(src, "utf-8", *parse_url("file:///lecture.html"));
  Interrupt none;
  if (page.layout(kCols, none) != Halt::Done) {
    th::fail(file, line, "layout interrompu sans Interrupt armee");
    return;
  }
  Grid g;
  page.paint(g, 0, kRows);
  compare(name, ".txt", dump_text(g), file, line);
  compare(name, ".style.txt", dump_style(g, file, line), file, line);
}

}  // namespace

TEST(web_paint_golden_titres)   { run("titres.html",   "web_lecture_titres",   __FILE__, __LINE__); }
TEST(web_paint_golden_listes)   { run("listes.html",   "web_lecture_listes",   __FILE__, __LINE__); }
TEST(web_paint_golden_citation) { run("citation.html", "web_lecture_citation", __FILE__, __LINE__); }
TEST(web_paint_golden_emphase)  { run("emphase.html",  "web_lecture_emphase",  __FILE__, __LINE__); }
