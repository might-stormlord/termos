#include "web/dom/document.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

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

TEST(web_dom_insert_before_refuses_the_five_cases) {
  Document d;
  Mutation m(d);
  const NodeId root = d.root();
  const NodeId html = m.create_element("html", SourceSpan{});
  const NodeId p = m.create_element("p", SourceSpan{});
  const NodeId t = m.create_text("x", SourceSpan{});
  const NodeId autre = m.create_element("div", SourceSpan{});
  CHECK(m.insert_before(root, html, kNullNode));
  CHECK(m.insert_before(html, p, kNullNode));
  CHECK(m.insert_before(p, t, kNullNode));

  // 1. POIGNÉE MORTE, kNullNode COMPRIS. C'est le contrat que le constructeur
  //    d'arbre exploite : il n'examine JAMAIS le retour de create_*().
  CHECK(!m.insert_before(root, kNullNode, kNullNode));
  CHECK(!m.insert_before(kNullNode, html, kNullNode));
  // 2. `child` ANCÊTRE de `parent`.
  CHECK(!m.insert_before(p, html, kNullNode));
  // 3. `parent` LUI-MÊME.
  CHECK(!m.insert_before(p, p, kNullNode));
  // 4. `before` QUI N'EST PAS ENFANT DE `parent`.
  CHECK(!m.insert_before(html, autre, t));
  // 5. `parent` NI Document NI Element -- ici un nœud Text.
  CHECK(!m.insert_before(t, autre, kNullNode));

  // AUCUN DES CINQ REFUS N'A RIEN CHANGÉ : c'est la moitié de l'assertion que
  // les plans oublient, et c'est celle qui attrape un refus qui a d'abord
  // détaché puis renoncé.
  CHECK_EQ(serialize_tree(d, root), std::string("#document(<html>(<p>(\"x\")))"));
  CHECK(!d.parent(autre).has_value());
  CHECK(d.alive(autre));
}

TEST(web_dom_attributes_keep_their_document_order_and_the_first_id_wins) {
  Document d;
  Mutation m(d);
  const NodeId a = m.create_element("a", SourceSpan{});
  CHECK(m.insert_before(d.root(), a, kNullNode));
  CHECK(m.set_attr(a, "href", "/un"));
  CHECK(m.set_attr(a, "id", "cible"));
  CHECK(m.set_attr(a, "class", "lien"));
  CHECK(m.set_attr(a, "href", "/deux"));   // ÉCRASE, ne réordonne pas

  CHECK_EQ(std::string(*d.attr(a, "href")), std::string("/deux"));
  CHECK_EQ(std::string(*d.attr(a, "class")), std::string("lien"));
  CHECK(!d.attr(a, "target").has_value());
  CHECK(d.element_by_id("cible") == a);
  CHECK(d.element_by_id("inconnu") == kNullNode);

  // PREMIER ARRIVÉ GAGNE : un second élément portant le MÊME id ne remplace
  // pas le premier. En analyse par ajout seul, c'est l'ordre d'arbre.
  const NodeId b = m.create_element("b", SourceSpan{});
  CHECK(m.insert_before(d.root(), b, kNullNode));
  CHECK(m.set_attr(b, "id", "cible"));
  CHECK(d.element_by_id("cible") == a);

  // UN ATTRIBUT NE SE POSE PAS SUR UN NŒUD TEXTE.
  const NodeId t = m.create_text("x", SourceSpan{});
  CHECK(!m.set_attr(t, "id", "non"));
}

TEST(web_dom_append_data_extends_the_span_and_never_moves_its_start) {
  Document d;
  Mutation m(d);
  const NodeId t = m.create_text("", SourceSpan{});
  CHECK(m.insert_before(d.root(), t, kNullNode));

  // LE CAS CHAUD DU TOKENISEUR : un point de code par jeton, collés au même
  // nœud Text. Sans l'extension de span.end, text_in_range() rendrait « b »
  // pour la plage [10,13) au lieu de « bon ».
  CHECK(m.append_data(t, "b", SourceSpan{10, 11}));
  CHECK(m.append_data(t, "o", SourceSpan{11, 12}));
  CHECK(m.append_data(t, "n", SourceSpan{12, 13}));
  CHECK_EQ(std::string(*d.data(t)), std::string("bon"));
  CHECK(*d.span(t) == (SourceSpan{10, 13}));

  // set_data() REMPLACE, étendue comprise -- l'orpheline n° 5, exercée ici et
  // nulle part ailleurs avant la tâche 10.
  CHECK(m.set_data(t, "autre", SourceSpan{40, 45}));
  CHECK_EQ(std::string(*d.data(t)), std::string("autre"));
  CHECK(*d.span(t) == (SourceSpan{40, 45}));

  const NodeId e = m.create_element("p", SourceSpan{});
  CHECK(!m.append_data(e, "x", SourceSpan{}));   // pas de données sur un élément
  CHECK(!m.set_data(e, "x", SourceSpan{}));
}

TEST(web_dom_removing_a_child_detaches_it_and_keeps_it_alive) {
  Document d;
  Mutation m(d);
  const NodeId body = m.create_element("body", SourceSpan{});
  const NodeId p1 = m.create_element("p", SourceSpan{});
  const NodeId p2 = m.create_element("p", SourceSpan{});
  const NodeId t = m.create_text("dedans", SourceSpan{});
  CHECK(m.insert_before(d.root(), body, kNullNode));
  CHECK(m.insert_before(body, p1, kNullNode));
  CHECK(m.insert_before(body, p2, kNullNode));
  CHECK(m.insert_before(p1, t, kNullNode));

  CHECK(m.remove(p1));
  CHECK_EQ(serialize_tree(d, d.root()), std::string("#document(<body>(<p>()))"));
  // LE SOUS-ARBRE RETIRÉ EST DÉTACHÉ, PAS DÉTRUIT : c'est la sémantique du DOM
  // et c'est ce qui permettra au J3 qu'un script garde une référence dessus.
  CHECK(d.alive(p1));
  CHECK(d.alive(t));
  CHECK(*d.parent(t) == p1);
  CHECK(!d.parent(p1).has_value());
  CHECK_EQ(d.node_count_for_tests(), size_t(5));

  CHECK(!m.remove(p1));        // déjà détaché : rien à faire, et il le dit
  CHECK(!m.remove(kNullNode));
  CHECK(!m.remove(d.root()));  // la racine n'a pas de parent

  // ⚠️ ET LA RACINE NE SE DÉTRUIT PAS NON PLUS (constat I3 de la revue : cette
  // garde-là n'était discriminée par aucun cas). Sans elle, `destroy()` marque
  // le nœud Document lui-même comme mort, détache tous ses enfants, et TOUT
  // l'arbre devient invisible au moteur -- `root()` rend une poignée périmée et
  // le mode lecture peint un écran blanc, sans qu'aucune assertion ne bouge.
  CHECK(!m.destroy(d.root()));
  CHECK(d.alive(d.root()));
  CHECK_EQ(serialize_tree(d, d.root()), std::string("#document(<body>(<p>()))"));

  m.clear_children(body);
  CHECK_EQ(serialize_tree(d, d.root()), std::string("#document(<body>())"));
  CHECK(d.alive(p2));
  m.clear_children(kNullNode);  // ne doit ni planter ni boucler
}

TEST(web_dom_a_stale_handle_never_resolves_to_a_recycled_node) {
  Document d;
  Mutation m(d);
  const NodeId premier = m.create_element("p", SourceSpan{1, 2});
  CHECK(m.insert_before(d.root(), premier, kNullNode));
  CHECK(m.set_attr(premier, "id", "cible"));
  CHECK_EQ(premier.gen, uint32_t(1));

  CHECK(m.destroy(premier));
  CHECK(!d.alive(premier));
  CHECK(!d.kind(premier).has_value());
  CHECK(d.element_by_id("cible") == kNullNode);   // la table oublie le mort
  CHECK_EQ(serialize_tree(d, d.root()), std::string("#document()"));
  CHECK(!m.destroy(premier));                       // deux fois : refusé

  // LE CRÉNEAU EST RECYCLÉ, ET C'EST LE SEUL MOMENT DE TOUT LE JALON OÙ IL
  // L'EST. Sans la génération, `premier` désignerait maintenant `second` :
  // une poignée VALIDE ET FAUSSE, que ni le compilateur, ni ASan, ni aucun
  // test structurel ne verrait.
  const NodeId second = m.create_element("div", SourceSpan{7, 8});
  CHECK_EQ(second.index, premier.index);
  CHECK(second.gen != premier.gen);
  CHECK(d.alive(second));
  CHECK(!d.alive(premier));
  CHECK(!d.local_name(premier).has_value());
  CHECK_EQ(std::string(*d.local_name(second)), std::string("div"));
  CHECK(!m.insert_before(d.root(), premier, kNullNode));
  CHECK(!m.set_attr(premier, "id", "encore"));
  CHECK(!m.append_data(premier, "x", SourceSpan{}));

  // ⚠️ CONSTAT I2 DE LA REVUE : LE CAS QUI SÉPARE DEUX LIGNES MUTUELLEMENT
  // MASQUANTES. Le nettoyage de la table dans `destroy()` et le re-contrôle
  // `alive()` d'`element_by_id()` se couvraient l'un l'autre -- retirer L'UN
  // OU L'AUTRE laissait la suite verte. Ici on réutilise l'identifiant du mort :
  //   - avec le nettoyage : la clé a disparu, `emplace` réussit, on obtient `troisieme` ;
  //   - sans lui : la clé périmée survit, `emplace` N'ÉCRASE PAS, `alive()` rend
  //     faux, et `element_by_id("cible")` rend kNullNode au lieu du nœud neuf.
  // Mon rapport de premier tour reportait cette interaction au J3 ; elle est
  // séparable AUJOURD'HUI, et c'est un défaut de correction, pas une dette.
  const NodeId troisieme = m.create_element("span", SourceSpan{});
  CHECK(m.insert_before(d.root(), troisieme, kNullNode));
  CHECK(m.set_attr(troisieme, "id", "cible"));
  CHECK(d.element_by_id("cible") == troisieme);
}

TEST(web_dom_destroying_a_parent_leaves_its_children_alive_and_detached) {
  Document d;
  Mutation m(d);
  const NodeId p = m.create_element("p", SourceSpan{});
  const NodeId t = m.create_text("survivant", SourceSpan{3, 12});
  CHECK(m.insert_before(d.root(), p, kNullNode));
  CHECK(m.insert_before(p, t, kNullNode));
  CHECK(m.destroy(p));
  CHECK(!d.alive(p));
  CHECK(d.alive(t));
  CHECK(!d.parent(t).has_value());
  CHECK_EQ(std::string(*d.data(t)), std::string("survivant"));
  CHECK_EQ(d.node_count_for_tests(), size_t(2));   // la racine et le texte
}

TEST(web_dom_a_text_view_survives_ten_thousand_insertions) {
  // ⚠️ CE CAS EXISTE POUR LE std::deque, ET POUR RIEN D'AUTRE. Avec un
  // std::vector<Slot>, la réallocation déplace le créneau, la chaîne SSO
  // voyage avec lui, et `vue` PEND : rien en Release, un crash ASan ici. Ne
  // JAMAIS le convertir en comparaison de std::string -- ce serait exactement
  // le test complaisant qui laisse passer le défaut qu'il prétend couvrir.
  Document d;
  Mutation m(d);
  const NodeId t = m.create_text("ancre", SourceSpan{0, 5});
  CHECK(m.insert_before(d.root(), t, kNullNode));
  const std::string_view vue = *d.data(t);
  const NodeId body = m.create_element("body", SourceSpan{});
  CHECK(m.insert_before(d.root(), body, kNullNode));
  for (int i = 0; i < 10000; ++i) {
    const NodeId n = m.create_element("b", SourceSpan{});
    CHECK(m.insert_before(body, n, kNullNode));
  }
  CHECK_EQ(vue, std::string_view("ancre"));
  CHECK_EQ(d.node_count_for_tests(), size_t(10003));
}

TEST(web_dom_the_node_ceiling_turns_creation_into_a_refusal) {
  // ⚠️ CE CAS ALLOUE ~1 048 576 CRÉNEAUX. Mesurer sa durée et sa mémoire à
  // l'étape 14 ; si elle dépasse le délai du harnais (TERMOS_TEST_TIMEOUT_MS)
  // ou l'enveloppe d'ASan, LE RAPPORTER dans le rapport de tâche -- jamais
  // abaisser la garde ni retirer le cas.
  Document d;
  Mutation m(d);
  const NodeId body = m.create_element("body", SourceSpan{});
  CHECK(m.insert_before(d.root(), body, kNullNode));
  NodeId dernier = kNullNode;
  while (d.node_count_for_tests() < Document::kMaxNodes) {
    dernier = m.create_text("", SourceSpan{});
    if (!dernier.valid()) break;
  }
  CHECK_EQ(d.node_count_for_tests(), Document::kMaxNodes);

  // AU PLAFOND : create_* rend kNullNode, insert_before le REFUSE, et le
  // sous-arbre devient une suite de non-opérations. L'analyse se termine
  // PROPREMENT sur un document tronqué au lieu de planter -- et c'est ce qui
  // donne à Document::alive() son producteur de « faux » RÉEL au J2.
  const NodeId refuse = m.create_element("p", SourceSpan{});
  CHECK(refuse == kNullNode);
  CHECK(!m.insert_before(body, refuse, kNullNode));
  CHECK(!m.set_attr(refuse, "id", "x"));
  CHECK_EQ(d.node_count_for_tests(), Document::kMaxNodes);
}

TEST(web_dom_inserting_a_child_before_itself_is_a_no_op_and_never_makes_a_cycle) {
  // ⚠️ LE SIXIÈME REFUS, ABSENT DU CORPS DE LA TÂCHE 2 (constat C1 de la revue).
  // Sans la garde, `b` et `c` désignent le MÊME créneau dans insert_before() :
  // `c.next = before` puis `b.prev = child` font de `a` SON PROPRE FRÈRE
  // SUIVANT. Ce cas ne rougit alors pas sur une assertion -- il ne rend JAMAIS
  // la main : `serialize_tree()` ci-dessous et `Document::body()` bouclent tous
  // deux à l'infini, et c'est le superviseur de délai du harnais qui le dit.
  // Aucun des deux ne consulte `Interrupt` : en production ce serait le chien
  // de garde du démon, ou rien.
  Document d;
  Mutation m(d);
  const NodeId html = m.create_element("html", SourceSpan{});
  const NodeId body = m.create_element("body", SourceSpan{});
  const NodeId a = m.create_element("a", SourceSpan{});
  CHECK(m.insert_before(d.root(), html, kNullNode));
  CHECK(m.insert_before(html, a, kNullNode));
  CHECK(m.insert_before(html, body, kNullNode));

  // DEVANT LUI-MÊME : ACCEPTÉ, ET SANS AUCUN EFFET. C'est ce que dit la norme
  // DOM (« If referenceChild is node, set referenceChild to node's next
  // sibling »), qui replace le nœud exactement où il était.
  CHECK(m.insert_before(html, a, a));
  CHECK_EQ(serialize_tree(d, d.root()), std::string("#document(<html>(<a>()<body>()))"));
  CHECK(*d.next_sibling(a) == body);
  CHECK(d.body() == body);

  // ET LE REFUS RESTE UN REFUS QUAND `before` N'EST PAS ENFANT DE `parent` :
  // la garde vient APRÈS la validation de `before`, jamais avant.
  const NodeId ailleurs = m.create_element("i", SourceSpan{});
  CHECK(!m.insert_before(body, ailleurs, ailleurs));
  CHECK(!d.parent(ailleurs).has_value());
}

TEST(web_dom_a_deep_chain_keeps_the_cycle_guard_biting) {
  // ⚠️ RENOMMÉ PAR LA VAGUE DE CORRECTION FINALE, ET LE NOM D'AVANT ÉTAIT LE
  // DÉFAUT. Il s'appelait `..._does_not_walk_the_ancestors_each_time` et
  // n'assertait plus rien de tel depuis que la tâche 7 a ramené la profondeur
  // de 80 000 à 2 000 : un nom qui reste la spécification qu'un lecteur croit,
  // au-dessus d'un corps qui ne l'épingle plus. Ce corps assert le compte de
  // nœuds et LES DEUX REFUS DE CYCLE AU FOND DE L'ARBRE -- rien d'autre, et il
  // s'appelle désormais comme ça.
  //
  // ⚠️ CE QUI N'EST PAS ASSERTÉ ICI, ET POURQUOI. La garde de coût d'
  // `is_ancestor_or_self()` (`...first.valid() &&`, mutation.cpp) est une
  // ÉQUIVALENCE EXACTE, donc invisible à toute assertion de RÉSULTAT ; et son
  // coût est désormais borné par `TreeBuilder::kMaxProfondeur` sur le chemin
  // de production, ce qui retire aussi toute marge à une assertion de DÉLAI.
  // Elle est donc DÉCLARÉE NON DISCRIMINÉE, ici, plutôt que couverte par un
  // cas complaisant. Ce qui EST discriminé -- et c'était le vrai défaut, celui
  // que la revue finale a mesuré à 94 512 ms -- c'est la remontée de
  // `touch()`, par
  // web_html_tree_a_deep_document_does_not_pay_the_square_of_its_size, qui
  // compte des PAS et non des millisecondes.
  //
  // ⚠️ NE PAS APPELER serialize_tree() ICI : elle est récursive, et une
  // profondeur de plusieurs milliers ferait sauter la pile du test lui-même.
  Document d;
  Mutation m(d);
  NodeId courant = d.root();
  for (int i = 0; i < 2000; ++i) {
    const NodeId e = m.create_element("b", SourceSpan{});
    CHECK(m.insert_before(courant, e, kNullNode));
    courant = e;
  }
  CHECK_EQ(d.node_count_for_tests(), size_t(2001));

  // ET LA GARDE DU CYCLE MORD TOUJOURS, AU FOND DE L'ARBRE : c'est la moitié
  // de l'assertion qui manquerait si on ne mesurait que la durée.
  CHECK(!m.insert_before(courant, *d.first_child(d.root()), kNullNode));
  CHECK(!m.insert_before(courant, courant, kNullNode));
}

TEST(web_dom_renaming_an_id_forgets_the_old_key) {
  // ⚠️ CONSTAT I1 DE LA REVUE. Réécrire un `id` laissait l'ANCIENNE clé dans la
  // table. `element_by_id()` re-contrôle `alive()`, mais le nœud est bien
  // VIVANT : il a seulement changé d'identifiant. `element_by_id("vieux")`
  // rendait donc un élément qui ne porte plus cet identifiant -- pas une fuite,
  // une MAUVAISE RÉPONSE. Atteignable dès le J2 par `<body id=a>…<body id=b>`,
  // que la branche html/head/body de tree_builder.cpp fait passer deux fois sur
  // le MÊME élément déjà synthétisé.
  Document d;
  Mutation m(d);
  const NodeId a = m.create_element("a", SourceSpan{});
  CHECK(m.insert_before(d.root(), a, kNullNode));
  CHECK(m.set_attr(a, "id", "vieux"));
  CHECK(d.element_by_id("vieux") == a);
  CHECK(m.set_attr(a, "id", "neuf"));
  CHECK(d.element_by_id("neuf") == a);
  CHECK(d.element_by_id("vieux") == kNullNode);

  // ET ON N'EFFACE JAMAIS L'ENTRÉE D'UN AUTRE ÉLÉMENT : `b` prend « vieux »,
  // puis `a` renonce à « neuf » -- la table de `b` ne bouge pas.
  const NodeId b = m.create_element("b", SourceSpan{});
  CHECK(m.insert_before(d.root(), b, kNullNode));
  CHECK(m.set_attr(b, "id", "vieux"));
  CHECK(d.element_by_id("vieux") == b);
  CHECK(m.set_attr(a, "id", "encore"));
  CHECK(d.element_by_id("vieux") == b);
  CHECK(d.element_by_id("neuf") == kNullNode);

  // ⚠️ ET ON N'EFFACE QUE SA PROPRE ENTRÉE : `forget_id()` ne retire la clé que
  // si elle désigne ENCORE ce nœud-ci. Sans ce contrôle, un élément qui a
  // réclamé un identifiant DÉJÀ PRIS -- `emplace` a échoué, le premier arrivé
  // garde la table -- effacerait l'entrée du VRAI propriétaire en changeant
  // d'avis, et `element_by_id("vieux")` cesserait de trouver `b` alors que `b`
  // porte toujours cet identifiant. Aucun cas ne discriminait ce contrôle avant
  // celui-ci.
  const NodeId c = m.create_element("c", SourceSpan{});
  CHECK(m.insert_before(d.root(), c, kNullNode));
  CHECK(m.set_attr(c, "id", "vieux"));       // refusé par la table : b garde
  CHECK(d.element_by_id("vieux") == b);
  CHECK(m.set_attr(c, "id", "autre"));       // c renonce : la table de b ne bouge pas
  CHECK(d.element_by_id("vieux") == b);
  CHECK(m.destroy(c));                       // et sa destruction non plus
  CHECK(d.element_by_id("vieux") == b);
}

TEST(web_dom_a_detached_root_cannot_be_inserted_under_its_own_descendant) {
  // ⚠️ CONSTAT N-C1 : CE CAS GARDE UN DÉFAUT QUE MON PROPRE CORRECTIF C3 AVAIT
  // INTRODUIT. La première rédaction court-circuitait la vérification de cycle
  // sur `child.parent.valid()`, sous la prémisse -- fausse -- qu'un nœud sans
  // parent ne peut être l'ancêtre de personne. Or `remove()` DÉTACHE DU PARENT
  // ET GARDE LES ENFANTS : une racine détachée conserve tout son sous-arbre.
  // L'insérer sous l'un de ses propres descendants rouvrait exactement le cycle
  // de C1 -- mesuré `=1` là où la version d'avant rendait `=0` -- et le cycle
  // faisait ensuite boucler `is_ancestor_or_self()`, donc `insert_before()`
  // elle-même : `timeout 5` -> rc=124, sans aucune consultation d'Interrupt.
  // C'est la MÊME surface que la tâche 10 branchera à DomHost::insertBefore.
  Document d;
  Mutation m(d);
  const NodeId body = m.create_element("body", SourceSpan{});
  const NodeId racine = m.create_element("div", SourceSpan{});
  const NodeId enfant = m.create_element("span", SourceSpan{});
  const NodeId petit = m.create_element("i", SourceSpan{});
  CHECK(m.insert_before(d.root(), body, kNullNode));
  CHECK(m.insert_before(body, racine, kNullNode));
  CHECK(m.insert_before(racine, enfant, kNullNode));
  CHECK(m.insert_before(enfant, petit, kNullNode));

  // DÉTACHÉE, MAIS ELLE GARDE SON SOUS-ARBRE : c'est la moitié de la prémisse
  // que le défaut avait perdue de vue.
  CHECK(m.remove(racine));
  CHECK(!d.parent(racine).has_value());
  CHECK(d.first_child(racine).has_value());

  // ET C'EST TOUJOURS UN CYCLE, PARENT OU PAS.
  CHECK(!m.insert_before(petit, racine, kNullNode));
  CHECK(!d.parent(racine).has_value());          // le refus n'a rien changé
  CHECK(*d.parent(petit) == enfant);
  CHECK(!m.insert_before(enfant, racine, kNullNode));

  // ET UN DÉPLACEMENT ORDINAIRE REND TOUJOURS LA MAIN -- sans cette ligne, le
  // cas passerait au vert sur un arbre déjà bouclé.
  const NodeId frais = m.create_element("p", SourceSpan{});
  CHECK(m.insert_before(d.root(), frais, kNullNode));
  CHECK(m.insert_before(petit, frais, kNullNode));
  CHECK(*d.parent(frais) == petit);
}

// ----------------------------------------------------------------------------
// LA MARQUE MONOTONE (tâche 7) : révision, ligne de flottaison, oracle O4.
// ----------------------------------------------------------------------------

namespace {

// O4 -- LA SECONDE IMPLÉMENTATION, DANS LE FICHIER DE TEST.
//
// ⚠️ ELLE N'EMPRUNTE RIEN AU Document : ni son champ `subtree`, ni son
// compteur. C'est ce que la coupe du champ `modified` (décision 7) impose, et
// c'est plus juste ainsi -- une implémentation scolaire qui lit les champs de
// celle qu'elle vérifie s'accorde avec elle PAR CONSTRUCTION.
//
// Elle tient sa propre table « poignée -> date de modification DIRECTE »,
// alimentée par le SCÉNARIO. Ce que ça couple, et il faut le dire : le
// scénario redit QUEL nœud chaque opération touche. L'oracle porte donc sur la
// PROPAGATION, pas sur le choix du nœud touché -- ce choix-là, c'est
// l'assertion 3 (remove) et le différentiel de bout en bout qui le couvrent.
class NaiveMark {
 public:
  void touched(dom::NodeId n) { direct_[key(n)] = ++clock_; }
  [[nodiscard]] uint64_t clock() const { return clock_; }

  [[nodiscard]] uint64_t subtree(const dom::Document& doc, dom::NodeId n) const {
    uint64_t best = value(n);
    for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
      const uint64_t sub = subtree(doc, *c);
      if (sub > best) best = sub;
    }
    return best;
  }

 private:
  static uint64_t key(dom::NodeId n) {
    return (static_cast<uint64_t>(n.gen) << 32) | n.index;
  }
  uint64_t value(dom::NodeId n) const {
    const auto it = direct_.find(key(n));
    return it == direct_.end() ? 0 : it->second;
  }
  std::map<uint64_t, uint64_t> direct_;
  uint64_t clock_ = 0;
};

// Tous les nœuds VIVANTS atteignables depuis la racine, en ordre de document.
std::vector<dom::NodeId> all_nodes(const dom::Document& doc, dom::NodeId n) {
  std::vector<dom::NodeId> out{n};
  for (std::optional<dom::NodeId> c = doc.first_child(n); c; c = doc.next_sibling(*c)) {
    const std::vector<dom::NodeId> sub = all_nodes(doc, *c);
    out.insert(out.end(), sub.begin(), sub.end());
  }
  return out;
}

size_t depth_of(const dom::Document& doc, dom::NodeId n) {
  size_t d = 0;
  for (std::optional<dom::NodeId> a = n; a; a = doc.parent(*a)) ++d;
  return d;
}

}  // namespace

// O4, ASSERTION 1 -- EXACT, JAMAIS CONSERVATEUR.
TEST(web_dom_the_mark_matches_a_naive_full_walk) {
  dom::Document doc;
  dom::Mutation mut(doc);
  NaiveMark naive;

  // Un arbre à trois niveaux : racine > a > {b, c > d}.
  const dom::NodeId a = mut.create_element("a", {0, 1});  naive.touched(a);
  CHECK(mut.insert_before(doc.root(), a, dom::kNullNode)); naive.touched(a);
  const dom::NodeId b = mut.create_element("b", {1, 2});  naive.touched(b);
  CHECK(mut.insert_before(a, b, dom::kNullNode));          naive.touched(a);
  const dom::NodeId c = mut.create_element("c", {2, 3});  naive.touched(c);
  CHECK(mut.insert_before(a, c, dom::kNullNode));          naive.touched(a);
  const dom::NodeId d = mut.create_text("d", {3, 4});     naive.touched(d);
  CHECK(mut.insert_before(c, d, dom::kNullNode));          naive.touched(c);

  CHECK_EQ(doc.revision(), naive.clock());
  for (dom::NodeId n : all_nodes(doc, doc.root())) {
    CHECK_EQ(doc.subtree_modified(n), naive.subtree(doc, n));
  }

  // Une mutation profonde remonte jusqu'à la racine, et pas plus loin.
  CHECK(mut.append_data(d, "e", {4, 5}));                  naive.touched(d);
  for (dom::NodeId n : all_nodes(doc, doc.root())) {
    CHECK_EQ(doc.subtree_modified(n), naive.subtree(doc, n));
  }
}

// O4, ASSERTION 2 -- LA BORNE DE FINESSE.
// ⚠️ SANS ELLE, UNE IMPLÉMENTATION QUI MARQUE TOUT PASSE L'ASSERTION 1 --
// c'est-à-dire un test qui n'assère rien, le défaut le plus cher du projet.
TEST(web_dom_a_mutation_marks_exactly_the_node_and_its_ancestors) {
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId a = mut.create_element("a", {0, 1});
  CHECK(mut.insert_before(doc.root(), a, dom::kNullNode));
  const dom::NodeId frere = mut.create_element("frere", {1, 2});
  CHECK(mut.insert_before(doc.root(), frere, dom::kNullNode));
  const dom::NodeId b = mut.create_element("b", {2, 3});
  CHECK(mut.insert_before(a, b, dom::kNullNode));
  const dom::NodeId c = mut.create_element("c", {3, 4});
  CHECK(mut.insert_before(b, c, dom::kNullNode));

  const size_t avant = doc.propagation_steps_for_tests();
  CHECK(mut.set_attr(c, "id", "x"));
  const uint64_t rev = doc.revision();

  // EXACTEMENT c et ses ancêtres portent la révision courante.
  for (dom::NodeId n : all_nodes(doc, doc.root())) {
    const bool ancetre = (n == c || n == b || n == a || n == doc.root());
    CHECK_EQ(doc.subtree_modified(n) == rev, ancetre);
  }
  // ET LE COMPTE DE PAS EST EXACTEMENT LA PROFONDEUR : root, a, b, c = 4.
  CHECK_EQ(doc.propagation_steps_for_tests() - avant, depth_of(doc, c));
  CHECK_EQ(depth_of(doc, c), size_t(4));
}

// O4, ASSERTION 3 -- remove() MARQUE L'ANCIEN PARENT, PAS L'ENFANT.
// ⚠️ LE CONTRAT A UN PIÈGE CHER : l'enfant retiré n'a plus de chaîne
// d'ancêtres à remonter. Le marquer laisserait la boîte de l'ancien parent
// PROPRE -- c'est-à-dire LE PARAGRAPHE SUPPRIMÉ QUI RESTE À L'ÉCRAN.
TEST(web_dom_removing_a_child_marks_the_old_parent_not_the_child) {
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId p = mut.create_element("p", {0, 1});
  CHECK(mut.insert_before(doc.root(), p, dom::kNullNode));
  const dom::NodeId t = mut.create_text("x", {1, 2});
  CHECK(mut.insert_before(p, t, dom::kNullNode));

  const uint64_t avant_enfant = doc.subtree_modified(t);
  CHECK(mut.remove(t));
  CHECK_EQ(doc.subtree_modified(p), doc.revision());
  CHECK_EQ(doc.subtree_modified(t), avant_enfant);   // INCHANGÉE
}

// L'ARRÊT ANTICIPÉ A UN PRODUCTEUR, ET IL EN A EXACTEMENT UN : le DÉPLACEMENT,
// qui touche DEUX parents SOUS LA MÊME RÉVISION. Sans le `break`, la seconde
// remontée refait tout le chemin commun jusqu'à la racine.
TEST(web_dom_a_move_stops_early_at_the_common_ancestor) {
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId g = mut.create_element("g", {0, 1});
  CHECK(mut.insert_before(doc.root(), g, dom::kNullNode));
  const dom::NodeId x = mut.create_element("x", {1, 2});
  CHECK(mut.insert_before(g, x, dom::kNullNode));
  const dom::NodeId y = mut.create_element("y", {2, 3});
  CHECK(mut.insert_before(g, y, dom::kNullNode));
  const dom::NodeId t = mut.create_text("t", {3, 4});
  CHECK(mut.insert_before(x, t, dom::kNullNode));

  const size_t avant = doc.propagation_steps_for_tests();
  CHECK(mut.insert_before(y, t, dom::kNullNode));   // DÉPLACEMENT x -> y
  const size_t pas = doc.propagation_steps_for_tests() - avant;

  // x, g, root (3) pour l'ancien parent ; y SEUL (1) pour le nouveau, parce
  // que g et root portent DÉJÀ la révision. Quatre, jamais six.
  CHECK_EQ(pas, size_t(4));
}

// ---------------------------------------------------------------------
// TÂCHE 12 -- LES DEUX GARDES QUE « RIEN NE DISCRIMINAIT » (minors différés
// de la tâche 2, dont le rapport annonçait que leurs mutants SURVIVENT).
// Elles sont discriminées ici, et ce n'étaient pas des équivalences.
// ---------------------------------------------------------------------

// LA QUATRIÈME DE LA FAMILLE DES PRÉCONDITIONS : `insert_before()` validait le
// genre du PARENT et jamais celui de l'ENFANT.
//
// ⚠️ IL ASSERTE L'ÉTAT, PAS LE CODE DE RETOUR. Un cas qui vérifierait
// seulement `!m.insert_before(...)` laisserait passer le vrai dommage -- le
// `Document` qui ACQUIERT un parent et cesse d'être une racine. C'est
// exactement ce qui se produisait : `doc.parent(doc.root())` cessait de rendre
// `nullopt` et le genre du parent devenait `Element`.
TEST(web_dom_the_document_node_is_never_anyones_child) {
  Document d;
  Mutation m(d);
  // ⚠️ LE `div` RESTE DÉTACHÉ, ET C'EST LA MOITIÉ QUI COMPTE. Attaché, il est
  // refusé par le garde de CYCLE (la remontée depuis `div` atteint la racine)
  // et ce cas ne prouverait rien de la précondition de GENRE. Détaché, la
  // remontée ne trouve rien -- c'est exactement la forme que
  // `document.createElement('div')` puis `div.appendChild(document)` produit
  // au J3, et c'est celle que la revue finale a mesurée à `HostStatus::Ok`.
  const NodeId div = m.create_element("div", SourceSpan{});

  CHECK(!m.insert_before(div, d.root(), kNullNode));
  // L'ÉTAT : la racine n'a toujours PAS de parent.
  CHECK(!d.parent(d.root()).has_value());
  // ET LE div n'a pas gagné d'enfant en douce.
  CHECK(!d.first_child(div).has_value());

  // LE SECOND CAS DE LA NORME : un DocumentType n'est enfant QUE du Document.
  const NodeId dt = m.create_doctype("html", "", "", false, SourceSpan{});
  CHECK(!m.insert_before(div, dt, kNullNode));
  CHECK(!d.parent(dt).has_value());
  // ET LE TÉMOIN : sous le Document, il est accepté.
  CHECK(m.insert_before(d.root(), dt, kNullNode));
  CHECK(d.parent(dt).has_value());
}

TEST(web_dom_inserting_a_leaf_under_itself_is_refused) {
  // ⚠️ `if (child == parent) return false;` (mutation.cpp) EST PORTEUSE, et
  // la précondition qui la suit explique pourquoi personne ne s'en
  // apercevait : la remontée `is_ancestor_or_self()` n'est tentée QUE si
  // `child` a au moins un enfant. Un nœud SANS ENFANT inséré sous LUI-MÊME
  // ne rencontre donc AUCUN autre garde -- et sans celui-ci, `detach()`
  // puis le rattachement écrivent `parent.first = child` avec
  // `child.parent = child` : le nœud devient son propre parent, et tout
  // parcours d'arbre (`Document::child_named()`, `ReadingModeBuilder::
  // gather()`) boucle POUR TOUJOURS -- aucun des deux ne consulte
  // `Interrupt`, donc ni Halt::Stopped, ni le budget de 100 ms, ni le
  // superviseur de délai du harnais ne s'appliquent. Même mode d'échec que
  // le constat C1 de la revue de la tâche 2.
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId feuille = mut.create_element("feuille", {0, 1});
  CHECK(mut.insert_before(doc.root(), feuille, dom::kNullNode));
  CHECK(!doc.first_child(feuille).has_value());   // VRAIMENT une feuille

  CHECK(!mut.insert_before(feuille, feuille, dom::kNullNode));
  // ET L'ARBRE N'A PAS BOUGÉ -- la sérialisation, jamais un simple booléen :
  // un refus qui aurait quand même détaché le nœud rendrait `false` en ayant
  // cassé le document.
  CHECK_EQ(serialize_tree(doc, doc.root()), std::string("#document(<feuille>())"));
  CHECK(doc.parent(feuille) == std::optional<dom::NodeId>(doc.root()));
}

TEST(web_dom_destroying_a_late_duplicate_id_leaves_the_first_owner_in_the_table) {
  // ⚠️ `if (it != doc_.ids_.end() && it->second == n)` (Mutation::forget_id)
  // EST PORTEUSE : la table d'identifiants garde LE PREMIER ARRIVÉ (§8.3),
  // donc un SECOND élément qui porte le même `id` n'y entre jamais. Sans la
  // seconde moitié de la garde, détruire ce second élément effacerait
  // l'entrée du PREMIER -- qui est vivant, qui possède légitimement cet
  // identifiant, et qui deviendrait introuvable par `element_by_id()`.
  // Conséquence de production directe : `HtmlPage::row_of_fragment()` rend
  // alors `nullopt`, et un lien `#ancre` défile à zéro au lieu d'aller à
  // l'ancre (§13 : « introuvable -> scroll = 0 »).
  dom::Document doc;
  dom::Mutation mut(doc);
  const dom::NodeId premier = mut.create_element("p", {0, 1});
  CHECK(mut.insert_before(doc.root(), premier, dom::kNullNode));
  CHECK(mut.set_attr(premier, "id", "ancre"));
  const dom::NodeId second = mut.create_element("p", {1, 2});
  CHECK(mut.insert_before(doc.root(), second, dom::kNullNode));
  CHECK(mut.set_attr(second, "id", "ancre"));

  // LE PREMIER ARRIVÉ TIENT LA TABLE, avant comme après.
  CHECK(doc.element_by_id("ancre") == premier);
  CHECK(mut.destroy(second));
  CHECK(!doc.alive(second));
  CHECK(doc.alive(premier));
  CHECK(doc.element_by_id("ancre") == premier);
}
