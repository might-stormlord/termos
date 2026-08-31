#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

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
// ⚠️ PAS DE PARAMÈTRE `charset` À CETTE TÂCHE, ET C'EST VOLONTAIRE : le §5.2
// écrit `HtmlPage(resp.body, resp.charset, base)`, mais `Encoding` n'a qu'une
// valeur ici et `encoding_from_label()` n'existe pas encore. Un paramètre sans
// lecteur serait de la surface morte dans la tâche même qui existe pour donner
// un appelant à tout. LA TÂCHE 3 L'AJOUTE, avec `decide()`, et
// make_page() gagne alors une ligne -- ce changement d'une ligne ÉTANT la
// preuve de l'appelant.
//
// ⚠️ ET LA SIGNATURE FINALE EST FIXÉE DÈS MAINTENANT, pour que les tâches 7, 8
// et 11 s'écrivent contre elle sans la deviner :
//     HtmlPage(std::string source, std::string_view charset_label, Url base);
// Le paramètre s'insère AU MILIEU. `source` et `base` restent PAR VALEUR (les
// deux sont déplacés dans des membres) ; `charset_label` est un string_view
// parce qu'il n'est que recopié dans un std::string membre.
class HtmlPage : public Page {
 public:
  HtmlPage(std::string source, Url base);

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

  std::string src_;
  // ⚠️ ORDRE DE DÉCLARATION CHARGE-PORTANT : mut_ tient une référence sur doc_,
  // parser_ une sur mut_. L'inverser compile et lit un membre non construit.
  dom::Document doc_;
  dom::Mutation mut_;
  html::HtmlParser parser_;
  text::Decoder dec_;
  paint::DisplayList list_;
  paint::ReadingModeBuilder builder_;
  size_t fed_ = 0;
  bool parse_done_ = false;
  bool closed_ = false;
  uint16_t cols_ = 0;
};

}  // namespace sshos::web
