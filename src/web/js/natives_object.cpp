// src/web/js/natives_object.cpp -- LES NATIFS D'Object (ES5.1 §15.2).
// ⚠️ Un natif n'appelle JAMAIS de JavaScript (§9.5) : il ne reçoit que des
// valeurs converties par le répartiteur, et il écrit par les MUTATEURS
// d'Obj, jamais par un champ (R6).
#include <string>
#include <string_view>

#include "web/js/native.hpp"
#include "web/js/vm.hpp"

namespace sshos::web::js {

namespace {

// [[Class]] (ES5.1 §8.6.2), lu sur la FORME de la cellule : aucune propriété
// lue, donc aucun accesseur appelé.
std::u16string_view classe_de(const Value& v) {
  switch (v.js_type()) {
    case Type::Undefined: return u"Undefined";
    case Type::Null: return u"Null";
    // Une PRIMITIVE : sa classe SANS l'envelopper (étape 3, ToObject, n'a pas
    // d'effet observable autre que la classe).
    case Type::Bool: return u"Boolean";
    case Type::Number: return u"Number";
    case Type::String: return u"String";
    case Type::Function: return u"Function";
    case Type::Object: break;
  }
  const Obj* o = v.as_obj();
  switch (o->cell_kind()) {
    case CellKind::Arr: return u"Array";
    case CellKind::Fun: return u"Function";
    case CellKind::Args: return u"Arguments";
    case CellKind::Box:
      switch (static_cast<const Box*>(o)->box_class()) {
        case BoxClass::Number: return u"Number";
        case BoxClass::String: return u"String";
        case BoxClass::Boolean: return u"Boolean";
        case BoxClass::Date: return u"Date";
        case BoxClass::Error: return u"Error";
        case BoxClass::Math: return u"Math";
        case BoxClass::Json: return u"JSON";
      }
      break;
    case CellKind::Obj:
    case CellKind::Str:
    case CellKind::Env:
    case CellKind::Chunk: break;
  }
  return u"Object";
}

}  // namespace

// Object.prototype.toString (ES5.1 §15.2.4.2) : « [object » + [[Class]] + « ] ».
// Le `this` BRUT : undefined et null ont leur classe (étapes 1-2).
Completion nat_object_proto_to_string(Vm& vm, const Value& self, const Value*, size_t, Interrupt&) {
  std::u16string r = u"[object ";
  r += classe_de(self);
  r += u']';
  Str* s = vm.heap().new_string(r);
  if (s == nullptr) return native_heap_refusal();
  return native_value(Value::string(s));
}

}  // namespace sshos::web::js
