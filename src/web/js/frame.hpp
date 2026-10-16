// src/web/js/frame.hpp -- UNE TRAME D'EXÉCUTION de la machine (§9). Chaque
// champ qui tient une cellule est TRACÉ par Vm::trace_roots().
#pragma once
#include <cstdint>
#include "web/js/value.hpp"

namespace sshos::web::js {

class Chunk;
class Env;
class Fun;

// OÙ VA LA VALEUR QUE CETTE TRAME RENDRA.
enum class RetourVers : uint8_t {
  Pile,        // appel ordinaire : écrite dans la case `dest` de l'appelant, sp = dest + 1,
               // et l'appelant CONTINUE après son Call
  Construit,   // `new` : idem, mais si la valeur n'est pas un objet, c'est `this` qui est rendu
  Recu,        // appel INTERNE d'une instruction (accesseur, valueOf/toString) : écrite dans
               // `recu` de l'appelant, qui RÉEXÉCUTE son instruction à son étape (§9.4)
  Fin,         // la trame du programme : rend la complétion (par End, jamais par Return)
};

struct Frame {
  Chunk* chunk = nullptr;
  uint32_t pc = 0;
  Env* env = nullptr;
  Value this_v;
  Fun* callee = nullptr;          // nullptr pour la trame du programme
  uint32_t dest = 0;              // pour RetourVers::Pile/Construit : case de l'appelant
  RetourVers retour = RetourVers::Pile;
  // L'ÉTAT DE L'INSTRUCTION EN COURS (§9.4) : 0 = pas commencée. Remis à 0
  // quand l'instruction se termine. `recu` reçoit la valeur d'un appel interne.
  uint32_t etape = 0;
  Value recu;
  Value completion;               // SetCompletion / End
  uint32_t base_pile = 0;         // la pile de cette trame commence ici
  uint32_t base_gestionnaires = 0;// tâche 9
  Env* env_variables = nullptr;   // le maillon où vont les `var` d'un eval direct (tâche 8)
};

}  // namespace sshos::web::js
