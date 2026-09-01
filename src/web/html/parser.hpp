#pragma once

#include <cstdint>
#include <string_view>

#include "web/dom/mutation.hpp"
#include "web/dom/node.hpp"
#include "web/engine/interrupt.hpp"
#include "web/html/input_stream.hpp"
#include "web/html/tokenizer.hpp"
#include "web/html/tree_builder.hpp"

namespace sshos::web::html {

// ⚠️ TROIS VALEURS ICI, QUATRE AU JALON COMPLET, ET LES DEUX QUI MANQUENT N'ONT
// AUCUN RAPPORT ENTRE ELLES :
//   - `Interrupted` est un ABANDON DE COURTOISIE. Il POURRAIT continuer ; on
//     lui demande de rendre la main. Il est ICI parce qu'Interrupt existe.
//   - `AwaitingScript` sera une SUSPENSION SÉMANTIQUE : l'analyseur ne peut
//     PAS continuer, quel que soit le temps qu'on lui donne -- les octets
//     suivants n'existent pas encore, un script doit les produire. Il arrive à
//     la TÂCHE 9, et `-Wswitch -Werror` obligera HtmlPage::layout() à écrire sa
//     branche. Les deux vivront dans la même énumération précisément pour
//     qu'un lecteur ne puisse pas les confondre sans le voir.
enum class ParseStatus : uint8_t { Done, NeedInput, Interrupted };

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
  // promesse OBSERVABLE (`in_pump_`, `reentry_refusals_for_tests()`) arrive
  // avec son producteur, à la tâche 9 : sans document_write(), il n'y a
  // aujourd'hui aucun chemin qui puisse rentrer.
  [[nodiscard]] ParseStatus pump(Interrupt& in);

  // L'ACCESSEUR QUE LE REDÉMARRAGE D'ENCODAGE EXIGE (tâche 3) : il gagne son
  // appelant de production ICI, `HtmlPage::maybe_restart_encoding()`, qui lit
  // `tree_builder().discovered_encoding()` à chaque tour de layout().
  [[nodiscard]] const TreeBuilder& tree_builder() const { return tb_; }

 private:
  // ⚠️ L'ORDRE DE DÉCLARATION EST CHARGE-PORTANTE : `tok_` tient une référence
  // sur `in_`, donc `in_` se construit d'abord. L'inverser compile et lit un
  // membre non construit.
  InputStream in_;
  Tokenizer tok_;
  TreeBuilder tb_;
  bool tb_stopped_ = false;
  bool done_ = false;
};

}  // namespace sshos::web::html
