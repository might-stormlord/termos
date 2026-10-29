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

// make_error rend undefined au plafond : le refus est alors celui du tas, que le
// répartiteur rejoue (l'erreur se fabrique avant tout effet).
Completion native_throw(Vm& vm, ErrorKind k, std::u16string_view message) {
  const Value e = vm.make_error(k, message);
  if (e.is_undefined()) return native_heap_refusal();
  return Completion{Completion::Kind::Throw, e, AbortCause::None};
}

}  // namespace sshos::web::js
