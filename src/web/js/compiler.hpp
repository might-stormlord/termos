// src/web/js/compiler.hpp -- DE LA SOURCE AU BYTECODE : analyse (AstParser),
// puis descente de l'arbre jetable vers un Chunk.
//
// ⚠️ LA DESCENTE NE RÉCURSE QUE SUR L'IMBRICATION RÉELLE, celle que
// l'analyseur borne à kMaxNestingDepth. Les chaînes qu'il lit par une BOUCLE
// sans les compter -- épines gauches (binaire et logique ; membre, indexation
// et appel mêlés) et épines droites (sinon de `?:`, `else if`) -- sont
// descendues ici par une boucle aussi : cent mille maillons compilent en Debug.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include "web/engine/interrupt.hpp"
#include "web/js/chunk.hpp"
#include "web/js/heap.hpp"

namespace sshos::web::js {

struct CompileError {
  std::u16string message;          // NOMMÉ : il devient une rangée visible
  uint32_t line = 0, col = 0;
  bool interrupted = false;
  // LE TAS a manqué (une chaîne, un nom, le bytecode, le scellement) : ce
  // n'est PAS une faute du script -- la machine en fait un Abort(Heap) (§19.1),
  // jamais une SyntaxError. Le message reste nommé.
  bool heap = false;
};

enum class CompileMode : uint8_t {
  Program,      // un <script> : `var` et fonctions remontés dans l'objet GLOBAL
  Eval,         // eval direct : `var` remontés dans le maillon VARIABLE de l'appelant (tâche 8)
  Function,     // `new Function(p…, corps)` : gabarit [1] = la fonction, gabarit [0] = un programme vide
  // L'AMORCE (§12.3, §12.4 ; bootstrap.hpp) : compilée comme un Program, mais
  // `%nom(…)` est reconnu, et CHAQUE gabarit porte kFunBuiltin. Appelant :
  // compile_bootstrap (builtins_boot.cpp) seul.
  Bootstrap,
};

// Appelant : Vm::eval() (tâche 7) -- elle-même orpheline déclarée jusqu'au
// pont des <script> (phase C).
class Compiler {
 public:
  // nullptr sur erreur ; `err` est alors TOUJOURS renseignée. Consulte `in`
  // (lexeur et analyseur à chaque jeton/nœud ; le compilateur à chaque
  // instruction). La compilation n'est PAS reprenable (§8 de la spec).
  //
  // ⚠️ Rendre un Chunk* NU est LÉGAL parce qu'AUCUNE COLLECTE NE SURVIENT
  // ENTRE LE RETOUR DE compile() ET L'ENRACINEMENT (§9.2). Pas parce
  // qu'« aucune Vm ne tourne » -- c'est faux pour un eval direct :
  // Vm::entrer_eval() compile AU MILIEU d'une instruction, sous dispatch().
  // C'est sûr parce qu'aucune collecte ne tombe DANS une instruction (le
  // point de sûreté est en tête de boucle, et collect_when_idle() refuse
  // sous Heap::Execution), et Vm::eval() ne collecte qu'AVANT d'appeler
  // compile(). L'appelant doit l'enraciner avant la fin de l'instruction
  // (entrer_eval : dans la trame qu'il pousse) ou avant toute exécution
  // (eval : programme_).
  [[nodiscard]] static Chunk* compile(Heap& h, std::u16string_view source, CompileMode mode,
                                      Interrupt& in, CompileError& err);
  // LE CONSTRUCTEUR Function (ES5.1 §15.3.2.1). `params` : les paramètres joints
  // par des virgules ; `corps` : le corps, où un `}` est une erreur et jamais la
  // fin. Premier appelant de production d'AstParser::parse_function_parts
  // (orpheline de la phase A). Même contrat que compile() (Chunk* nu : §9.2).
  // Appelant : Vm::construire_fonction.
  [[nodiscard]] static Chunk* compile_function(Heap& h, std::u16string_view params,
                                               std::u16string_view corps, Interrupt& in,
                                               CompileError& err);
};

}  // namespace sshos::web::js
