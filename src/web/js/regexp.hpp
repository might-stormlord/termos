// src/web/js/regexp.hpp -- L'OBJET RegExp (satellite R4) : la fabrique PARTAGÉE
// par l'opcode NewRegex (vm.cpp), l'intrinsèque %RegexCreate (natives_regexp.cpp,
// R4b) et le constructeur de la Vm (RegExp.prototype est lui-même une RegExp,
// ES5.1 §15.10.6).
#pragma once
#include <cstdint>
#include <memory>
#include "web/js/regex/regex.hpp"

namespace sshos::web::js {

class Vm;
class Obj;
class Chunk;
class Regex;

// Une RegExp de prototype `proto`, de programme POSSÉDÉ (`propre`, non nul) ou
// EMPRUNTÉ (`porteur`->motifs[`indice`], si `propre` est nul). Pose, DANS CET
// ORDRE (ES5.1 §15.10.7.1-.5), source, global, ignoreCase, multiline -- non
// inscriptibles, non énumérables, non configurables -- puis lastIndex = 0,
// inscriptible SEULEMENT (§12.9 : non configurable, donc jamais un accesseur).
// ⚠️ ALLOUE TOUT AVANT DE RENDRE et n'écrit que sur la cellule NEUVE : nullptr au
// plafond, rien d'observable n'a eu lieu -- l'appelant fait refus_du_tas()
// (l'opcode), native_heap_refusal() (le natif) ou naufrage_ (le constructeur).
[[nodiscard]] Regex* regexp_instancier(Vm& vm, Obj* proto, std::unique_ptr<RegexProgram> propre,
                                       Chunk* porteur, uint32_t indice);

}  // namespace sshos::web::js
