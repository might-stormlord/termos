// src/web/js/lexer.hpp
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include "web/engine/interrupt.hpp"

namespace sshos::web::js {

enum class Tok : uint8_t {
  Eof, Error, Interrupted,
  Ident,        // y compris `let`, `of`, `get`, `set` : contextuels, l'analyseur tranche
  Keyword,
  Number, String,
  Regex,        // texte_ = corps, drapeaux_ = drapeaux
  // GABARITS : `a${ -> TemplateHead ; }b${ -> TemplateMiddle ; }c` -> TemplateTail ;
  // `abc` sans substitution -> NoSubstTemplate. La valeur cuite est dans texte_.
  NoSubstTemplate, TemplateHead, TemplateMiddle, TemplateTail,
  Punct,
};

enum class Kw : uint8_t {
  Break, Case, Catch, Continue, Debugger, Default, Delete, Do, Else, Finally, For,
  Function, If, In, Instanceof, New, Return, Switch, This, Throw, Try, Typeof, Var,
  Void, While, With, Null, True, False, Const,
  // RÉSERVÉS POUR L'AVENIR (ES5.1 §7.6.1.2) : l'analyseur les REFUSE NOMMÉMENT
  // (§5.2 de la spec : « `class` n'existe pas au jalon 3 »).
  Class, Enum, Extends, Super, Export, Import,
};

enum class Punct : uint8_t {
  LBrace, RBrace, LParen, RParen, LBracket, RBracket, Dot, Semi, Comma,
  Lt, Gt, Le, Ge, Eq, Ne, StrictEq, StrictNe, Plus, Minus, Star, Percent,
  PlusPlus, MinusMinus, Shl, Shr, Ushr, Amp, Pipe, Caret, Bang, Tilde,
  AmpAmp, PipePipe, Question, Colon, Assign, PlusAssign, MinusAssign,
  StarAssign, PercentAssign, ShlAssign, ShrAssign, UshrAssign, AmpAssign,
  PipeAssign, CaretAssign, Slash, SlashAssign, Arrow,
  Ellipsis,     // reconnu pour être REFUSÉ NOMMÉMENT (§5.2), jamais lu comme trois points
};

struct Token {
  Tok tok = Tok::Eof;
  Kw kw = Kw::Break;            // si tok == Keyword
  Punct punct = Punct::Semi;    // si tok == Punct
  double number = 0;            // si tok == Number
  std::u16string text;          // Ident (après \uXXXX), String/Template (cuite), Regex (corps), Error (message)
  std::u16string flags;         // si tok == Regex
  uint32_t start = 0, end = 0;  // décalages en UNITÉS dans la source
  uint32_t line = 1, col = 1;   // du premier caractère, pour les messages
  // ⚠️ L'ASI REPOSE ENTIÈREMENT SUR CE BIT : vrai si au moins une fin de
  // ligne (LF, CR, U+2028, U+2029, ou un commentaire /* */ qui en contient
  // une) sépare ce jeton du précédent.
  bool newline_before = false;
};

enum class Goal : uint8_t { Division, RegExp };

class Lexer {
 public:
  explicit Lexer(std::u16string_view source);
  // UN JETON. ⚠️ CONSULTE `in` À CHAQUE APPEL (§15.1, boucle n° 2) : un script
  // minifié de 1 Mio est un seul appel de compile(), et sans ce poll le moteur
  // cesse de répondre pendant toute la compilation. Rend Tok::Interrupted dès
  // que in.stopped().
  [[nodiscard]] Token jeton_suivant(Goal goal, Interrupt& in);
  // APRÈS le `}` qui ferme une substitution de gabarit : relit la suite comme
  // TemplateMiddle ou TemplateTail. Appelé par l'analyseur, qui seul sait
  // qu'un `}` ferme une substitution plutôt qu'un bloc.
  [[nodiscard]] Token suite_de_gabarit(Interrupt& in);
  [[nodiscard]] uint32_t position() const { return pos_; }
  // L'analyseur rembobine pour les deux seules lectures à deux jetons
  // d'ES5.1+ : `(`…`)` `=>` (fonction fléchée) et `let` en tête d'instruction.
  void rembobiner(uint32_t pos, uint32_t line, uint32_t col);

 private:
  std::u16string_view src_;
  uint32_t pos_ = 0, line_ = 1, col_ = 1;
  bool debut_de_ligne_ = true;   // pour `-->` (commentaire HTML de fin)

  // Aides privées (tout le lexeur est un seul fichier, lexer.cpp).
  [[nodiscard]] int ch(size_t k = 0) const;   // -1 en fin de source
  void avancer();                              // une unité ; CR LF compte pour une fin de ligne
  [[nodiscard]] bool sauter_blancs(Token& t);  // faux si erreur (commentaire non terminé)
  [[nodiscard]] Token jeton_depuis(Token t);   // pose start/end/line/col déjà connus
  void lire_nombre(Token& t);
  void lire_chaine(Token& t, char16_t quote);
  void lire_identifiant(Token& t);
  void lire_regex(Token& t);
  void lire_gabarit(Token& t);                 // après l'ouverture : jusqu'à ` ou ${
  // Lit un échappement (le `\` est consommé). Faux + message si invalide.
  [[nodiscard]] bool lire_echappement(std::u16string& out, bool gabarit, const char16_t*& msg);
  void echouer(Token& t, const char16_t* msg);
};

[[nodiscard]] bool is_line_terminator(char16_t c);   // LF CR U+2028 U+2029
[[nodiscard]] bool is_js_whitespace(char16_t c);     // TAB VT FF SP NBSP FEFF + Zs (liste close)

}  // namespace sshos::web::js
