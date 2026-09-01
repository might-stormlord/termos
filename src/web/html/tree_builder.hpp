#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "web/dom/mutation.hpp"
#include "web/dom/node.hpp"
#include "web/html/tokenizer.hpp"
#include "web/text/sniff.hpp"

namespace sshos::web::html {

// LE SCRIPT QUE `TreeBuilder` VIENT DE RENCONTRER, ET QUE PERSONNE N'EXÉCUTE
// AU J2 (décision 5 de l'utilisateur -- suspendre quand même, pour de vrai).
struct PendingScript {
  // ⚠️ ORPHELINE DÉCLARÉE N° 12 DU §15.1 -- UN CHAMP, PAS UNE MÉTHODE, donc
  // hors de portée d'`atteignabilite.py`, qui compte des SECTIONS. La boucle
  // du J2 lit `text` et `offset` pour compter ; elle ne lit JAMAIS `element`.
  // Son lecteur de production est `bind::run_script()` -> `document.currentScript`
  // et le nœud sous lequel `document.write` réinsère, au J3. Indifférable :
  // l'information n'existe qu'à l'instant où le script est rencontré, et la
  // pile d'éléments ouverts est revalidée entre-temps. RETIRER CE PARAGRAPHE
  // le jour où web/bind le lit.
  dom::NodeId element;   // le <script> DÉJÀ inséré dans l'arbre
  std::string text;      // son contenu textuel
  // ⚠️ ORPHELINE DÉCLARÉE N° 10 DU §15.1 -- UN CHAMP, hors de portée de
  // l'outil pour la même raison qu'`element`. TOUJOURS VIDE au J2 : PORTÉ,
  // jamais suivi. L'omettre ferait qu'un `<script src>` deviendrait
  // indistinguable d'un `<script>` vide -- un silence là où la doctrine du
  // module exige un refus nommé. Son lecteur de production est le chargement
  // d'un script externe, J5a. RETIRER CE PARAGRAPHE ce jour-là.
  std::string src;       // l'attribut src ; TOUJOURS VIDE au J2 (§14.2, J5a)
  size_t offset = 0;
};

// ⚠️ IL REÇOIT UNE `Mutation`, PAS UN `Document`. C'est ce qui rend « web/dom
// ne connaît pas web/html » STRUCTUREL : le constructeur d'arbre n'a
// littéralement pas d'autre verbe à sa disposition que ceux que JavaScript
// aura au J3.
//
// ⚠️ CE CONSTRUCTEUR D'ARBRE EST ÉCRIT POUR ÊTRE REMPLACÉ, PAS ÉTENDU. Il n'a
// NI les 23 modes d'insertion, NI l'algorithme d'adoption, NI la liste
// d'éléments de mise en forme actifs, NI le foster parenting (décision 1) :
// ceux-là arrivent au J5a, avec de vraies pages. Il ne parle au DOM que par
// Mutation et au tokeniseur que par les jetons. SI CETTE RÉÉCRITURE TOUCHE
// Document, Mutation, InputStream OU HostObject, C'EST QUE LA COUTURE ÉTAIT
// MAUVAISE.
//
// ⚠️ IL PORTE DÉSORMAIS LES SIX RÈGLES DE RÉCUPÉRATION DU §7.4, EN ENTIER :
// la 1 (synthèse de html/head/body), la 2 (les quatorze éléments vides), la 3
// (les trois auto-fermetures -- <li>, <p>, <h1>..<h6> -- avec leur borne de
// portée), la 4 (balise fermante orpheline jetée, ou dépilement jusqu'à elle
// incluse), la 5 (élément inconnu = conteneur générique) et la 6 (dépilement
// à EOF, aucun nœud jeté). Ce que ces six règles NE FONT PAS -- l'algorithme
// d'adoption, le foster parenting, le contenu étranger -- reste un manque
// DÉCLARÉ, nommé un par un dans la liste d'exclusion de
// tests/test_web_html5lib.cpp, et c'est le jalon J5a qui les apporte.
class TreeBuilder {
 public:
  TreeBuilder(dom::Mutation& mut, dom::NodeId document_root) : mut_(mut), root_(document_root) {}

  // ⚠️ QUATRE VALEURS, LE JALON COMPLET. `SwitchTokenizer` est produite depuis
  // la tâche 6 (RAWTEXT sur <style>/<xmp>, RCDATA sur <title>/<textarea>,
  // ScriptData sur <script>, Plaintext sur <plaintext>) ; `RunScript` arrive
  // À CETTE TÂCHE (9), posée par `on(const EndTagToken&)` quand `</script>`
  // referme un `<script>` reconnu -- et c'est `-Wswitch -Werror` chez
  // `HtmlParser::pump()` qui a rendu son ajout impossible à oublier.
  enum class Action : uint8_t {
    Continue,        // rien de particulier
    Stop,            // </html> traité : plus rien n'entre dans l'arbre
    SwitchTokenizer, // le tokeniseur doit changer de mode de contenu
    RunScript,       // </script> reconnu : PendingScript est prêt, pump() suspend
  };

  [[nodiscard]] Action accept(const Token& t);

  // LE SCRIPT EN ATTENTE, POSÉ PAR `on(const EndTagToken&)` SUR `</script>`,
  // ET LU UNE SEULE FOIS : `HtmlParser::pump()` reçoit `Action::RunScript`
  // dans la MÊME passe où il est posé, avant tout autre jeton -- il n'est
  // donc jamais écrasé avant d'avoir été lu.
  //
  // ⚠️ ORPHELINE DÉCLARÉE : aucun chemin de PRODUCTION ne la lit au J2 --
  // aucun script ne s'exécute avant le J3. Son appelant de production est
  // `bind::run_script(host_, parser_.pending_script())`, appelé depuis la
  // branche `AwaitingScript` de `HtmlPage::layout()` (web/engine/html_page.cpp,
  // commentaire sur place) une fois le moteur JavaScript livré. RETIRER CE
  // PARAGRAPHE le jour où ce chemin existe.
  [[nodiscard]] const PendingScript& pending_script() const;

  // <meta charset> DÉCOUVERT AU-DELÀ DU PRÉ-BALAYAGE de kSniffBytes (§6).
  // ⚠️ AU-DELÀ SEULEMENT, ET C'EST LA MOITIÉ DU CONTRAT : dans les
  // kSniffBytes, text::decide() l'a DÉJÀ lu et le décodeur est déjà le bon --
  // le signaler ferait redémarrer le moteur pour arriver au même encodage --
  // une reconstruction complète de l'arbre, pour rien, sur chaque page
  // ordinaire, qui porte justement son <meta> en tête.
  // ⚠️ ET LE PREMIER GAGNE : deux <meta> tardifs contradictoires ne font pas
  // osciller cette valeur. La borne de terminaison vit tout de même chez
  // l'appelant (`HtmlPage::restarted_`), parce que c'est LUI qui boucle.
  [[nodiscard]] std::optional<text::Encoding> discovered_encoding() const {
    return discovered_;
  }

  // LES DEUX LECTEURS D'`Action::SwitchTokenizer`, POSÉS PAR `switch_to()`.
  // Le seul appelant de production des deux est `HtmlParser::pump()`, sur
  // l'issue `SwitchTokenizer` : `tok.set_content_mode(tb.requested_mode(),
  // tb.requested_end_tag())`.
  [[nodiscard]] ContentMode requested_mode() const { return requested_; }
  [[nodiscard]] std::string_view requested_end_tag() const { return requested_end_tag_; }

  // LA REVALIDATION DE LA PILE D'ÉLÉMENTS OUVERTS : dépile les poignées MORTES
  // depuis le sommet. Elle vit ici, et nulle part ailleurs, parce que c'est
  // cette classe qui possède `open_` et ses invariants (§7.4, §8.4).
  //
  // APPELANT DE PRODUCTION (tâche 9) : `HtmlParser::resume_after_script()`,
  // appelée sur CHAQUE reprise -- pas seulement quand un nœud est réellement
  // mort.
  //
  // ⚠️ SA BRANCHE DISCRIMINANTE RESTE ÉTEINTE EN PRODUCTION AU J2 : seul un
  // script qui fait `document.write` ET `parentNode.removeChild(this)` peut
  // retirer un élément que la pile tient encore, et aucun script ne
  // s'exécute avant le J3. La méthode EST appelée en production ; sa branche
  // intéressante (dépiler un nœud mort) ne l'est pas -- seul le cas direct
  // web_html_tree_revalidate_pops_the_dead_handles_only (tâche 6) la couvre.
  // Sans elle au J3, un script qui fait ces deux choses insère la suite du
  // document sous un nœud DÉTACHÉ, silencieusement. §15.1 n° 8.
  void revalidate_open_elements();

  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR. Sans lui,
  // `revalidate_open_elements()` n'a AUCUNE propriété observable et son cas
  // ne pourrait rien asserter.
  [[nodiscard]] size_t open_elements_for_tests() const;

  // LE PLAFOND DE PROFONDEUR DE L'ARBRE -- ET C'EST UNE BORNE DE COÛT, PAS UN
  // GOÛT DE MISE EN FORME.
  //
  // ⚠️ CE QU'IL BORNE, MESURÉ. `Mutation::touch()` remonte la chaîne
  // d'ancêtres à CHAQUE insertion (web/dom/mutation.cpp, §9) : bâtir une
  // chaîne de profondeur n coûte donc O(n²). Mesuré sur cet arbre, par le
  // vrai `HtmlParser`, AVANT ce plafond :
  //     <b> x  2 000  (6 Ko)   ->     28,6 ms,       2 009 012 pas
  //     <b> x  5 000  (15 Ko)  ->    174,2 ms,      12 522 512 pas
  //     <b> x 10 000  (30 Ko)  ->    868,3 ms,      50 045 012 pas
  //     <b> x 20 000  (60 Ko)  ->  3 423,1 ms,     200 090 012 pas
  // soit exactement n²/2 pas, et 94,5 s pour les 240 Ko de la mesure de la
  // revue finale. Rien, en amont, ne bornait la profondeur : ni
  // `Loader::kMaxFileBytes` (8 Mio), ni `Document::kMaxNodes` (2^20), ni
  // cette pile. AUCUN document ordinaire ne dépasse quelques dizaines de
  // niveaux ; 60 Ko de `<b>` imbriqués coûtaient 3,4 s.
  //
  // ⚠️ CE N'EST PAS UNE INVENTION LOCALE : Blink porte la même borne
  // (`kMaximumHTMLParserDOMTreeDepth`, 512) et le même remède -- l'élément
  // excédentaire est CRÉÉ et RATTACHÉ à l'ancêtre du plafond, jamais jeté.
  // Le contenu ne se perd donc pas : il s'APLATIT. La norme WHATWG ne fixe
  // aucune profondeur ; c'est un écart assumé, identique à celui de tous les
  // navigateurs réels.
  //
  // ⚠️ CE QU'IL NE FAIT PAS, ET IL FAUT LE DIRE. Le coût par insertion reste
  // O(profondeur) : un document adverse qui ouvre et referme sans cesse
  // kMaxProfondeur niveaux paie toujours `nombre de balises x plafond`. Le
  // retirer VRAIMENT demanderait que `touch()` s'arrête au premier ancêtre
  // déjà marqué DEPUIS LA DERNIÈRE LECTURE -- donc une barrière de lecture
  // que ni `Document` (aucune méthode publique non-const) ni `web/paint`
  // (qui ne tient pas la porte d'écriture) ne peuvent poser aujourd'hui sans
  // ouvrir un défaut de PÉREMPTION SILENCIEUSE. Ce plafond borne le coût
  // par un facteur constant ; il ne change pas la classe de complexité.
  // Cas : web_html_tree_a_very_deep_document_stays_under_the_depth_ceiling,
  //       web_dom_a_deep_document_does_not_pay_the_square_of_its_size.
  static constexpr size_t kMaxProfondeur = 256;

 private:
  // ⚠️ LA PILE PORTE LE NOM, PAS SEULEMENT LA POIGNÉE. Le §7.4 écrit
  // `std::vector<dom::NodeId> open_` ; c'est inimplémentable, et pour une
  // raison qui est DANS le même §7.4 : ce constructeur d'arbre reçoit une
  // `Mutation`, PAS un `Document`, donc il n'a AUCUN lecteur du DOM et ne
  // peut pas relire local_name() d'un élément qu'il vient d'insérer. Les
  // règles 3 et 4 sont toutes deux des recherches PAR NOM dans cette pile.
  // Membre privé : la correction est locale à ce fichier.
  struct OpenElement { dom::NodeId id; std::string name; };

  [[nodiscard]] dom::NodeId current() const;

  // LE POINT D'INSERTION RÉEL -- `current()` TANT QUE L'ARBRE RESTE SOUS LE
  // PLAFOND DE PROFONDEUR, l'ancêtre du plafond au-delà. Voir kMaxProfondeur.
  [[nodiscard]] dom::NodeId point_d_insertion() const;

  dom::NodeId ensure_html(dom::SourceSpan sp);
  dom::NodeId ensure_head(dom::SourceSpan sp);
  dom::NodeId ensure_body(dom::SourceSpan sp);
  void close_open(std::string_view name);       // règle 3
  void close_open_heading();                    // règle 3, h1..h6
  void append_char(const CharacterToken& c);
  void note_encoding(const StartTagToken& t);
  Action switch_to(ContentMode m, std::string_view end_tag);

  Action on(const DoctypeToken& t);
  Action on(const StartTagToken& t);
  Action on(const EndTagToken& t);
  Action on(const CommentToken& t);
  Action on(const CharacterToken& t);
  Action on(const EofToken& t);

  dom::Mutation& mut_;
  dom::NodeId root_;
  std::vector<OpenElement> open_;

  dom::NodeId html_ = dom::kNullNode, head_ = dom::kNullNode, body_ = dom::kNullNode;
  bool body_open_ = false;
  // LE DERNIER NŒUD Text OUVERT, pour que mille CharacterToken fassent UN
  // nœud (Mutation::append_data, §8.3). Il est REMIS À kNullNode par tout
  // gestionnaire de jeton qui change RÉELLEMENT `current()` -- DoctypeToken,
  // CommentToken, et les branches de StartTagToken/EndTagToken qui insèrent,
  // dépilent ou empilent quelque chose.
  //
  // ⚠️ PAS INCONDITIONNELLEMENT SUR TOUTE BALISE FERMANTE, ET C'EST UNE
  // CORRECTION DE CETTE TÂCHE : une balise fermante JETÉE SANS BRUIT (RÈGLE
  // 4, rien ne correspond dans la pile) NE CHANGE PAS `current()`, donc ne
  // doit PAS couper le nœud Text en cours -- exactement la sémantique de
  // « insert a character » de la norme (WHATWG §13.2.6.1), qui ne regarde que
  // le DERNIER ENFANT du point d'insertion, jamais les jetons traités
  // entretemps. Cas : web_html_tree_end_tags_are_dropped_or_pop_through,
  // première assertion (« a</div>b » doit rester UN SEUL nœud "ab").
  dom::NodeId text_run_ = dom::kNullNode;
  ContentMode requested_ = ContentMode::Data;
  std::string requested_end_tag_;
  std::optional<text::Encoding> discovered_;

  // L'ÉTAT D'UN <script> EN COURS DE TOKENISATION (tâche 9) : `script_element_`
  // est valide entre le StartTagToken qui l'ouvre et le EndTagToken qui le
  // referme, JAMAIS plus longtemps -- c'est ce qui garde on(CharacterToken)
  // capable de distinguer « je suis dans un script » de « je ne le suis
  // plus » sans consulter `open_.back()` deux fois.
  dom::NodeId script_element_ = dom::kNullNode;
  std::string script_text_;
  std::string script_src_;
  size_t script_offset_ = 0;
  PendingScript pending_;
};

}  // namespace sshos::web::html
