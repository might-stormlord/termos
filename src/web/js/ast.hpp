// src/web/js/ast.hpp -- L'ARBRE JETABLE. Il ne vit pas dans le tas JS, il
// n'est jamais visible d'un script, il est détruit à la fin de compile().
//
// ⚠️ C'EST UNE ARÈNE : `std::vector<AstNode>` et des indices `uint32_t`, jamais
// des pointeurs possédants. Une chaîne gauche-associative de cent mille
// opérandes (`a+a+a+…`, du code minifié) produit une épine gauche de cent
// mille nœuds ; un arbre de `unique_ptr` la détruirait par cent mille appels
// imbriqués. Ici la destruction est celle d'un vecteur : jamais récursive.
// Et quiconque DESCEND l'arbre (le compilateur, tâche 6 ; le rendu de test)
// descend une chaîne gauche par une BOUCLE, jamais par récursion.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace sshos::web::js {

inline constexpr uint32_t kNone = 0xFFFFFFFFu;

enum class AstKind : uint8_t {
  // Expressions
  Number, String, Template, Regex, Ident, This, Null, True, False,
  // Template : list = morceaux, ALTERNÉS : String cuite, expression, String
  //   cuite, …, String cuite (toujours un de plus que d'expressions).
  // Regex : str = corps ; a = drapeaux -- ⚠️ un indice de CHAÎNE, pas de nœud.
  ArrayLit,    // list = éléments, kNone pour un trou ([1,,2])
  ObjectLit,   // list = Prop
  Prop,        // str = clé ; a = valeur ; op = Init | Getter | Setter
  Function,    // voir FunFlag ; str = nom ou kNone ; list = paramètres (indices de chaînes) ; a = Block
  Member,      // a = objet ; str = nom
  Index,       // a = objet ; b = clé
  Call,        // a = appelé ; list = arguments
  New,         // a = constructeur ; list = arguments
  Unary,       // op ; a
  Update,      // op (PreInc PreDec PostInc PostDec) ; a
  Binary,      // op ; a ; b
  Logical,     // op (And Or) ; a ; b
  Conditional, // a ? b : c
  Assign,      // op (Assign, ou l'opérateur composé) ; a = cible ; b = valeur
  Sequence,    // list
  Intrinsic,   // `%nom(a…)` -- AMORCE SEULEMENT (§12.4) : str = nom ; list = arguments
  // Instructions
  Program,     // list ; flags : Strict
  VarDecl,     // op = Var | Let | Const ; list = Declarator
  Declarator,  // str = nom ; a = initialiseur ou kNone
  FunctionDecl,// comme Function
  ExprStmt, Block, Empty, Debugger,
  If,          // a ; b ; c (else ou kNone)
  For,         // a = init (VarDecl ou expression ou kNone) ; b = test ; c = mise à jour ; d = corps
  ForIn,       // a = VarDecl à UN déclarateur, ou cible ; b = objet ; c = corps
  While, DoWhile,           // a = test ; b = corps
  Continue, Break,          // str = étiquette ou kNone
  Return,                   // a ou kNone
  With,                     // a = objet ; b = corps
  Switch,                   // a = discriminant ; list = Case
  Case,                     // a = test (kNone : default) ; list = instructions
  Labeled,                  // str = étiquette ; a
  Throw,                    // a
  Try,                      // a = bloc ; str = paramètre de catch ou kNone ; b = bloc catch ou kNone ; c = finally ou kNone
};

enum class AstOp : uint8_t {
  None,
  Add, Sub, Mul, Div, Mod, Shl, Shr, Ushr, BitAnd, BitOr, BitXor,
  Eq, Ne, StrictEq, StrictNe, Lt, Gt, Le, Ge, In, InstanceOf,
  And, Or,
  Neg, Plus, Not, BitNot, Typeof, Void, Delete,
  PreInc, PreDec, PostInc, PostDec,
  Assign,                       // affectation simple ; un composé porte l'opérateur binaire
  Var, Let, Const,              // VarDecl
  Init, Getter, Setter,         // Prop
};

enum FunFlag : uint8_t {
  kFunExpression = 1,           // expression de fonction (son nom lie dans SA portée)
  kFunArrow = 2,                // `this` et `arguments` LEXICAUX
  kFunStrict = 4,               // directive reconnue -- sémantique NON appliquée (§5.3)
  kFunUsesArguments = 8,        // le corps mentionne l'identifiant `arguments`
  kFunHasDirectEval = 16,       // le corps contient un appel `eval(…)` -- D.2 m30 : alors
                                // `arguments` est construit même sans mention
  kFunConciseBody = 32,         // fléchée `x => expr` : a = l'expression, pas un Block
  kFunLexicalArguments = 64,    // posé par le COMPILATEUR (pas l'analyseur) : le corps
                                // déclare `let`/`const arguments` à son niveau -- alors pas
                                // d'objet `arguments` (ES2015 §9.2.12 étape 18)
  kFunBuiltin = 128,            // posé par le COMPILATEUR en mode Bootstrap sur CHAQUE
                                // fonction : `this` BRUT (une intégrée n'est pas du « code de
                                // fonction » au sens du §10.4.3), PAS de `prototype`, PAS de
                                // [[Construct]] sauf Fun::mark_bootstrap_constructor()
};

struct AstNode {
  AstKind kind;
  AstOp op = AstOp::None;
  uint8_t flags = 0;
  uint32_t a = kNone, b = kNone, c = kNone, d = kNone;
  uint32_t str = kNone;         // index dans Ast::strings
  double num = 0;
  uint32_t line = 0, col = 0;
  std::vector<uint32_t> list;   // fils variadiques (indices de nœuds, ou de chaînes pour les paramètres)
};

struct Ast {
  std::vector<AstNode> nodes;
  std::vector<std::u16string> strings;
  uint32_t root = kNone;
};

}  // namespace sshos::web::js
