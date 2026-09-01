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

  // LES TROIS VIRTUELLES DE LA TÂCHE 11 -- voir leur contrat sur `Page`
  // (page.hpp). link_at() remonte par Document::parent() jusqu'au premier
  // ancêtre portant un `href` (rend cliquable un <strong> à l'intérieur
  // d'un <a>) ; row_of_fragment() traverse la liste d'affichage à la
  // recherche de la première rangée dont un segment atteint le décalage
  // source de l'élément ciblé ; title() délègue à Document::title().
  [[nodiscard]] LinkHit link_at(uint16_t x, uint16_t y,
                                           uint32_t scroll) const override;
  [[nodiscard]] std::optional<uint32_t> row_of_fragment(std::string_view id) const override;
  [[nodiscard]] std::string_view title() const override;

  // POUR LES CAS QUI VÉRIFIENT L'ARBRE PLUTÔT QUE L'ÉCRAN. Suffixé
  // `_for_tests` par la convention du dépôt : le second passage de
  // balayage.py signale une API `_for_tests` que plus aucun test n'appelle.
  [[nodiscard]] const dom::Document& document_for_tests() const { return doc_; }

  // FRÈRE EXACT de PlainTextPage::layout_count_for_tests() (page.hpp:135) : il
  // rend observable la propriété qui décide de tout ce fichier -- un
  // DÉFILEMENT (paint() seul, à scroll variable) ne le fait JAMAIS bouger.
  [[nodiscard]] uint32_t blocks_rebuilt_for_tests() const {
    return list_.blocks_rebuilt_for_tests();
  }

  // FRÈRE de PlainTextPage::layout_count_for_tests() : il rend le garde
  // `restarted_` de maybe_restart_encoding() discriminé par une ASSERTION
  // plutôt que par le superviseur de délai de tests/main.cpp.
  //
  // ⚠️ ET IL NE SUFFIT PAS SEUL -- CE PARAGRAPHE DISAIT LE CONTRAIRE. Une
  // boucle éternelle n'atteint JAMAIS l'assertion qui suit : il faut AUSSI
  // une `Interrupt` armée pour la transformer en `Halt::Stopped`. C'est ce
  // que fait web_page_html_two_metas_that_swap_places_between_passes_still_
  // terminate, et c'est le seul cas qui discrimine réellement ce garde --
  // celui qui était nommé sur place ne le faisait pas (voir html_page.cpp).
  [[nodiscard]] size_t encoding_restarts_for_tests() const { return encoding_restarts_; }

  // LA TAILLE DES OCTETS BRUTS. Suffixée `_for_tests` par la convention du
  // dépôt : son seul lecteur est le cas qui borne un text_in_range() sur tout
  // le document. ⚠️ C'est la taille des octets BRUTS, pas du flux décodé : sur
  // une page windows-1252 les deux diffèrent (chaque octet haut y devient
  // potentiellement deux ou trois octets UTF-8), mais comme borne SUPÉRIEURE
  // d'une plage la première convient toujours (elle majore la seconde).
  [[nodiscard]] size_t source_size_for_tests() const { return src_.size(); }

  // LA TRANCHE D'ALIMENTATION DE L'ANALYSEUR (§7.6).
  //
  // ⚠️ CHERCHER LE PLUS PETIT ACCEPTABLE, PAS LE PLUS GRAND, et l'argument de
  // kScanChunk = 4096 (page.cpp:79) NE SE TRANSPORTE PAS : kScanChunk borne
  // un BALAYAGE D'INDICES, kFeedSlice borne une FRONTIÈRE DE REPRISE, et sa
  // valeur décide de ce que la PRODUCTION exerce. À 4096, une fixture de 300
  // octets ne traverse AUCUNE reprise au milieu d'un nom d'attribut ; à 256 ou
  // 512, chaque page ordinaire en traverse plusieurs.
  //
  // MESURÉ (tâche 5), protocole de kMaxFileBytes : dix passes, quatre formes
  // de 1 Mio, MINIMUM ET MAXIMUM RAPPORTÉS SÉPARÉMENT, plus le pire intervalle
  // entre deux consultations d'Interrupt. Rejouable :
  //     TERMOS_MESURE_FEEDSLICE=1 ./build-release/termos_tests web_html_feedslice
  //
  // RÈGLE DE CHOIX, ÉCRITE AVANT DE REGARDER LES CHIFFRES (voir tests/
  // test_web_html_bench.cpp) : la PLUS PETITE tranche dont (a) le MAXIMUM de
  // temps total, PAR FORME, reste à moins de 5 % du maximum de CETTE FORME à
  // la tranche « un bloc », sur les QUATRE formes, et (b) le MAXIMUM de pire
  // intervalle reste sous les 100 ms du §14.3 du maître. Un budget se juge sur
  // le maximum.
  //
  // ⚠️ CE QUE LA MESURE A VRAIMENT MONTRÉ : la colonne « pire intervalle »
  // tient (a) haut la main -- moins de 7 ms mesurés sur toute tranche
  // découpée, contre 100 ms de budget et 15 à 32 ms pour « un bloc » lui-même
  // (c'est justement l'écart que kFeedSlice existe pour fermer : sans
  // découpage, le premier poll() n'arrive qu'APRÈS le décodage ET la
  // tokenisation du Mio entier). La colonne « temps total », elle, est BIEN
  // PLUS BRUYANTE que « pire intervalle » d'une passe à l'autre sur cette
  // machine -- le maximum de la forme « prose + entités » à la tranche « un
  // bloc » est passé de 289,7 ms à 407,4 ms d'une mesure à l'autre, dix
  // minutes plus tard, sans qu'aucun code n'ait changé. Deux mesures
  // indépendantes, table pour table (forme, tranche, min-max ms totaux,
  // min-max ms de pire intervalle) :
  //
  //   MESURE 1 (charge faible, load average ~1.1 sur 12 coeurs) :
  //   forme                              tranche  total ms      pire interv. ms
  //   -----------------------------------------------------------------------
  //   prose + entites                       128   205.3- 315.3     0.30-  3.94
  //   prose + entites                       256   268.9- 322.9     0.54-  3.92
  //   prose + entites                       512   256.7- 297.0     1.26-  6.73
  //   prose + entites                      1024   239.6- 337.1     1.17-  4.12
  //   prose + entites                      4096   236.8- 279.7     0.22-  4.25
  //   prose + entites                         0   247.2- 289.7    16.93- 26.14
  //   un seul <style> (RAWTEXT)             128   162.3- 230.8     0.40-  3.78
  //   un seul <style> (RAWTEXT)             256   147.0- 264.2     0.25-  4.79
  //   un seul <style> (RAWTEXT)             512   171.9- 218.0     0.47-  4.10
  //   un seul <style> (RAWTEXT)            1024   156.6- 212.6     0.36-  3.96
  //   un seul <style> (RAWTEXT)            4096   146.9- 217.1     0.35-  3.86
  //   un seul <style> (RAWTEXT)               0   163.1- 197.4    17.06- 20.39
  //   balise a milliers d'attributs         128    43.8-  53.8     0.28-  3.81
  //   balise a milliers d'attributs         256    44.1-  55.4     0.26-  3.67
  //   balise a milliers d'attributs         512    44.6-  65.2     0.27-  3.95
  //   balise a milliers d'attributs        1024    40.2-  63.7     0.27-  3.57
  //   balise a milliers d'attributs        4096    43.5-  64.6     0.31-  4.05
  //   balise a milliers d'attributs           0    43.7-  59.2    17.09- 28.15
  //   un seul commentaire                   128    39.0-  45.3     0.21-  1.14
  //   un seul commentaire                   256    40.7-  65.3     0.20-  4.05
  //   un seul commentaire                   512    38.5-  50.6     0.22-  2.90
  //   un seul commentaire                  1024    38.4-  47.6     0.22-  3.51
  //   un seul commentaire                  4096    39.0-  47.4     0.26-  3.63
  //   un seul commentaire                     0    42.5-  52.1    17.37- 24.57
  //
  //   MESURE 2 (dix minutes plus tard, meme machine, load average ~1.1-2.0) :
  //   forme                              tranche  total ms      pire interv. ms
  //   -----------------------------------------------------------------------
  //   prose + entites                       128   254.4- 296.0     0.27-  3.89
  //   prose + entites                       256   251.1- 300.2     1.18-  4.00
  //   prose + entites                       512   229.4- 322.0     0.38-  3.99
  //   prose + entites                      1024   265.4- 331.8     0.41-  4.14
  //   prose + entites                      4096   251.4- 297.0     0.34-  3.95
  //   prose + entites                         0   238.6- 407.4    15.52- 32.34
  //   un seul <style> (RAWTEXT)             128   174.0- 223.5     0.43-  3.64
  //   un seul <style> (RAWTEXT)             256   173.2- 269.2     0.26-  4.01
  //   un seul <style> (RAWTEXT)             512   165.4- 226.6     0.28-  1.24
  //   un seul <style> (RAWTEXT)            1024   148.2- 202.5     0.26-  3.92
  //   un seul <style> (RAWTEXT)            4096   167.3- 216.1     0.31-  3.86
  //   un seul <style> (RAWTEXT)               0   176.6- 219.6    16.80- 27.59
  //   balise a milliers d'attributs         128    40.5-  70.9     0.28-  5.99
  //   balise a milliers d'attributs         256    35.4-  56.1     0.25-  1.15
  //   balise a milliers d'attributs         512    36.2-  52.9     0.26-  3.44
  //   balise a milliers d'attributs        1024    36.8-  61.6     0.27-  4.06
  //   balise a milliers d'attributs        4096    45.5-  66.1     0.37-  3.11
  //   balise a milliers d'attributs           0    42.4-  57.4    15.21- 24.90
  //   un seul commentaire                   128    36.9-  68.1     0.21-  0.50
  //   un seul commentaire                   256    28.5-  51.3     0.22-  3.92
  //   un seul commentaire                   512    31.4-  48.1     0.22-  1.37
  //   un seul commentaire                  1024    35.4-  59.0     0.22-  1.53
  //   un seul commentaire                  4096    35.6-  60.3     0.29-  4.13
  //   un seul commentaire                     0    36.6-  48.7    17.10- 22.85
  //
  // ⚠️ CORRIGÉ APRÈS RELECTURE (tour 1) : une première rédaction affirmait que
  // 512 n'était « jamais exclue » par (a). C'était FAUX -- vérifié en
  // recalculant sur CE tableau : mesure 1, forme « attributs », le seuil est
  // 59,2 * 1,05 = 62,16 ms, et 512 y mesure 65,2 ms. EXCLUE, comme le montre
  // le score forme par forme, mesure par mesure (8 cases : 4 formes x 2
  // mesures, ✓ = reste sous 105 % du maximum de « un bloc » CETTE forme CETTE
  // mesure) :
  //
  //   tranche   M1 prose  M1 style  M1 attr  M1 comment  M2 prose  M2 style  M2 attr  M2 comment  score
  //   ------------------------------------------------------------------------------------------------
  //   128          ✗         ✗         ✓         ✓          ✓         ✓         ✗         ✗        4/8
  //   256          ✗         ✗         ✓         ✗          ✓         ✗         ✓         ✗        3/8
  //   512          ✓         ✗         ✗         ✓          ✓         ✓         ✓         ✓        6/8
  //   1024         ✗         ✗         ✗         ✓          ✓         ✓         ✗         ✗        3/8
  //   4096         ✓         ✗         ✗         ✓          ✓         ✓         ✗         ✗        4/8
  //
  // AUCUNE tranche n'atteint 8/8 : le bruit de mesure (jusqu'à 40 % d'écart
  // sur LE MÊME couple forme/tranche, dix minutes d'écart, machine partagée)
  // dépasse par endroits la fenêtre de 5 % elle-même, et aucune tranche fixe
  // ne peut satisfaire une règle plus stricte que son propre bruit -- la
  // forme <style> à elle seule exclut TOUTES les tranches en mesure 1. Ceci
  // dit honnêtement : la règle (a), appliquée à la lettre, ne départage pas
  // proprement sous ce bruit. 512 reste le choix le mieux soutenu, pas le
  // seul licite : SEUL candidat à passer les QUATRE formes d'une mesure
  // complète (mesure 2), et SEUL à obtenir 6/8 -- le second meilleur score
  // (128 et 4096) plafonne à 4/8. Combiné à (b), qu'elle satisfait avec une
  // marge de plus de 14x (6,73 ms mesurés au pire, sous 100 ms) dans les deux
  // mesures, et au fait que les tranches plus grandes (1024, 4096) n'ap-
  // portent aucun gain mesurable tout en laissant passer plus de pages
  // ordinaires sans reprise (§ ci-dessus), 512 est le meilleur DÉPARTAGE
  // disponible -- pas une valeur qui « passe » la règle au sens strict, mais
  // celle qu'aucune mesure ne vient jamais contredire par une marge franche.
  // Ce n'était pas la conclusion écrite d'avance : le §18 (question ouverte
  // n° 1) demandait exactement cette vérification pour que 512 ne devienne
  // pas un fait par répétition sans avoir été mesuré, et la mesure a montré
  // que la question était plus fine qu'un simple pass/fail.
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
