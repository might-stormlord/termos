#include "web/html/parser.hpp"

namespace sshos::web::html {

ParseStatus HtmlParser::pump(Interrupt& in) {
  if (done_) return ParseStatus::Done;
  // ⚠️ SANS CONSOMMER UN OCTET, et le compteur monte : un
  // resume_after_script() oublié devient VISIBLE au lieu d'être un gel
  // silencieux (§13). Cas : web_html_parser_refuses_to_pump_while_suspended.
  if (suspended_) {
    ++reentry_refusals_;
    return ParseStatus::AwaitingScript;
  }
  // RAII, PAS UN `in_pump_ = false` EN FIN DE FONCTION : il y a quatre
  // `return` dans la boucle ci-dessous, et un cinquième s'ajoutera au J3.
  struct Marque {
    bool& f;
    explicit Marque(bool& x) : f(x) { f = true; }
    ~Marque() { f = false; }
  } marque(in_pump_);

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
        // où `RunScript` s'ajoute -- exactement le défaut que ce garde
        // existe pour interdire, et c'est lui qui a obligé cette tâche à
        // écrire la branche ci-dessous.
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
            case TreeBuilder::Action::RunScript:
              // LE POINT DE SUSPENSION, ET IL SE FAIT EN RENDANT LA MAIN : le
              // point d'insertion s'ouvre ICI, sur la PILE, et c'est ce que le
              // document.write du script trouvera au J3.
              suspended_ = true;
              in_.push_insertion_point();
              return ParseStatus::AwaitingScript;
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

void HtmlParser::resume_after_script() {
  // ⚠️ LA GARDE N'EST PAS DE LA DÉFENSE : le point d'insertion est une
  // PILE. Un resume de trop dépilerait celui du script ENGLOBANT, et le
  // write suivant atterrirait au mauvais endroit -- en silence.
  // Cas : web_html_parser_a_resume_without_a_suspension_changes_nothing
  if (!suspended_) return;
  suspended_ = false;
  in_.pop_insertion_point();
  // LA PILE D'ÉLÉMENTS OUVERTS PEUT AVOIR DES POIGNÉES MORTES depuis le
  // J3 (un script qui retire un élément ouvert). Appelée dès le J2 pour
  // que le chemin existe ; sa branche discriminante, elle, est éteinte et
  // déclarée telle (§15.1, n° 8, et le rapport de cette tâche).
  tb_.revalidate_open_elements();
}

dom::WriteOutcome HtmlParser::document_write(std::string_view utf8) {
  // ⚠️ REFUSÉ DEPUIS L'INTÉRIEUR DE pump(). La thèse du §4.5 est que
  // pump() n'est JAMAIS réentrée : une écriture qui viendrait de
  // l'intérieur voudrait dire qu'un script tourne dans la boucle
  // d'analyse, ce que ce modèle ne permet pas. NoInsertionPoint est la
  // bonne issue -- au J3 elle déclenchera le document.open() implicite.
  if (in_pump_) return dom::WriteOutcome::NoInsertionPoint;
  return in_.write_at_insertion_point(utf8);
}

bool HtmlParser::suspended() const { return suspended_; }
size_t HtmlParser::reentry_refusals_for_tests() const { return reentry_refusals_; }
const PendingScript& HtmlParser::pending_script() const { return tb_.pending_script(); }

}  // namespace sshos::web::html
