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
  [[nodiscard]] std::optional<NodeId> parent(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> first_child(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> next_sibling(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> local_name(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> data(NodeId n) const;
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

  // LE DOCTYPE, POSÉ ET LISIBLE. Ses champs exotiques n'ont pas de lecteur
  // avant le mode quirks (J4) -- mais un champ ÉCRIT ET NON LISIBLE serait
  // pire qu'une méthode sans appelant : de la mémoire en écriture seule.
  // ⚠️ `force_quirks()` N'EST PAS ICI : son écrivain est DoctypeToken, que le
  // tokeniseur ne produit qu'à la tâche 6. L'accesseur y arrive AVEC lui, ET
  // AVEC LE CINQUIÈME PARAMÈTRE DE `Mutation::create_doctype()` -- le poser
  // sans ce paramètre ferait de l'accesseur un lecteur de mémoire que rien
  // n'écrit, et le §15.1 n° 11 juge ça PIRE qu'une méthode sans appelant.
  [[nodiscard]] std::optional<NodeId> doctype() const;
  [[nodiscard]] std::optional<std::string_view> doctype_public_id() const;
  [[nodiscard]] std::optional<std::string_view> doctype_system_id() const;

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
  NodeId doctype_ = kNullNode;
  std::string doctype_public_, doctype_system_;
  size_t live_ = 0;

  [[nodiscard]] const Slot* at(NodeId n) const;
  [[nodiscard]] Slot* at(NodeId n);
  [[nodiscard]] NodeId child_named(NodeId parent, std::string_view name) const;
};

}  // namespace sshos::web::dom
