#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "web/dom/node.hpp"
#include "web/url/url.hpp"

namespace sshos::web::dom {

// ⚠️ AUCUNE MÉTHODE PUBLIQUE NON-const, SANS AUCUNE EXCEPTION. Ce n'est pas un
// style, c'est LA mécanique de « il n'existe pas d'autre porte à oublier de
// brancher » : Mutation est le SEUL friend, donc le seul chemin d'écriture,
// donc le seul endroit où une invalidation peut être oubliée (§9, tâche 7). Un
// constructeur d'arbre qui voudrait contourner la porte NE COMPILE PAS.
//
// ⚠️ LES DEUX CONSTRUCTEURS SONT UNE DÉVIATION DÉCLARÉE : le §8.2 de la spec
// n'écrit que `Document()`. `Document(Url)` est ajouté ici parce que la base
// du document doit être posée quelque part et qu'un SETTER public serait
// exactement la seconde porte que la phrase ci-dessus interdit. Un
// constructeur n'est pas une méthode non-const : l'invariant porte sur ce qui
// peut écrire APRÈS construction. Le jour où <base href> arrive (J4), c'est
// Mutation qui gagnera le verbe, jamais Document.
class Document {
 public:
  // ⚠️ ORPHELINE DÉCLARÉE, ET ELLE NE FIGURAIT PAS DANS LA LISTE DU CORPS DE
  // LA TÂCHE 2 : `tools/atteignabilite.py` la sort. Le SEUL constructeur
  // appelé en production est `Document(Url)` (HtmlPage). Celui-ci n'a que des
  // appelants de TEST, et il reste parce que `Document d;` est la forme
  // naturelle d'un cas qui ne parle pas d'URL. Son appelant de production sera
  // le document vide d'`about:blank`, J4. CE COMMENTAIRE DOIT ÊTRE RETIRÉ
  // alors.
  Document();
  explicit Document(Url base);
  Document(const Document&) = delete;
  Document& operator=(const Document&) = delete;

  [[nodiscard]] NodeId root() const { return root_; }

  // index dans les bornes ET génération concordante.
  [[nodiscard]] bool alive(NodeId n) const;

  // TOUS LES LECTEURS RENDENT UN optional ET SONT [[nodiscard]]. Une poignée
  // périmée doit produire une ABSENCE que l'appelant est OBLIGÉ de regarder.
  [[nodiscard]] std::optional<NodeKind> kind(NodeId n) const;
  // ⚠️ ORPHELINE DÉCLARÉE, ABSENTE ELLE AUSSI DE LA LISTE DU CORPS : le mode
  // lecture DESCEND l'arbre (first_child / next_sibling) et ne remonte jamais.
  // Le premier appelant de production qui REMONTE est la résolution du <base>
  // le plus proche puis `element.parentNode` de web/bind, J3. CE COMMENTAIRE
  // DOIT ÊTRE RETIRÉ alors.
  [[nodiscard]] std::optional<NodeId> parent(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> first_child(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> next_sibling(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> local_name(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> data(NodeId n) const;
  // ⚠️ ORPHELINE DÉCLARÉE, ABSENTE ELLE AUSSI DE LA LISTE DU CORPS. Les
  // attributs sont ÉCRITS dès cette tâche (TreeBuilder::accept -> set_attr) et
  // ne sont LUS par personne : le mode lecture du J2 ne consulte ni `id`, ni
  // `href`, ni `class`. Son appelant de production est la résolution d'un
  // a[href] cliqué, TÂCHE 11. CE COMMENTAIRE DOIT ÊTRE RETIRÉ alors.
  [[nodiscard]] std::optional<std::string_view> attr(NodeId n, std::string_view name) const;
  [[nodiscard]] std::optional<SourceSpan> span(NodeId n) const;

  // LES CINQ ACCÈS NOMMÉS -- exactement ceux que web/bind exposera au J3.
  // head() et body() DESCENDENT l'arbre (root -> <html> -> <head>/<body>)
  // plutôt que de mémoriser une poignée : un champ posé à la synthèse
  // mentirait le jour où un script déplace l'élément, et le J2 n'a aucune
  // raison de payer cette dette-là.
  // APPELANTS DE PRODUCTION : body() <- ReadingModeBuilder::rebuild(), dès
  // cette tâche. head(), element_by_id(), title() et base_url() attendent les
  // tâches 11 (<title> dans Status, défilement de fragment, résolution d'un
  // a[href] cliqué) -- ORPHELINES DÉCLARÉES jusque-là, et CES QUATRE LIGNES
  // DOIVENT ÊTRE RETIRÉES quand la tâche 11 les branche.
  [[nodiscard]] NodeId head() const;
  [[nodiscard]] NodeId body() const;
  [[nodiscard]] NodeId element_by_id(std::string_view id) const;
  [[nodiscard]] std::string_view title() const;
  [[nodiscard]] const Url& base_url() const { return base_; }

  // ⚠️ LE GROUPE DOCTYPE A ÉTÉ COUPÉ (constat I4 de la revue), ET C'EST UNE
  // DÉVIATION ASSUMÉE DU BLOC *Produit* DU CORPS DE LA TÂCHE 2. `doctype()`,
  // `doctype_public_id()`, `doctype_system_id()` et leur unique écrivain
  // `Mutation::create_doctype()` formaient un groupe FERMÉ SUR LUI-MÊME : zéro
  // appelant de production ET zéro appelant de test, dans les deux sens. Le
  // corps les défendait par « un champ ÉCRIT ET NON LISIBLE serait pire qu'une
  // méthode sans appelant » -- mais l'argument est CIRCULAIRE quand le champ
  // n'est écrit par personne non plus : le tokeniseur avale `<!…>` dans
  // BogusComment et ne produit aucun DoctypeToken avant la tâche 6.
  //
  // ⚠️ ET LE CORPS PORTAIT DÉJÀ L'ARGUMENT QUI LES CONDAMNE, trois lignes plus
  // haut, à propos de `force_quirks()` : « son écrivain est DoctypeToken, que
  // le tokeniseur ne produit qu'à la tâche 6. L'accesseur y arrive AVEC lui ».
  // C'est mot pour mot le raisonnement qui s'applique aux trois accesseurs
  // écrits juste en dessous.
  //
  // LA TÂCHE 6 LES REPOSE TOUS LES QUATRE D'UN SEUL TENANT, avec
  // `force_quirks()` et le CINQUIÈME PARAMÈTRE de `create_doctype()` -- c'est
  // le paquet que le §15.1 n° 11 décrit, et il n'a de sens qu'entier.

  [[nodiscard]] size_t node_count_for_tests() const { return live_; }

  // LE PLAFOND DE NŒUDS, symétrique de Loader::kMaxFileBytes et pour la même
  // raison : le moteur tourne sous RLIMIT_AS, et kMaxFileBytes (8 Mio) laisse
  // passer ~2,8 M d'éléments à trois octets (`<b>`). PUBLIQUE pour qu'un cas
  // construise une charge EXACTEMENT à la limite.
  static constexpr size_t kMaxNodes = 1u << 20;

 private:
  friend class Mutation;  // LA PORTE UNIQUE

  struct Slot {
    NodeKind kind = NodeKind::Element;
    uint32_t gen = 0;
    NodeId parent, first, last, prev, next;  // `last`/`prev` sont INTERNES :
    std::string name;                        //   dénouer en O(1) les exige,
    std::string data;                        //   rien ne les LIT au J2, donc
    std::vector<Attr> attrs;                 //   aucun accesseur public.
    SourceSpan span;
    bool alive = false;
  };

  // ⚠️ RÉFÉRENCE-STABLE, ET C'EST UNE DÉCISION, PAS UN GOÛT. Un std::deque ne
  // DÉPLACE JAMAIS un créneau existant à l'ajout, donc un string_view rendu
  // par data()/local_name()/attr() survit à la CROISSANCE de l'arène. Avec un
  // std::vector<Slot>, une chaîne SSO se déplace avec le créneau et la vue
  // PEND -- rien en Release, un crash sous ASan au dix-millième nœud,
  // c'est-à-dire seulement sur de vraies pages, au J5a, quand plus personne ne
  // regarde ce fichier. C'est le risque le PLUS PROBABLE de ce jalon, parce
  // que std::vector est le réflexe et que le deque a l'air d'une coquetterie.
  // Cas : web_dom_a_text_view_survives_ten_thousand_insertions (sous ASan).
  std::deque<Slot> slots_;
  std::vector<uint32_t> free_;
  std::unordered_map<std::string, NodeId> ids_;
  Url base_;
  NodeId root_;
  size_t live_ = 0;

  [[nodiscard]] const Slot* at(NodeId n) const;
  [[nodiscard]] Slot* at(NodeId n);
  [[nodiscard]] NodeId child_named(NodeId parent, std::string_view name) const;
};

}  // namespace sshos::web::dom
