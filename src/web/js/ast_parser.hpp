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
#include "web/js/bornes.hpp"
#include "web/js/lexer.hpp"

namespace sshos::web::js {

// kMaxNestingDepth (256) vit dans web/js/bornes.hpp : la MÊME borne pour
// l'analyseur de script, JSON (phase B) et l'imbrication d'un motif (satellite R1).

struct ParseError {
  std::u16string message;       // en français, NOMMÉ : il devient une rangée visible
  uint32_t line = 0, col = 0;
  bool interrupted = false;     // vrai si l'analyse a été coupée par Interrupt, pas par une faute
};

class AstParser {
 public:
  // `amorce` : la syntaxe `%nom(…)` est reconnue en position d'expression
  // primaire. Faux pour tout script d'utilisateur : `%` n'y commence rien, et
  // l'erreur d'analyse est l'ordinaire (§12.4).
  explicit AstParser(std::u16string_view source, bool amorce = false);
  // FAUX sur erreur ; `err` est alors TOUJOURS renseignée. Consulte `in` À
  // CHAQUE NŒUD (via le lexeur, à chaque jeton). La compilation n'est PAS
  // reprenable (§8) : une interruption ABANDONNE, et l'appelant recompile.
  // Appelant de production : Compiler::compile() (tâche 6).
  [[nodiscard]] bool parse_program(Ast& out, Interrupt& in, ParseError& err);
  // Pour `new Function(p, corps)` : la liste de paramètres et le
  // corps sont analysés comme ceux d'une fonction. `out.root` est alors un
  // nœud Function anonyme (kFunExpression) dont le corps est la source
  // donnée au constructeur ; un `}` dans le corps est une erreur, jamais la
  // fin de la fonction. Appelant de production : Compiler::compile_function()
  // (le constructeur `Function`, tâche 11d).
  [[nodiscard]] bool parse_function_parts(std::u16string_view params, Ast& out,
                                          Interrupt& in, ParseError& err);

 private:
  Lexer lx_;
  size_t profondeur_ = 0;
  bool amorce_ = false;
};

// Rendu S-EXPRESSION de l'arbre, POUR LES TESTS : « (+ 1 (* 2 3)) ». Suffixé
// _for_tests ; balayage.py signalera le jour où plus aucun test ne le lit.
// Itératif (pile explicite) : l'épine gauche de cent mille nœuds s'imprime.
[[nodiscard]] std::string ast_to_sexpr_for_tests(const Ast& ast);

}  // namespace sshos::web::js
