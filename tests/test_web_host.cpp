// tests/test_web_host.cpp

#include "web/dom/host.hpp"

#include <algorithm>  // std::find -- ABSENT DU BRIEF, DIVERGENCE DÉCLARÉE :
                       // web_host_a_name_that_was_never_announced_is_refused
                       // l'appelle sans que ce fichier ne l'inclue.
#include <string>
#include <vector>

#include "harness.hpp"
#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"

using namespace sshos;
using namespace sshos::web;
using namespace sshos::web::dom;

namespace {

// xorshift64*, JAMAIS rand() NI L'HORLOGE : un échec se rejoue depuis sa
// seule graine, et la graine est écrite en dur dans le cas.
struct Rng {
  uint64_t s;
  explicit Rng(uint64_t graine) : s(graine ? graine : 88172645463325252ull) {}
  uint64_t next() {
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return s * 2685821657736338717ull;
  }
  size_t below(size_t n) { return n == 0 ? 0 : static_cast<size_t>(next() % n); }
};

std::string serialize_tree(const Document& d, NodeId n) {
  if (!d.alive(n)) return "";
  std::string out;
  const auto k = d.kind(n);
  if (k == NodeKind::Element) out += "<" + std::string(d.local_name(n).value_or("?")) + ">";
  else if (k == NodeKind::Text) out += "\"" + std::string(d.data(n).value_or("")) + "\"";
  else if (k == NodeKind::Comment) out += "<!--" + std::string(d.data(n).value_or("")) + "-->";
  else if (k == NodeKind::Document) out += "#doc";
  else out += "#dt";
  out += "(";
  for (auto c = d.first_child(n); c; c = d.next_sibling(*c)) out += serialize_tree(d, *c);
  return out + ")";
}

// Un petit arbre : #doc( <html>( <body>( <p>( "bonjour" <b>( "gras" ) ) ) ) )
struct Arbre {
  Document doc;
  NodeId html, body, p, b, texte;
  Arbre() {
    Mutation m(doc);
    html = m.create_element("html", SourceSpan{0, 6});
    body = m.create_element("body", SourceSpan{6, 12});
    p = m.create_element("p", SourceSpan{12, 15});
    texte = m.create_text("bonjour", SourceSpan{15, 22});
    b = m.create_element("b", SourceSpan{22, 25});
    CHECK(m.insert_before(doc.root(), html, kNullNode));
    CHECK(m.insert_before(html, body, kNullNode));
    CHECK(m.insert_before(body, p, kNullNode));
    CHECK(m.insert_before(p, texte, kNullNode));
    CHECK(m.insert_before(p, b, kNullNode));
    CHECK(m.set_attr(p, "id", "para"));
    CHECK(m.set_attr(p, "href", "cible.html"));
  }
};

// Des arguments VALIDES pour chaque méthode annoncée : O5 exige `Ok` sur
// tout nom déclaré, ce qui n'a de sens qu'avec un appel bien formé.
std::vector<HostValue> args_valides(std::string_view nom, NodeId enfant) {
  if (nom == "getAttribute") return {HostValue{std::string("id")}};
  if (nom == "setAttribute") return {HostValue{std::string("data-x")}, HostValue{std::string("1")}};
  if (nom == "appendChild") return {HostValue{enfant}};
  if (nom == "removeChild") return {HostValue{enfant}};
  if (nom == "createElement") return {HostValue{std::string("span")}};
  if (nom == "write") return {HostValue{std::string("<i>x</i>")}};
  return {};
}

}  // namespace

TEST(web_host_every_announced_property_answers_ok) {
  // O5, PREMIER SENS. Une propriété ANNONCÉE et non branchée ne passe pas.
  Arbre a;
  DomHost h(a.doc);
  for (const NodeId n : {a.doc.root(), a.html, a.p, a.texte}) {
    for (const std::string& nom : h.property_names(n)) {
      HostValue v;
      CHECK(h.get_property(n, nom, v) == HostStatus::Ok);
    }
  }
}

TEST(web_host_a_name_that_was_never_announced_is_refused) {
  // O5, SECOND SENS. Une propriété BRANCHÉE et non annoncée ne passe pas
  // non plus. Noms tirés au hasard depuis une graine ÉCRITE EN DUR.
  Arbre a;
  DomHost h(a.doc);
  Rng r(0x5eed'1234'abcd'0001ull);
  const std::string alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_";
  int tires = 0;
  for (int i = 0; i < 2000; ++i) {
    std::string nom;
    const size_t len = 1 + r.below(12);
    for (size_t k = 0; k < len; ++k) nom += alphabet[r.below(alphabet.size())];
    const auto& noms = h.property_names(a.p);
    if (std::find(noms.begin(), noms.end(), nom) != noms.end()) continue;
    ++tires;
    HostValue v;
    CHECK(h.get_property(a.p, nom, v) == HostStatus::NoSuchProperty);
    CHECK(h.set_property(a.p, nom, HostValue{std::string("x")}) == HostStatus::NoSuchProperty);
    HostValue o;
    CHECK(h.call_method(a.p, nom, {}, o) == HostStatus::NoSuchProperty);
  }
  // ⚠️ UN LOT QUI NE TIRE RIEN PASSE AU VERT SANS RIEN VÉRIFIER : la même
  // forme dégénérée que l'axe d'insertion à chaîne vide d'O2. Le lot
  // ÉCHOUE s'il n'a pas tiré.
  CHECK(tires > 1900);
}

TEST(web_host_every_announced_method_answers_ok) {
  Arbre a;
  DomHost h(a.doc);
  h.set_write_hook([](std::string_view) { return WriteOutcome::Written; });
  for (const NodeId n : {a.doc.root(), a.p, a.texte}) {
    for (const std::string& nom : h.method_names(n)) {
      // Un enfant FRAIS pour chaque appel : appendChild puis removeChild
      // sur le même nœud laisserait le second sans parent.
      Mutation m(a.doc);
      const NodeId enfant = m.create_element("span", SourceSpan{});
      if (nom == "removeChild") CHECK(m.insert_before(n, enfant, kNullNode));
      HostValue out;
      CHECK(h.call_method(n, nom, args_valides(nom, enfant), out) == HostStatus::Ok);
    }
  }
}

TEST(web_host_a_declared_property_is_writable_or_says_why) {
  // O5, PROPRIÉTÉ « ÉCRIVABILITÉ DÉCLARÉE » : un lecteur branché sans
  // écrivain SE SIGNALE. Jamais NoSuchProperty sur un nom annoncé.
  Arbre a;
  DomHost h(a.doc);
  for (const NodeId n : {a.doc.root(), a.p, a.texte}) {
    for (const std::string& nom : h.property_names(n)) {
      const HostStatus s = h.set_property(n, nom, HostValue{std::string("v")});
      CHECK(s == HostStatus::Ok || s == HostStatus::NotWritable);
    }
  }
  // ET NotWritable A UN PRODUCTEUR RÉEL, sinon la propriété ci-dessus ne
  // discrimine rien.
  CHECK(h.set_property(a.p, "nodeName", HostValue{std::string("X")}) == HostStatus::NotWritable);
}

TEST(web_host_setting_then_getting_gives_the_value_back) {
  // O5, ALLER-RETOUR. C'est le SEUL appelant de Mutation::set_data() au J2
  // (§15.1, n° 5) -- une orpheline EN CHAÎNE, et il faut le dire ainsi.
  Arbre a;
  DomHost h(a.doc);
  CHECK(h.set_property(a.texte, "textContent", HostValue{std::string("autre")}) == HostStatus::Ok);
  HostValue v;
  CHECK(h.get_property(a.texte, "textContent", v) == HostStatus::Ok);
  CHECK_EQ(std::get<std::string>(v), std::string("autre"));

  // Sur un ÉLÉMENT : les enfants sont remplacés par un seul nœud Text.
  CHECK(h.set_property(a.p, "textContent", HostValue{std::string("neuf")}) == HostStatus::Ok);
  HostValue w;
  CHECK(h.get_property(a.p, "textContent", w) == HostStatus::Ok);
  CHECK_EQ(std::get<std::string>(w), std::string("neuf"));
  CHECK(!a.doc.alive(a.b));   // <b> a été retiré ET détruit par clear_children
}

TEST(web_host_a_wrong_type_is_named_not_coerced) {
  Arbre a;
  DomHost h(a.doc);
  CHECK(h.set_property(a.texte, "textContent", HostValue{42.0}) == HostStatus::WrongType);
  HostValue out;
  CHECK(h.call_method(a.p, "getAttribute", {HostValue{true}}, out) == HostStatus::WrongType);
  CHECK(h.call_method(a.p, "getAttribute", {}, out) == HostStatus::WrongType);
}

TEST(web_host_a_stale_handle_is_rejected_by_all_three_verbs) {
  // O5, POIGNÉES PÉRIMÉES, SOUS ASan. C'est la SECONDE fois que `gen`
  // paie : une référence gardée à travers un destroy() puis un recyclage
  // est REJETÉE au lieu de lire un AUTRE élément.
  Arbre a;
  DomHost h(a.doc);
  const NodeId mort = a.b;
  {
    Mutation m(a.doc);
    CHECK(m.remove(mort));
    CHECK(m.destroy(mort));
    // ET ON RECYCLE LE CRÉNEAU : sans ce second create_element, le cas
    // vérifierait « index hors bornes », pas « génération discordante ».
    const NodeId neuf = m.create_element("i", SourceSpan{});
    CHECK(neuf.valid());
    CHECK(neuf != mort);
    CHECK(m.insert_before(a.p, neuf, kNullNode));
  }
  HostValue v;
  CHECK(h.get_property(mort, "nodeName", v) == HostStatus::StaleHandle);
  CHECK(h.set_property(mort, "textContent", HostValue{std::string("x")}) == HostStatus::StaleHandle);
  HostValue o;
  CHECK(h.call_method(mort, "getAttribute", {HostValue{std::string("id")}}, o)
        == HostStatus::StaleHandle);
  CHECK(h.property_names(mort).empty());
  CHECK(h.method_names(mort).empty());
}

TEST(web_host_reads_the_same_thing_the_document_does) {
  // O5, LE DIFFÉRENTIEL -- gratuit, parce que la seconde implémentation
  // EXISTE DÉJÀ. Sans lui, la moitié des propriétés n'a pour tout oracle
  // que « rend Ok ».
  Arbre a;
  DomHost h(a.doc);
  for (const NodeId n : {a.doc.root(), a.html, a.body, a.p, a.b, a.texte}) {
    HostValue v;
    CHECK(h.get_property(n, "firstChild", v) == HostStatus::Ok);
    const auto attendu = a.doc.first_child(n);
    if (attendu) CHECK(std::get<NodeId>(v) == *attendu);
    else CHECK(std::holds_alternative<HostNull>(v));

    HostValue p;
    CHECK(h.get_property(n, "parentNode", p) == HostStatus::Ok);
    const auto pa = a.doc.parent(n);
    if (pa) CHECK(std::get<NodeId>(p) == *pa);
    else CHECK(std::holds_alternative<HostNull>(p));

    if (a.doc.kind(n) == NodeKind::Element) {
      HostValue nn;
      CHECK(h.get_property(n, "nodeName", nn) == HostStatus::Ok);
      std::string majuscule(a.doc.local_name(n).value_or(""));
      for (char& c : majuscule) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      CHECK_EQ(std::get<std::string>(nn), majuscule);
    }
  }
}

TEST(web_host_append_child_builds_the_same_tree_as_the_door_does) {
  // LE DIFFÉRENTIEL DE LA PORTE : call_method(appendChild) doit produire
  // le MÊME arbre sérialisé que Mutation::insert_before(n, c, kNullNode).
  Arbre a;
  DomHost h(a.doc);
  NodeId ajoute;
  {
    Mutation m(a.doc);
    ajoute = m.create_element("em", SourceSpan{});
  }
  HostValue out;
  CHECK(h.call_method(a.p, "appendChild", {HostValue{ajoute}}, out) == HostStatus::Ok);
  const std::string par_le_pont = serialize_tree(a.doc, a.doc.root());

  Arbre b;
  {
    Mutation m(b.doc);
    const NodeId em = m.create_element("em", SourceSpan{});
    CHECK(m.insert_before(b.p, em, kNullNode));
  }
  CHECK_EQ(par_le_pont, serialize_tree(b.doc, b.doc.root()));
}

TEST(web_host_replaying_its_writes_rebuilds_the_same_tree) {
  // LE REJEU DE LA PORTE. Un journal des OPÉRATIONS COMPLÈTES, rejoué
  // dans un Document neuf par la porte directe : si une écriture de
  // DomHost passait ailleurs que par Mutation, le rejeu DIVERGERAIT.
  struct Op { std::string verbe, a, b; };
  std::vector<Op> journal;

  Document doc;
  DomHost h(doc);
  {
    Mutation m(doc);
    const NodeId racine = m.create_element("html", SourceSpan{});
    CHECK(m.insert_before(doc.root(), racine, kNullNode));
    HostValue cree;
    CHECK(h.call_method(doc.root(), "createElement", {HostValue{std::string("p")}}, cree)
          == HostStatus::Ok);
    journal.push_back({"create", "p", ""});
    CHECK(h.call_method(racine, "appendChild", {cree}, cree) == HostStatus::Ok);
    journal.push_back({"append", "", ""});
    CHECK(h.call_method(std::get<NodeId>(cree), "setAttribute",
                        {HostValue{std::string("id")}, HostValue{std::string("z")}}, cree)
          == HostStatus::Ok);
    journal.push_back({"attr", "id", "z"});
  }

  Document rejeu;
  {
    Mutation m(rejeu);
    const NodeId racine = m.create_element("html", SourceSpan{});
    CHECK(m.insert_before(rejeu.root(), racine, kNullNode));
    NodeId dernier;
    for (const Op& o : journal) {
      if (o.verbe == "create") dernier = m.create_element(o.a, SourceSpan{});
      else if (o.verbe == "append") CHECK(m.insert_before(racine, dernier, kNullNode));
      else CHECK(m.set_attr(dernier, o.a, o.b));
    }
  }
  CHECK_EQ(serialize_tree(doc, doc.root()), serialize_tree(rejeu, rejeu.root()));
}

TEST(web_host_write_reports_the_quota_instead_of_swallowing_it) {
  // LE CROCHET EST UN std::function : le cas lui fait rendre CHACUNE des
  // trois issues, y compris celle que le J2 n'a AUCUN moyen de produire
  // pour de vrai (kMaxWrittenBytes vaut 8 Mio et n'a pas d'écrivain).
  // C'est ce qui donne à la troisième branche un cas plutôt qu'un vœu.
  Document doc;
  DomHost h(doc);
  HostValue out;

  // Sans crochet du tout : NOMMÉ, jamais un silence.
  CHECK(h.call_method(doc.root(), "write", {HostValue{std::string("x")}}, out)
        == HostStatus::Throws);

  h.set_write_hook([](std::string_view) { return WriteOutcome::Written; });
  CHECK(h.call_method(doc.root(), "write", {HostValue{std::string("x")}}, out) == HostStatus::Ok);

  h.set_write_hook([](std::string_view) { return WriteOutcome::NoInsertionPoint; });
  // PAS UNE ERREUR : au J3 c'est ici que le document.open() implicite
  // s'insère, et rendre Throws obligerait le J3 à le défaire.
  CHECK(h.call_method(doc.root(), "write", {HostValue{std::string("x")}}, out) == HostStatus::Ok);

  h.set_write_hook([](std::string_view) { return WriteOutcome::Quota; });
  CHECK(h.call_method(doc.root(), "write", {HostValue{std::string("x")}}, out)
        == HostStatus::Throws);
}

// LE TROU D'O5, NOMMÉ PAR LA REVUE FINALE : `args_valides()` donne TOUJOURS un
// `<span>` fraîchement créé à `appendChild`, et le fuzz tire les NOMS au
// hasard, jamais les ARGUMENTS `NodeId`. Une seule ligne de fuzz de plus
// aurait trouvé la précondition manquante du premier coup.
//
// ⚠️ IL ASSERTE L'ÉTAT : le code de retour d'une opération refusée ne dit rien
// du dégât. Ce qui compte, c'est que le `Document` n'ait pas acquis de parent.
TEST(web_host_append_child_refuses_the_document_itself) {
  Document doc;
  Mutation mut(doc);
  DomHost h(doc);
  const NodeId div = mut.create_element("div", SourceSpan{});
  CHECK(mut.insert_before(doc.root(), div, kNullNode));

  HostValue out;
  CHECK(h.call_method(div, "appendChild", {HostValue{doc.root()}}, out) !=
        HostStatus::Ok);
  CHECK(!doc.parent(doc.root()).has_value());
  CHECK(!doc.first_child(div).has_value());
}

// `textContent` NE FAIT PLUS SAUTER LA PILE. La collecte était RÉCURSIVE, sans
// borne en amont : mesuré, 100 000 niveaux tuaient le processus par SIGSEGV à
// -O2 (60 000 survivait), et sous ASan le seuil descend d'autant. C'est le
// même défaut, dans le même jalon, que celui pour lequel le cas de web/paint
// existe -- et celui-ci n'en avait aucun.
TEST(web_host_text_content_of_a_deep_chain_does_not_blow_the_stack) {
  Document doc;
  Mutation mut(doc);
  DomHost h(doc);

  // ⚠️ BÂTI DE BAS EN HAUT ET DÉTACHÉ, ET IL FAUT DIRE POURQUOI -- c'est le
  // motif que la revue finale reproche à un AUTRE cas (« réécrit pour éviter
  // le chemin lent »). Ici il n'évite rien de ce que ce cas mesure : la
  // propriété visée est la PROFONDEUR DE RÉCURSION de `collect_text()`, pas le
  // coût d'insertion. Bâtir de haut en bas ferait payer la remontée
  // d'ancêtres de `touch()` -- 100 000²/2 pas -- et le cas dépasserait les
  // 30 s du superviseur SANS AUCUNE régression, c'est-à-dire mentirait.
  // L'arbre obtenu est identique.
  NodeId courant = mut.create_text("fond", SourceSpan{});
  for (int i = 0; i < 100000; ++i) {
    const NodeId e = mut.create_element("b", SourceSpan{});
    CHECK(mut.insert_before(e, courant, kNullNode));
    courant = e;
  }
  CHECK(mut.insert_before(doc.root(), courant, kNullNode));

  HostValue out;
  CHECK(h.get_property(courant, "textContent", out) == HostStatus::Ok);
  CHECK(std::holds_alternative<std::string>(out));
  CHECK_EQ(std::get<std::string>(out), std::string("fond"));
}

TEST(web_host_append_child_with_a_dead_handle_is_rejected) {
  // GARDE RÉELLE, PAS UN VŒU (tour de correction 1) : sans elle,
  // insert_before() la refuse déjà, mais avec un statut DIFFÉRENT (Throws
  // au lieu de StaleHandle) -- ce cas discrimine PRÉCISÉMENT ce statut.
  Document doc;
  DomHost h(doc);
  NodeId parent, mort;
  {
    Mutation m(doc);
    parent = m.create_element("div", SourceSpan{});
    CHECK(m.insert_before(doc.root(), parent, kNullNode));
    mort = m.create_element("i", SourceSpan{});
    CHECK(m.insert_before(parent, mort, kNullNode));
    CHECK(m.remove(mort));
    CHECK(m.destroy(mort));
  }
  HostValue out;
  CHECK(h.call_method(parent, "appendChild", {HostValue{mort}}, out) == HostStatus::StaleHandle);
}

TEST(web_host_remove_child_with_a_dead_handle_is_rejected) {
  // MÊME RAISON QUE CI-DESSUS, CÔTÉ removeChild.
  Document doc;
  DomHost h(doc);
  NodeId parent, mort;
  {
    Mutation m(doc);
    parent = m.create_element("div", SourceSpan{});
    CHECK(m.insert_before(doc.root(), parent, kNullNode));
    mort = m.create_element("i", SourceSpan{});
    CHECK(m.insert_before(parent, mort, kNullNode));
    CHECK(m.remove(mort));
    CHECK(m.destroy(mort));
  }
  HostValue out;
  CHECK(h.call_method(parent, "removeChild", {HostValue{mort}}, out) == HostStatus::StaleHandle);
}

TEST(web_host_remove_child_refuses_a_child_of_another_parent_and_leaves_it_attached) {
  // L'EXPLOIT (tour de correction 1) : SANS le garde `parent(c) != self`,
  // e2.removeChild(c) DÉTACHE SILENCIEUSEMENT c de son VRAI parent e1 --
  // Mutation::remove() ne vérifie QUE que `c` a un parent, jamais LEQUEL.
  // Pas une erreur, un détachement muet du MAUVAIS nœud. La garde doit
  // refuser ET laisser c attaché : c'est CE POINT-LÀ qu'il faut vérifier,
  // pas seulement le code de retour Throws.
  Document doc;
  DomHost h(doc);
  NodeId e1, e2, c;
  {
    Mutation m(doc);
    e1 = m.create_element("e1", SourceSpan{});
    e2 = m.create_element("e2", SourceSpan{});
    c = m.create_element("c", SourceSpan{});
    CHECK(m.insert_before(doc.root(), e1, kNullNode));
    CHECK(m.insert_before(doc.root(), e2, kNullNode));
    CHECK(m.insert_before(e1, c, kNullNode));
  }
  HostValue out;
  CHECK(h.call_method(e2, "removeChild", {HostValue{c}}, out) == HostStatus::Throws);
  // LE POINT QUE L'EXPLOIT DÉTRUIT : c reste vivant ET attaché à e1, pas à
  // e2, pas détaché.
  CHECK(doc.alive(c));
  CHECK(doc.parent(c) == std::optional<NodeId>(e1));
}
