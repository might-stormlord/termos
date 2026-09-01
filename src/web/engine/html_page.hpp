#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "web/dom/document.hpp"
#include "web/dom/mutation.hpp"
#include "web/engine/halt.hpp"
#include "web/engine/interrupt.hpp"
#include "web/engine/page.hpp"
#include "web/html/parser.hpp"
#include "web/paint/display_list.hpp"
#include "web/paint/reading_mode.hpp"
#include "web/text/decoder.hpp"

namespace sshos::web {

// LE DOCUMENT HTML. Il possède son arbre, son analyseur et sa liste
// d'affichage ; il est le SEUL endroit du moteur qui convertit un `SourcePos`
// en `size_t` et retour (règle R-C2 : aucun type de web/engine n'apparaît dans
// une signature de web/dom ni de web/paint).
//
// ⚠️ LE PARAMÈTRE `charset_label`, AJOUTÉ À LA TÂCHE 3 : la tâche 2 livrait
// `HtmlPage(std::string source, Url base)` parce qu'`Encoding` n'avait qu'une
// valeur et que `decide()` n'existait pas encore -- un paramètre sans lecteur
// aurait été de la surface morte. Il s'insère AU MILIEU, forme définitive
// contre laquelle les tâches 7, 8 et 11 s'écrivent :
//     HtmlPage(std::string source, std::string_view charset_label, Url base);
// `source` et `base` restent PAR VALEUR (les deux sont déplacés dans des
// membres) ; `charset_label` est un string_view : `decide()` le lit une seule
// fois, à la construction, et rien ne le recopie dans un membre -- voir
// maybe_restart_encoding() ci-dessous, qui compare des `text::Encoding`,
// jamais une étiquette de transport.
class HtmlPage : public Page {
 public:
  HtmlPage(std::string source, std::string_view charset_label, Url base);

  // ⚠️ L'ANALYSE VIT DANS layout(), PAS DANS LE CONSTRUCTEUR ET PAS DANS UNE
  // SECONDE VIRTUELLE `advance()`. Le constructeur n'a pas d'Interrupt
  // (apply_response(), renderer.cpp:219, n'en reçoit pas) : y analyser 8 Mio
  // rendrait le J2 ININTERRUPTIBLE et ferait sauter le budget de 100 ms du
  // §14.3 du maître. Et un second virtuel `advance()` plus un second drapeau
  // `needs_parse` doublerait la machine à états de run() sans rien rendre
  // observable au J2.
  [[nodiscard]] Halt layout(uint16_t cols, Interrupt& in) override;
  void paint(Grid& out, uint32_t scroll, uint16_t rows) const override;
  [[nodiscard]] uint32_t height() const override;
  [[nodiscard]] std::string text_in_range(SourcePos a, SourcePos b) const override;
  [[nodiscard]] std::optional<SourcePos> source_at(uint16_t x, uint16_t y,
                                                   uint32_t scroll) const override;

  // POUR LES CAS QUI VÉRIFIENT L'ARBRE PLUTÔT QUE L'ÉCRAN. Suffixé
  // `_for_tests` par la convention du dépôt : le second passage de
  // balayage.py signale une API `_for_tests` que plus aucun test n'appelle.
  [[nodiscard]] const dom::Document& document_for_tests() const { return doc_; }

  // FRÈRE de PlainTextPage::layout_count_for_tests() (page.hpp:135) : il rend
  // le garde `restarted_` de maybe_restart_encoding() discriminé par une
  // ASSERTION plutôt que par le superviseur de délai de tests/main.cpp -- deux
  // <meta charset> tardifs et contradictoires font sinon osciller le moteur
  // indéfiniment, et Interrupt ne peut pas couper une boucle qui PROGRESSE.
  [[nodiscard]] size_t encoding_restarts_for_tests() const { return encoding_restarts_; }

  // LA TAILLE DES OCTETS BRUTS. Suffixée `_for_tests` par la convention du
  // dépôt : son seul lecteur est le cas qui borne un text_in_range() sur tout
  // le document. ⚠️ C'est la taille des octets BRUTS, pas du flux décodé : sur
  // une page windows-1252 les deux diffèrent (chaque octet haut y devient
  // potentiellement deux ou trois octets UTF-8), mais comme borne SUPÉRIEURE
  // d'une plage la première convient toujours (elle majore la seconde).
  [[nodiscard]] size_t source_size_for_tests() const { return src_.size(); }

  // ⚠️ VALEUR PROVISOIRE, NON MESURÉE, ET DÉCLARÉE TELLE. L'argument de
  // `kScanChunk = 4096` (page.cpp:79) NE SE TRANSPORTE PAS : kScanChunk borne
  // un balayage d'indices, kFeedSlice borne une FRONTIÈRE DE REPRISE, et sa
  // valeur décide de ce que la PRODUCTION exerce. À 4096, une fixture de 300
  // octets ne traverse AUCUNE reprise au milieu d'un nom d'attribut ; à 512,
  // chaque page ordinaire en traverse plusieurs. MESURE À LA TÂCHE 5, au
  // protocole de kMaxFileBytes : dix passes, quatre formes de document,
  // MINIMUM ET MAXIMUM RAPPORTÉS SÉPARÉMENT, et le pire intervalle entre deux
  // consultations d'Interrupt. Un budget se juge sur le MAXIMUM. Question
  // ouverte n° 1 du §18.
  static constexpr size_t kFeedSlice = 512;

 private:
  [[nodiscard]] std::string_view next_slice();

  // §6, LE REDÉMARRAGE D'ENCODAGE. Appelée en fin de corps de boucle de
  // layout(), une fois par tour : `restarted_` la rend effectivement
  // active UNE SEULE fois par document, quel que soit le nombre de <meta>
  // tardifs et contradictoires rencontrés ensuite.
  void maybe_restart_encoding();
  // Rebâtit `dec_` et `parser_` À NEUF, remet `fed_`/`parse_done_`/`closed_`
  // à leur valeur de départ et vide `list_` : rien de ce qui a été peint ou
  // analysé sous le mauvais décodeur ne doit survivre.
  void restart_with(text::Encoding e);

  std::string src_;
  // ⚠️ ORDRE DE DÉCLARATION CHARGE-PORTANT : mut_ tient une référence sur doc_,
  // parser_ une sur mut_. L'inverser compile et lit un membre non construit.
  // `dec_`, lui, ne dépend que de `src_` (lu, jamais référencé) : sa position
  // après `parser_` n'a donc aucune incidence sur l'ordre de construction.
  dom::Document doc_;
  dom::Mutation mut_;
  // ⚠️ std::optional, ET C'EST LE REDÉMARRAGE QUI L'EXIGE. HtmlParser tient un
  // jeton partiel, une pile d'éléments ouverts et un tampon dont les décalages
  // viennent d'un AUTRE décodage : les trois se jettent ENSEMBLE ou pas du
  // tout. Il n'est ni copiable-utilement ni assignable (Tokenizer et
  // TreeBuilder y tiennent des références qui ne se rebranchent pas toutes
  // seules à la copie), donc `emplace()` est le seul verbe qui existe pour le
  // remplacer -- jamais une affectation.
  std::optional<html::HtmlParser> parser_;
  text::Decoder dec_;
  paint::DisplayList list_;
  paint::ReadingModeBuilder builder_;
  size_t fed_ = 0;
  bool parse_done_ = false;
  bool closed_ = false;
  uint16_t cols_ = 0;
  // ⚠️ BORNE DE TERMINAISON, PAS PRUDENCE. Voir maybe_restart_encoding() :
  // deux <meta charset> tardifs et contradictoires feraient sinon osciller le
  // moteur entre deux encodages INDÉFINIMENT -- chaque tour consomme,
  // recommence, et Interrupt ne peut pas couper une boucle qui PROGRESSE.
  bool restarted_ = false;
  size_t encoding_restarts_ = 0;
};

}  // namespace sshos::web
