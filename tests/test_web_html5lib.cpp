#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/engine/interrupt.hpp"
#include "web/html/parser.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

// TERMOS_VECTORS_DIR d'abord, __FILE__ ensuite -- exactement le raisonnement
// de tests/test_web_url.cpp:18-32 : __FILE__ est absolu et convient au
// développement, jamais à un binaire publié.
std::string vectors_dir() {
  if (const char* d = std::getenv("TERMOS_VECTORS_DIR")) {
    std::string p = d;
    if (!p.empty()) {
      if (p.back() != '/') p.push_back('/');
      return p + "html5lib/";
    }
  }
  std::string p = __FILE__;
  p.resize(p.rfind('/') + 1);
  return p + "vectors/html5lib/";
}

// LA SÉRIALISATION CANONIQUE, au format tree-construction de html5lib --
// RECOPIÉE depuis tests/test_web_html.cpp : le dépôt duplique déjà
// `EnvVarGuard` dans trois fichiers de test pour la même raison. Faire
// dépendre cinquante fichiers d'un en-tête commun pour trente lignes coûte
// plus que la copie.
void serialize_node_h5(const dom::Document& doc, dom::NodeId n, int depth, std::string& out);

std::string serialize_h5(const dom::Document& doc) {
  std::string out;
  // ⚠️ PROFONDEUR 0 POUR LES ENFANTS DE LA RACINE -- MÊME CORRECTION QUE
  // tests/test_web_html.cpp : le corps donné par la tâche décalait tout
  // l'arbre d'un niveau (`…, 1, out)`), ce qui fait échouer la totalité des
  // cas amont. Recopiée corrigée, comme la fonction elle-même est recopiée.
  for (std::optional<dom::NodeId> c = doc.first_child(doc.root()); c;
       c = doc.next_sibling(*c)) {
    serialize_node_h5(doc, *c, 0, out);
  }
  return out;
}

void serialize_node_h5(const dom::Document& doc, dom::NodeId n, int depth, std::string& out) {
  const std::optional<dom::NodeKind> k = doc.kind(n);
  if (!k) return;
  const std::string pad(static_cast<size_t>(depth) * 2, ' ');
  switch (*k) {
    case dom::NodeKind::Element: {
      out += "| " + pad + "<" + std::string(*doc.local_name(n)) + ">\n";
      std::vector<std::string_view> names = doc.attr_names_for_tests(n);
      std::sort(names.begin(), names.end());
      for (std::string_view a : names) {
        out += "| " + pad + "  " + std::string(a) + "=\"" +
               std::string(*doc.attr(n, a)) + "\"\n";
      }
      break;
    }
    case dom::NodeKind::Text:
      out += "| " + pad + "\"" + std::string(*doc.data(n)) + "\"\n";
      break;
    case dom::NodeKind::Comment:
      out += "| " + pad + "<!-- " + std::string(*doc.data(n)) + " -->\n";
      break;
    case dom::NodeKind::DocumentType:
      out += "| " + pad + "<!DOCTYPE " + std::string(*doc.local_name(n)) + ">\n";
      break;
    case dom::NodeKind::Document:
      break;
  }
  for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
    serialize_node_h5(doc, *c, depth + 1, out);
  }
}

// ⚠️ LA SEULE DIFFÉRENCE AVEC `parse_to_tree()` DE tests/test_web_html.cpp :
// celui-ci prend la chaîne `#data` TELLE QUELLE, retour à la ligne final
// compris, là où `parse_to_tree()` reçoit un `string_view` sans fin de ligne.
std::string parse_to_tree_h5(std::string_view src) {
  dom::Document doc;
  dom::Mutation mut(doc);
  html::HtmlParser p(mut, doc.root());
  p.append(src);
  p.close();
  Interrupt none;
  // ⚠️ DURCI PAR LA TÂCHE 9, EN PRÉVENTION : `j2-recuperation.dat` ne porte
  // aujourd'hui aucun `<script>` (vérifié), mais ce fichier vise le format
  // html5lib tree-construction -- dont les vecteurs amont (`#script-on` /
  // `#script-off`, ligne ~131) en portent abondamment -- et un futur ajout de
  // vecteur figerait cette boucle sans cette branche, en silence.
  for (;;) {
    const html::ParseStatus s = p.pump(none);
    if (s == html::ParseStatus::AwaitingScript) { p.resume_after_script(); continue; }
    CHECK(s == html::ParseStatus::Done);
    break;
  }
  return serialize_h5(doc);
}

// ⚠️ UN N EN DUR PAR FICHIER, ET C'EST LA GARDE QUI COMPTE : un test piloté par
// fichier qui ne charge rien passe au vert avec ZÉRO cas (§16.2). Le compte
// est vérifié fichier par fichier, jamais en total : un total tolère qu'un
// fichier disparaisse tant qu'un autre grossit.
struct VectorFile { const char* name; size_t min_cases; };
inline constexpr VectorFile kVectorFiles[] = {
    {"j2-recuperation.dat", 25},
};

// LA LISTE D'EXCLUSION, NOMMÉE, AVEC SON JALON. Un cas exclu n'est pas un cas
// oublié : chaque entrée porte le mécanisme qui lui manque et le jalon qui le
// rouvrira (§14.2 de la spec).
struct Excluded { const char* data; const char* mecanisme; };
inline constexpr Excluded kExcluded[] = {
    {"<b><i>x</b>y",
     "algorithme d'adoption et liste des elements de mise en forme actifs -- J5a"},
    {"<table>x</table>", "foster parenting -- J5a"},
    // ⚠️ L'ÉTIQUETTE ÉTAIT PLUS LARGE QUE L'ÉCART. La FORME de l'arbre obtenue
    // est DÉJÀ EXACTE -- `<svg>` contient `<circle>`, et `</svg>` dépile bien
    // à travers `<circle>` grâce à la règle 5 (élément inconnu = conteneur
    // générique) et à la règle 4. Le SEUL écart est le préfixe `svg ` que le
    // format amont exige dans la SÉRIALISATION : un `serialize_h5()`
    // conscient des espaces de noms ferait passer ce cas aujourd'hui, sans
    // une ligne de constructeur d'arbre. « contenu etranger » laissait croire
    // que la récupération manque, alors qu'elle est là.
    {"<svg><circle></svg>", "serialisation des espaces de noms (l'arbre, lui, "
                            "est deja correct) -- J5a"},
};

struct DatCase {
  std::string file;
  size_t line = 0;      // la ligne du `#data` -- L'IDENTITÉ pour rejouer un échec
  std::string data;
  std::string document;
};

bool is_section(std::string_view l) {
  return l == "#data" || l == "#errors" || l == "#new-errors" || l == "#document" ||
         l == "#document-fragment" || l == "#script-on" || l == "#script-off";
}

// Le `.dat` amont sépare deux cas par UNE ligne vide, qui appartient
// syntaxiquement à la section précédente. On la retire à la fermeture, et
// UNIQUEMENT la dernière : un `#data` peut légitimement contenir des lignes
// vides au milieu.
void strip_one_trailing_newline(std::string& s) {
  if (!s.empty() && s.back() == '\n') s.pop_back();
  if (!s.empty() && s.back() == '\n') s.pop_back();
  if (!s.empty()) s.push_back('\n');
}

std::vector<DatCase> load(const char* name) {
  std::vector<DatCase> out;
  std::ifstream in(vectors_dir() + name, std::ios::binary);
  std::string l;
  std::string section;
  DatCase cur;
  size_t lineno = 0;
  // ⚠️ `#data` ET `#document` N'ONT PAS LE MÊME BESOIN, ET C'EST UNE
  // CORRECTION DE LA TÂCHE : le corps donné appliquait `strip_one_trailing_
  // newline()` -- « retire jusqu'à deux \n, en remet UN » -- AUX DEUX
  // SECTIONS. C'est correct pour `#document`, qui EST suivi de la ligne vide
  // qui sépare deux cas (ou de la fin du fichier) -- retirer cette
  // séparatrice tout en gardant le \n naturel de la DERNIÈRE vraie ligne.
  // Mais `#data` n'est JAMAIS suivi d'une ligne vide dans ce format : il
  // enchaîne directement sur `#errors`, DANS LA MÊME entrée. Le seul \n en
  // fin de `#data` est donc un pur ARTEFACT du découpage en lignes de la
  // boucle de lecture ci-dessous (`cur.data += l; cur.data += '\n';`),
  // jamais un octet réel de la source HTML testée -- il se retire EN
  // ENTIER, sans qu'on en remette un. Sans cette distinction, `parse_to_
  // tree_h5("hello")` recevait littéralement "hello\n" : un CharacterToken
  // supplémentaire, espace HTML, qui se collait SANS BRUIT à la fin du nœud
  // Text déjà ouvert (`<body>` est déjà ouvert, donc la garde qui jette les
  // blancs avant <body> ne s'applique plus) -- mesuré : chacun des 22 cas
  // NON exclus de j2-recuperation.dat échouait, TOUS avec un \n littéral en
  // trop dans le dernier texte ou une balise du dernier texte.
  auto close_section = [&] {
    if (section == "#data") {
      if (!cur.data.empty() && cur.data.back() == '\n') cur.data.pop_back();
    }
    if (section == "#document") strip_one_trailing_newline(cur.document);
  };
  while (std::getline(in, l)) {
    ++lineno;
    if (is_section(l)) {
      close_section();
      if (l == "#data") {
        if (!cur.data.empty() || !cur.document.empty()) out.push_back(cur);
        cur = DatCase{};
        cur.file = name;
        cur.line = lineno;
      }
      section = l;
      continue;
    }
    if (section == "#data") { cur.data += l; cur.data += '\n'; }
    else if (section == "#document") { cur.document += l; cur.document += '\n'; }
  }
  close_section();
  if (!cur.data.empty() || !cur.document.empty()) out.push_back(cur);
  return out;
}

}  // namespace

TEST(web_html5lib_tree_construction_vectors) {
  for (const VectorFile& vf : kVectorFiles) {
    const std::vector<DatCase> cases = load(vf.name);
    // LA GARDE DU §16.2 : sans elle, un fichier absent rend la suite verte.
    REQUIRE(cases.size() >= vf.min_cases);

    for (const DatCase& c : cases) {
      bool skip = false;
      for (const Excluded& e : kExcluded) {
        if (c.data == std::string(e.data)) skip = true;
      }
      if (skip) continue;
      const std::string got = parse_to_tree_h5(c.data);
      if (got != c.document) {
        th::fail(__FILE__, __LINE__,
                 std::string(c.file) + ":" + std::to_string(c.line) +
                     "\n       entree = " + th::show(c.data) +
                     "\n       obtenu =\n" + got + "       attendu =\n" + c.document);
      }
    }
  }
}

// ⚠️ L'ORPHELINE DE LA LISTE D'EXCLUSION, et elle est réelle : une clé qui ne
// correspond à AUCUN cas chargé n'exclut plus rien -- soit le cas a changé de
// nom en amont, soit il a disparu, et dans les deux situations la liste ment
// sur ce que le jalon ne fait pas. Le §15 exige un appelant pour une méthode ;
// une entrée d'exclusion a exactement le même besoin.
TEST(web_html5lib_every_exclusion_matched_a_case) {
  std::vector<DatCase> all;
  for (const VectorFile& vf : kVectorFiles) {
    const std::vector<DatCase> c = load(vf.name);
    all.insert(all.end(), c.begin(), c.end());
  }
  for (const Excluded& e : kExcluded) {
    size_t hits = 0;
    for (const DatCase& c : all) {
      if (c.data == std::string(e.data)) ++hits;
    }
    if (hits == 0) {
      th::fail(__FILE__, __LINE__,
               std::string("exclusion sans cas : ") + e.data + "  (" + e.mecanisme + ")");
    }
  }
}
