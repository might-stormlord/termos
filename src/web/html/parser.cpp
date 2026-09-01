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
        if (!tb_stopped_ && tb_.accept(t) == TreeBuilder::Action::Stop) tb_stopped_ = true;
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
