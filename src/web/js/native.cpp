// src/web/js/native.cpp -- LES AIDES DES NATIFS (native.hpp). Ce qu'un natif
// rend est une Completion, jamais un Step : le répartiteur (Vm::appeler_natif)
// traduit, et décide seul du rejeu d'un refus du tas (NativeEntry::rejouable).
#include "web/js/native.hpp"

#include "web/js/vm.hpp"

namespace sshos::web::js {

Completion native_value(const Value& v) { return Completion{Completion::Kind::Normal, v, AbortCause::None}; }

// ⚠️ À RENDRE AVANT TOUTE ÉCRITURE SUR UN OBJET PRÉEXISTANT (R6) : un natif
// `rejouable` est réexécuté en entier après la collecte.
Completion native_heap_refusal() { return Completion{Completion::Kind::Abort, Value(), AbortCause::Heap}; }

}  // namespace sshos::web::js
