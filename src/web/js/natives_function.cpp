// src/web/js/natives_function.cpp -- LES NATIFS DE Function (ES5.1 §15.3).
// ⚠️ Un natif n'appelle JAMAIS de JavaScript (§9.5) : il ne reçoit que des
// valeurs converties par le répartiteur.
#include "web/js/native.hpp"

#include "web/js/vm.hpp"

namespace sshos::web::js {

// Function.prototype LUI-MÊME (ES5.1 §15.3.4) : « itself a Function object …
// that, when invoked, accepts any arguments and returns undefined ». Pas de
// [[Construct]] (la ligne de kNatives n'en a pas).
Completion nat_function_prototype(Vm&, const Value&, const Value*, size_t, Interrupt&) {
  return native_value(Value::undefined());
}

}  // namespace sshos::web::js
