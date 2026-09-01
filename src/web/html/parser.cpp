#include "web/html/parser.hpp"

namespace sshos::web::html {

ParseStatus HtmlParser::pump(Interrupt& in) {
  if (done_) return ParseStatus::Done;
  for (;;) {
    Token t;
    switch (tok_.next(t, in)) {
      case Yield::Token:
        // APRÈS `</html>`, LES JETONS SONT ENCORE TIRÉS MAIS PLUS DONNÉS À
        // L'ARBRE : il faut aller jusqu'à l'EofToken pour que le flux se
        // termine, et le tokeniseur reste la seule autorité sur la fin.
        //
        // ⚠️ `switch` SUR `Action`, ET PAS UN `if` : c'est ce qui donne son
        // sens à la phrase du plan de jalon (§ Décisions transverses n° 4)
        // -- « le garde : -Wswitch -Werror chez HtmlParser::pump() ». Un
        // simple `== Action::Stop` compilerait toujours, en silence, le jour
        // où la tâche 9 ajoute `RunScript` -- exactement le défaut que ce
        // garde existe pour interdire.
        if (!tb_stopped_) {
          switch (tb_.accept(t)) {
            case TreeBuilder::Action::Continue:
              break;
            case TreeBuilder::Action::SwitchTokenizer:
              // LE SEUL APPELANT DE PRODUCTION DE `requested_mode()` /
              // `requested_end_tag()` : sans cette ligne, `TreeBuilder`
              // produirait `SwitchTokenizer` mais rien ne le consommerait,
              // et <title>/<style>/<script>/<textarea>/<xmp>/<plaintext>
              // tokeniseraient leur contenu comme du balisage ordinaire sur
              // CHAQUE page réelle.
              tok_.set_content_mode(tb_.requested_mode(), tb_.requested_end_tag());
              break;
            case TreeBuilder::Action::Stop:
              tb_stopped_ = true;
              break;
          }
        }
        break;
      case Yield::NeedInput:
        return ParseStatus::NeedInput;
      case Yield::Interrupted:
        return ParseStatus::Interrupted;
      case Yield::Done:
        done_ = true;
        return ParseStatus::Done;
    }
  }
}

dom::WriteOutcome HtmlParser::document_write(std::string_view utf8) {
  return in_.write_at_insertion_point(utf8);
}

}  // namespace sshos::web::html
