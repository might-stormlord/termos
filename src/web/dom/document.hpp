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
  // APPELANT DE PRODUCTION (tâche 8, plus tôt que prévu -- §15.1 du plan de
  // jalon l'attendait de web/bind au J3) : `ReadingModeBuilder::context_of()`
  // (reading_mode.cpp) REMONTE par cet accesseur pour calculer le retrait et
  // le préfixe d'un bloc (ancêtres <li>/<blockquote>) et le rang d'un <li>
  // sous <ol> (son parent).
  [[nodiscard]] std::optional<NodeId> parent(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> first_child(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> next_sibling(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> local_name(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> data(NodeId n) const;
  // APPELANT DE PRODUCTION (tâche 8, plus tôt que prévu -- le §15.1 du plan
  // de jalon l'attendait de la résolution d'un a[href] cliqué, TÂCHE 11) :
  // `ReadingModeBuilder::continuer_rassemblement()` (reading_mode.cpp) lit
  // `href` pour décider si un `<a>` gagne `attr::Underline` -- la tâche 11
  // reste la première à en lire la VALEUR pour la suivre.
  [[nodiscard]] std::optional<std::string_view> attr(NodeId n, std::string_view name) const;
  [[nodiscard]] std::optional<SourceSpan> span(NodeId n) const;

  // LES CINQ ACCÈS NOMMÉS -- exactement ceux que web/bind exposera au J3.
  // head() et body() DESCENDENT l'arbre (root -> <html> -> <head>/<body>)
  // plutôt que de mémoriser une poignée : un champ posé à la synthèse
  // mentirait le jour où un script déplace l'élément, et le J2 n'a aucune
  // raison de payer cette dette-là.
  // APPELANTS DE PRODUCTION : body() <- ReadingModeBuilder::rebuild()
  // (tâche 8). head(), element_by_id() et title() <- HtmlPage::title() et
  // HtmlPage::row_of_fragment() (tâche 11, <title> dans Status et
  // défilement de fragment). base_url() <- HtmlPage::link_at() (tâche 11,
  // résolution d'un a[href] cliqué).
  [[nodiscard]] NodeId head() const;
  [[nodiscard]] NodeId body() const;
  [[nodiscard]] NodeId element_by_id(std::string_view id) const;
  [[nodiscard]] std::string_view title() const;
  [[nodiscard]] const Url& base_url() const { return base_; }

  // ⚠️ LE GROUPE DOCTYPE A ÉTÉ COUPÉ (constat I4 de la revue de la tâche 2),
  // PARCE QU'IL ÉTAIT FERMÉ SUR LUI-MÊME : zéro appelant de production ET zéro
  // appelant de test, dans les deux sens -- le tokeniseur avalait `<!…>` dans
  // BogusComment et ne produisait aucun DoctypeToken. LA TÂCHE 6 EN ROUVRE
  // DEUX DES QUATRE, PAS LES QUATRE : `doctype()` et `force_quirks()`
  // ci-dessous ont désormais un lecteur -- ce cas-ci, et le mode quirks de la
  // cascade au J4. `doctype_public_id()` et `doctype_system_id()` N'EN ONT
  // TOUJOURS AUCUN : ils restent coupés, et c'est un arbitrage explicite du
  // rapport de tâche, pas un oubli.
  //
  // ⚠️ `doctype()` N'EST PAS SEULEMENT « ÉCRIVAIN MAINTENANT, LECTEUR AU
  // J4 » -- ELLE EST PORTANTE (load-bearing) DANS LE CAS QUI EXERCE
  // `force_quirks()` LUI-MÊME : web_html_tree_carries_the_force_quirks_
  // flag_to_the_document fait deux REQUIRE(doc.doctype().has_value()) --
  // sur ses deux premiers blocs, DOCTYPE présent -- PLUS UN CHECK NÉGATIF,
  // CHECK(!doc.doctype().has_value()), sur son 3ᵉ bloc, sans DOCTYPE
  // (tests/test_web_html.cpp:1107). Sans `doctype()`, ce cas ne pourrait pas
  // DISTINGUER « pas de DOCTYPE » (son 3ᵉ bloc, force_quirks() = false par
  // déviation déclarée) de « DOCTYPE présent mais sans force_quirks() » (son
  // 1ᵉʳ bloc, même valeur `false` pour une raison opposée) -- les deux blocs
  // liraient la même chose et le cas complaisant ne discriminerait plus le
  // champ qu'il prétend tester (relecture, tour de correction 1).
  //
  // ⚠️ CECI EST LE POINT DE REPRISE : quand le mode quirks (J4) ou un futur
  // lecteur des identifiants publics/système les réclame, C'EST À CE MOMENT
  // qu'ils reviennent -- avec leur appelant, jamais avant.
  // ⚠️ ORPHELINE DÉCLARÉE N° 11 DU §15.1 (la moitié `Document` de l'entrée) :
  // `atteignabilite.py` la nomme, et aucun `src/` ne la lit -- son lecteur de
  // production est le MODE QUIRKS de la cascade, J4, comme `force_quirks()`
  // plus bas. Elle est VÉRIFIÉE sans être lue, et le §15.1 exige qu'elle
  // existe : « Document DOIT exposer leurs accesseurs, sinon c'est de la
  // mémoire en écriture seule -- un défaut pire qu'une méthode sans
  // appelant ». RETIRER CE PARAGRAPHE le jour où web/css la lit.
  [[nodiscard]] std::optional<NodeId> doctype() const;

  // POSÉ PAR `DoctypeToken::force_quirks` (tokeniseur, tâche 5, sept
  // transitions), ÉCRIT PAR LE CINQUIÈME PARAMÈTRE DE `Mutation::
  // create_doctype()` (tâche 6), ET LU ICI. §15.1 n° 11 : « Document DOIT
  // exposer leurs accesseurs, sinon c'est de la mémoire en écriture seule --
  // un défaut pire qu'une méthode sans appelant ».
  //
  // ⚠️ ORPHELINE DÉCLARÉE : son lecteur de production est le MODE QUIRKS de
  // la cascade, au J4. Elle est VÉRIFIÉE sans être lue -- par
  // web_html_tree_carries_the_force_quirks_flag_to_the_document. CE
  // COMMENTAIRE DOIT ÊTRE RETIRÉ le jour où web/css la lit.
  //
  // ⚠️ `false` QUAND IL N'Y A PAS DE DOCTYPE, et c'est une DÉVIATION
  // DÉCLARÉE : un navigateur conforme met alors la page en quirks. Rien ne le
  // lit avant le J4, et inventer un `true` que personne ne vérifie serait un
  // fait affiché sans producteur.
  [[nodiscard]] bool force_quirks() const { return doctype_force_quirks_; }

  // LES NOMS D'ATTRIBUTS, DANS L'ORDRE DE DOCUMENT.
  //
  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN LECTEUR DE PRODUCTION, et
  // la convention du dépôt est massive (state_for_tests, layout_count_for_tests,
  // node_count_for_tests, propagation_steps_for_tests...). Le §8.4 range
  // `attrs()` parmi ce qui N'EST PAS ÉCRIT au J2 faute de lecteur ; son lecteur
  // de production est `element.attributes`, dans web/bind, au J3. Celui-ci
  // existe pour une raison distincte et bornée : SANS LUI, LA SÉRIALISATION
  // CANONIQUE DE LA FAMILLE html5lib NE PEUT PAS COMPARER LES ATTRIBUTS DU
  // TOUT, et des milliers de cas amont deviendraient des cas de structure
  // seule. Le suffixe fait aussi que le second passage de tools/balayage.py
  // le signalera le jour où plus aucun test ne l'appellera -- ce qu'un
  // `attr_names()` nu ne ferait pas.
  //
  // Contrat de durée de vie, celui du §8.2 : les vues sont valides jusqu'à la
  // prochaine mutation de CE nœud.
  [[nodiscard]] std::vector<std::string_view> attr_names_for_tests(NodeId n) const;

  [[nodiscard]] size_t node_count_for_tests() const { return live_; }

  // LE PLAFOND DE NŒUDS, symétrique de Loader::kMaxFileBytes et pour la même
  // raison : le moteur tourne sous RLIMIT_AS, et kMaxFileBytes (8 Mio) laisse
  // passer ~2,8 M d'éléments à trois octets (`<b>`). PUBLIQUE pour qu'un cas
  // construise une charge EXACTEMENT à la limite.
  static constexpr size_t kMaxNodes = 1u << 20;

  // LA MARQUE DE SALETÉ -- §9. Purement en LECTURE : rien ne se nettoie, donc
  // il n'y a PAS de second écrivain à exposer, donc la promesse du §8.2
  // (« aucune méthode publique non-const ») ne PEUT PAS se casser.
  //
  // ⚠️ PAS DE last_modified(n) PAR NŒUD (décision 7) : ni l'accesseur, ni le
  // champ. 8 octets par nœud, soit 8 Mio au plafond kMaxNodes, pour un
  // consommateur -- l'invalidation par nœud -- qui n'arrive qu'au J4. Sur une
  // FEUILLE, subtree_modified() EST déjà la date de sa propre modification.
  [[nodiscard]] uint64_t revision() const { return revision_; }

  // 0 sur une poignée morte -- une ABSENCE, jamais une date plausible.
  [[nodiscard]] uint64_t subtree_modified(NodeId n) const;

  // LE COÛT, MESURÉ ET NON SUPPOSÉ : O(profondeur) par mutation, soit
  // O(n × profondeur) pour une analyse complète. Lu par
  // web_dom_a_mutation_marks_exactly_the_node_and_its_ancestors, qui en fait
  // la BORNE DE FINESSE de l'oracle O4 -- sans elle, une implémentation qui
  // marque TOUT passe la première assertion.
  [[nodiscard]] size_t propagation_steps_for_tests() const { return propagation_steps_; }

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
    // LA MARQUE MONOTONE ELLE-MÊME -- §9, tâche 7. La révision globale sous
    // laquelle CE NŒUD OU L'UN DE SES DESCENDANTS a été touché en dernier.
    // Écrite EXCLUSIVEMENT par Mutation::touch(), lue par
    // Document::subtree_modified(). Une valeur de recyclage (créneau
    // réutilisé par alloc()) n'a jamais besoin d'être remise à zéro : le
    // premier touch() du nœud neuf porte une révision FRAÎCHE, donc
    // strictement supérieure à toute valeur déjà écrite -- y compris une
    // valeur périmée laissée par l'occupant précédent du créneau.
    uint64_t subtree = 0;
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
  // LE DOCTYPE, ET SES DEUX IDENTIFIANTS EXOTIQUES -- SUR LE Document, PAS
  // DANS LE CRÉNEAU : un doctype est unique par document, deux std::string
  // par NŒUD pour un seul par document seraient du gâchis au plafond
  // kMaxNodes. `doctype_public_` et `doctype_system_` sont ÉCRITS par
  // `Mutation::create_doctype()` (tâche 6, qui reçoit déjà ces deux chaînes
  // du DoctypeToken) mais N'ONT TOUJOURS AUCUN ACCESSEUR : exactement le
  // même arbitrage « vérifié sans être lu » que `DoctypeToken::public_id`/
  // `::system_id` au tokeniseur (tokenizer.hpp) -- poser les deux chaînes
  // maintenant, c'est ne pas avoir à retoucher `create_doctype()` le jour où
  // `doctype_public_id()`/`doctype_system_id()` reviennent avec leur lecteur.
  NodeId doctype_ = kNullNode;
  std::string doctype_public_, doctype_system_;
  bool doctype_force_quirks_ = false;
  size_t live_ = 0;
  // LA MARQUE MONOTONE -- §9, tâche 7. `revision_` s'incrémente PAR
  // MUTATION (pas par touch(), voir mutation.cpp) ; `propagation_steps_`
  // compte les pas de remontée réels, lu par
  // propagation_steps_for_tests() comme borne de finesse de l'oracle O4.
  uint64_t revision_ = 0;
  size_t propagation_steps_ = 0;

  [[nodiscard]] const Slot* at(NodeId n) const;
  [[nodiscard]] Slot* at(NodeId n);
  [[nodiscard]] NodeId child_named(NodeId parent, std::string_view name) const;
};

}  // namespace sshos::web::dom
