#pragma once

#include <cstdint>
#include <string_view>

#include "web/dom/mutation.hpp"
#include "web/dom/node.hpp"
#include "web/dom/write_outcome.hpp"
#include "web/engine/interrupt.hpp"
#include "web/html/input_stream.hpp"
#include "web/html/tokenizer.hpp"
#include "web/html/tree_builder.hpp"

namespace sshos::web::html {

// ⚠️ QUATRE VALEURS, LE JALON COMPLET, ET LES DEUX DERNIÈRES N'ONT AUCUN
// RAPPORT ENTRE ELLES :
//   - `Interrupted` est un ABANDON DE COURTOISIE. Il POURRAIT continuer ; on
//     lui demande de rendre la main. Il est ICI parce qu'Interrupt existe.
//   - `AwaitingScript` EST UNE SUSPENSION SÉMANTIQUE (tâche 9) : l'analyseur
//     ne peut PAS continuer, quel que soit le temps qu'on lui donne -- les
//     octets suivants n'existent pas encore, un script doit les produire (ou,
//     au J2, rien du tout -- décision 5 de l'utilisateur : suspendre quand
//     même, pour de vrai, sans qu'aucun script ne s'exécute). `-Wswitch
//     -Werror` oblige HtmlPage::layout() (et tout autre switch exhaustif sur
//     ce type) à écrire sa branche. Les deux vivent dans la même énumération
//     précisément pour qu'un lecteur ne puisse pas les confondre sans le voir.
// ⚠️ ORPHELINE DÉCLARÉE N° 9 DU §15.1, ET C'EST UNE BRANCHE, PAS UNE MÉTHODE
// -- donc hors de portée d'`atteignabilite.py`, qui compte des sections et
// jamais des chemins. `NeedInput` EST produit et consommé en production au J2 ;
// ce qui est éteint, c'est son sens de FRONTIÈRE DE RÉSEAU -- « le tokeniseur
// possède un CURSEUR dans un flux qui grandit » plutôt que « il possède le
// document ». Son producteur de production est `web/http` en tronçons, J5a.
// ⚠️ MITIGATION RÉELLE ET FORTE, dite ici pour qu'on ne la redécouvre pas :
// `kFeedSlice` produit cette branche EN PRODUCTION, sur chaque page, et le
// harnais O1 des milliers de fois par exécution. RETIRER CE PARAGRAPHE quand
// les tranches viendront de la socket.
enum class ParseStatus : uint8_t { Done, NeedInput, AwaitingScript, Interrupted };

class HtmlParser {
 public:
  HtmlParser(dom::Mutation& mut, dom::NodeId document_root)
      : tok_(in_), tb_(mut, document_root) {}

  void append(std::string_view utf8) { in_.append(utf8); }
  void close() { in_.close(); }

  // AVANCE AUTANT QUE POSSIBLE : tire des jetons, les donne au constructeur
  // d'arbre, jusqu'à l'une des issues.
  //
  // ⚠️ `pump()` N'EST JAMAIS RÉENTRÉE, et c'est la thèse de tout le module :
  // le tokeniseur n'appelle jamais le constructeur d'arbre, le constructeur
  // d'arbre n'appellera jamais de script. Un script s'exécutera APRÈS son
  // retour, jamais depuis l'intérieur -- c'est ce qui fait de document.write
  // un problème de DONNÉES et non de PILE D'APPELS. Le garde qui rend cette
  // promesse OBSERVABLE (`in_pump_`, `reentry_refusals_for_tests()`) EST posé
  // PAR CETTE TÂCHE (9), avec `document_write()` comme premier -- et seul --
  // chemin qui puisse tenter de rentrer.
  //
  // SUR `Action::RunScript` : `suspended_` se lève, un point d'insertion
  // s'ouvre sur la PILE d'`InputStream` (`push_insertion_point()`), et la
  // fonction REND LA MAIN -- c'est la suspension elle-même. Tant que
  // `resume_after_script()` n'a pas été appelée, un nouvel appel refuse sans
  // consommer un octet (`reentry_refusals_for_tests()` compte ces refus).
  [[nodiscard]] ParseStatus pump(Interrupt& in);

  // L'ACCESSEUR QUE LE REDÉMARRAGE D'ENCODAGE EXIGE (tâche 3) : il gagne son
  // appelant de production ICI, `HtmlPage::maybe_restart_encoding()`, qui lit
  // `tree_builder().discovered_encoding()` à chaque tour de layout().
  [[nodiscard]] const TreeBuilder& tree_builder() const { return tb_; }

  // LA PORTE DE document.write(), branchée sur DomHost::set_write_hook().
  // ⚠️ ORPHELINE DÉCLARÉE (§15.1, n° 2). SON FUTUR APPELANT DE PRODUCTION :
  // `DomHost::call_method(root, "write", …)` -> le crochet posé par
  // `HtmlPage`, au **J3**. INDIFFÉRABLE parce qu'elle porte le retour
  // TERNAIRE (`NoInsertionPoint` = `document.open()` implicite), impossible à
  // rétablir après coup sans toucher chaque liaison écrite d'ici là.
  // ⚠️ RETIRER CE PARAGRAPHE le jour où `web/bind` l'appelle.
  //
  // ⚠️ ELLE PORTE DÉSORMAIS LA GARDE `in_pump_` (tâche 9) : la thèse du §4.5
  // est que `pump()` n'est JAMAIS réentrée, et cette garde la rend
  // OBSERVABLE -- une écriture tentée DEPUIS l'intérieur de `pump()` (ce que
  // ce modèle ne permet à aucun appelant de production de faire aujourd'hui)
  // rend `NoInsertionPoint` au lieu d'écrire au mauvais endroit en silence.
  [[nodiscard]] dom::WriteOutcome document_write(std::string_view utf8);

  // ⚠️ ORPHELINE DÉCLARÉE, MÊME ENTRÉE : lue par le J3 pour distinguer « le
  // document est en cours d'analyse » de « document.open() implicite ».
  [[nodiscard]] bool has_insertion_point() const { return in_.has_insertion_point(); }

  // LE SCRIPT QUE LA DERNIÈRE SUSPENSION PORTE. Valide seulement quand
  // `suspended()` est vrai. ⚠️ ORPHELINE DÉCLARÉE : son appelant de
  // production est `bind::run_script(host_, parser_.pending_script())`,
  // depuis la branche `AwaitingScript` de `HtmlPage::layout()`, au J3 (voir
  // le commentaire sur place, web/engine/html_page.cpp). RETIRER CE
  // PARAGRAPHE le jour où ce chemin existe.
  [[nodiscard]] const PendingScript& pending_script() const;

  // REPREND L'ANALYSE APRÈS UNE SUSPENSION. Dépile le point d'insertion
  // (symétrique de `push_insertion_point()` sur `Action::RunScript`) et
  // revalide la pile d'éléments ouverts contre les poignées mortes qu'un
  // script aurait pu y laisser.
  void resume_after_script();

  // VRAI ENTRE `Action::RunScript` ET `resume_after_script()`.
  // ⚠️ ORPHELINE DÉCLARÉE : aucun appelant de production au J2 --
  // `HtmlPage::layout()` sait déjà qu'il est suspendu par la VALEUR DE
  // RETOUR de `pump()` (`ParseStatus::AwaitingScript`), donc il n'a pas
  // besoin de la redemander. Lecteur plausible : un diagnostic ou une barre
  // d'état qui interrogerait l'état d'une page depuis l'EXTÉRIEUR de la
  // boucle de layout, au J3 ou au-delà. Mesuré : `atteignabilite.py` la
  // rapporte JETÉE (rapport de la tâche 9). RETIRER CE PARAGRAPHE le jour
  // où un appelant de production existe.
  [[nodiscard]] bool suspended() const;

  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR : sans lui,
  // le garde `if (suspended_) { ++reentry_refusals_; … }` de `pump()` n'a
  // AUCUNE propriété observable et son cas ne pourrait rien asserter.
  [[nodiscard]] size_t reentry_refusals_for_tests() const;

 private:
  // ⚠️ L'ORDRE DE DÉCLARATION EST CHARGE-PORTANTE : `tok_` tient une référence
  // sur `in_`, donc `in_` se construit d'abord. L'inverser compile et lit un
  // membre non construit.
  InputStream in_;
  Tokenizer tok_;
  TreeBuilder tb_;
  bool tb_stopped_ = false;
  bool done_ = false;
  // ⚠️ LA SUSPENSION SÉMANTIQUE (tâche 9), ET LES DEUX GARDES QUI LA RENDENT
  // OBSERVABLE. `suspended_` distingue « en cours d'analyse » de « en
  // attente d'un script » ; `in_pump_` distingue « à l'arrêt » de « au
  // milieu d'une passe de pump() » -- posé par RAII dans le corps de
  // pump(), JAMAIS par une affectation en fin de fonction (quatre `return`
  // dans sa boucle, un cinquième au J3). `reentry_refusals_` compte les
  // pompes de trop pendant une suspension : SANS consommer un octet, pour
  // qu'un resume_after_script() oublié devienne VISIBLE au lieu d'un gel
  // silencieux.
  bool suspended_ = false;
  bool in_pump_ = false;
  size_t reentry_refusals_ = 0;
};

}  // namespace sshos::web::html
