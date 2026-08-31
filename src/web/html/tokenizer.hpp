#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "web/engine/interrupt.hpp"
#include "web/html/input_stream.hpp"

namespace sshos::web::html {

struct Attribute {
  std::string name, value;  // nom minuscule, dédupliqué (le PREMIER gagne)
};

// TOUT JETON PORTE SON ÉTENDUE SOURCE [offset, end), EN OCTETS DU FLUX DÉCODÉ.
// Ce n'est pas de la décoration : c'est l'oracle de partition (O3), et c'est ce
// que la liste d'affichage recopie dans Segment::col_source.
struct StartTagToken {
  std::string name;
  std::vector<Attribute> attrs;
  bool self_closing = false;
  size_t offset = 0, end = 0;
};
struct EndTagToken {
  std::string name;
  size_t offset = 0, end = 0;
};

// UN POINT DE CODE PAR JETON, comme le dit le WHATWG, JAMAIS une plage. Une
// plage rendrait le flux SENSIBLE AU DÉCOUPAGE des append() et tuerait
// l'oracle d'ordonnancement (O1), le plus précieux des cinq. La fusion en
// nœuds Text appartient au constructeur d'arbre (Mutation::append_data).
struct CharacterToken {
  char32_t ch = 0;
  size_t offset = 0, end = 0;
};
struct EofToken {
  size_t offset = 0, end = 0;
};

// ⚠️ LES JETONS POSSÈDENT LEURS CHAÎNES (std::string), JAMAIS un string_view
// dans buf_ : append() réalloue, et compact() déplacera (tâche 4). C'est le
// prix explicite de la réentrance, payé une fois ici plutôt que débogué au J3
// sous ASan.
//
// ⚠️ QUATRE ALTERNATIVES ICI, SIX À LA TÂCHE 6 : DoctypeToken et CommentToken
// arrivent avec leurs sept transitions de récupération. Les ajouter fera
// échouer la compilation de CHAQUE std::visit exhaustif -- c'est le garde du
// compilateur sur un variant, et c'est le mécanisme, pas un effet de bord.
using Token = std::variant<StartTagToken, EndTagToken, CharacterToken, EofToken>;

// LES ÉTATS DE LA SECTION *Tokenization* DE LA NORME, NOMMÉS UN PAR UN, dans un
// MEMBRE `uint8_t` -- JAMAIS une position dans une fonction récursive. C'est
// cette phrase-là qui EST la suspendabilité : tout ce que le tokeniseur sait
// vit dans les membres de cette classe, rien ne vit dans la pile d'appel.
//
// ⚠️ QUATORZE ICI, SOIXANTE-DIX-SEPT À LA TÂCHE 5 (quatre-vingts dans la
// norme, moins les trois états CdataSection*, coupés -- décision 6). Ce
// tokeniseur-CI ne connaît ni référence de caractère, ni commentaire, ni
// DOCTYPE, ni RAWTEXT/RCDATA/ScriptData : `&amp;` sort tel quel, `<!…>` est
// avalé. CETTE PHRASE DOIT DISPARAÎTRE À LA TÂCHE 5, remplacée par celle du
// §7.2 -- sans elle, le fichier laisserait croire à une conformité totale.
enum class TokState : uint8_t {
  Data, TagOpen, EndTagOpen, TagName,
  BeforeAttributeName, AttributeName, AfterAttributeName, BeforeAttributeValue,
  AttributeValueDoubleQuoted, AttributeValueSingleQuoted, AttributeValueUnquoted,
  AfterAttributeValueQuoted, SelfClosingStartTag, BogusComment,
};

// POURQUOI next() A RENDU LA MAIN. enum class + -Wswitch -Werror : ajouter une
// raison sans la traiter chez l'appelant ne compile pas.
//
// QUATRE VALEURS, ET PAS CINQ : un `Suspended` a été écrit puis RETIRÉ. Dans
// une machine à TIRER, c'est l'APPELANT qui cesse de tirer ; une valeur « je
// me suis suspendu » n'aurait aucun producteur, ni au J2 ni au J3.
enum class Yield : uint8_t {
  Token,        // `out` porte un jeton ; rappeler next() tout de suite
  NeedInput,    // flux épuisé et PAS clos ; append() puis rappeler
  Interrupted,  // Interrupt::stopped() ; L'ÉTAT RESTE REPRENABLE, TEL QUEL
  Done,         // l'EofToken a été rendu ; next() rendra Done à jamais
};

class Tokenizer {
 public:
  explicit Tokenizer(InputStream& in) : in_(in) {}

  // TIRE LE PROCHAIN JETON.
  //
  // ⚠️ `Interrupt` EST CONSULTÉE UNE FOIS PAR OCTET CONSOMMÉ, EN UN SEUL
  // ENDROIT (consume()) -- pas une fois par JETON ÉMIS. Trois familles d'états
  // pourront avaler 8 Mio sans produire un seul jeton (RAWTEXT/ScriptData,
  // Comment, BogusComment) ; un poll() par jeton ne les couvrirait pas du tout.
  // Interrupt::poll() ne consulte qu'un passage sur kPollInterval (= 256), donc
  // le grain de l'octet est GRATUIT -- c'est la transposition exacte du grain
  // du GLYPHE de wrap_line() (page.cpp, ruling T7-R3 du J1).
  [[nodiscard]] Yield next(Token& out, Interrupt& in);

  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR, et la
  // convention du dépôt est massive. Le second passage de balayage.py signale
  // une API `_for_tests` que plus aucun test n'appelle ; un `state()` nu aurait
  // échappé aux DEUX passages, comme vt::Parser::state() y échappe aujourd'hui.
  [[nodiscard]] TokState state_for_tests() const { return state_; }

 private:
  [[nodiscard]] int consume(Interrupt& in);
  [[nodiscard]] Yield finish_tag(Token& out);
  [[nodiscard]] Yield at_eof(Token& out);
  [[nodiscard]] std::string& tag_name();
  [[nodiscard]] std::vector<Attribute>* attrs();

  InputStream& in_;
  TokState state_ = TokState::Data;
  std::optional<Token> current_;  // LE JETON PARTIEL, ENTRE DEUX APPELS
  size_t token_offset_ = 0;
  bool done_ = false;
  // ⚠️ PAS DE return_state_, PAS DE temp_, PAS DE char_ref_code_, PAS DE mode_
  // NI D'appropriate_end_tag_ : ce sont les membres des références de
  // caractères et des cinq ContentMode, qui arrivent à la tâche 5. Un membre
  // sans lecteur serait ici de la mémoire en écriture seule.
};

}  // namespace sshos::web::html
