#include "web/dom/document.hpp"

#include <string>

#include "harness.hpp"
#include "web/dom/mutation.hpp"
#include "web/dom/node.hpp"

using namespace sshos::web;
using namespace sshos::web::dom;

namespace {

// Sérialisation canonique d'un arbre : c'est l'oracle structurel de tout ce
// fichier, et c'est celui que le rejeu de la porte (§16.1) réutilisera à la
// tâche 10. Les attributs y sont écrits DANS L'ORDRE DE DOCUMENT -- c'est
// exactement la propriété qu'un std::map aurait perdue sans retour.
std::string serialize_tree(const Document& d, NodeId n) {
  if (!d.alive(n)) return "<mort>";
  std::string out;
  switch (*d.kind(n)) {
    case NodeKind::Document: out += "#document"; break;
    case NodeKind::DocumentType: out += "<!DOCTYPE " + std::string(*d.local_name(n)) + ">"; break;
    case NodeKind::Element: out += "<" + std::string(*d.local_name(n)) + ">"; break;
    case NodeKind::Text: out += "\"" + std::string(*d.data(n)) + "\""; break;
    case NodeKind::Comment: out += "<!--" + std::string(*d.data(n)) + "-->"; break;
  }
  // ⚠️ LES TROIS FEUILLES NE PORTENT PAS DE PARENTHÈSES, et c'est une
  // CORRECTION du corps de la tâche 2 : le brief écrivait `out += "("` sans
  // condition, ce qui rendait `"bonjour"()` là où ses douze chaînes attendues
  // écrivent toutes `"bonjour"`. Un nœud Text, Comment ou DocumentType n'a
  // jamais d'enfant ici ; ne parenthéser que Document et Element garde
  // `<p>()` (élément vide, parenthèses présentes) discernable de `"x"`.
  if (*d.kind(n) != NodeKind::Document && *d.kind(n) != NodeKind::Element) return out;
  out += "(";
  for (std::optional<NodeId> c = d.first_child(n); c; c = d.next_sibling(*c)) {
    out += serialize_tree(d, *c);
  }
  return out + ")";
}

}  // namespace

TEST(web_dom_a_fresh_document_has_a_live_root_and_nothing_else) {
  Document d;
  CHECK(d.root().valid());
  CHECK(d.alive(d.root()));
  CHECK(*d.kind(d.root()) == NodeKind::Document);
  CHECK(!d.first_child(d.root()).has_value());
  CHECK_EQ(d.node_count_for_tests(), size_t(1));

  // LA POIGNÉE NULLE NE RÉSOUT RIEN, ET RIEN N'EST UNE ABSENCE -- jamais une
  // valeur par défaut plausible : un kind() qui rendrait `Document` sur une
  // poignée morte serait un mensonge silencieux.
  CHECK(!kNullNode.valid());
  CHECK(!d.alive(kNullNode));
  CHECK(!d.kind(kNullNode).has_value());
  CHECK(!d.parent(kNullNode).has_value());
  CHECK(!d.local_name(kNullNode).has_value());
  CHECK(!d.span(kNullNode).has_value());
}

TEST(web_dom_the_tree_reads_back_in_document_order) {
  Document d;
  Mutation m(d);

  const NodeId html = m.create_element("html", SourceSpan{0, 6});
  const NodeId body = m.create_element("body", SourceSpan{6, 12});
  const NodeId p = m.create_element("p", SourceSpan{12, 15});
  const NodeId t = m.create_text("bonjour", SourceSpan{15, 22});
  const NodeId q = m.create_element("p", SourceSpan{26, 29});

  // UN NŒUD CRÉÉ EST DÉTACHÉ : vivant, sans parent, invisible dans l'arbre.
  CHECK(d.alive(p));
  CHECK(!d.parent(p).has_value());

  CHECK(m.insert_before(d.root(), html, kNullNode));
  CHECK(m.insert_before(html, body, kNullNode));
  CHECK(m.insert_before(body, p, kNullNode));
  CHECK(m.insert_before(p, t, kNullNode));
  CHECK(m.insert_before(body, q, kNullNode));

  CHECK_EQ(serialize_tree(d, d.root()),
           std::string("#document(<html>(<body>(<p>(\"bonjour\")<p>())))"));
  CHECK(*d.parent(t) == p);
  CHECK(*d.next_sibling(p) == q);
  CHECK(!d.next_sibling(q).has_value());
  CHECK(*d.span(t) == (SourceSpan{15, 22}));
  CHECK_EQ(d.node_count_for_tests(), size_t(6));

  // LES CINQ ACCÈS NOMMÉS : head() et body() DESCENDENT l'arbre, ils ne sont
  // pas un champ posé à la création -- c'est ce qui les rend justes quand le
  // constructeur d'arbre les synthétise plus tard, dans n'importe quel ordre.
  CHECK(d.body() == body);
  CHECK(d.head() == kNullNode);   // aucun <head> ici : une ABSENCE, pas un body
}

TEST(web_dom_the_second_form_of_insert_before_puts_a_child_in_the_middle) {
  // ⚠️ ORPHELINE DÉCLARÉE N° 7 DU §15.1 : `before != kNullNode` est une VALEUR
  // DE PARAMÈTRE éteinte en production au J2 (le constructeur d'arbre n'ajoute
  // qu'en dernier). Son appelant est DomHost::insertBefore, tâche 10 du plan
  // et J3 du jalon. Elle est TESTÉE ici parce qu'une primitive d'insertion
  // unique n'a d'intérêt que si ses deux formes sont exercées : deux méthodes
  // auraient pu diverger sur la vérification de cycle, une seule ne le peut
  // pas. CE COMMENTAIRE DOIT ÊTRE RETIRÉ le jour où web/bind l'appelle.
  Document d;
  Mutation m(d);
  const NodeId root = d.root();
  const NodeId a = m.create_element("a", SourceSpan{});
  const NodeId b = m.create_element("b", SourceSpan{});
  const NodeId c = m.create_element("c", SourceSpan{});
  CHECK(m.insert_before(root, a, kNullNode));
  CHECK(m.insert_before(root, c, kNullNode));
  CHECK(m.insert_before(root, b, c));
  CHECK_EQ(serialize_tree(d, root), std::string("#document(<a>()<b>()<c>())"));
}
