// src/web/js/ast_parser.hpp -- l'analyseur descendant, BORNÉ.
//
// ⚠️ LA PROFONDEUR DE RÉCURSION N'EST PAS LA PROFONDEUR DE L'ARBRE. Une chaîne
// gauche-associative (binaire, logique, virgule, membre `.`, indexation `[]`,
// appel) s'analyse par une BOUCLE : elle ne récurse pas, n'entre pas dans
// kMaxNestingDepth, et la refuser serait un faux refus de code minifié réel.
// Seule l'imbrication RÉELLE compte : `(`, `[`, `{`, préfixe unaire,
// conditionnelle, affectation (associative à droite), corps de fonction,
// instruction imbriquée.
#pragma once
#include <string>
#include <string_view>
#include "web/engine/interrupt.hpp"
#include "web/js/ast.hpp"
#include "web/js/lexer.hpp"

namespace sshos::web::js {

// ⚠️ NON MESURÉE (§16.1). La même valeur, et le même esprit, que
// TreeBuilder::kMaxProfondeur. Elle borne aussi la profondeur JSON (phase B)
// et l'imbrication d'un motif (satellite R1).
inline constexpr size_t kMaxNestingDepth = 256;

struct ParseError {
  std::u16string message;       // en français, NOMMÉ : il devient une rangée visible
  uint32_t line = 0, col = 0;
  bool interrupted = false;     // vrai si l'analyse a été coupée par Interrupt, pas par une faute
};

class AstParser {
 public:
  explicit AstParser(std::u16string_view source);
  // FAUX sur erreur ; `err` est alors TOUJOURS renseignée. Consulte `in` À
  // CHAQUE NŒUD (via le lexeur, à chaque jeton). La compilation n'est PAS
  // reprenable (§8) : une interruption ABANDONNE, et l'appelant recompile.
  //
  // ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est Compiler::compile()
  // (tâche 6) ; retirer cette mention à son arrivée.
  [[nodiscard]] bool parse_program(Ast& out, Interrupt& in, ParseError& err);
  // Pour `new Function(p, corps)` (phase B) : la liste de paramètres et le
  // corps sont analysés comme ceux d'une fonction. `out.root` est alors un
  // nœud Function anonyme (kFunExpression) dont le corps est la source
  // donnée au constructeur ; un `}` dans le corps est une erreur, jamais la
  // fin de la fonction.
  //
  // ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est le constructeur
  // `Function` (phase B) ; retirer cette mention à son arrivée.
  [[nodiscard]] bool parse_function_parts(std::u16string_view params, Ast& out,
                                          Interrupt& in, ParseError& err);

 private:
  Lexer lx_;
  size_t profondeur_ = 0;
};

// Rendu S-EXPRESSION de l'arbre, POUR LES TESTS : « (+ 1 (* 2 3)) ». Suffixé
// _for_tests ; balayage.py signalera le jour où plus aucun test ne le lit.
// Itératif (pile explicite) : l'épine gauche de cent mille nœuds s'imprime.
[[nodiscard]] std::string ast_to_sexpr_for_tests(const Ast& ast);

}  // namespace sshos::web::js
